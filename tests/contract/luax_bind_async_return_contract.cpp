#include <luax/Runtime.hpp>
#include <luax/bind/Bind.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

struct ApprovedTask {
    luax::AwaitRequest request;
    std::uint64_t retainedBytes = 0;

    ApprovedTask(luax::AwaitRequest requestValue, std::uint64_t retainedBytesValue)
        : request(std::move(requestValue)), retainedBytes(retainedBytesValue) {}

    ApprovedTask(const ApprovedTask&) = delete;
    ApprovedTask& operator=(const ApprovedTask&) = delete;
    ApprovedTask(ApprovedTask&&) noexcept = default;
    ApprovedTask& operator=(ApprovedTask&&) noexcept = default;
};

struct RejectedTask {};
struct UnapprovedTask {};
struct BorrowedCompletionTask {};

template <> struct luax::bind::AsyncReturnCodec<ApprovedTask> {
    using completion_type = std::expected<std::tuple<std::int64_t, std::string>, luax::Error>;

    [[nodiscard]] static luax::Result<luax::HostSuspend> suspend(ApprovedTask&& task) noexcept {
        return luax::HostSuspend{std::move(task.request), task.retainedBytes};
    }
};

template <> struct luax::bind::AsyncReturnCodec<RejectedTask> {
    using completion_type = std::int64_t;

    [[nodiscard]] static luax::Result<luax::HostSuspend> suspend(RejectedTask&&) noexcept {
        return std::unexpected(
            luax::Error(luax::ErrorCode::invalid_state, luax::ErrorPhase::execution,
                        "approved Task rejected before suspension"));
    }
};

template <> struct luax::bind::AsyncReturnCodec<BorrowedCompletionTask> {
    using completion_type = std::string_view;

    [[nodiscard]] static luax::Result<luax::HostSuspend> suspend(BorrowedCompletionTask&&) noexcept {
        return luax::HostSuspend{luax::TimerAwait{1}, 0};
    }
};

namespace {

struct RawSuspendCallable {
    [[nodiscard]] luax::HostSuspend operator()() const {
        return {luax::TimerAwait{1}, 0};
    }
};

struct UnapprovedTaskCallable {
    [[nodiscard]] UnapprovedTask operator()() const {
        return {};
    }
};

struct BorrowedCompletionCallable {
    [[nodiscard]] BorrowedCompletionTask operator()() const {
        return {};
    }
};

template <typename Callable>
concept BindFunctionAvailable = requires(Callable&& callable) {
    luax::bind::function(std::forward<Callable>(callable));
};

static_assert(luax::bind::AsyncReturnEncodable<luax::bind::AsyncReturn<std::int64_t>>);
static_assert(luax::bind::AsyncReturnEncodable<ApprovedTask>);
static_assert(luax::bind::AsyncReturnEncodable<RejectedTask>);
static_assert(!luax::bind::AsyncReturnEncodable<UnapprovedTask>);
static_assert(!BindFunctionAvailable<RawSuspendCallable>);
static_assert(!BindFunctionAvailable<UnapprovedTaskCallable>);
static_assert(!BindFunctionAvailable<BorrowedCompletionCallable>);
static_assert(std::same_as<luax::bind::AsyncCompletion<ApprovedTask>,
                           std::expected<std::tuple<std::int64_t, std::string>, luax::Error>>);

[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax Bind structured-async contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        fail(message);
    }
}

template <typename T>
void requireCode(const luax::Result<T>& result, luax::ErrorCode code, std::string_view message) {
    require(!result && result.error().code() == code, message);
}

[[nodiscard]] luax::FunctionHandle find(const luax::Isolate& isolate, luax::ModuleHandle module,
                                        std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), name);
    return *function;
}

[[nodiscard]] luax::ExecutionSuspended suspended(luax::Result<luax::ExecutionStep>& step,
                                                 std::string_view message) {
    require(step.has_value(), message);
    auto* value = std::get_if<luax::ExecutionSuspended>(&*step);
    require(value != nullptr && value->continuation.valid(), message);
    return std::move(*value);
}

[[nodiscard]] luax::ExecutionCompleted completed(luax::Result<luax::ExecutionStep>& step,
                                                 std::string_view message) {
    require(step.has_value(), message);
    auto* value = std::get_if<luax::ExecutionCompleted>(&*step);
    require(value != nullptr, message);
    return std::move(*value);
}

} // namespace

