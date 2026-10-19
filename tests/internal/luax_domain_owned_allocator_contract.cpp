#include "common/types.hpp"

#include <luax/Runtime.hpp>
#include "core/function.hpp"
#include "core/string_pool.hpp"
#include "core/value.hpp"
#include "debug/json_trace_sink.hpp"
#include "debug/value_serializer.hpp"
#include "runtime/execution_policy.hpp"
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
#include <thread>

namespace {

template <typename T>
concept IntegerText = requires(T value) { Lua::integerToStr<T>(value); };

static_assert(IntegerText<Lua::i64> && IntegerText<Lua::u64>);
static_assert(!IntegerText<bool> && !IntegerText<const bool> && !IntegerText<double>);
static_assert(std::same_as<Lua::Mtx, std::mutex>);
static_assert(std::same_as<Lua::i8, luax::i8> && std::same_as<Lua::i16, luax::i16> &&
              std::same_as<Lua::i32, luax::i32> && std::same_as<Lua::f32, luax::f32> &&
              std::same_as<Lua::isize, luax::isize>);
static_assert(std::same_as<Lua::WPtr<int>, luax::WPtr<int>> &&
              std::same_as<Lua::Atom<int>, luax::Atom<int>> &&
              std::same_as<Lua::SLock<Lua::Mtx>, luax::SLock<luax::Mtx>>);
static_assert(!std::same_as<Lua::Str, luax::Str> &&
              !std::same_as<Lua::Vec<int>, luax::Vec<int>> &&
              !std::same_as<Lua::HashMap<int, int>, luax::HashMap<int, int>> &&
              !std::same_as<Lua::HashSet<int>, luax::HashSet<int>> &&
              !std::same_as<Lua::Map<int, int>, luax::Map<int, int>> &&
              !std::same_as<Lua::Set<int>, luax::Set<int>> &&
              !std::same_as<Lua::UPtr<int>, luax::UPtr<int>>);
static_assert(std::same_as<Lua::u8, luax::u8> && std::same_as<Lua::u16, luax::u16> &&
              std::same_as<Lua::u32, luax::u32> && std::same_as<Lua::u64, luax::u64>);
static_assert(std::same_as<Lua::Ptr<const int>, luax::Ptr<const int>> &&
              std::same_as<Lua::Var<int, bool>, luax::Var<int, bool>> &&
              std::same_as<Lua::Expect<int, bool>, luax::Expect<int, bool>> &&
              std::same_as<Lua::Unexpect<int>, luax::Unexpect<int>>);
static_assert(std::same_as<Lua::usize, luax::usize> && std::same_as<Lua::i64, luax::i64> &&
              std::same_as<Lua::f64, luax::f64> && std::same_as<Lua::CharPtr, luax::CharPtr> &&
              std::same_as<Lua::StrView, luax::StrView> &&
              std::same_as<Lua::Opt<std::string>, luax::Opt<std::string>> &&
              std::same_as<Lua::Arr<char, 4096>, luax::Arr<char, 4096>>);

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
        failAfter(1);
    }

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

    std::size_t liveBytes_ = 0;
    std::size_t allocations_ = 0;
    std::size_t deallocations_ = 0;
    std::size_t allocationAttempts_ = 0;
    std::size_t failOnAttempt_ = 0;
};

