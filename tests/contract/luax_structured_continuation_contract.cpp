#include <luax/Runtime.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <type_traits>
#include <variant>
#include <vector>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax structured-continuation contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

void requireCode(const auto& result, luax::ErrorCode code, const std::string& message) {
    require(!result && result.error().code() == code, message);
}

luax::FunctionHandle find(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), std::string(name) + " lookup");
    return *function;
}

luax::ExecutionSuspended takeSuspended(luax::Result<luax::ExecutionStep>& step, const std::string& message) {
    require(step.has_value(), message + " result");
    auto* suspended = std::get_if<luax::ExecutionSuspended>(&*step);
    require(suspended != nullptr, message + " kind");
    return *suspended;
}

luax::CallResult takeCompleted(luax::Result<luax::ExecutionStep>& step, const std::string& message) {
    require(step.has_value(), message + " result");
    auto* completed = std::get_if<luax::ExecutionCompleted>(&*step);
    require(completed != nullptr, message + " kind");
    return std::move(completed->result);
}

struct Fixture {
    std::unique_ptr<luax::Runtime> runtime;
    luax::Isolate isolate;
    luax::ModuleHandle module;
    luax::FunctionHandle suspendHost;
    luax::FunctionHandle single;
    luax::FunctionHandle twice;
    luax::FunctionHandle tail;
    luax::FunctionHandle resumeError;
    luax::FunctionHandle nestedProtected;
    luax::FunctionHandle plain;
    luax::FunctionHandle rooted;
    luax::FunctionHandle structured;
};

constexpr luax::TypeTag transferTag{77, 1};

luax::AwaitRequest testAwaitRequest() {
    return luax::RpcAwait{"test.rpc", "suspend", luax::TransferValue::integer(7)};
}

Fixture makeFixture(luax::RuntimeConfig config = {}, luax::AwaitRequest request = testAwaitRequest()) {
    config.taggedScalarTypes.push_back({transferTag, "TransferActorId", 64});
    Fixture fixture;
    auto runtime = luax::Runtime::create(std::move(config));
    require(runtime.has_value(), "runtime creation");
    fixture.runtime = std::move(*runtime);
    auto isolate = fixture.runtime->createIsolate();
    require(isolate.has_value(), "isolate creation");
    fixture.isolate = *isolate;
    auto module = fixture.isolate.compile(R"lua(
        function single(seed)
            local value, label = suspend_host(seed)
            return value + 1, label
        end

        function twice()
            local first = suspend_host(1)
            local second = suspend_host(2)
            return first + second
        end

        function tail()
            return suspend_host(1, 2, 3)
        end

        function resume_error()
            suspend_host()
            error('resume boom')
        end

        function nested_protected()
            return pcall(function() suspend_host() end)
        end

        function plain()
            return 9
        end

        function rooted(payload)
            local root = payload .. ':root'
            suspend_host()
            local after = string.rep('m', 4096)
            return root, #after
        end

        function structured()
            local response = suspend_host()
            return response.values[1] + response.values[2], response.meta.label, response.meta.id,
                buffer.len(response.bytes), response.flag, response.none == nil, response.ratio
        end

        return true
    )lua",
                                          "=(structured-continuation)");
    require(module.has_value(), "module compilation");
    fixture.module = *module;
    auto suspendHost = fixture.isolate.registerHostFunction(
        fixture.module, "suspend_host",
        luax::HostFunction([request = std::move(request)](
                               luax::HostCallContext&, std::span<const luax::ValueView>)
                               -> luax::Result<luax::HostStep> {
            return luax::HostStep::suspended(luax::HostSuspend{request, 13});
        }));
    require(suspendHost.has_value(), "suspending Host registration");
    fixture.suspendHost = *suspendHost;
    require(fixture.isolate.call(fixture.module).has_value(), "module initialization");
    fixture.single = find(fixture.isolate, fixture.module, "single");
    fixture.twice = find(fixture.isolate, fixture.module, "twice");
    fixture.tail = find(fixture.isolate, fixture.module, "tail");
    fixture.resumeError = find(fixture.isolate, fixture.module, "resume_error");
    fixture.nestedProtected = find(fixture.isolate, fixture.module, "nested_protected");
    fixture.plain = find(fixture.isolate, fixture.module, "plain");
    fixture.rooted = find(fixture.isolate, fixture.module, "rooted");
    fixture.structured = find(fixture.isolate, fixture.module, "structured");
    return fixture;
}

