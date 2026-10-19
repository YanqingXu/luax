#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/metatable.hpp"
#include "core/table.hpp"
#include "core/upvalue.hpp"
#include "core/userdata.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/execution_policy.hpp"
#include "runtime/runtime_services.hpp"
#include "stdlib/bit32_library.hpp"
#include "stdlib/json_library.hpp"
#include "stdlib/math_library.hpp"
#include "stdlib/native_call.hpp"
#include "stdlib/standard_library.hpp"
#include "stdlib/string_library.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <new>
#include <optional>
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
    luax::usize objects = 0;
    luax::usize roots = 0;
    luax::usize pendingFinalizers = 0;
    luax::usize totalMemory = 0;
    luax::usize accountedMemory = 0;
    luax::isize debtBytes = 0;
};

[[nodiscard]] GCSnapshot snapshot(const luax::core::GarbageCollector& gc) {
    return GCSnapshot{gc.getObjectCount(), gc.getRootCount(),       gc.getPendingFinalizerCount(),
                      gc.getTotalMemory(), gc.getAccountedMemory(), gc.getDebtBytes()};
}

void requireSameSnapshot(const GCSnapshot& actual, const GCSnapshot& expected, const std::string& message) {
    require(actual.objects == expected.objects && actual.roots == expected.roots &&
                actual.pendingFinalizers == expected.pendingFinalizers && actual.totalMemory == expected.totalMemory &&
                actual.accountedMemory == expected.accountedMemory && actual.debtBytes == expected.debtBytes,
            message);
}

void noOpFinalizer(luax::core::NativeCallFrame&) {}

int finalizerCalls = 0;

void recordingFinalizer(luax::core::NativeCallFrame&) {
    ++finalizerCalls;
}

[[nodiscard]] luax::HostFunction makeNoOpHostFunction() {
    return luax::HostFunction(
        [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
            return luax::HostStep::completed();
        });
}

class FinalizerFixture {
public:
    explicit FinalizerFixture(std::shared_ptr<FailOnNthResource> resource)
        : upstream(std::move(resource)), context(upstream), state(luax::core::LuaState::newResourceState(context)) {
        require(state != nullptr, "allocator-backed Lua state is created");

        luax::core::GarbageCollector& gc = context.gc();
        metatable = gc.createRoot<luax::core::Table>();
        finalizer = gc.createRoot<luax::core::Function>(&noOpFinalizer);
        metatable->set(luax::core::Value(context.globalState().getMetamethodName(luax::core::TMS::TM_GC)), luax::core::Value(finalizer));
        userdata = gc.create<luax::core::Userdata>(luax::usize{256});
        userdata->setMetatable(metatable);
    }

    FinalizerFixture(const FinalizerFixture&) = delete;
    FinalizerFixture& operator=(const FinalizerFixture&) = delete;

    ~FinalizerFixture() {
        upstream->disableFailure();
        luax::core::LuaState::destroyState(state);
    }

    std::shared_ptr<FailOnNthResource> upstream;
    luax::core::EngineContext context;
    luax::core::LuaState* state = nullptr;
    luax::core::Table* metatable = nullptr;
    luax::core::Function* finalizer = nullptr;
    luax::core::Userdata* userdata = nullptr;
};

[[nodiscard]] std::size_t successfulRootAllocationAttempts() {
    auto upstream = std::make_shared<FailOnNthResource>();
    std::size_t attempts = 0;
    {
        luax::core::EngineContext context(upstream);
        luax::core::GarbageCollector& gc = context.gc();
        const std::size_t before = upstream->allocationAttempts();
        luax::core::Userdata* userdata = gc.createRoot<luax::core::Userdata>(luax::usize{4096});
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
                    (fixture.userdata->getMarked() & luax::core::GCBits::FINALIZED) != 0,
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
        luax::core::LuaAllocator allocator(upstream);
        luax::core::GarbageCollector gc(&allocator);
        const std::size_t before = upstream->allocationAttempts();
        luax::core::Function* function = gc.createRoot<luax::core::Function>(makeNoOpHostFunction());
        attempts = upstream->allocationAttempts() - before;
        gc.removeRoot(function);
        gc.destroyManagedObject(function);
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "successful HostFunction root probe releases object, callback holder, and root storage");
    return attempts;
}