void verifyOrderedContainerSnapshots() {
    auto original = std::make_shared<TrackingResource>();
    auto replacement = std::make_shared<TrackingResource>();
    Lua::LuaAllocator allocator(original, Lua::AllocationDomain::Compiler);
    {
        Lua::Map<int, int> map;
        Lua::Set<int> set;
        {
            Lua::ScopedLuaAllocator scope(allocator);
            Lua::Map<int, int> sourceMap;
            sourceMap.emplace(4, 5);
            map = std::move(sourceMap);
            Lua::Set<int> sourceSet;
            sourceSet.emplace(6);
            set = sourceSet;
            require(Lua::integerToStr(std::numeric_limits<Lua::i64>::min()) == "-9223372036854775808" &&
                        Lua::integerToStr(std::numeric_limits<Lua::u64>::max()) == "18446744073709551615" &&
                        Lua::integerToStr(0) == "0",
                    "integer formatting preserves signed and unsigned boundaries");
        }
        allocator.setMemoryResource(replacement);
        require(map.get_allocator().getLuaAllocator().getMemoryResource() == original &&
                    set.get_allocator().getLuaAllocator().getMemoryResource() == original &&
                    map.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Compiler &&
                    set.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Compiler,
                "ordered container assignment preserves resource and domain after scope exit and retargeting");
        const Lua::usize liveBytes = original->liveBytes();
        original->failNextAllocation();
        bool mapRejected = false;
        try {
            map.emplace(7, 8);
        } catch (const std::bad_alloc&) {
            mapRejected = true;
        }
        require(mapRejected && map.size() == 1 && map.at(4) == 5 && original->liveBytes() == liveBytes,
                "failed ordered map insertion preserves contents and resource charges");
        original->failNextAllocation();
        bool setRejected = false;
        try {
            set.emplace(9);
        } catch (const std::bad_alloc&) {
            setRejected = true;
        }
        require(setRejected && set.size() == 1 && set.contains(6) && original->liveBytes() == liveBytes,
                "failed ordered set insertion preserves contents and resource charges");
        map.emplace(7, 8);
        set.emplace(9);
        require(map.at(7) == 8 && set.contains(9) && original->liveBytes() > liveBytes &&
                    replacement->allocations() == 0,
                "ordered container insertions remain retryable on their creation resource");
    }
    require(original->liveBytes() == 0 && original->allocations() == original->deallocations() &&
                replacement->allocations() == 0,
            "delayed ordered container destruction returns every byte to the original resource");
}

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

void verifyExecutionCancellationStateSnapshots() {
    auto original = std::make_shared<TrackingResource>();
    auto replacement = std::make_shared<TrackingResource>();
    Lua::LuaAllocator allocator(original, Lua::AllocationDomain::Runtime);

    original->failNextAllocation();
    bool rejected = false;
    try {
        Lua::ExecutionPolicy failed(&allocator);
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    require(rejected && original->liveBytes() == 0,
            "failed cancellation-state construction publishes no shared storage");
    original->disableFailure();

    Lua::ExecutionCancellationHandle delayed;
    {
        Lua::ExecutionPolicy policy(&allocator);
        delayed = policy.cancellationHandle();
        require(static_cast<bool>(delayed) && original->liveBytes() > 0,
                "execution cancellation state is charged to its Runtime resource");
        allocator.setMemoryResource(replacement);
    }

    require(!static_cast<bool>(delayed) && original->liveBytes() > 0,
            "expired cancellation handle safely retains its delayed weak control block");
    delayed.requestCancellation();
    delayed = Lua::ExecutionCancellationHandle{};
    require(original->liveBytes() == 0 && original->allocations() == original->deallocations(),
            "delayed cancellation-state destruction returns through its allocator snapshot");
    require(replacement->allocations() == 0 && replacement->deallocations() == 0,
            "allocator rebinding cannot redirect cancellation-state destruction");
}

void verifyPublicCancellationHandleTransactions() {
    auto upstream = std::make_shared<TrackingResource>();
    luax::RuntimeConfig config;
    config.memoryResource = upstream;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "cancellation-handle fixture creates a Runtime");
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);
    auto isolate = runtime->createIsolate();
    require(isolate.has_value(), "cancellation-handle fixture creates an Isolate");

    const std::size_t baselineLiveBytes = upstream->liveBytes();
    auto baselineMemory = isolate->memorySnapshot();
    require(baselineMemory.has_value(), "cancellation-handle fixture captures its generation baseline");
    upstream->failNextAllocation();
    auto rejected = isolate->cancellationHandle();
    auto rejectedMemory = isolate->memorySnapshot();
    require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                rejected.error().stopReason() == luax::StopReason::memory_limit &&
                rejectedMemory && rejectedMemory->generation.liveBytes == baselineMemory->generation.liveBytes &&
                rejectedMemory->generation.upstreamFailures > baselineMemory->generation.upstreamFailures &&
                upstream->liveBytes() == baselineLiveBytes,
            "failed cancellation-request allocation publishes no handle or live bytes");

    upstream->disableFailure();
    auto handle = isolate->cancellationHandle();
    auto routedMemory = isolate->memorySnapshot();
    require(handle && static_cast<bool>(*handle) && routedMemory &&
                routedMemory->generation.liveBytes > baselineMemory->generation.liveBytes &&
                upstream->liveBytes() > baselineLiveBytes,
            "cancellation request retry is charged to the Isolate Runtime resource");
    luax::CancellationHandle delayed = std::move(*handle);

    require(isolate->close().has_value(), "cancellation-handle fixture closes its Isolate");
    require(!static_cast<bool>(delayed) && upstream->liveBytes() > 0,
            "late public cancellation handle is invalid but keeps its shared storage releasable");
    delayed.requestCancellation();
    require(runtime->shutdown().has_value(), "cancellation-handle fixture shuts down its Runtime");

    std::thread foreignRelease([handle = std::move(delayed)]() mutable { handle = luax::CancellationHandle{}; });
    foreignRelease.join();
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "last public cancellation handle returns delayed Runtime storage at any thread-safe lifetime boundary");
}

