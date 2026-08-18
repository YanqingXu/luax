#include "core/function.hpp"
#include "core/metatable.hpp"
#include "core/table.hpp"
#include "core/userdata.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/runtime_services.hpp"
#include "stdlib/native_call.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <new>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax GC allocation-transaction contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

class FailOnNthResource final : public std::pmr::memory_resource {
public:
    void failAfter(std::size_t relativeAttempt) noexcept {
        failOnAttempt_ = allocationAttempts_ + relativeAttempt;
    }

    void disableFailure() noexcept {
        failOnAttempt_ = 0;
    }

    [[nodiscard]] std::size_t liveBytes() const noexcept {
        return liveBytes_;
    }

    [[nodiscard]] std::size_t allocations() const noexcept {
        return allocations_;
    }

    [[nodiscard]] std::size_t deallocations() const noexcept {
        return deallocations_;
    }

    [[nodiscard]] std::size_t allocationAttempts() const noexcept {
        return allocationAttempts_;
    }

private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        ++allocationAttempts_;
        if (failOnAttempt_ != 0 && allocationAttempts_ == failOnAttempt_) {
            throw std::bad_alloc();
        }

        void* pointer = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_ += bytes;
        ++allocations_;
        return pointer;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        require(bytes <= liveBytes_, "upstream live-byte accounting underflow");
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        liveBytes_ -= bytes;
        ++deallocations_;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    std::size_t liveBytes_ = 0;
    std::size_t allocations_ = 0;
    std::size_t deallocations_ = 0;
    std::size_t allocationAttempts_ = 0;
    std::size_t failOnAttempt_ = 0;
};

struct GCSnapshot {
    Lua::usize objects = 0;
    Lua::usize roots = 0;
    Lua::usize pendingFinalizers = 0;
    Lua::usize totalMemory = 0;
    Lua::usize accountedMemory = 0;
    Lua::isize debtBytes = 0;
};

[[nodiscard]] GCSnapshot snapshot(const Lua::GarbageCollector& gc) {
    return GCSnapshot{gc.getObjectCount(),          gc.getRootCount(),       gc.getPendingFinalizerCount(),
                      gc.getTotalMemory(),          gc.getAccountedMemory(), gc.getDebtBytes()};
}

void requireSameSnapshot(const GCSnapshot& actual, const GCSnapshot& expected, const std::string& message) {
    require(actual.objects == expected.objects && actual.roots == expected.roots &&
                actual.pendingFinalizers == expected.pendingFinalizers && actual.totalMemory == expected.totalMemory &&
                actual.accountedMemory == expected.accountedMemory && actual.debtBytes == expected.debtBytes,
            message);
}

void noOpFinalizer(Lua::NativeCallFrame&) {}

int finalizerCalls = 0;

void recordingFinalizer(Lua::NativeCallFrame&) {
    ++finalizerCalls;
}

[[nodiscard]] luax::HostFunction makeNoOpHostFunction() {
    return luax::HostFunction([](luax::HostCallContext&, std::span<const luax::ValueView>)
                                  -> luax::Result<luax::HostStep> { return luax::HostStep::completed(); });
}

class FinalizerFixture {
public:
    explicit FinalizerFixture(std::shared_ptr<FailOnNthResource> resource)
        : upstream(std::move(resource)), context(upstream), state(Lua::LuaState::newResourceState(context)) {
        require(state != nullptr, "allocator-backed Lua state is created");

        Lua::GarbageCollector& gc = context.gc();
        metatable = gc.createRoot<Lua::Table>();
        finalizer = gc.createRoot<Lua::Function>(&noOpFinalizer);
        metatable->set(Lua::Value(context.globalState().getMetamethodName(Lua::TMS::TM_GC)), Lua::Value(finalizer));
        userdata = gc.create<Lua::Userdata>(Lua::usize{256});
        userdata->setMetatable(metatable);
    }

    FinalizerFixture(const FinalizerFixture&) = delete;
    FinalizerFixture& operator=(const FinalizerFixture&) = delete;

    ~FinalizerFixture() {
        upstream->disableFailure();
        Lua::LuaState::destroyState(state);
    }

    std::shared_ptr<FailOnNthResource> upstream;
    Lua::EngineContext context;
    Lua::LuaState* state = nullptr;
    Lua::Table* metatable = nullptr;
    Lua::Function* finalizer = nullptr;
    Lua::Userdata* userdata = nullptr;
};

[[nodiscard]] std::size_t successfulRootAllocationAttempts() {
    auto upstream = std::make_shared<FailOnNthResource>();
    std::size_t attempts = 0;
    {
        Lua::EngineContext context(upstream);
        Lua::GarbageCollector& gc = context.gc();
        const std::size_t before = upstream->allocationAttempts();
        Lua::Userdata* userdata = gc.createRoot<Lua::Userdata>(Lua::usize{4096});
        attempts = upstream->allocationAttempts() - before;
        gc.removeRoot(userdata);
        gc.destroyManagedObject(userdata);
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "successful root-allocation probe releases every upstream block");
    return attempts;
}