void destroyRootState(luax::core::EngineContext& context, luax::core::LuaState* state) {
    luax::core::Table* globalTable = state->getGlobalTable();
    luax::core::LuaState::destroyState(state);
    context.gc().destroyManagedObject(globalTable);
}

[[nodiscard]] std::size_t successfulRootStateAllocationAttempts() {
    auto upstream = std::make_shared<FailOnNthResource>();
    std::size_t attempts = 0;
    {
        luax::core::EngineContext context(upstream);
        const std::size_t before = upstream->allocationAttempts();
        luax::core::LuaState* state = luax::core::LuaState::newResourceState(context);
        require(state != nullptr, "successful root-state probe creates an allocator-backed state");
        attempts = upstream->allocationAttempts() - before;
        destroyRootState(context, state);
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "successful root-state probe releases state, stacks, global table, and root storage");
    return attempts;
}

[[nodiscard]] std::size_t successfulChildStateAllocationAttempts() {
    auto upstream = std::make_shared<FailOnNthResource>();
    std::size_t attempts = 0;
    {
        luax::core::EngineContext context(upstream);
        luax::core::LuaState* parent = luax::core::LuaState::newResourceState(context);
        require(parent != nullptr, "child-state probe creates its parent state");
        const std::size_t before = upstream->allocationAttempts();
        luax::core::LuaState* child = luax::core::LuaState::newThread(parent);
        require(child != nullptr && child->getGlobalTable() == parent->getGlobalTable(),
                "successful child-state probe shares the parent global table");
        attempts = upstream->allocationAttempts() - before;
        luax::core::LuaState::destroyState(child);
        destroyRootState(context, parent);
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "successful child-state probe releases every state-owned block");
    return attempts;
}

void verifyOwnedStateFactories() {
    {
        luax::core::LuaOwnedPtr<luax::core::LuaState> isolated = luax::core::LuaState::createIsolated();
        require(isolated != nullptr && isolated->getGlobalTable() != nullptr,
                "isolated LuaState retains its allocator-owned EngineContext until state destruction");
    }

    auto upstream = std::make_shared<FailOnNthResource>();
    {
        luax::core::EngineContext context(upstream);
        luax::core::LuaOwnedPtr<luax::core::LuaState> state = luax::core::LuaState::create(context);
        require(state != nullptr && context.globalState().getMainThread() == state.get(),
                "allocator-owned UPtr state factory publishes the root state");
        luax::core::Table* globalTable = state->getGlobalTable();
        state.reset();
        context.gc().destroyManagedObject(globalTable);
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "allocator-owned UPtr state factory returns every block through its creation resource");
}

void verifyAllocatorSnapshotsSurviveRebinding() {
    auto original = std::make_shared<FailOnNthResource>();
    auto replacement = std::make_shared<FailOnNthResource>();
    {
        luax::core::LuaAllocator allocator(original);
        luax::core::GarbageCollector gc(&allocator);
        const std::size_t baselineAllocations = original->allocations();
        const std::size_t baselineDeallocations = original->deallocations();
        const std::size_t baselineLiveBytes = original->liveBytes();
        luax::core::Userdata* userdata = gc.create<luax::core::Userdata>(luax::usize{4096});
        require(original->allocations() == baselineAllocations + 2 && original->liveBytes() != 0,
                "userdata object and payload are both charged to the creation resource");

        allocator.setMemoryResource(replacement);
        gc.destroyManagedObject(userdata);
        require(original->liveBytes() == baselineLiveBytes &&
                    original->allocations() - baselineAllocations == original->deallocations() - baselineDeallocations,
                "GC object and payload snapshots ignore allocator rebinding and return to the original resource");
        require(replacement->allocations() == 0 && replacement->deallocations() == 0,
                "allocator rebinding cannot redirect destruction to a resource that never allocated the blocks");
    }
    require(original->liveBytes() == 0 && original->allocations() == original->deallocations() &&
                replacement->liveBytes() == 0,
            "allocator snapshot fixture leaves both resources empty");
}

void addFinalizedUserdata(luax::core::GarbageCollector& gc, luax::core::Table* metatable, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        luax::core::Userdata* userdata = gc.create<luax::core::Userdata>(luax::usize{0});
        userdata->setMetatable(metatable);
    }
}