void verifyCoreHashStorageSnapshots() {
    auto original = std::make_shared<TrackingResource>();
    auto replacement = std::make_shared<TrackingResource>();
    Lua::LuaAllocator allocator(original, Lua::AllocationDomain::Runtime);

    {
        Lua::Proto proto(&allocator);
        require(proto.addConstant(Lua::Value(Lua::LuaInteger{41})) == 0,
                "Proto constant storage accepts its first snapshot-owned entry");

        Lua::StringPool pool(&allocator);
        pool.resize(64);
        require(original->liveBytes() > 0 && original->allocations() >= 4,
                "Proto and StringPool hash storage is charged to the creation resource");

        allocator.setMemoryResource(replacement);
    }

    require(original->liveBytes() == 0 && original->allocations() == original->deallocations(),
            "Proto and StringPool destruction returns hash storage through allocator snapshots");
    require(replacement->allocations() == 0 && replacement->deallocations() == 0,
            "allocator rebinding cannot redirect existing core hash storage");
}

[[nodiscard]] std::size_t exerciseHostBridgeAllocationFailure(std::size_t failure) {
    auto upstream = std::make_shared<TrackingResource>();
    luax::RuntimeConfig config;
    config.memoryResource = upstream;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "Host bridge allocation fixture creates a Runtime");
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);

    auto isolate = runtime->createIsolate();
    require(isolate.has_value(), "Host bridge allocation fixture creates an Isolate");
    auto module = isolate->compile(R"lua(
        function exercise_host_bridge()
            host_bridge(11, 22, 33)
            return 7
        end
        return true
    )lua",
                                   "=(host-bridge-allocation)");
    require(module.has_value(), "Host bridge allocation fixture compiles its module");

    std::size_t callbackCalls = 0;
    auto registered = isolate->registerHostFunction(
        *module, "host_bridge",
        luax::HostFunction(
            [&callbackCalls](luax::HostCallContext&, std::span<const luax::ValueView> arguments)
                -> luax::Result<luax::HostStep> {
                require(arguments.size() == 3 && arguments[0].integerIf() != nullptr &&
                            *arguments[0].integerIf() == 11 && arguments[2].integerIf() != nullptr &&
                            *arguments[2].integerIf() == 33,
                        "Host bridge preserves its detached argument view");
                ++callbackCalls;
                return luax::HostStep::completed();
            }));
    require(registered.has_value(), "Host bridge allocation fixture registers its typed callback");
    require(isolate->call(*module).has_value(), "Host bridge allocation fixture initializes its module");
    auto function = isolate->findFunction(*module, "exercise_host_bridge");
    require(function.has_value(), "Host bridge allocation fixture resolves its script wrapper");

    auto warm = isolate->call(*function);
    require(warm && warm->values.size() == 1 && warm->values.front().integerIf() != nullptr &&
                *warm->values.front().integerIf() == 7 && callbackCalls == 1,
            "Host bridge allocation fixture warms reusable VM stack capacity");

    callbackCalls = 0;
    const std::size_t baselineLiveBytes = upstream->liveBytes();
    const std::size_t beforeAttempts = upstream->allocationAttempts();
    if (failure != 0) {
        upstream->failAfter(failure);
    }

    auto result = isolate->call(*function);
    const std::size_t attempts = upstream->allocationAttempts() - beforeAttempts;
    if (failure == 0) {
        require(result && result->values.size() == 1 && result->values.front().integerIf() != nullptr &&
                    *result->values.front().integerIf() == 7 && callbackCalls == 1 &&
                    upstream->liveBytes() == baselineLiveBytes,
                "successful Host bridge call releases every invocation-temporary allocation");
    } else {
        require(!result && result.error().code() == luax::ErrorCode::resource_limit &&
                    result.error().stopReason() == luax::StopReason::memory_limit && callbackCalls == 0 &&
                    attempts == failure && upstream->liveBytes() == baselineLiveBytes,
                "each Host bridge allocation failure is normalized without publishing the callback");
        auto rejectedMemory = isolate->lastInvocationMemorySnapshot();
        require(rejectedMemory && rejectedMemory->scope == luax::MemoryScope::invocation &&
                    rejectedMemory->liveBytes == 0 && rejectedMemory->failedAllocations > 0,
                "failed Host bridge temporaries leave a rolled-back invocation ledger");

        upstream->disableFailure();
        auto retry = isolate->call(*function);
        require(retry && retry->values.size() == 1 && retry->values.front().integerIf() != nullptr &&
                    *retry->values.front().integerIf() == 7 && callbackCalls == 1 &&
                    upstream->liveBytes() == baselineLiveBytes,
                "Host bridge call is retryable after each injected allocation failure");
    }

    upstream->disableFailure();
    require(isolate->close().has_value(), "Host bridge allocation fixture closes its Isolate");
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "Host bridge allocation fixture returns every block at close");
    require(runtime->shutdown().has_value(), "Host bridge allocation fixture shuts down its Runtime");
    return attempts;
}