void executionResultParity() {
    const auto verify = [](std::string_view body, luax::RuntimeConfig config,
                           std::optional<luax::ErrorCode> expectedError = {}) {
        config.taggedScalarTypes.push_back({transferTag, "ParityTag", 64});
        auto runtime = luax::Runtime::create(std::move(config));
        require(runtime.has_value(), "result parity Runtime creation");
        auto isolate = (*runtime)->createIsolate();
        require(isolate.has_value(), "result parity Isolate creation");
        std::string source = "function probe(wait, tag, object)\n if wait then suspend_host() end\n ";
        source.append(body);
        source.append("\nend\nreturn");
        auto module = isolate->compile(source, "=(result-parity)");
        require(module.has_value(), "result parity compilation");
        require(isolate->registerHostFunction(*module, "suspend_host", luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::suspended({luax::TimerAwait{1}, 0});
            })).has_value(), "result parity suspension binding");
        require(isolate->registerHostFunction(*module, "host_failure", luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return std::unexpected(luax::Error(luax::ErrorCode::invalid_argument,
                                                   luax::ErrorPhase::execution, "parity Host failure"));
            })).has_value(), "result parity error binding");
        require(isolate->call(*module).has_value(), "result parity initialization");
        const auto probe = find(*isolate, *module, "probe");
        const luax::ObjectHandle object{{88, 1}, 0, 1, 1, 1, 1};
        const std::array input{luax::OwnedValue::boolean(false),
                               luax::OwnedValue::taggedScalar(transferTag, 0xffff'ffff'ffff'ffffULL),
                               luax::OwnedValue::objectHandle(object)};
        const std::array directArguments{input[0].view(), input[1].view(), input[2].view()};
        auto direct = isolate->dispatch(probe, directArguments);
        const auto wait = luax::OwnedValue::boolean(true);
        const std::array resumedArguments{wait.view(), input[1].view(), input[2].view()};
        auto pending = isolate->dispatch(probe, resumedArguments);
        const auto suspension = takeSuspended(pending, "result parity suspension");
        auto resumed = isolate->resume(suspension.continuation);
        if (expectedError) {
            requireCode(direct, *expectedError, "direct execution failure classification");
            requireCode(resumed, *expectedError, "resumed execution failure classification");
            const auto& first = direct.error();
            const auto& second = resumed.error();
            require(first.phase() == second.phase() && first.stopReason() == second.stopReason() &&
                        first.message() == second.message(), "execution failure detail parity");
            require(first.budget().has_value() == second.budget().has_value(), "failure budget presence parity");
            if (first.budget()) {
                require(first.budget()->limit == second.budget()->limit &&
                            first.budget()->consumed == second.budget()->consumed, "failure budget accounting parity");
            }
            require(first.stackFrames().size() == second.stackFrames().size(), "failure frame count parity");
            for (std::size_t i = 0; i < first.stackFrames().size(); ++i) {
                const auto& left = first.stackFrames()[i];
                const auto& right = second.stackFrames()[i];
                require(left.source == right.source && left.line == right.line && left.function == right.function,
                        "failure diagnostic frame parity");
            }
        } else {
            auto first = takeCompleted(direct, "direct mixed detached values");
            auto second = takeCompleted(resumed, "resumed mixed detached values");
            for (const auto* result : {&first, &second}) {
                require(result->values.size() == 8 && result->values[0].kind() == luax::ValueKind::nil &&
                            *result->values[1].booleanIf() && *result->values[2].numberIf() == 1.5 &&
                            *result->values[3].integerIf() == 42 &&
                            *result->values[4].taggedScalarIf() == *input[1].taggedScalarIf() &&
                            *result->values[5].stringIf() == "done" &&
                            result->values[6].bufferIf()->size() == 3 &&
                            *result->values[7].objectHandleIf() == object, "all detached result kinds preserved");
            }
            require(first.hostBoundary.resultBytes == second.hostBoundary.resultBytes &&
                        first.hostBoundary.copyBytes == second.hostBoundary.copyBytes &&
                        first.hostBoundary.conversionBytes == second.hostBoundary.conversionBytes,
                    "empty completion adds no detached-result charge drift");
        }
        requireCode(isolate->resume(suspension.continuation), luax::ErrorCode::stale_handle,
                    "terminal result releases continuation");
        require(isolate->call(*module).has_value(), "Isolate reusable after result collection");
        require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), "result parity shutdown");
    };
    verify("return nil, true, 1.5, 42, tag, 'done', buffer.fromstring('abc'), object", {});
    verify("return {}", {}, luax::ErrorCode::unsupported_value);
    verify("return 1 + nil", {}, luax::ErrorCode::runtime_error);
    verify("return 9223372036854775807 + 1", {}, luax::ErrorCode::integer_overflow);
    verify("return host_failure()", {}, luax::ErrorCode::invalid_argument);
    luax::RuntimeConfig count;
    count.maxResults = 1;
    verify("return 1, 2", count, luax::ErrorCode::resource_limit);
    luax::RuntimeConfig strings;
    strings.maxResultStringBytes = 3;
    verify("return 'ab', 'cd'", strings, luax::ErrorCode::resource_limit);
    luax::RuntimeConfig buffers;
    buffers.maxResultBufferBytes = 3;
    verify("return buffer.create(2), buffer.create(2)", buffers, luax::ErrorCode::resource_limit);
    luax::RuntimeConfig crossing;
    crossing.hostBoundary.resultBytes = 1;
    verify("return 42", crossing, luax::ErrorCode::resource_limit);
}