void verifyFinalizerBudgetSlices() {
    auto upstream = std::make_shared<FailOnNthResource>();
    {
        luax::core::EngineContext context(upstream);
        luax::core::LuaState* state = luax::core::LuaState::newResourceState(context);
        require(state != nullptr, "finalizer-budget fixture creates a resource-backed state");
        luax::core::GarbageCollector& gc = context.gc();
        luax::core::ExecutionPolicy::Limits limits;
        limits.finalizerBudgetPerDrain = 2;
        context.globalState().getExecutionPolicy().configure(limits);

        luax::core::Table* metatable = gc.createRoot<luax::core::Table>();
        luax::core::Function* finalizer = gc.createRoot<luax::core::Function>(&recordingFinalizer);
        metatable->set(luax::core::Value(context.globalState().getMetamethodName(luax::core::TMS::TM_GC)), luax::core::Value(finalizer));
        addFinalizedUserdata(gc, metatable, 5);
        finalizerCalls = 0;
        const luax::u64 baselineWork = gc.getWorkStatistics().finalizerWorkUnits;

        (void)gc.collect(context.strings(), state);
        require(finalizerCalls == 2 && gc.getPendingFinalizerCount() == 3,
                "one finalizer drain enters no more than its configured callback budget");
        (void)gc.collect(context.strings(), state);
        require(finalizerCalls == 4 && gc.getPendingFinalizerCount() == 1,
                "the next collection receives a fresh bounded finalizer slice");
        (void)gc.collect(context.strings(), state);
        require(finalizerCalls == 5 && gc.getPendingFinalizerCount() == 0 &&
                    gc.getWorkStatistics().finalizerWorkUnits - baselineWork == 5,
                "budgeted finalizers drain exactly once and publish exact work");
        (void)gc.collect(context.strings(), state);
        require(finalizerCalls == 5, "later collections never repeat a finalized userdata callback");

        luax::core::LuaState::destroyState(state);
    }
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "budgeted finalizer slices and state close return every allocator-backed byte");
}

void verifyFinalizerCloseBudget() {
    for (const std::size_t limit : {std::size_t{0}, std::size_t{1}}) {
        auto upstream = std::make_shared<FailOnNthResource>();
        {
            luax::core::EngineContext context(upstream);
            luax::core::LuaState* state = luax::core::LuaState::newResourceState(context);
            require(state != nullptr, "close-budget fixture creates a resource-backed state");
            luax::core::GarbageCollector& gc = context.gc();
            luax::core::ExecutionPolicy::Limits limits;
            limits.finalizerBudgetPerDrain = limit;
            context.globalState().getExecutionPolicy().configure(limits);

            luax::core::Table* metatable = gc.createRoot<luax::core::Table>();
            luax::core::Function* finalizer = gc.createRoot<luax::core::Function>(&recordingFinalizer);
            metatable->set(luax::core::Value(context.globalState().getMetamethodName(luax::core::TMS::TM_GC)), luax::core::Value(finalizer));
            addFinalizedUserdata(gc, metatable, 3);
            finalizerCalls = 0;

            gc.finalizeAll(state);
            require(finalizerCalls == static_cast<int>(limit),
                    "state close enters at most the configured finalizer callback count");
            luax::core::LuaState::destroyState(state);
        }
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                "close finalizer budget skips excess callbacks without leaking allocator-backed storage");
    }
}