[[nodiscard]] luax::HostFunction makeCompletedHostFunction() {
    return luax::HostFunction(
        [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
            return luax::HostStep::completed();
        });
}

[[nodiscard]] std::size_t exerciseHostFunctionPublicationFailure(std::size_t failure) {
    auto upstream = std::make_shared<TrackingResource>();
    luax::RuntimeConfig config;
    config.memoryResource = upstream;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "HostFunction publication fixture creates a Runtime");
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);

    auto isolate = runtime->createIsolate();
    require(isolate.has_value(), "HostFunction publication fixture creates an Isolate");
    auto module = isolate->compile(R"lua(
        local unpublished = host_publication_target
        return unpublished == nil
    )lua",
                                   "=(host-function-publication)");
    require(module.has_value(), "HostFunction publication fixture compiles its module");

    for (std::size_t index = 0; index < 6; ++index) {
        const std::string warmName = "host_warm_" + std::to_string(index);
        auto warmed = isolate->registerHostFunction(*module, warmName, makeCompletedHostFunction());
        require(warmed.has_value(), "HostFunction publication fixture warms root and function-slot capacity");
    }

    /**
     * MSVC 会在下一次插入时扩容六元素函数槽向量，而 libstdc++ 此时已有
     * 剩余容量。让随后的 GC 分配失败一次，确保两种实现进入被测事务时
     * 都具有可复用的空槽位且没有环境绑定。
     */
    upstream->failAfter(2);
    auto staged = isolate->registerHostFunction(*module, "host_publication_target", makeCompletedHostFunction());
    require(!staged && staged.error().code() == luax::ErrorCode::resource_limit,
            "HostFunction publication fixture stages a reusable function slot without a binding");
    upstream->disableFailure();
    auto stagedMissing = isolate->findFunction(*module, "host_publication_target");
    require(!stagedMissing && stagedMissing.error().code() == luax::ErrorCode::symbol_not_found,
            "HostFunction publication staging failure remains externally invisible");

    const std::size_t baselineLiveBytes = upstream->liveBytes();
    const std::size_t beforeAttempts = upstream->allocationAttempts();
    if (failure != 0) {
        upstream->failAfter(failure);
    }

    auto registered =
        isolate->registerHostFunction(*module, "host_publication_target", makeCompletedHostFunction());
    const std::size_t attempts = upstream->allocationAttempts() - beforeAttempts;
    if (failure == 0) {
        require(registered.has_value() && attempts >= 2 && upstream->liveBytes() > baselineLiveBytes,
                "successful HostFunction publication enumerates its platform-specific Runtime allocations");
    } else {
        if (registered || registered.error().code() != luax::ErrorCode::resource_limit ||
            registered.error().stopReason() != luax::StopReason::memory_limit || attempts != failure ||
            upstream->liveBytes() != baselineLiveBytes) {
            fail("each HostFunction publication failure destroys the unpublished GC object and callback holder "
                 "(failure=" +
                 std::to_string(failure) + ", attempts=" + std::to_string(attempts) + ", baseline=" +
                 std::to_string(baselineLiveBytes) + ", live=" + std::to_string(upstream->liveBytes()) + ")");
        }

        upstream->disableFailure();
        auto missing = isolate->findFunction(*module, "host_publication_target");
        require(!missing && missing.error().code() == luax::ErrorCode::symbol_not_found,
                "failed HostFunction environment publication leaves no visible binding");
        auto retry = isolate->registerHostFunction(*module, "host_publication_target", makeCompletedHostFunction());
        require(retry.has_value(), "HostFunction environment publication is retryable after every failure point");
    }

    upstream->disableFailure();
    require(isolate->close().has_value(), "HostFunction publication fixture closes its Isolate");
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "HostFunction publication fixture returns every Runtime-owned block at close");
    require(runtime->shutdown().has_value(), "HostFunction publication fixture shuts down its Runtime");
    return attempts;
}