void rejectedSuspensionCleanup() {
    enum class Failure { invalidName, nameLimit, retainedLimit, initialRetainedLimit };
    constexpr std::uint64_t hostRetainedBytes = 13;
    const auto timerStats = luax::validateAwaitRequest(luax::TimerAwait{1});
    require(timerStats.has_value(), "suspension cleanup Timer measurement");
    const std::uint64_t retainedPerAwait = hostRetainedBytes + timerStats->logicalBytes;
    for (const auto failure : {Failure::invalidName, Failure::nameLimit, Failure::retainedLimit,
                               Failure::initialRetainedLimit}) {
        luax::RuntimeConfig config;
        luax::AwaitRequest rejectedRequest = luax::TimerAwait{1};
        if (failure == Failure::invalidName) {
            rejectedRequest = luax::RpcAwait{"", "read", luax::TransferValue::nil()};
        } else if (failure == Failure::nameLimit) {
            config.awaitRequests.maxNameBytes = 4;
            rejectedRequest = luax::RpcAwait{"oversized", "read", luax::TransferValue::nil()};
        } else {
            config.hostBoundary.retainedBytes =
                retainedPerAwait * (failure == Failure::initialRetainedLimit ? 1 : 2) - 1;
        }
        auto runtime = luax::Runtime::create(config);
        require(runtime.has_value(), "suspension cleanup Runtime creation");
        auto isolate = (*runtime)->createIsolate();
        require(isolate.has_value(), "suspension cleanup Isolate creation");
        auto module = isolate->compile(R"lua(
            function twice()
                suspend_next()
                suspend_next()
                return 7
            end
            function plain() return 9 end
            return true
        )lua", "=(rejected-suspension-cleanup)");
        require(module.has_value(), "suspension cleanup module compilation");
        require(isolate->registerHostFunction(*module, "suspend_next", luax::HostFunction(
            [turn = 0, rejectedRequest](luax::HostCallContext&, std::span<const luax::ValueView>) mutable
                -> luax::Result<luax::HostStep> {
                luax::AwaitRequest request = ++turn == 1 ? luax::AwaitRequest(luax::TimerAwait{1}) : rejectedRequest;
                return luax::HostStep::suspended({std::move(request), hostRetainedBytes});
            })).has_value(), "suspension cleanup Host registration");
        require(isolate->call(*module).has_value(), "suspension cleanup module initialization");
        auto rejected = isolate->dispatch(find(*isolate, *module, "twice"));
        if (failure != Failure::initialRetainedLimit) {
            const auto first = takeSuspended(rejected, "suspension cleanup first Await");
            rejected = isolate->resume(first.continuation);
            requireCode(isolate->resume(first.continuation), luax::ErrorCode::stale_handle,
                        "rejected second Await releases the consumed continuation");
        }
        requireCode(rejected, failure == Failure::invalidName ? luax::ErrorCode::invalid_argument
                                                              : luax::ErrorCode::resource_limit,
                    "suspension preparation rejects the invalid or over-budget request");
        const auto metrics = isolate->metricsSnapshot();
        require(metrics && metrics->continuation.activeContinuations == 0 && metrics->continuation.pendingTurns == 0 &&
                    metrics->continuation.continuationReleases ==
                        (failure == Failure::initialRetainedLimit ? 0U : 1U),
                "rejected suspension retains no continuation frame");
        const auto boundary = isolate->lastHostBoundarySnapshot();
        require(boundary && boundary->retainedBytes == hostRetainedBytes +
                    (failure == Failure::initialRetainedLimit ? 0 : retainedPerAwait) &&
                    boundary->rejectedCharges ==
                        (failure == Failure::retainedLimit || failure == Failure::initialRetainedLimit ? 1U : 0U),
                "rejected preparation publishes successful charges and budget rejections once");
        auto plain = isolate->call(find(*isolate, *module, "plain"));
        require(plain && *plain->values.front().integerIf() == 9,
                "isolate is reusable after first or repeated suspension preparation failure");
        require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), "suspension cleanup shutdown");
    }
}

} // 命名空间