void verifyNativeTemporaryPublication() {
    auto upstream = std::make_shared<FailOnNthResource>();
    {
        luax::core::EngineContext context(upstream);
        auto state = luax::core::LuaState::create(context);
        require(state != nullptr, "temporary result fixture state");
        auto& gc = context.gc();
        luax::core::Function* function = gc.createRoot<luax::core::Function>(&noOpFinalizer);
        const luax::usize baselineRoots = gc.getRootCount();
        const luax::usize initialTop = state->getAbsoluteTop();
        luax::core::NativeCallFrame frame(*state, *function, state->getGlobalTable(), initialTop, 0);
        {
            auto parent = frame.makeTemporaryTable();
            luax::core::Table* table = parent.value().asTable();
            require(gc.getRootCount() == baselineRoots + 1 && frame.results().size() == 0 &&
                        state->getAbsoluteTop() == initialTop,
                    "temporary table has an explicit root without publishing a result");
            {
                auto child = frame.makeTemporaryUserdata(sizeof(luax::u64), luax::core::TypeTag{0x54454d50U, 1U});
                auto* payload = child.value().asUserdata()->constructData<luax::u64>(0xfedcba9876543210ULL);
                (void)gc.collect(context.strings(), state.get());
                require(*payload == 0xfedcba9876543210ULL && gc.getRootCount() == baselineRoots + 2,
                        "unattached temporary userdata survives forced collection");
                table->set(luax::core::Value(luax::core::LuaInteger{1}), child.value());
            }
            (void)gc.collect(context.strings(), state.get());
            require(*table->get(luax::core::Value(luax::core::LuaInteger{1})).asUserdata()->getTypedData<luax::u64>() ==
                            0xfedcba9876543210ULL &&
                        gc.getRootCount() == baselineRoots + 1,
                    "attached child survives after its temporary root is released");
            {
                auto alias = frame.rootValue(parent.value());
                require(gc.getRootCount() == baselineRoots + 1 && alias.value().asTable() == table,
                        "nested temporary alias preserves preexisting root ownership");
            }
            frame.results().addValue(parent.value());
        }
        require(frame.results().size() == 1 && gc.getRootCount() == baselineRoots &&
                    state->getAbsoluteTop() == initialTop + 1,
                "publishing the composite adds exactly one stack result and releases temporary roots");
        (void)gc.collect(context.strings(), state.get());
        const luax::core::Value returned = state->getStack().at(initialTop);
        require(returned.isTable() && returned.asTable()->get(luax::core::Value(luax::core::LuaInteger{1})).isUserdata(),
                "published composite graph survives on the VM result stack");
        state->getStack().at(initialTop) = luax::core::Value();
        state->setAbsoluteTop(initialTop);
        gc.removeRoot(function);
    }
    require(upstream->liveBytes() == 0, "temporary result fixture releases every allocation");
}

void returnNativeArgument(luax::core::NativeCallFrame& frame) {
    frame.results().addValue(frame.arguments().value(0));
}

void returnNativeTable(luax::core::NativeCallFrame& frame) {
    luax::core::Table& table = frame.results().addTable();
    table.set(luax::core::Value(luax::core::LuaInteger{1}), luax::core::Value(luax::core::LuaInteger{42}));
}