void verifyMissingFunctionLookupIsReadOnly() {
    auto upstream = std::make_shared<TrackingResource>();
    luax::RuntimeConfig config;
    config.memoryResource = upstream;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "missing-function lookup fixture creates a Runtime");
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);

    auto isolate = runtime->createIsolate();
    require(isolate.has_value(), "missing-function lookup fixture creates an Isolate");
    auto module = isolate->compile("return true", "=(missing-function-lookup)");
    require(module.has_value(), "missing-function lookup fixture compiles its module");

    constexpr std::string_view missingName = "host_lookup_never_interned_7c43f019";
    const std::size_t baselineLiveBytes = upstream->liveBytes();
    const std::size_t baselineAttempts = upstream->allocationAttempts();
    for (std::size_t attempt = 0; attempt < 64; ++attempt) {
        auto missing = isolate->findFunction(*module, missingName);
        require(!missing && missing.error().code() == luax::ErrorCode::symbol_not_found,
                "missing function lookup returns symbol_not_found without publishing a key");
    }
    require(upstream->allocationAttempts() == baselineAttempts && upstream->liveBytes() == baselineLiveBytes,
            "repeated missing function lookup does not intern Host input or grow Runtime storage");

    auto registered = isolate->registerHostFunction(*module, missingName, makeCompletedHostFunction());
    require(registered.has_value(), "a missing lookup does not prevent later registration of the same name");
    auto found = isolate->findFunction(*module, missingName);
    require(found.has_value(), "the later registered HostFunction is visible to read-only lookup");

    require(isolate->close().has_value(), "missing-function lookup fixture closes its Isolate");
    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "missing-function lookup fixture returns every Runtime-owned block at close");
    require(runtime->shutdown().has_value(), "missing-function lookup fixture shuts down its Runtime");
}

} // 命名空间

int main() {
    verifyOrderedContainerSnapshots();
    verifyExecutionCancellationStateSnapshots();
    verifyPublicCancellationHandleTransactions();
    verifyCoreHashStorageSnapshots();
    verifyMissingFunctionLookupIsReadOnly();

    {
        Lua::LuaVector<int> unconfiguredCompatibilityVector;
        unconfiguredCompatibilityVector.push_back(19);
        require(unconfiguredCompatibilityVector.size() == 1 && unconfiguredCompatibilityVector.front() == 19,
                "unconfigured compatibility vector needs no process-global implementation-allocation registry");
    }

    const std::size_t hostBridgeAttempts = exerciseHostBridgeAllocationFailure(0);
    require(hostBridgeAttempts >= 3,
            "Host bridge call routes protected-call and both argument snapshots through the Runtime resource");
    for (std::size_t failure = 1; failure <= hostBridgeAttempts; ++failure) {
        (void)exerciseHostBridgeAllocationFailure(failure);
    }

    const std::size_t hostPublicationAttempts = exerciseHostFunctionPublicationFailure(0);
    for (std::size_t failure = 1; failure <= hostPublicationAttempts; ++failure) {
        (void)exerciseHostFunctionPublicationFailure(failure);
    }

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
