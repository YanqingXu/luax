#include <luax/Runtime.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax unified-safepoint contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

} // namespace

int main() {
    static_assert(std::is_copy_constructible_v<luax::DebugInterruptHandle>);
    static_assert(std::is_nothrow_move_constructible_v<luax::DebugInterruptHandle>);
    static_assert(!std::is_constructible_v<luax::DebugInterruptHandle, void*>);
    static_assert(static_cast<std::uint8_t>(luax::SafepointKind::instruction) == 0);
    static_assert(static_cast<std::uint8_t>(luax::SafepointKind::native_work) == 1);
    static_assert(static_cast<std::uint8_t>(luax::SafepointKind::gc_assist) == 2);
    static_assert(static_cast<std::uint8_t>(luax::SafepointKind::debug_interrupt) == 3);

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

        function native_probe()
            return string.upper("unified-safepoint")
        end

        function gc_churn(count)
            local values = {}
            for i = 1, count do
                values[1] = {i, i + 1, i + 2}
            end
            return count
        end

        function debug_spin()
            debug_interrupt_gate()
            while true do end
        end

        return 1
    )lua",
                                   "=(unified-safepoint)");
    require(module && isolate->call(*module), "module compilation and initialization");

    std::atomic<bool> gateEntered = false;
    std::atomic<bool> interruptStormComplete = false;
    auto registered = isolate->registerHostFunction(
        *module, "debug_interrupt_gate",
        luax::HostFunction(
            [&](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                gateEntered.store(true, std::memory_order_release);
                while (!interruptStormComplete.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }
                return luax::HostStep::completed();
            }));
    require(registered.has_value(), "debug interrupt gate registration");

    auto finite = isolate->findFunction(*module, "finite");
    auto nativeProbe = isolate->findFunction(*module, "native_probe");
    auto gcChurn = isolate->findFunction(*module, "gc_churn");
    auto debugSpin = isolate->findFunction(*module, "debug_spin");
    require(finite && nativeProbe && gcChurn && debugSpin, "function lookup");

    std::uint64_t nativeEvents = 0;
    std::uint64_t nativeEventUnits = 0;
    luax::ExecutionOptions nativeOptions;
    nativeOptions.observerInterval = std::numeric_limits<std::uint64_t>::max();
    nativeOptions.observer =
        luax::ExecutionObserver([&](const luax::Safepoint& safepoint) -> luax::Result<luax::SafepointAction> {
            if (safepoint.kind == luax::SafepointKind::native_work) {
                require(safepoint.workUnits > 0, "native-work safepoint publishes requested units");
                ++nativeEvents;
                nativeEventUnits += safepoint.workUnits;
            }
            return luax::SafepointAction::continue_execution;
        });
    auto nativeResult = isolate->call(*nativeProbe, {}, std::move(nativeOptions));
    require(nativeResult && nativeEvents > 0 && nativeEventUnits > 0, "native work reaches the unified observer");
    auto nativeSnapshot = isolate->executionSnapshot();
    require(nativeSnapshot && nativeSnapshot->nativeWorkSafepoints == nativeEvents &&
                nativeSnapshot->consumedNativeWork == nativeEventUnits &&
                nativeSnapshot->observerNotifications == nativeEvents,
            "native work uses one authoritative safepoint counter");
    auto beforeGc = isolate->metricsSnapshot();
    require(beforeGc.has_value(), "pre-GC metrics snapshot");
    std::uint64_t gcEvents = 0;
    std::uint64_t gcEventUnits = 0;
    luax::ExecutionOptions gcOptions;
    gcOptions.observerInterval = std::numeric_limits<std::uint64_t>::max();
    gcOptions.observer =
        luax::ExecutionObserver([&](const luax::Safepoint& safepoint) -> luax::Result<luax::SafepointAction> {
            if (safepoint.kind == luax::SafepointKind::gc_assist) {
                require(safepoint.workUnits > 0, "GC-assist safepoint publishes actual work");
                ++gcEvents;
                gcEventUnits += safepoint.workUnits;
            }
            return luax::SafepointAction::continue_execution;
        });
    const luax::OwnedValue churnCount = luax::OwnedValue::integer(4096);
    const std::array churnArguments{churnCount.view()};
    auto churnResult = isolate->call(*gcChurn, churnArguments, std::move(gcOptions));
    require(churnResult && churnResult->values.size() == 1 && churnResult->values[0].integerIf() != nullptr &&
                *churnResult->values[0].integerIf() == 4096,
            "automatic GC workload");
    auto afterGc = isolate->metricsSnapshot();
    auto gcSnapshot = isolate->executionSnapshot();
    require(afterGc && gcSnapshot && afterGc->gc.totalWorkUnits > beforeGc->gc.totalWorkUnits,
            "automatic GC publishes absolute work");
    const std::uint64_t absoluteGcDelta = afterGc->gc.totalWorkUnits - beforeGc->gc.totalWorkUnits;
    require(gcEvents > 0 && gcEventUnits == absoluteGcDelta && gcSnapshot->consumedGcWork == absoluteGcDelta &&
                gcSnapshot->gcAssistSafepoints == gcEvents && gcSnapshot->observerNotifications == gcEvents &&
                gcSnapshot->reachedSafepoints > gcSnapshot->consumedInstructions,
            "ExecutionCell GC delta and unified safepoint accounting are identical: absolute=" +
                std::to_string(absoluteGcDelta) + ", event-units=" + std::to_string(gcEventUnits) +
                ", consumed=" + std::to_string(gcSnapshot->consumedGcWork) + ", events=" + std::to_string(gcEvents) +
                ", gc-safepoints=" + std::to_string(gcSnapshot->gcAssistSafepoints) +
                ", notifications=" + std::to_string(gcSnapshot->observerNotifications) +
                ", reached=" + std::to_string(gcSnapshot->reachedSafepoints) +
                ", instructions=" + std::to_string(gcSnapshot->consumedInstructions));

    auto interrupt = isolate->debugInterruptHandle();
    require(interrupt && static_cast<bool>(*interrupt), "live debug interrupt handle");
    std::uint64_t debugEvents = 0;
    luax::ExecutionOptions debugOptions;
    debugOptions.observerInterval = std::numeric_limits<std::uint64_t>::max();
    debugOptions.observer =
        luax::ExecutionObserver([&](const luax::Safepoint& safepoint) -> luax::Result<luax::SafepointAction> {
            if (safepoint.kind != luax::SafepointKind::debug_interrupt) {
                return luax::SafepointAction::continue_execution;
            }
            require(safepoint.workUnits == 0, "debug interrupt carries no fabricated work");
            ++debugEvents;
            return luax::SafepointAction::cancel_execution;
        });
    std::thread interrupter([handle = *interrupt, &gateEntered, &interruptStormComplete] {
        while (!gateEntered.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        for (std::size_t request = 0; request < 4096; ++request) {
            handle.requestInterrupt();
        }
        interruptStormComplete.store(true, std::memory_order_release);
    });
    auto interrupted = isolate->call(*debugSpin, {}, std::move(debugOptions));
    interrupter.join();
    require(!interrupted && interrupted.error().stopReason() == luax::StopReason::cancelled && debugEvents == 1,
            "interrupt storm coalesces and stops an active infinite loop through the observer");
    auto debugSnapshot = isolate->executionSnapshot();
    require(debugSnapshot && debugSnapshot->debugInterruptSafepoints == 1 &&
                debugSnapshot->nativeWorkSafepoints == 1 && debugSnapshot->observerNotifications == 2 &&
                !debugSnapshot->debugInterruptRequested,
            "debug interrupt and Host descriptor base work each have one authoritative consumed event");

    std::optional<luax::ErrorCode> wrongThreadCode;
    std::thread wrongThread([isolate = *isolate, &wrongThreadCode] {
        auto handle = isolate.debugInterruptHandle();
        if (!handle) {
            wrongThreadCode = handle.error().code();
        }
    });
    wrongThread.join();
    require(wrongThreadCode == luax::ErrorCode::wrong_thread,
            "debug interrupt handle acquisition remains owner-thread only");

    require(isolate->close().has_value(), "isolate close");
    require(!static_cast<bool>(*interrupt), "debug interrupt handle expires with the Isolate");
    std::thread lateRequester([handle = *interrupt] { handle.requestInterrupt(); });
    lateRequester.join();
    require((*runtime)->shutdown().has_value(), "runtime shutdown");

    std::cout << "Luax unified-safepoint contract passed\n";
    return 0;
}