void verifyNativeRootLifetimes() {
    auto upstream = std::make_shared<FailOnNthResource>();
    {
        luax::core::EngineContext context(upstream);
        auto state = luax::core::LuaState::create(context);
        auto& gc = context.gc();
        gc.stopAutomatic();
        auto* identity = gc.createRoot<luax::core::Function>(&returnNativeArgument);
        auto* factory = gc.createRoot<luax::core::Function>(&returnNativeTable);
        identity->setEnv(state->getGlobalTable());
        factory->setEnv(state->getGlobalTable());
        luax::core::NativeCallFrame frame(*state, *identity, state->getGlobalTable(), state->getAbsoluteTop(), 0);
        const auto baselineRoots = gc.getRootCount();

        luax::core::Table* table = nullptr;
        std::optional<luax::core::NativeTemporaryValue> survivingAlias;
        {
            auto original = frame.makeTemporaryTable();
            table = original.value().asTable();
            table->set(luax::core::Value(luax::core::LuaInteger{1}), luax::core::Value(luax::core::LuaInteger{42}));
            auto alias = frame.rootValue(original.value());
            survivingAlias.emplace(std::move(alias));
        }
        require(gc.isRoot(table) && gc.getRootCount() == baselineRoots + 1,
                "moved temporary alias independently retains its root after the original is destroyed");
        (void)gc.collect(context.strings(), state.get());
        require(table->get(luax::core::Value(luax::core::LuaInteger{1})).asInteger() == 42,
                "temporary alias survives collection after crossing the original lifetime");
        survivingAlias.reset();
        require(!gc.isRoot(table) && gc.getRootCount() == baselineRoots,
                "destroying the last temporary alias releases its root");

        std::optional<luax::core::NativeProtectedCallResult> survivingResult;
        {
            auto original = frame.protectedCall(luax::core::Value(factory));
            require(original.succeeded() && original.values().size() == 1,
                    "protected-call lifetime fixture creates a result table");
            table = original.values().front().asTable();
            auto alias = frame.protectedCall(luax::core::Value(identity), original.values());
            require(alias.succeeded(), "protected call returns the first result through an identity callback");
            survivingResult.emplace(std::move(alias));
        }
        require(gc.isRoot(table) && gc.getRootCount() == baselineRoots + 1,
                "moved protected-call result independently roots values shared with an earlier result");
        (void)gc.collect(context.strings(), state.get());
        require(survivingResult->values().front().asTable()->get(luax::core::Value(luax::core::LuaInteger{1})).asInteger() == 42,
                "protected-call result survives collection after crossing the first result lifetime");
        survivingResult.reset();
        require(!gc.isRoot(table) && gc.getRootCount() == baselineRoots,
                "destroying the last protected-call result releases its roots");

        table = gc.createRoot<luax::core::Table>();
        {
            auto scope = frame.rootValue(luax::core::Value(table));
            gc.removeRoot(table);
            require(gc.isRoot(table), "removing a manual pin preserves an independent temporary root");
        }
        require(!gc.isRoot(table), "temporary root releases after its manual pin was removed");
        {
            auto scope = frame.makeTemporaryTable();
            table = scope.value().asTable();
            gc.addRoot(table);
            gc.addRoot(table);
        }
        require(gc.isRoot(table), "a manual pin outlives a temporary root to the same object");
        gc.removeRoot(table);
        require(!gc.isRoot(table) && gc.getRootCount() == baselineRoots,
                "manual pin registration remains idempotent alongside scoped roots");
    }
    require(upstream->liveBytes() == 0, "crossing native root lifetimes release all upstream allocations");
}

void verifyProtectedResultRootFailures() {
    auto exercise = [](std::size_t failure) {
        auto upstream = std::make_shared<FailOnNthResource>();
        std::size_t attempts = 0;
        {
            luax::core::EngineContext foreign(upstream);
            luax::core::EngineContext context(upstream);
            auto state = luax::core::LuaState::create(context);
            auto& gc = context.gc();
            auto* child = foreign.gc().createRoot<luax::core::Table>();
            auto* table = gc.create<luax::core::Table>();
            table->set(luax::core::Value(luax::core::LuaInteger{1}), luax::core::Value(child));
            auto* identity = gc.createRoot<luax::core::Function>(&returnNativeArgument);
            identity->setEnv(state->getGlobalTable());
            luax::core::NativeCallFrame frame(*state, *identity, state->getGlobalTable(), state->getAbsoluteTop(), 0);
            gc.stopAutomatic();
            require(!gc.step(state.get(), 0), "root failure fixture leaves an incremental cycle active");
            const std::array arguments{luax::core::Value(table)};
            const auto baselineRoots = gc.getRootCount();
            const auto baselineTop = state->getAbsoluteTop();
            const auto before = upstream->allocationAttempts();
            if (failure != 0) {
                upstream->failAfter(failure);
            }
            bool rejected = false;
            try {
                auto result = frame.protectedCall(luax::core::Value(identity), arguments);
                rejected = !result.succeeded();
            } catch (const std::bad_alloc&) {
                rejected = true;
            }
            attempts = upstream->allocationAttempts() - before;
            upstream->disableFailure();
            require(rejected == (failure != 0), "protected-result root allocation failure is propagated");
            require(gc.getRootCount() == baselineRoots && !gc.isRoot(table),
                    "protected-result registration rolls back a root when its active barrier fails");
            require(state->getAbsoluteTop() == baselineTop,
                    "protected-result allocation failure restores the native stack checkpoint");
            {
                auto retry = frame.protectedCall(luax::core::Value(identity), arguments);
                require(retry.succeeded() && retry.values().front().asTable() == table && gc.isRoot(table),
                        "protected-result rooting is retryable after every allocation failure");
            }
            require(gc.getRootCount() == baselineRoots,
                    "successful protected-result retry releases its temporary roots");
        }
        require(upstream->liveBytes() == 0, "protected-result fault injection releases every upstream allocation");
        return attempts;
    };
    const auto attempts = exercise(0);
    for (std::size_t failure = 1; failure <= attempts; ++failure) {
        (void)exercise(failure);
    }
}