[[nodiscard]] std::size_t successfulFinalizerSchedulingAttempts() {
    auto upstream = std::make_shared<FailOnNthResource>();
    std::size_t attempts = 0;
    {
        FinalizerFixture fixture(upstream);
        const std::size_t before = upstream->allocationAttempts();
        (void)fixture.context.gc().collectAutomatic(fixture.context.strings(), fixture.state);
        attempts = upstream->allocationAttempts() - before;
        require(fixture.context.gc().getPendingFinalizerCount() == 1 &&
                    (fixture.userdata->getMarked() & Lua::GCBits::FINALIZED) != 0,
                "successful scheduling probe publishes exactly one finalized userdata");
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "successful finalizer-scheduling probe releases every upstream block");
    return attempts;
}

[[nodiscard]] std::size_t successfulHostRootAllocationAttempts() {
    auto upstream = std::make_shared<FailOnNthResource>();
    std::size_t attempts = 0;
    {
        Lua::LuaAllocator allocator(upstream);
        Lua::GarbageCollector gc(&allocator);
        const std::size_t before = upstream->allocationAttempts();
        Lua::Function* function = gc.createRoot<Lua::Function>(makeNoOpHostFunction());
        attempts = upstream->allocationAttempts() - before;
        gc.removeRoot(function);
        gc.destroyManagedObject(function);
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "successful HostFunction root probe releases object, callback holder, and root storage");
    return attempts;
}

void verifyAllocatorSnapshotsSurviveRebinding() {
    auto original = std::make_shared<FailOnNthResource>();
    auto replacement = std::make_shared<FailOnNthResource>();
    {
        Lua::LuaAllocator allocator(original);
        Lua::GarbageCollector gc(&allocator);
        Lua::Userdata* userdata = gc.create<Lua::Userdata>(Lua::usize{4096});
        require(original->allocations() == 2 && original->liveBytes() != 0,
                "userdata object and payload are both charged to the creation resource");

        allocator.setMemoryResource(replacement);
        gc.destroyManagedObject(userdata);
        require(original->liveBytes() == 0 && original->allocations() == original->deallocations(),
                "GC object and payload snapshots ignore allocator rebinding and return to the original resource");
        require(replacement->allocations() == 0 && replacement->deallocations() == 0,
                "allocator rebinding cannot redirect destruction to a resource that never allocated the blocks");
    }
    require(original->liveBytes() == 0 && replacement->liveBytes() == 0,
            "allocator snapshot fixture leaves both resources empty");
}

} // namespace

