#include "common/types.hpp"
#include "core/value.hpp"
#include "debug/json_trace_sink.hpp"
#include "debug/value_serializer.hpp"
#include "runtime/runtime_services.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm_internal.hpp"

#include <cstddef>
#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <new>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax domain-owned allocator contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

class TrackingResource final : public std::pmr::memory_resource {
public:
    void failNextAllocation() noexcept {
        failNext_ = true;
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

private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (failNext_) {
            failNext_ = false;
            throw std::bad_alloc();
        }
        void* pointer = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_ += bytes;
        ++allocations_;
        return pointer;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        if (bytes > liveBytes_) {
            fail("upstream live-byte accounting underflow");
        }
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        liveBytes_ -= bytes;
        ++deallocations_;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    bool failNext_ = false;
    std::size_t liveBytes_ = 0;
    std::size_t allocations_ = 0;
    std::size_t deallocations_ = 0;
};

struct LeadingInterface {
    virtual ~LeadingInterface() = default;
    virtual void leading() = 0;
    std::size_t padding = 0;
};

struct OwnedInterface {
    virtual ~OwnedInterface() = default;
    [[nodiscard]] virtual int value() const noexcept = 0;
};

struct MultiOwned final : LeadingInterface, OwnedInterface {
    explicit MultiOwned(int* destructions) noexcept : destructions_(destructions) {}

    ~MultiOwned() override {
        ++*destructions_;
    }

    void leading() override {}

    [[nodiscard]] int value() const noexcept override {
        return 41;
    }

    int* destructions_ = nullptr;
};

} // namespace