void verifyStandardLibraryPublication() {
    struct LibraryCase {
        luax::StrView name;
        luax::StrView function;
        void (*install)(luax::core::LuaState&, luax::core::Table&);
    };
    constexpr LibraryCase libraries[]{
        {"bit32", "band", luax::core::installBit32Library},
        {"math", "abs", luax::core::installMathLibrary},
        {"string", "len", luax::core::installStringLibrary},
        {"json", "decode", luax::core::installJsonLibrary},
    };

    for (const auto& library : libraries) {
        const std::string label(library.name);
        auto exercise = [&](std::size_t failure) {
            auto upstream = std::make_shared<FailOnNthResource>();
            std::size_t attempts = 0;
            {
                luax::core::EngineContext context(upstream);
                auto state = luax::core::LuaState::create(context);
                require(state != nullptr, label + " installation fixture state");
                auto& gc = context.gc();
                auto& strings = context.strings();
                auto& environment = *state->getGlobalTable();
                const luax::core::Value key(strings.intern(library.name));
                const luax::core::Value previous(luax::core::LuaInteger{17});
                environment.set(key, previous);
                const luax::usize baselineRoots = gc.getRootCount();
                const std::size_t before = upstream->allocationAttempts();
                if (failure != 0) {
                    upstream->failAfter(failure);
                }
                bool rejected = false;
                try {
                    library.install(*state, environment);
                } catch (const std::bad_alloc&) {
                    rejected = true;
                }
                attempts = upstream->allocationAttempts() - before;
                upstream->disableFailure();
                require(gc.getRootCount() == baselineRoots,
                        label + " installation releases every temporary root on success or failure");
                if (failure != 0) {
                    require(rejected, label + " installation propagates every injected allocation failure");
                    require(environment.get(key) == previous,
                            label + " failed installation preserves the previous binding");
                    (void)gc.collect(strings, state.get());
                    library.install(*state, environment);
                } else {
                    require(!rejected, label + " allocation probe completes installation");
                }
                require(gc.getRootCount() == baselineRoots,
                        label + " successful installation retains no temporary roots");
                (void)gc.collect(strings, state.get());
                const luax::core::Value installed = environment.get(key);
                require(installed.isTable() && installed.asTable()->isReadOnly(),
                        label + " publishes a readonly library that survives collection");
                const luax::core::Value function = installed.asTable()->get(luax::core::Value(strings.intern(library.function)));
                require(function.isFunction() && function.asFunction()->isNativeFunction() &&
                            function.asFunction()->getEnv() == &environment,
                        label + " publishes a native function with the module environment");
                if (library.name == "json") {
                    const luax::core::Value sentinel = installed.asTable()->get(luax::core::Value(strings.intern("null")));
                    require(sentinel.isUserdata() && function.asFunction()->getUpvalueCount() == 1 &&
                                function.asFunction()->getUpvalue(0)->getValue(state->getStack()) == sentinel,
                            "JSON closure retains the published null sentinel after collection");
                } else if (library.name == "string") {
                    luax::core::Table* metatable = context.globalState().getMetatable(luax::core::ValueType::String);
                    require(metatable != nullptr && metatable->get(luax::core::Value(strings.intern("__index"))).isTable(),
                            "string method table survives installation retries and collection");
                }
            }
            require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                    label + " installation fixture releases every upstream allocation");
            return attempts;
        };

        const std::size_t attempts = exercise(0);
        for (std::size_t failure = 1; failure <= attempts; ++failure) {
            (void)exercise(failure);
        }
    }
}