int main() {
    verifyAllocatorSnapshotsSurviveRebinding();

    const std::size_t rootAttempts = successfulRootAllocationAttempts();
    require(rootAttempts >= 3, "rooted userdata creation exercises object, payload, and root storage");

    for (std::size_t failure = 1; failure <= rootAttempts; ++failure) {
        auto upstream = std::make_shared<FailOnNthResource>();
        {
            Lua::EngineContext context(upstream);
            Lua::GarbageCollector& gc = context.gc();
            const GCSnapshot baseline = snapshot(gc);
            const std::size_t baselineLiveBytes = upstream->liveBytes();

            upstream->failAfter(failure);
            bool rejected = false;
            try {
                (void)gc.createRoot<Lua::Userdata>(Lua::usize{4096});
            } catch (const std::bad_alloc&) {
                rejected = true;
            }

            require(rejected, "each rooted userdata allocation point propagates bad_alloc");
            requireSameSnapshot(snapshot(gc), baseline,
                                "failed rooted userdata creation restores GC lists and accounting");
            require(upstream->liveBytes() == baselineLiveBytes,
                    "failed rooted userdata creation releases every partially acquired block");

            upstream->disableFailure();
            Lua::Userdata* retry = gc.createRoot<Lua::Userdata>(Lua::usize{4096});
            require(retry != nullptr && gc.isRoot(retry), "rooted userdata creation is retryable after bad_alloc");
            gc.removeRoot(retry);
            gc.destroyManagedObject(retry);
            requireSameSnapshot(snapshot(gc), baseline, "successful retry can be explicitly returned to baseline");
        }
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                "root-allocation failure fixture releases every upstream block at shutdown");
    }

    const std::size_t hostRootAttempts = successfulHostRootAllocationAttempts();
    require(hostRootAttempts >= 3,
            "rooted HostFunction creation exercises GC object, Runtime-owned callback holder, and root storage");

    for (std::size_t failure = 1; failure <= hostRootAttempts; ++failure) {
        auto upstream = std::make_shared<FailOnNthResource>();
        {
            Lua::LuaAllocator allocator(upstream);
            Lua::GarbageCollector gc(&allocator);
            const GCSnapshot baseline = snapshot(gc);
            const std::size_t baselineLiveBytes = upstream->liveBytes();

            upstream->failAfter(failure);
            bool rejected = false;
            try {
                (void)gc.createRoot<Lua::Function>(makeNoOpHostFunction());
            } catch (const std::bad_alloc&) {
                rejected = true;
            }

            require(rejected, "each rooted HostFunction allocation point propagates bad_alloc");
            requireSameSnapshot(snapshot(gc), baseline,
                                "failed rooted HostFunction creation restores GC lists and accounting");
            require(upstream->liveBytes() == baselineLiveBytes,
                    "failed rooted HostFunction creation releases each Runtime-owned partial block");

            upstream->disableFailure();
            Lua::Function* retry = gc.createRoot<Lua::Function>(makeNoOpHostFunction());
            require(retry != nullptr && retry->getHostFunction() != nullptr && gc.isRoot(retry),
                    "rooted HostFunction creation is retryable after bad_alloc");
            gc.removeRoot(retry);
            gc.destroyManagedObject(retry);
            requireSameSnapshot(snapshot(gc), baseline,
                                "successful HostFunction retry can be explicitly returned to baseline");
        }
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                "HostFunction root failure fixture releases every upstream block at shutdown");
    }

    const std::size_t schedulingAttempts = successfulFinalizerSchedulingAttempts();
    require(schedulingAttempts >= 3,
            "finalizer scheduling exercises mark, weak-table, and pending-finalizer queue storage");

    for (std::size_t failure = 1; failure <= schedulingAttempts; ++failure) {
        auto upstream = std::make_shared<FailOnNthResource>();
        {
            FinalizerFixture fixture(upstream);
            Lua::GarbageCollector& gc = fixture.context.gc();
            const GCSnapshot baseline = snapshot(gc);

            upstream->failAfter(failure);
            bool rejected = false;
            try {
                (void)gc.collectAutomatic(fixture.context.strings(), fixture.state);
            } catch (const std::bad_alloc&) {
                rejected = true;
            }

            require(rejected, "each finalizer-scheduling allocation point propagates bad_alloc");
            requireSameSnapshot(snapshot(gc), baseline,
                                "failed finalizer scheduling preserves GC ownership and accounting");
            require((fixture.userdata->getMarked() & Lua::GCBits::FINALIZED) == 0,
                    "failed queue publication never loses a finalizer by publishing FINALIZED early");

            upstream->disableFailure();
            (void)gc.collectAutomatic(fixture.context.strings(), fixture.state);
            require(gc.getPendingFinalizerCount() == 1 &&
                        (fixture.userdata->getMarked() & Lua::GCBits::FINALIZED) != 0,
                    "finalizer scheduling is retryable after every injected allocation failure");
            (void)gc.collectAutomatic(fixture.context.strings(), fixture.state);
            require(gc.getPendingFinalizerCount() == 1,
                    "a finalized userdata is not duplicated in the pending queue on a later collection");
        }
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                "finalizer-scheduling failure fixture releases every upstream block at shutdown");
    }

    auto upstream = std::make_shared<FailOnNthResource>();
    {
        FinalizerFixture fixture(upstream);
        Lua::GarbageCollector& gc = fixture.context.gc();
        fixture.finalizer = gc.createRoot<Lua::Function>(&recordingFinalizer);
        fixture.metatable->set(Lua::Value(fixture.context.globalState().getMetamethodName(Lua::TMS::TM_GC)),
                               Lua::Value(fixture.finalizer));
        finalizerCalls = 0;

        (void)gc.collectAutomatic(fixture.context.strings(), fixture.state);
        require(gc.getPendingFinalizerCount() == 1, "automatic collection defers the prepared finalizer");

        upstream->failAfter(1);
        bool rejected = false;
        try {
            (void)gc.collect(fixture.context.strings(), fixture.state);
        } catch (const std::bad_alloc&) {
            rejected = true;
        }
        require(rejected && finalizerCalls == 0 && gc.getPendingFinalizerCount() == 1,
                "failed finalizer-drain copy keeps the callback pending and the reentry guard retryable");

        upstream->disableFailure();
        (void)gc.collect(fixture.context.strings(), fixture.state);
        require(finalizerCalls == 1 && gc.getPendingFinalizerCount() == 0,
                "finalizer drain succeeds exactly once after allocation failure is removed");
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "finalizer-drain failure fixture releases every upstream block at shutdown");

    std::cout << "Luax GC allocation-transaction contract passed\n";
    return 0;
}