int main() {
    require(Lua::currentLuaAllocator() == nullptr, "allocator scope starts empty");

    Lua::LuaReallocVector<int> unscopedRealloc;
    bool unscopedRejected = false;
    try {
        unscopedRealloc.push_back(1);
    } catch (const std::bad_alloc&) {
        unscopedRejected = true;
    }
    require(unscopedRejected && unscopedRealloc.data() == nullptr && unscopedRealloc.empty() &&
                unscopedRealloc.capacity() == 0,
            "unscoped realloc vector fails closed instead of escaping to the C heap");

    auto upstream = std::make_shared<TrackingResource>();
    Lua::LuaAllocator runtimeAllocator(upstream, Lua::AllocationDomain::Runtime);
    Lua::LuaAllocator compilerAllocator = runtimeAllocator.inDomain(Lua::AllocationDomain::Compiler);
    Lua::LuaAllocator debuggerAllocator = runtimeAllocator.inDomain(Lua::AllocationDomain::Debugger);
    const std::filesystem::path tracePath =
        std::filesystem::temp_directory_path() / "luax_debugger_domain_contract.jsonl";
    std::filesystem::remove(tracePath);

    {
        Lua::Str delayedText;
        Lua::Vec<int> delayedValues;
        Lua::HashMap<int, int> delayedMap;
        Lua::HashSet<int> delayedSet;
        Lua::LuaReallocVector<int> delayedReallocValues;
        std::shared_ptr<int> delayedShared;

        {
            Lua::ScopedLuaAllocator runtimeScope(runtimeAllocator);
            require(Lua::currentLuaAllocator() != nullptr &&
                        Lua::currentLuaAllocator()->domain() == Lua::AllocationDomain::Runtime,
                    "runtime scope publishes its domain on the owner thread");

            delayedText = Lua::Str(256, 'r');
            Lua::HashMap<int, int> runtimeMap;
            runtimeMap.emplace(1, 2);
            delayedMap = std::move(runtimeMap);
            Lua::HashSet<int> runtimeSet;
            runtimeSet.emplace(3);
            delayedSet = std::move(runtimeSet);
            delayedShared = Lua::makePtr<int>(17);
            Lua::LuaReallocVector<int> runtimeReallocValues;
            runtimeReallocValues.resize(16, 29);
            require(runtimeReallocValues.getLuaAllocator().domain() == Lua::AllocationDomain::Runtime,
                    "realloc vector snapshots its runtime owner before escaping the allocation scope");
            delayedReallocValues = std::move(runtimeReallocValues);
            require(delayedText.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Runtime &&
                        delayedMap.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Runtime &&
                        delayedSet.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Runtime,
                    "default owned aliases snapshot the active runtime domain");

            int concreteDestructions = 0;
            {
                Lua::LuaOwnedPtr<OwnedInterface> polymorphic =
                    Lua::makeLuaOwnedAs<OwnedInterface, MultiOwned>(&runtimeAllocator, &concreteDestructions);
                require(polymorphic->value() == 41,
                        "allocator-owned concrete objects preserve their base interface view");
            }
            require(concreteDestructions == 1,
                    "type-erased owned deleter destroys the concrete allocation exactly once");

            {
                Lua::EngineContext traceContext(upstream);
                Lua::LuaState* traceState = Lua::LuaState::newResourceState(traceContext);
                require(traceState != nullptr, "trace scope contract creates an allocator-backed state");
                Lua::Vec<Lua::Value> captured =
                    Lua::VM::detail::captureTraceRegisters(traceState, 0, 8);
                require(captured.size() == 8 &&
                            captured.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Debugger,
                        "VM trace capture overrides its runtime caller with the debugger domain");
                Lua::LuaState::destroyState(traceState);
            }

            const std::string debugInput(512, '\x01');
            {
                Lua::ScopedLuaAllocator debuggerScope(debuggerAllocator);
                Lua::Str escaped = Lua::Trace::jsonEscape(debugInput);
                Lua::Str integer = Lua::Trace::serializeValue(Lua::Value(Lua::LuaInteger{-9223372036854775807LL}));
                Lua::Str tagged = Lua::Trace::serializeValue(
                    Lua::Value(Lua::TaggedScalar{Lua::TypeTag{17, 2}, 0xfedcba9876543210ULL}));
                require(escaped.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Debugger &&
                            integer == "-9223372036854775807" &&
                            tagged == "{\"type_tag\":{\"id\":17,\"version\":2},"
                                      "\"bits\":\"0xfedcba9876543210\"}",
                        "active trace serialization is exact and snapshots the debugger domain");

                const std::size_t beforeFailure = upstream->liveBytes();
                upstream->failNextAllocation();
                bool debugRejected = false;
                try {
                    static_cast<void>(Lua::Trace::jsonEscape(debugInput));
                } catch (const std::bad_alloc&) {
                    debugRejected = true;
                }
                require(debugRejected && upstream->liveBytes() == beforeFailure,
                        "failed debugger serialization leaves no partial allocation charge");
                require(Lua::Trace::jsonEscape("retry\ntrace") == "retry\\ntrace",
                        "debugger serialization remains retryable after allocation failure");

                {
                    Lua::JsonTraceSink sink(Lua::makeStr(tracePath.string()), 1);
                    require(sink.isOpen(), "debugger JSON sink opens its bounded output file");
                    Lua::TraceEvent event;
                    event.seq = 9;
                    event.pc = 3;
                    event.op = Lua::OpCode::LOADK;
                    event.a = 1;
                    event.b = 2;
                    event.c = 3;
                    event.bx = 4;
                    event.sbx = -5;
                    event.line = 12;
                    event.source = "trace\"source.lua";
                    event.callDepth = 2;
                    event.funcName = "trace\nfunction";
                    sink.onInstruction(event);
                    sink.flush();
                }

                std::ifstream traceInput(tracePath, std::ios::binary);
                std::string traceText((std::istreambuf_iterator<char>(traceInput)),
                                      std::istreambuf_iterator<char>());
                std::erase(traceText, '\r');
                require(traceText ==
                            "{\"seq\":9,\"kind\":\"instruction\",\"funcName\":\"trace\\nfunction\","
                            "\"pc\":3,\"op\":\"LOADK\",\"a\":1,\"b\":2,\"c\":3,\"bx\":4,"
                            "\"sbx\":-5,\"line\":12,\"source\":\"trace\\\"source.lua\","
                            "\"callDepth\":2}\n",
                        "debugger JSON sink preserves the stable JSONL wire form without default format temporaries");
            }

            {
                Lua::ScopedLuaAllocator compilerScope(compilerAllocator);
                Lua::Vec<int> values(32, 7);
                require(values.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Compiler,
                        "nested compiler scope overrides the runtime domain");
                delayedValues = std::move(values);
            }
            require(Lua::currentLuaAllocator() != nullptr &&
                        Lua::currentLuaAllocator()->domain() == Lua::AllocationDomain::Runtime,
                    "nested scope restores its parent domain");

            Lua::Vec<int> stable(8, 11);
            const std::size_t oldSize = stable.size();
            const std::size_t oldCapacity = stable.capacity();
            const std::size_t oldLiveBytes = upstream->liveBytes();
            upstream->failNextAllocation();
            bool rejected = false;
            try {
                stable.reserve(oldCapacity + 128);
            } catch (const std::bad_alloc&) {
                rejected = true;
            }
            require(rejected && stable.size() == oldSize && stable.capacity() == oldCapacity &&
                        stable.front() == 11 && stable.back() == 11 && upstream->liveBytes() == oldLiveBytes,
                    "failed owned-vector growth preserves the old block and logical state");

            Lua::LuaReallocVector<int> stableRealloc;
            stableRealloc.resize(4, 13);
            const int* const oldReallocData = stableRealloc.data();
            const std::size_t oldReallocSize = stableRealloc.size();
            const std::size_t oldReallocCapacity = stableRealloc.capacity();
            const std::size_t oldReallocLiveBytes = upstream->liveBytes();
            upstream->failNextAllocation();
            bool reallocRejected = false;
            try {
                stableRealloc.reserve(oldReallocCapacity + 128);
            } catch (const std::bad_alloc&) {
                reallocRejected = true;
            }
            require(reallocRejected && stableRealloc.data() == oldReallocData &&
                        stableRealloc.size() == oldReallocSize && stableRealloc.capacity() == oldReallocCapacity &&
                        stableRealloc[0] == 13 && stableRealloc[stableRealloc.size() - 1] == 13 &&
                        upstream->liveBytes() == oldReallocLiveBytes,
                    "failed realloc-vector growth preserves the old block and logical state");
            stableRealloc.reserve(oldReallocCapacity + 128);
            require(stableRealloc.size() == oldReallocSize && stableRealloc.capacity() == oldReallocCapacity + 128 &&
                        stableRealloc[0] == 13 && stableRealloc[stableRealloc.size() - 1] == 13,
                    "realloc-vector growth remains retryable after injected allocation failure");

            const std::size_t beforeExactAllocation = upstream->liveBytes();
            Lua::LuaSnapshotStdAllocator<int> exactAllocator;
            int* exact = exactAllocator.allocate(8);
            exactAllocator.deallocate(exact, 7);
            require(upstream->liveBytes() == beforeExactAllocation,
                    "snapshot allocation header returns the exact upstream block despite a differing size hint");
        }

        require(Lua::currentLuaAllocator() == nullptr, "outer scope restores the empty thread context");
        require(upstream->liveBytes() > 0 && delayedValues.size() == 32 && delayedValues.front() == 7 &&
                    delayedText.size() == 256 && delayedReallocValues.size() == 16 &&
                    delayedReallocValues[0] == 29 && delayedReallocValues[delayedReallocValues.size() - 1] == 29 &&
                    *delayedShared == 17,
                "owned values remain valid and charged after their creation scopes end");
    }

    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "delayed destruction returns every domain-owned byte to the original resource");

    std::filesystem::remove(tracePath);

    std::cout << "Luax domain-owned allocator contract passed\n";
    return 0;
}