void verifyStandardLibraryPermissions() {
    auto upstream = std::make_shared<FailOnNthResource>();
    luax::core::EngineContext context(upstream);
    auto profile = luax::core::SandboxProfile::gameServer();
    profile.standardLibraries =
        luax::core::StandardLibrarySet::Base | luax::core::StandardLibrarySet::Math | luax::core::StandardLibrarySet::Json;
    context.globalState().getSandboxPolicy().configure(profile);
    auto state = luax::core::LuaState::create(context);
    require(state != nullptr, "standard-library permission fixture state");
    auto& environment = *state->getGlobalTable();
    auto& strings = context.strings();
    auto& gc = context.gc();
    luax::core::Table* existing = gc.createRoot<luax::core::Table>();
    environment.set(luax::core::Value(strings.intern("string")), luax::core::Value(existing));
    gc.removeRoot(existing);

    luax::core::installProductStandardLibraries(*state, environment);
    require(environment.get(luax::core::Value(strings.intern("type"))).isFunction() &&
                environment.get(luax::core::Value(strings.intern("math"))).isTable() &&
                environment.get(luax::core::Value(strings.intern("json"))).isTable(),
            "standard-library permissions install permitted base functions and named tables");
    require(environment.get(luax::core::Value(strings.intern("buffer"))).isNil() &&
                environment.get(luax::core::Value(strings.intern("integer"))).isNil(),
            "standard-library permissions omit disabled buffer and integer libraries");
    require(existing->isReadOnly() && environment.get(luax::core::Value(strings.intern("string"))).asTable() == existing,
            "disabled named libraries retain and freeze preexisting bindings");
    require(environment.isSafeEnvironment() && !environment.isReadOnly() &&
                environment.get(luax::core::Value(strings.intern("_G"))).asTable() == &environment,
            "base installs into a safe environment that remains writable for exports");
}

} // 命名空间

