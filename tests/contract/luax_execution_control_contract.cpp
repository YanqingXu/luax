#include <luax/Runtime.hpp>

#include <atomic>
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax execution-control contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

luax::ExecutionOptions instructionLimit(std::uint64_t budget) {
    luax::ExecutionOptions options;
    options.limits.instructionBudget = budget;
    return options;
}

} // namespace

int main() {
    using namespace std::chrono_literals;

    static_assert(!std::is_copy_constructible_v<luax::ExecutionObserver>);
    static_assert(std::is_nothrow_move_constructible_v<luax::ExecutionObserver>);
    static_assert(std::is_copy_constructible_v<luax::CancellationHandle>);
    static_assert(std::is_nothrow_move_constructible_v<luax::CancellationHandle>);
    static_assert(std::is_same_v<luax::ExecutionObserver::Callback,
                                 std::move_only_function<luax::Result<luax::SafepointAction>(const luax::Safepoint&)>>);
    static_assert(!std::is_constructible_v<luax::ExecutionObserver, void*>);

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile(R"lua(
        function finite(n)
            local total = 0
            for i = 1, n do total = total + i end
            return total
        end
        function spin() while true do end end
        function native_work() return string.upper("abcdefghijklmnopqrstuvwxyz") end
        return 42
    )lua",
                                   "=(execution-control)");
    require(module.has_value(), "module compilation");
    require(isolate->call(*module).has_value(), "module initialization");

    auto finite = isolate->findFunction(*module, "finite");
    auto spin = isolate->findFunction(*module, "spin");
    auto nativeWork = isolate->findFunction(*module, "native_work");
    require(finite && spin && nativeWork, "function lookup");

    const auto finiteArgument = luax::OwnedValue::integer(10);
    const std::array finiteArguments{finiteArgument.view()};
    auto finiteResult = isolate->call(*finite, finiteArguments, instructionLimit(10'000));
    require(finiteResult && finiteResult->values.size() == 1 && finiteResult->values[0].integerIf() != nullptr &&
                *finiteResult->values[0].integerIf() == 55,
            "bounded finite execution");
    auto finiteSnapshot = isolate->executionSnapshot();
    require(finiteSnapshot && finiteSnapshot->consumedInstructions > 0 &&
                finiteSnapshot->consumedInstructions <= finiteSnapshot->initialInstructionBudget &&
                finiteSnapshot->stopReason == luax::StopReason::none,
            "successful execution snapshot");

    auto instructionFailure = isolate->call(*spin, {}, instructionLimit(64));
    require(!instructionFailure && instructionFailure.error().code() == luax::ErrorCode::resource_limit &&
                instructionFailure.error().stopReason() == luax::StopReason::instruction_limit &&
                instructionFailure.error().budget() && instructionFailure.error().budget()->limit == 64 &&
                instructionFailure.error().budget()->consumed == 64,
            "instruction budget classification and snapshot");

    luax::ExecutionOptions nativeOptions;
    nativeOptions.limits.nativeWorkBudget = 1;
    auto nativeFailure = isolate->call(*nativeWork, {}, std::move(nativeOptions));
    require(!nativeFailure && nativeFailure.error().code() == luax::ErrorCode::resource_limit &&
                nativeFailure.error().stopReason() == luax::StopReason::native_work_limit &&
                nativeFailure.error().budget() && nativeFailure.error().budget()->limit == 1,
            "native-work budget classification");

    luax::ExecutionOptions expiredDeadline;
    expiredDeadline.limits.deadline = std::chrono::steady_clock::now() - 1ms;
    auto deadlineFailure = isolate->call(*finite, finiteArguments, std::move(expiredDeadline));
    require(!deadlineFailure && deadlineFailure.error().code() == luax::ErrorCode::resource_limit &&
                deadlineFailure.error().stopReason() == luax::StopReason::deadline,
            "monotonic deadline classification");

    std::uint64_t observerCalls = 0;
    std::uint64_t previousInstructions = 0;
    luax::ExecutionOptions observed;
    observed.observerInterval = 7;
    observed.observer =
        luax::ExecutionObserver([&](const luax::Safepoint& safepoint) -> luax::Result<luax::SafepointAction> {
            require(safepoint.kind == luax::SafepointKind::instruction, "typed instruction safepoint kind");
            require(safepoint.execution.consumedInstructions > previousInstructions,
                    "observer snapshots are monotonic");
            previousInstructions = safepoint.execution.consumedInstructions;
            ++observerCalls;
            return observerCalls == 3 ? luax::SafepointAction::cancel_execution
                                      : luax::SafepointAction::continue_execution;
        });
    auto observedCancellation = isolate->call(*spin, {}, std::move(observed));
    require(!observedCancellation && observedCancellation.error().stopReason() == luax::StopReason::cancelled &&
                observerCalls == 3 && previousInstructions == 21,
            "typed observer cancellation at a bounded interval");

    std::optional<luax::Error> reentryError;
    luax::ExecutionOptions reentrant;
    reentrant.observerInterval = 1;
    reentrant.observer = luax::ExecutionObserver([&](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
        auto nested = isolate->executionSnapshot();
        require(!nested, "observer reentry is rejected");
        reentryError = nested.error();
        return luax::SafepointAction::cancel_execution;
    });
    auto reentryCancellation = isolate->call(*spin, {}, std::move(reentrant));
    require(!reentryCancellation && reentryCancellation.error().stopReason() == luax::StopReason::cancelled &&
                reentryError && reentryError->code() == luax::ErrorCode::invalid_state,
            "observer callback non-reentrancy");

    luax::ExecutionOptions rejected;
    rejected.observerInterval = 1;
    rejected.observer = luax::ExecutionObserver([](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
        return std::unexpected(
            luax::Error(luax::ErrorCode::division_by_zero, luax::ErrorPhase::execution, "injected observer rejection"));
    });
    auto observerFailure = isolate->call(*spin, {}, std::move(rejected));
    require(!observerFailure && observerFailure.error().code() == luax::ErrorCode::division_by_zero &&
                observerFailure.error().message() == "injected observer rejection",
            "observer structured error propagation");

    luax::ExecutionOptions throwing;
    throwing.observerInterval = 1;
    throwing.observer = luax::ExecutionObserver([](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
        throw std::runtime_error("injected observer exception");
    });
    auto observerException = isolate->call(*spin, {}, std::move(throwing));
    require(!observerException && observerException.error().code() == luax::ErrorCode::internal_error &&
                observerException.error().stopReason() == luax::StopReason::runtime_fault,
            "observer exception mapping");

    luax::ExecutionOptions invalidObserver;
    invalidObserver.observerInterval = 0;
    invalidObserver.observer =
        luax::ExecutionObserver([](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
            return luax::SafepointAction::continue_execution;
        });
    auto invalidInterval = isolate->call(*finite, finiteArguments, std::move(invalidObserver));
    require(!invalidInterval && invalidInterval.error().code() == luax::ErrorCode::invalid_argument &&
                invalidInterval.error().phase() == luax::ErrorPhase::configuration,
            "zero observer interval rejection");

    auto cancellation = isolate->cancellationHandle();
    require(cancellation && static_cast<bool>(*cancellation), "live cancellation handle");
    std::atomic<bool> entered = false;
    luax::ExecutionOptions cancellable;
    cancellable.observerInterval = 1;
    cancellable.observer = luax::ExecutionObserver([&](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
        entered.store(true, std::memory_order_release);
        return luax::SafepointAction::continue_execution;
    });
    std::thread canceller([handle = *cancellation, &entered] {
        while (!entered.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        handle.requestCancellation();
    });
    auto externalCancellation = isolate->call(*spin, {}, std::move(cancellable));
    canceller.join();
    require(!externalCancellation && externalCancellation.error().stopReason() == luax::StopReason::cancelled,
            "cross-thread cancellation");
    auto cancelledSnapshot = isolate->executionSnapshot();
    require(cancelledSnapshot && cancelledSnapshot->cancellationRequested &&
                cancelledSnapshot->stopReason == luax::StopReason::cancelled,
            "cancelled execution snapshot");

    std::optional<luax::ErrorCode> wrongThreadCode;
    std::thread wrongThread([isolate = *isolate, &wrongThreadCode] {
        auto result = isolate.executionSnapshot();
        if (!result) {
            wrongThreadCode = result.error().code();
        }
    });
    wrongThread.join();
    require(wrongThreadCode == luax::ErrorCode::wrong_thread, "owner-thread observer API enforcement");

    require(isolate->close().has_value(), "isolate close");
    require(!static_cast<bool>(*cancellation), "cancellation handle expires with the isolate");
    std::thread lateRequester([handle = *cancellation] { handle.requestCancellation(); });
    lateRequester.join();
    require((*runtime)->shutdown().has_value(), "runtime shutdown");

    std::cout << "Luax execution-control contract passed\n";
    return 0;
}
