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
};

Fixture makeFixture(luax::RuntimeConfig config = {}) {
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

        return true
    )lua",
                                          "=(structured-continuation)");
    require(module.has_value(), "module compilation");
    fixture.module = *module;
    auto suspendHost = fixture.isolate.registerHostFunction(
        fixture.module, "suspend_host",
        luax::HostFunction([](luax::HostCallContext&, std::span<const luax::ValueView>)
                              -> luax::Result<luax::HostStep> {
            return luax::HostStep::suspended(luax::HostSuspend{13});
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
    return fixture;
}

} // namespace

int main() {
    static_assert(std::is_default_constructible_v<luax::ContinuationHandle>);
    static_assert(std::is_copy_constructible_v<luax::ContinuationHandle>);
    static_assert(!std::is_constructible_v<luax::ContinuationHandle, void*>);
    static_assert(std::variant_size_v<luax::ExecutionStep> == 2);

    Fixture fixture = makeFixture();
    auto unrelatedModule = fixture.isolate.compile("return true", "=(unrelated-continuation-module)");
    require(unrelatedModule.has_value(), "unrelated module compilation");
    const std::array seed{luax::OwnedValue::integer(7)};
    const std::array seedViews{seed[0].view()};
    auto first = fixture.isolate.dispatch(fixture.single, seedViews);
    luax::ExecutionSuspended suspended = takeSuspended(first, "single suspension");
    require(suspended.continuation.valid(), "continuation validity");
    require(suspended.retainedBytes == 13 && suspended.hostBoundary.retainedBytes == 13,
            "suspension retained-byte accounting");

    requireCode(fixture.isolate.dispatch(fixture.plain), luax::ErrorCode::invalid_state,
                "one active continuation per isolate");
    require(fixture.isolate.unload(*unrelatedModule).has_value(),
            "unrelated module unload while another epoch is referenced");
    requireCode(fixture.isolate.unload(fixture.module), luax::ErrorCode::invalid_state,
                "referenced module epoch unload rejected while suspended");
    requireCode(fixture.isolate.resume(luax::ContinuationHandle{}), luax::ErrorCode::stale_handle,
                "default continuation rejection");

    std::optional<luax::ErrorCode> wrongThreadCode;
    std::thread wrongThread([&] {
        auto result = fixture.isolate.resume(suspended.continuation);
        if (!result) {
            wrongThreadCode = result.error().code();
        }
    });
    wrongThread.join();
    require(wrongThreadCode == luax::ErrorCode::wrong_thread, "owner-thread resume enforcement");

    const std::array completion{luax::OwnedValue::integer(41), luax::OwnedValue::string("done")};
    const std::array completionViews{completion[0].view(), completion[1].view()};
    auto resumed = fixture.isolate.resume(suspended.continuation, completionViews);
    luax::CallResult singleResult = takeCompleted(resumed, "single completion");
    require(singleResult.values.size() == 2 && singleResult.values[0].integerIf() != nullptr &&
                *singleResult.values[0].integerIf() == 42 && singleResult.values[1].stringIf() != nullptr &&
                *singleResult.values[1].stringIf() == "done",
            "resume values replace suspended Host results");
    requireCode(fixture.isolate.resume(suspended.continuation), luax::ErrorCode::stale_handle,
                "single-use continuation handle");

    auto direct = fixture.isolate.dispatch(fixture.suspendHost);
    luax::ExecutionSuspended directSuspension = takeSuspended(direct, "direct Host suspension");
    const std::array directValues{luax::OwnedValue::integer(3), luax::OwnedValue::integer(4)};
    const std::array directViews{directValues[0].view(), directValues[1].view()};
    auto directResume = fixture.isolate.resume(directSuspension.continuation, directViews);
    luax::CallResult directResult = takeCompleted(directResume, "direct Host completion");
    require(directResult.values.size() == 2 && *directResult.values[0].integerIf() == 3 &&
                *directResult.values[1].integerIf() == 4,
            "direct Host resume results");

    auto tail = fixture.isolate.dispatch(fixture.tail);
    luax::ExecutionSuspended tailSuspension = takeSuspended(tail, "tail-call suspension");
    const std::array tailValues{luax::OwnedValue::integer(11), luax::OwnedValue::integer(12)};
    const std::array tailViews{tailValues[0].view(), tailValues[1].view()};
    auto tailResume = fixture.isolate.resume(tailSuspension.continuation, tailViews);
    luax::CallResult tailResult = takeCompleted(tailResume, "tail-call completion");
    require(tailResult.values.size() == 2 && *tailResult.values[0].integerIf() == 11 &&
                *tailResult.values[1].integerIf() == 12,
            "tail-call resume preserves open results");

    auto twice = fixture.isolate.dispatch(fixture.twice);
    luax::ExecutionSuspended twiceFirst = takeSuspended(twice, "first repeated suspension");
    const std::array firstValue{luax::OwnedValue::integer(20)};
    const std::array firstValueViews{firstValue[0].view()};
    auto resuspended = fixture.isolate.resume(twiceFirst.continuation, firstValueViews);
    luax::ExecutionSuspended twiceSecond = takeSuspended(resuspended, "second repeated suspension");
    requireCode(fixture.isolate.resume(twiceFirst.continuation), luax::ErrorCode::stale_handle,
                "previous turn handle invalidated on resuspension");
    const std::array secondValue{luax::OwnedValue::integer(22)};
    const std::array secondValueViews{secondValue[0].view()};
    auto twiceCompleted = fixture.isolate.resume(twiceSecond.continuation, secondValueViews);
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
    const std::array objectValue{luax::OwnedValue::objectHandle({{1, 1}, 1, 1, 0, 1, 1})};
    const std::array objectView{objectValue[0].view()};
    requireCode(fixture.isolate.resume(objectPending.continuation, objectView), luax::ErrorCode::unsupported_value,
                "pointer-free resume value boundary");
    require(fixture.isolate.cancel(objectPending.continuation).has_value(),
            "validation failure preserves pending continuation");

    auto otherIsolate = fixture.runtime->createIsolate();
    require(otherIsolate.has_value(), "second isolate creation");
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
    requireCode(resultBounded.isolate.resume(resultPending.continuation, completionViews),
                luax::ErrorCode::resource_limit, "suspended Host result-count limit");
    require(resultBounded.isolate.cancel(resultPending.continuation).has_value(),
            "result-limit rejection preserves pending continuation");
    require(resultBounded.isolate.close().has_value(), "result-bounded isolate close");
    require(resultBounded.runtime->shutdown().has_value(), "result-bounded runtime shutdown");

    std::cout << "Luax structured-continuation contract passed\n";
    return 0;
}