int main() {
    executionResultParity();
    rejectedSuspensionCleanup();
    static_assert(std::is_default_constructible_v<luax::ContinuationHandle>);
    static_assert(std::is_copy_constructible_v<luax::ContinuationHandle>);
    static_assert(!std::is_constructible_v<luax::ContinuationHandle, void*>);
    static_assert(std::is_copy_constructible_v<luax::TransferValue>);
    static_assert(!std::is_constructible_v<luax::TransferValue, luax::ObjectHandle>);
    static_assert(!std::is_constructible_v<luax::TransferValue, void*>);
    static_assert(std::variant_size_v<luax::ExecutionStep> == 2);
    static_assert(std::variant_size_v<luax::AwaitRequest> == 4);

    const std::array neutralRequests{
        luax::AwaitRequest{luax::RpcAwait{"world", "lookup", luax::TransferValue::integer(1)}},
        luax::AwaitRequest{luax::RepositoryAwait{"players", "load", luax::TransferValue::integer(2)}},
        luax::AwaitRequest{luax::TimerAwait{1'000'000}},
        luax::AwaitRequest{luax::ActorMessageAwait{luax::TaggedScalar{transferTag, 3}, "reply",
                                                   luax::TransferValue::boolean(true)}},
    };
    for (std::size_t index = 0; index < neutralRequests.size(); ++index) {
        auto validated = luax::validateAwaitRequest(neutralRequests[index]);
        require(validated.has_value() && static_cast<std::size_t>(validated->kind) == index,
                "neutral AwaitRequest variant validation");
    }
    auto duplicateKeys = luax::TransferValue::object({
        {"duplicate", luax::TransferValue::integer(1)},
        {"duplicate", luax::TransferValue::integer(2)},
    });
    requireCode(duplicateKeys, luax::ErrorCode::invalid_argument,
                "TransferValue duplicate object keys rejected");
    luax::TransferValueLimits scalarTooLarge;
    scalarTooLarge.maxTotalBytes = 1;
    requireCode(luax::validateTransferValue(luax::TransferValue::integer(1), scalarTooLarge),
                luax::ErrorCode::resource_limit, "TransferValue lower-than-header byte limit");
    luax::TransferValueLimits aggregateNodes;
    aggregateNodes.maxNodes = 1;
    const std::array twoTopLevelValues{luax::TransferValue::nil(), luax::TransferValue::nil()};
    requireCode(luax::validateTransferValues(twoTopLevelValues, aggregateNodes),
                luax::ErrorCode::resource_limit, "TransferValue aggregate node limit");
    luax::RuntimeConfig zeroTransferBound;
    zeroTransferBound.awaitRequests.transferValue.maxNodes = 0;
    requireCode(luax::Runtime::create(std::move(zeroTransferBound)), luax::ErrorCode::invalid_argument,
                "RuntimeConfig rejects an unbounded async critical path");

    Fixture fixture = makeFixture();
    auto unrelatedModule = fixture.isolate.compile("return true", "=(unrelated-continuation-module)");
    require(unrelatedModule.has_value(), "unrelated module compilation");
    const std::array seed{luax::OwnedValue::integer(7)};
    const std::array seedViews{seed[0].view()};
    auto otherIsolate = fixture.runtime->createIsolate();
    require(otherIsolate.has_value(), "second isolate creation");
    auto foreignModule =
        otherIsolate->compile("function foreign_call() return 1 end", "=(foreign-continuation-module)");
    require(foreignModule.has_value(), "foreign module compilation");
    require(otherIsolate->call(*foreignModule).has_value(), "foreign module initialization");
    const auto foreignFunction = find(*otherIsolate, *foreignModule, "foreign_call");
    auto first = fixture.isolate.dispatch(fixture.single, seedViews);
    luax::ExecutionSuspended suspended = takeSuspended(first, "single suspension");
    require(suspended.continuation.valid(), "continuation validity");
    auto suspendedRequestStats = luax::validateAwaitRequest(suspended.request);
    require(suspendedRequestStats.has_value() &&
                suspended.retainedBytes == 13 + suspendedRequestStats->logicalBytes &&
                suspended.hostBoundary.retainedBytes == suspended.retainedBytes,
            "suspension retained-byte accounting");
    const auto* rpcRequest = std::get_if<luax::RpcAwait>(&suspended.request);
    require(rpcRequest != nullptr && rpcRequest->service == "test.rpc" && rpcRequest->method == "suspend" &&
                rpcRequest->payload == luax::TransferValue::integer(7),
            "suspension publishes neutral AwaitRequest");

    requireCode(fixture.isolate.dispatch(fixture.plain), luax::ErrorCode::invalid_state,
                "one active continuation per isolate");
    auto busyModule = fixture.isolate.dispatch(fixture.module);
    requireCode(busyModule, luax::ErrorCode::invalid_state, "module dispatch preserves active continuation");
    require(busyModule.error().phase() == luax::ErrorPhase::execution, "busy module dispatch execution phase");
    auto foreignModuleDispatch = fixture.isolate.dispatch(*foreignModule);
    requireCode(foreignModuleDispatch, luax::ErrorCode::stale_handle,
                "foreign module rejection precedes active continuation rejection");
    require(foreignModuleDispatch.error().phase() == luax::ErrorPhase::loading,
            "foreign module dispatch loading phase while suspended");
    auto foreignFunctionDispatch = fixture.isolate.dispatch(foreignFunction);
    requireCode(foreignFunctionDispatch, luax::ErrorCode::invalid_state,
                "active continuation rejection precedes foreign function rejection");
    require(foreignFunctionDispatch.error().phase() == luax::ErrorPhase::execution,
            "busy function dispatch execution phase");
    auto foreignResume = otherIsolate->resume(suspended.continuation);
    requireCode(foreignResume, luax::ErrorCode::stale_handle, "foreign resume preserves pending continuation");
    require(foreignResume.error().phase() == luax::ErrorPhase::execution, "foreign resume execution phase");
    require(fixture.isolate.unload(*unrelatedModule).has_value(),
            "unrelated module unload while another epoch is referenced");
    requireCode(fixture.isolate.unload(fixture.module), luax::ErrorCode::invalid_state,
                "referenced module epoch unload rejected while suspended");
    requireCode(fixture.isolate.resume(luax::ContinuationHandle{}), luax::ErrorCode::stale_handle,
                "default continuation rejection");

    std::optional<luax::ErrorCode> wrongThreadCode;
    std::vector<luax::TransferValue> queuedCompletion;
    std::thread wrongThread([&] {
        queuedCompletion.push_back(luax::TransferValue::integer(41));
        queuedCompletion.push_back(luax::TransferValue::string("done"));
        auto result = fixture.isolate.resume(suspended.continuation, queuedCompletion);
        if (!result) {
            wrongThreadCode = result.error().code();
        }
    });
    wrongThread.join();
    require(wrongThreadCode == luax::ErrorCode::wrong_thread, "owner-thread resume enforcement");

    auto resumed = fixture.isolate.resume(suspended.continuation, queuedCompletion);
    luax::CallResult singleResult = takeCompleted(resumed, "single completion");
    require(singleResult.values.size() == 2 && singleResult.values[0].integerIf() != nullptr &&
                *singleResult.values[0].integerIf() == 42 && singleResult.values[1].stringIf() != nullptr &&
                *singleResult.values[1].stringIf() == "done",
            "resume values replace suspended Host results");
    requireCode(fixture.isolate.resume(suspended.continuation), luax::ErrorCode::stale_handle,
                "single-use continuation handle");
    auto idleForeignFunctionDispatch = fixture.isolate.dispatch(foreignFunction);
    requireCode(idleForeignFunctionDispatch, luax::ErrorCode::stale_handle,
                "idle isolate rejects foreign function after successful resume");
    require(idleForeignFunctionDispatch.error().phase() == luax::ErrorPhase::execution,
            "foreign function dispatch execution phase after resume");

    auto direct = fixture.isolate.dispatch(fixture.suspendHost);
    luax::ExecutionSuspended directSuspension = takeSuspended(direct, "direct Host suspension");
    const std::array directValues{luax::TransferValue::integer(3), luax::TransferValue::integer(4)};
    auto directResume = fixture.isolate.resume(directSuspension.continuation, directValues);
    luax::CallResult directResult = takeCompleted(directResume, "direct Host completion");
    require(directResult.values.size() == 2 && *directResult.values[0].integerIf() == 3 &&
                *directResult.values[1].integerIf() == 4,
            "direct Host resume results");

    auto tail = fixture.isolate.dispatch(fixture.tail);
    luax::ExecutionSuspended tailSuspension = takeSuspended(tail, "tail-call suspension");
    const std::array tailValues{luax::TransferValue::integer(11), luax::TransferValue::integer(12)};
    auto tailResume = fixture.isolate.resume(tailSuspension.continuation, tailValues);
    luax::CallResult tailResult = takeCompleted(tailResume, "tail-call completion");
    require(tailResult.values.size() == 2 && *tailResult.values[0].integerIf() == 11 &&
                *tailResult.values[1].integerIf() == 12,
            "tail-call resume preserves open results");

    auto twice = fixture.isolate.dispatch(fixture.twice);
    luax::ExecutionSuspended twiceFirst = takeSuspended(twice, "first repeated suspension");
    const std::array firstValue{luax::TransferValue::integer(20)};
    auto resuspended = fixture.isolate.resume(twiceFirst.continuation, firstValue);
    luax::ExecutionSuspended twiceSecond = takeSuspended(resuspended, "second repeated suspension");
    requireCode(fixture.isolate.resume(twiceFirst.continuation), luax::ErrorCode::stale_handle,
                "previous turn handle invalidated on resuspension");
    const std::array secondValue{luax::TransferValue::integer(22)};
    auto twiceCompleted = fixture.isolate.resume(twiceSecond.continuation, secondValue);
    luax::CallResult twiceResult = takeCompleted(twiceCompleted, "repeated suspension completion");
    require(twiceResult.values.size() == 1 && *twiceResult.values[0].integerIf() == 42,
            "repeated suspension control flow");

    const std::array rootedPayload{luax::OwnedValue::string("owned")};
    const std::array rootedPayloadView{rootedPayload[0].view()};
    auto rootedStep = fixture.isolate.dispatch(fixture.rooted, rootedPayloadView);
    luax::ExecutionSuspended rootedPending = takeSuspended(rootedStep, "rooted-value suspension");
    auto moduleBeforeResume = fixture.isolate.moduleMemorySnapshot(fixture.module);
    require(moduleBeforeResume.has_value(), "module ledger before rooted resume");
    auto rootedResume = fixture.isolate.resume(rootedPending.continuation);
    luax::CallResult rootedResult = takeCompleted(rootedResume, "rooted-value completion");
    require(rootedResult.values.size() == 2 && rootedResult.values[0].stringIf() != nullptr &&
                *rootedResult.values[0].stringIf() == "owned:root" &&
                rootedResult.values[1].integerIf() != nullptr && *rootedResult.values[1].integerIf() == 4096,
            "suspended frame owns cross-yield value roots");
    auto moduleAfterResume = fixture.isolate.moduleMemorySnapshot(fixture.module);
    require(moduleAfterResume.has_value() &&
                moduleAfterResume->successfulAllocations > moduleBeforeResume->successfulAllocations,
            "resume allocations retain original module ledger attribution");

    auto metadata = luax::TransferValue::object({
        {"label", luax::TransferValue::string("structured")},
        {"id", luax::TransferValue::taggedScalar(transferTag, 99)},
    });
    require(metadata.has_value(), "structured metadata construction");
    auto structuredObject = luax::TransferValue::object({
        {"values", luax::TransferValue::array(
                       {luax::TransferValue::integer(20), luax::TransferValue::integer(22)})},
        {"ratio", luax::TransferValue::number(1.25)},
        {"none", luax::TransferValue::nil()},
        {"meta", std::move(*metadata)},
        {"flag", luax::TransferValue::boolean(true)},
        {"bytes", luax::TransferValue::buffer({std::byte{1}, std::byte{2}, std::byte{3}})},
    });
    require(structuredObject.has_value(), "structured TransferValue construction");
    const std::array structuredValues{std::move(*structuredObject)};
    auto structuredStep = fixture.isolate.dispatch(fixture.structured);
    luax::ExecutionSuspended structuredPending = takeSuspended(structuredStep, "structured suspension");
    auto structuredResume = fixture.isolate.resume(structuredPending.continuation, structuredValues);
    luax::CallResult structuredResult = takeCompleted(structuredResume, "structured completion");
    require(structuredResult.values.size() == 7 && *structuredResult.values[0].integerIf() == 42 &&
                *structuredResult.values[1].stringIf() == "structured" &&
                *structuredResult.values[2].taggedScalarIf() == luax::TaggedScalar{transferTag, 99} &&
                *structuredResult.values[3].integerIf() == 3 && *structuredResult.values[4].booleanIf() &&
                *structuredResult.values[5].booleanIf() && *structuredResult.values[6].numberIf() == 1.25,
            "pointer-free structured TransferValue reaches script");
    require(structuredResult.hostBoundary.resultBytes != 0 &&
                structuredResult.hostBoundary.copyBytes >= 3 &&
                structuredResult.hostBoundary.conversionBytes != 0,
            "structured TransferValue is metered before VM materialization");

    auto errorStep = fixture.isolate.dispatch(fixture.resumeError);
    luax::ExecutionSuspended errorPending = takeSuspended(errorStep, "resume error suspension");
    auto resumeError = fixture.isolate.resume(errorPending.continuation);
    requireCode(resumeError, luax::ErrorCode::runtime_error, "post-resume runtime error translation");
    require(fixture.isolate.call(fixture.plain).has_value(), "isolate reuse after post-resume error");

    auto nestedProtected = fixture.isolate.call(fixture.nestedProtected);
    require(nestedProtected && nestedProtected->values.size() == 2 &&
                nestedProtected->values[0].booleanIf() != nullptr && !*nestedProtected->values[0].booleanIf(),
            "suspension fails closed across a nested native protected-call frame");
    require(fixture.isolate.call(fixture.plain).has_value(), "isolate reuse after nested suspension rejection");

    auto synchronous = fixture.isolate.call(fixture.single, seedViews);
    requireCode(synchronous, luax::ErrorCode::invalid_state, "synchronous compatibility rejects suspension");
    auto plainAfterSynchronous = fixture.isolate.call(fixture.plain);
    require(plainAfterSynchronous && *plainAfterSynchronous->values[0].integerIf() == 9,
            "synchronous suspension is safely discarded");

    auto cancellation = fixture.isolate.cancellationHandle();
    require(cancellation.has_value(), "continuation cancellation handle");
    auto cooperativeStep = fixture.isolate.dispatch(fixture.single, seedViews);
    luax::ExecutionSuspended cooperativePending = takeSuspended(cooperativeStep, "cooperative cancellation");
    std::thread cancellationThread([handle = *cancellation] { handle.requestCancellation(); });
    cancellationThread.join();
    auto cooperativeResume = fixture.isolate.resume(cooperativePending.continuation);
    requireCode(cooperativeResume, luax::ErrorCode::resource_limit,
                "pending continuation observes original cancellation identity");
    require(cooperativeResume.error().stopReason() == luax::StopReason::cancelled,
            "pending continuation cancellation stop reason");
    requireCode(fixture.isolate.resume(cooperativePending.continuation), luax::ErrorCode::stale_handle,
                "cancelled control state releases continuation root");
    require(fixture.isolate.call(fixture.plain).has_value(), "isolate reuse after cooperative cancellation");

    auto cancellable = fixture.isolate.dispatch(fixture.single, seedViews);
    luax::ExecutionSuspended cancelled = takeSuspended(cancellable, "cancellable suspension");
    require(fixture.isolate.cancel(cancelled.continuation).has_value(), "owner cancellation");
    requireCode(fixture.isolate.cancel(cancelled.continuation), luax::ErrorCode::stale_handle,
                "duplicate cancellation rejection");
    requireCode(fixture.isolate.resume(cancelled.continuation), luax::ErrorCode::stale_handle,
                "cancelled continuation resume rejection");
    require(fixture.isolate.call(fixture.plain).has_value(), "isolate reuse after cancellation");

    auto objectSuspension = fixture.isolate.dispatch(fixture.single, seedViews);
    luax::ExecutionSuspended objectPending = takeSuspended(objectSuspension, "object-value suspension");
    const std::array invalidTransfer{luax::TransferValue::taggedScalar({0xffff'fff0U, 1}, 1)};
    requireCode(fixture.isolate.resume(objectPending.continuation, invalidTransfer),
                luax::ErrorCode::invalid_argument, "registered tagged-scalar transfer boundary");
    require(fixture.isolate.cancel(objectPending.continuation).has_value(),
            "validation failure preserves pending continuation");

    auto crossPendingStep = fixture.isolate.dispatch(fixture.single, seedViews);
    luax::ExecutionSuspended crossPending = takeSuspended(crossPendingStep, "cross-isolate suspension");
    requireCode(otherIsolate->resume(crossPending.continuation), luax::ErrorCode::stale_handle,
                "cross-isolate continuation rejection");
    require(fixture.isolate.cancel(crossPending.continuation).has_value(), "cross-isolate source cancellation");
    require(otherIsolate->close().has_value(), "second isolate close");

    auto closePendingStep = fixture.isolate.dispatch(fixture.single, seedViews);
    luax::ExecutionSuspended closePending = takeSuspended(closePendingStep, "close-with-pending suspension");
    require(fixture.isolate.close().has_value(), "isolate close with pending continuation");
    requireCode(fixture.isolate.resume(closePending.continuation), luax::ErrorCode::stale_handle,
                "closed continuation rejection");
    require(fixture.runtime->shutdown().has_value(), "runtime shutdown");

    luax::RuntimeConfig boundedConfig;
    boundedConfig.hostBoundary.retainedBytes = 12;
    Fixture bounded = makeFixture(std::move(boundedConfig));
    auto rejected = bounded.isolate.dispatch(bounded.single, seedViews);
    requireCode(rejected, luax::ErrorCode::resource_limit, "retained-byte suspension budget");
    require(bounded.isolate.call(bounded.plain).has_value(), "isolate reuse after rejected suspension");
    require(bounded.isolate.close().has_value(), "bounded isolate close");
    require(bounded.runtime->shutdown().has_value(), "bounded runtime shutdown");

    Fixture deadline = makeFixture();
    luax::ExecutionOptions deadlineOptions;
    deadlineOptions.limits.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    auto deadlineStep = deadline.isolate.dispatch(deadline.single, seedViews, std::move(deadlineOptions));
    luax::ExecutionSuspended deadlinePending = takeSuspended(deadlineStep, "deadline suspension");
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    auto deadlineResume = deadline.isolate.resume(deadlinePending.continuation);
    requireCode(deadlineResume, luax::ErrorCode::resource_limit, "suspended continuation deadline");
    require(deadlineResume.error().stopReason() == luax::StopReason::deadline,
            "suspended continuation deadline stop reason");
    requireCode(deadline.isolate.resume(deadlinePending.continuation), luax::ErrorCode::stale_handle,
                "deadline releases continuation root");
    require(deadline.isolate.unload(deadline.module).has_value(),
            "deadline releases referenced module epoch");
    require(deadline.isolate.close().has_value(), "deadline isolate close");
    require(deadline.runtime->shutdown().has_value(), "deadline runtime shutdown");

    luax::RuntimeConfig resultConfig;
    resultConfig.maxResults = 1;
    Fixture resultBounded = makeFixture(std::move(resultConfig));
    auto resultPendingStep = resultBounded.isolate.dispatch(resultBounded.single, seedViews);
    luax::ExecutionSuspended resultPending = takeSuspended(resultPendingStep, "result-bounded suspension");
    requireCode(resultBounded.isolate.resume(resultPending.continuation, queuedCompletion),
                luax::ErrorCode::resource_limit, "suspended Host result-count limit");
    require(resultBounded.isolate.cancel(resultPending.continuation).has_value(),
            "result-limit rejection preserves pending continuation");
    require(resultBounded.isolate.close().has_value(), "result-bounded isolate close");
    require(resultBounded.runtime->shutdown().has_value(), "result-bounded runtime shutdown");

    luax::RuntimeConfig depthConfig;
    depthConfig.awaitRequests.transferValue.maxDepth = 2;
    Fixture depthBounded = makeFixture(std::move(depthConfig));
    auto depthPendingStep = depthBounded.isolate.dispatch(depthBounded.single, seedViews);
    luax::ExecutionSuspended depthPending = takeSuspended(depthPendingStep, "depth-bounded suspension");
    const std::array deepCompletion{luax::TransferValue::array(
        {luax::TransferValue::array({luax::TransferValue::integer(42)})})};
    requireCode(depthBounded.isolate.resume(depthPending.continuation, deepCompletion),
                luax::ErrorCode::resource_limit, "nested TransferValue depth limit");
    require(depthBounded.isolate.cancel(depthPending.continuation).has_value(),
            "transfer depth rejection preserves pending continuation");
    require(depthBounded.isolate.close().has_value(), "depth-bounded isolate close");
    require(depthBounded.runtime->shutdown().has_value(), "depth-bounded runtime shutdown");

    luax::RuntimeConfig requestConfig;
    requestConfig.awaitRequests.maxNameBytes = 4;
    Fixture requestBounded = makeFixture(std::move(requestConfig));
    auto requestRejected = requestBounded.isolate.dispatch(requestBounded.single, seedViews);
    requireCode(requestRejected, luax::ErrorCode::resource_limit, "AwaitRequest name limit");
    require(requestBounded.isolate.call(requestBounded.plain).has_value(),
            "isolate reuse after rejected AwaitRequest");
    require(requestBounded.isolate.close().has_value(), "request-bounded isolate close");
    require(requestBounded.runtime->shutdown().has_value(), "request-bounded runtime shutdown");

    luax::RuntimeConfig timerConfig;
    timerConfig.awaitRequests.maxTimerDelayNanoseconds = 1;
    Fixture timerBounded = makeFixture(std::move(timerConfig), luax::TimerAwait{2});
    auto timerRejected = timerBounded.isolate.dispatch(timerBounded.single, seedViews);
    requireCode(timerRejected, luax::ErrorCode::resource_limit, "TimerAwait delay limit");
    require(timerBounded.isolate.close().has_value(), "timer-bounded isolate close");
    require(timerBounded.runtime->shutdown().has_value(), "timer-bounded runtime shutdown");

    std::cout << "Luax structured-continuation contract passed\n";
    return 0;
}