int main() {
    verifyNativeRootLifetimes();
    verifyProtectedResultRootFailures();
    verifyStandardLibraryPublication();
    verifyStandardLibraryPermissions();
    verifyNativeTemporaryPublication();
    verifyAllocatorSnapshotsSurviveRebinding();
    verifyOwnedStateFactories();
    verifyFinalizerBudgetSlices();
    verifyFinalizerCloseBudget();

    const std::size_t rootStateAttempts = successfulRootStateAllocationAttempts();
    require(rootStateAttempts >= 4,
            "root LuaState creation exercises object, value stack, call stack, and GC global-table publication");

    for (std::size_t failure = 1; failure <= rootStateAttempts; ++failure) {
        auto upstream = std::make_shared<FailOnNthResource>();
        {
            luax::core::EngineContext context(upstream);
            luax::core::GarbageCollector& gc = context.gc();
            const GCSnapshot baseline = snapshot(gc);
            const std::size_t baselineLiveBytes = upstream->liveBytes();

            upstream->failAfter(failure);
            luax::core::LuaState* rejected = luax::core::LuaState::newResourceState(context);
            require(rejected == nullptr, "each root LuaState allocation point returns a null state on failure");
            require(context.globalState().getMainThread() == nullptr,
                    "failed root LuaState initialization releases the main-thread publication");
            requireSameSnapshot(snapshot(gc), baseline,
                                "failed root LuaState initialization restores GC lists and accounting");
            require(upstream->liveBytes() == baselineLiveBytes,
                    "failed root LuaState initialization releases every partially acquired block");

            upstream->disableFailure();
            luax::core::LuaState* retry = luax::core::LuaState::newResourceState(context);
            require(retry != nullptr && context.globalState().getMainThread() == retry,
                    "root LuaState initialization is retryable after every allocation failure");
            destroyRootState(context, retry);
            require(context.globalState().getMainThread() == nullptr,
                    "successful root LuaState retry releases the main-thread publication on destruction");
            requireSameSnapshot(snapshot(gc), baseline,
                                "successful root LuaState retry can be explicitly returned to the GC baseline");
        }
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                "root LuaState failure fixture releases every upstream block at shutdown");
    }

    const std::size_t childStateAttempts = successfulChildStateAllocationAttempts();
    require(childStateAttempts >= 3, "child LuaState creation exercises object, value stack, and call stack storage");

    for (std::size_t failure = 1; failure <= childStateAttempts; ++failure) {
        auto upstream = std::make_shared<FailOnNthResource>();
        {
            luax::core::EngineContext context(upstream);
            luax::core::LuaState* parent = luax::core::LuaState::newResourceState(context);
            require(parent != nullptr, "child-state failure fixture creates its parent state");
            luax::core::GarbageCollector& gc = context.gc();
            const GCSnapshot baseline = snapshot(gc);
            const std::size_t baselineLiveBytes = upstream->liveBytes();

            upstream->failAfter(failure);
            luax::core::LuaState* rejected = luax::core::LuaState::newThread(parent);
            require(rejected == nullptr, "each child LuaState allocation point returns a null state on failure");
            requireSameSnapshot(snapshot(gc), baseline,
                                "failed child LuaState initialization preserves parent GC state and accounting");
            require(upstream->liveBytes() == baselineLiveBytes,
                    "failed child LuaState initialization releases every partially acquired block");

            upstream->disableFailure();
            luax::core::LuaState* retry = luax::core::LuaState::newThread(parent);
            require(retry != nullptr && retry->getGlobalTable() == parent->getGlobalTable(),
                    "child LuaState initialization is retryable after every allocation failure");
            luax::core::LuaState::destroyState(retry);
            requireSameSnapshot(snapshot(gc), baseline,
                                "successful child LuaState retry returns to its parent GC baseline");
            require(upstream->liveBytes() == baselineLiveBytes,
                    "successful child LuaState retry returns every child-owned byte");
            destroyRootState(context, parent);
        }
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                "child LuaState failure fixture releases every upstream block at shutdown");
    }

    const std::size_t rootAttempts = successfulRootAllocationAttempts();
    require(rootAttempts >= 3, "rooted userdata creation exercises object, payload, and root storage");

    for (std::size_t failure = 1; failure <= rootAttempts; ++failure) {
        auto upstream = std::make_shared<FailOnNthResource>();
        {
            luax::core::EngineContext context(upstream);
            luax::core::GarbageCollector& gc = context.gc();
            const GCSnapshot baseline = snapshot(gc);
            const std::size_t baselineLiveBytes = upstream->liveBytes();

            upstream->failAfter(failure);
            bool rejected = false;
            try {
                (void)gc.createRoot<luax::core::Userdata>(luax::usize{4096});
            } catch (const std::bad_alloc&) {
                rejected = true;
            }

            require(rejected, "each rooted userdata allocation point propagates bad_alloc");
            requireSameSnapshot(snapshot(gc), baseline,
                                "failed rooted userdata creation restores GC lists and accounting");
            require(upstream->liveBytes() == baselineLiveBytes,
                    "failed rooted userdata creation releases every partially acquired block");

            upstream->disableFailure();
            luax::core::Userdata* retry = gc.createRoot<luax::core::Userdata>(luax::usize{4096});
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
            luax::core::LuaAllocator allocator(upstream);
            luax::core::GarbageCollector gc(&allocator);
            const GCSnapshot baseline = snapshot(gc);
            const std::size_t baselineLiveBytes = upstream->liveBytes();

            upstream->failAfter(failure);
            bool rejected = false;
            try {
                (void)gc.createRoot<luax::core::Function>(makeNoOpHostFunction());
            } catch (const std::bad_alloc&) {
                rejected = true;
            }

            require(rejected, "each rooted HostFunction allocation point propagates bad_alloc");
            requireSameSnapshot(snapshot(gc), baseline,
                                "failed rooted HostFunction creation restores GC lists and accounting");
            require(upstream->liveBytes() == baselineLiveBytes,
                    "failed rooted HostFunction creation releases each Runtime-owned partial block");

            upstream->disableFailure();
            luax::core::Function* retry = gc.createRoot<luax::core::Function>(makeNoOpHostFunction());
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
            luax::core::GarbageCollector& gc = fixture.context.gc();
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
            require((fixture.userdata->getMarked() & luax::core::GCBits::FINALIZED) == 0,
                    "failed queue publication never loses a finalizer by publishing FINALIZED early");

            upstream->disableFailure();
            (void)gc.collectAutomatic(fixture.context.strings(), fixture.state);
            require(gc.getPendingFinalizerCount() == 1 && (fixture.userdata->getMarked() & luax::core::GCBits::FINALIZED) != 0,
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
        luax::core::GarbageCollector& gc = fixture.context.gc();
        fixture.finalizer = gc.createRoot<luax::core::Function>(&recordingFinalizer);
        fixture.metatable->set(luax::core::Value(fixture.context.globalState().getMetamethodName(luax::core::TMS::TM_GC)),
                               luax::core::Value(fixture.finalizer));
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