int main() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");

    constexpr std::string_view source = R"lua(
        function builtin_probe()
            local value = async_builtin(7)
            return value + 1
        end
        function custom_probe()
            local value, text = async_custom()
            return value, text .. "!"
        end
        function overload_async_probe()
            return async_mixed(9)
        end
        function overload_sync_probe()
            return async_mixed("ready")
        end
        function rejected_probe()
            return async_rejected()
        end
        function invalid_probe()
            return async_invalid()
        end
        return true
    )lua";
    auto module = isolate->compile(source, "=(bind-structured-async)");
    require(module.has_value(), "module compilation");

    luax::HostFunctionDescriptor invalidModeDescriptor;
    luax::HostFunctionSignature invalidModeSignature;
    invalidModeSignature.resultMode = static_cast<luax::HostFunctionResultMode>(0xff);
    invalidModeDescriptor.signatures.push_back(std::move(invalidModeSignature));
    auto invalidMode = isolate->registerHostFunction(
        *module, "invalid_result_mode",
        luax::HostFunction(
            std::move(invalidModeDescriptor),
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::completed();
            }));
    requireCode(invalidMode, luax::ErrorCode::invalid_argument,
                "manual descriptor rejects an unknown result mode before publication");

    auto builtin = luax::bind::function([](std::int64_t delay) -> luax::bind::AsyncReturn<std::int64_t> {
        return luax::bind::AsyncReturn<std::int64_t>(
            luax::AwaitRequest{luax::TimerAwait{static_cast<std::uint64_t>(delay)}}, 11);
    });
    const auto& builtinSignature = builtin.descriptor().signatures.front();
    require(builtinSignature.resultMode == luax::HostFunctionResultMode::structured_async &&
                builtinSignature.arguments.size() == 1 && builtinSignature.results.size() == 1 &&
                builtinSignature.arguments.front().kind == luax::HostValueShapeKind::integer &&
                builtinSignature.results.front().kind == luax::HostValueShapeKind::integer,
            "built-in AsyncReturn publishes a structured-async typed descriptor");
    auto synchronousIdentity = luax::bind::function([](std::int64_t value) { return value; });
    require(builtin.descriptor().compatibilityIdentity != synchronousIdentity.descriptor().compatibilityIdentity,
            "sync and structured-async signatures have distinct compatibility identities");
    require(isolate->registerHostFunction(*module, "async_builtin", std::move(builtin)).has_value(),
            "built-in async registration");

    auto custom = luax::bind::function([]() -> ApprovedTask {
        return ApprovedTask{luax::RepositoryAwait{"players", "load", luax::TransferValue::integer(7)}, 17};
    });
    const auto& customSignature = custom.descriptor().signatures.front();
    require(customSignature.resultMode == luax::HostFunctionResultMode::structured_async &&
                customSignature.results.size() == 2 &&
                customSignature.results[0].kind == luax::HostValueShapeKind::integer &&
                customSignature.results[1].kind == luax::HostValueShapeKind::string,
            "approved Task codec unwraps Result and tuple completion shapes");
    require(isolate->registerHostFunction(*module, "async_custom", std::move(custom)).has_value(),
            "custom Task registration");

    auto mixed = luax::bind::overload(
        [](std::int64_t delay) -> luax::bind::AsyncReturn<std::int64_t> {
            return luax::bind::AsyncReturn<std::int64_t>(
                luax::AwaitRequest{luax::TimerAwait{static_cast<std::uint64_t>(delay)}}, 5);
        },
        [](std::string value) { return value + "-sync"; });
    require(mixed.descriptor().signatures.size() == 2 &&
                mixed.descriptor().signatures[0].resultMode != mixed.descriptor().signatures[1].resultMode,
            "deterministic overload retains per-signature completion mode");
    require(isolate->registerHostFunction(*module, "async_mixed", std::move(mixed)).has_value(),
            "mixed sync/async overload registration");

    require(isolate->registerHostFunction(*module, "async_rejected",
                                          luax::bind::function([]() -> RejectedTask { return {}; }))
                .has_value(),
            "rejecting Task codec registration");
    require(isolate->registerHostFunction(
                *module, "async_invalid",
                luax::bind::function([]() -> luax::bind::AsyncReturn<std::int64_t> {
                    return luax::bind::AsyncReturn<std::int64_t>(
                        luax::AwaitRequest{luax::RpcAwait{"", "method", luax::TransferValue::nil()}}, 3);
                }))
                .has_value(),
            "invalid request registration");
    require(isolate->call(*module).has_value(), "module initialization");

    const luax::FunctionHandle builtinProbe = find(*isolate, *module, "builtin_probe");
    auto builtinStep = isolate->dispatch(builtinProbe);
    const luax::ExecutionSuspended builtinPending = suspended(builtinStep, "built-in async suspension");
    const auto* timer = std::get_if<luax::TimerAwait>(&builtinPending.request);
    auto timerStats = luax::validateAwaitRequest(builtinPending.request);
    require(timer != nullptr && timer->delayNanoseconds == 7 && timerStats.has_value() &&
                builtinPending.retainedBytes == timerStats->logicalBytes + 11,
            "built-in async lowering preserves request and retained accounting");
    const std::array builtinCompletion{luax::TransferValue::integer(41)};
    auto builtinResumed = isolate->resume(builtinPending.continuation, builtinCompletion);
    const luax::ExecutionCompleted builtinDone = completed(builtinResumed, "built-in async completion");
    require(builtinDone.result.values.size() == 1 && builtinDone.result.values[0].integerIf() != nullptr &&
                *builtinDone.result.values[0].integerIf() == 42,
            "built-in async completion resumes the existing Luax frame");

    const luax::FunctionHandle customProbe = find(*isolate, *module, "custom_probe");
    auto customStep = isolate->dispatch(customProbe);
    const luax::ExecutionSuspended customPending = suspended(customStep, "custom Task suspension");
    const auto* repository = std::get_if<luax::RepositoryAwait>(&customPending.request);
    require(repository != nullptr && repository->repository == "players" && repository->operation == "load",
            "custom Task codec emits only the neutral AwaitRequest");
    const std::array customCompletion{luax::TransferValue::integer(7), luax::TransferValue::string("loaded")};
    auto customResumed = isolate->resume(customPending.continuation, customCompletion);
    const luax::ExecutionCompleted customDone = completed(customResumed, "custom Task completion");
    require(customDone.result.values.size() == 2 && customDone.result.values[0].integerIf() != nullptr &&
                *customDone.result.values[0].integerIf() == 7 && customDone.result.values[1].stringIf() != nullptr &&
                *customDone.result.values[1].stringIf() == "loaded!",
            "custom Task completion uses the existing TransferValue resume path");

    const luax::FunctionHandle syncProbe = find(*isolate, *module, "overload_sync_probe");
    auto syncResult = isolate->call(syncProbe);
    require(syncResult.has_value() && syncResult->values.size() == 1 &&
                syncResult->values[0].stringIf() != nullptr && *syncResult->values[0].stringIf() == "ready-sync",
            "mixed overload keeps the synchronous candidate completed");

    const luax::FunctionHandle overloadProbe = find(*isolate, *module, "overload_async_probe");
    auto overloadStep = isolate->dispatch(overloadProbe);
    const luax::ExecutionSuspended overloadPending = suspended(overloadStep, "mixed overload async suspension");
    require(isolate->cancel(overloadPending.continuation).has_value(),
            "mixed overload async candidate uses existing cancellation");

    const luax::FunctionHandle rejectedProbe = find(*isolate, *module, "rejected_probe");
    auto rejected = isolate->dispatch(rejectedProbe);
    requireCode(rejected, luax::ErrorCode::invalid_state, "Task codec failure rejects before suspension");
    const luax::FunctionHandle invalidProbe = find(*isolate, *module, "invalid_probe");
    auto invalid = isolate->dispatch(invalidProbe);
    requireCode(invalid, luax::ErrorCode::invalid_argument,
                "Runtime validates codec-produced AwaitRequest before publication");

    auto metrics = isolate->metricsSnapshot();
    require(metrics.has_value() && metrics->continuation.activeContinuations == 0 &&
                metrics->continuation.pendingTurns == 0 && metrics->continuation.suspendedTurns == 3 &&
                metrics->continuation.completedWins == 2 && metrics->continuation.cancelledWins == 1 &&
                metrics->continuation.continuationReleases == 3 && metrics->continuation.retainedBytes == 0,
            "Bind async returns reuse M6 winner/release accounting without a second state machine");

    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    std::cout << "Luax Bind structured-async return contract passed\n";
    return 0;
}
