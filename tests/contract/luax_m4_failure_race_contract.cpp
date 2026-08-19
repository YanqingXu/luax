#include <luax/Runtime.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <thread>
#include <type_traits>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax M4 failure/race contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

} // namespace

int main() {
    static_assert(std::is_copy_constructible_v<luax::CancellationHandle>);
    static_assert(std::is_nothrow_move_constructible_v<luax::CancellationHandle>);

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile(R"lua(
        function cancellation_spin()
            cancellation_storm_gate()
            while true do end
        end

        function cancellation_retry()
            return 42
        end

        return true
    )lua",
                                   "=(m4-failure-race)");
    require(module.has_value(), "race fixture compilation");

    constexpr std::size_t workerCount = 8;
    constexpr std::size_t requestsPerWorker = 2048;
    std::atomic<bool> gateEntered = false;
    std::atomic<std::size_t> workersFinished = 0;
    auto gate = isolate->registerHostFunction(
        *module, "cancellation_storm_gate",
        luax::HostFunction(
            [&](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                gateEntered.store(true, std::memory_order_release);
                while (workersFinished.load(std::memory_order_acquire) != workerCount) {
                    std::this_thread::yield();
                }
                return luax::HostStep::completed();
            }));
    require(gate.has_value() && isolate->call(*module).has_value(), "race fixture publication");

    auto spin = isolate->findFunction(*module, "cancellation_spin");
    auto retry = isolate->findFunction(*module, "cancellation_retry");
    auto cancellation = isolate->cancellationHandle();
    require(spin && retry && cancellation && static_cast<bool>(*cancellation), "race fixture handle lookup");

    std::atomic<bool> foreignOwnerViolation = false;
    std::array<std::thread, workerCount> workers;
    for (std::size_t index = 0; index < workerCount; ++index) {
        workers[index] = std::thread([handle = *cancellation, isolateCopy = *isolate, moduleCopy = *module,
                                      functionCopy = *retry, &gateEntered, &workersFinished,
                                      &foreignOwnerViolation] {
            while (!gateEntered.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }

            const auto memory = isolateCopy.memorySnapshot();
            const auto lookup = isolateCopy.findFunction(moduleCopy, "cancellation_retry");
            const auto call = isolateCopy.call(functionCopy);
            const auto acquire = isolateCopy.cancellationHandle();
            const auto close = isolateCopy.close();
            if (memory || memory.error().code() != luax::ErrorCode::wrong_thread || lookup ||
                lookup.error().code() != luax::ErrorCode::wrong_thread || call ||
                call.error().code() != luax::ErrorCode::wrong_thread || acquire ||
                acquire.error().code() != luax::ErrorCode::wrong_thread || close ||
                close.error().code() != luax::ErrorCode::wrong_thread) {
                foreignOwnerViolation.store(true, std::memory_order_release);
            }

            for (std::size_t request = 0; request < requestsPerWorker; ++request) {
                handle.requestCancellation();
            }
            workersFinished.fetch_add(1, std::memory_order_release);
        });
    }

    luax::ExecutionOptions cancellationOptions;
    cancellationOptions.limits.finalizerBudgetPerDrain = 1;
    auto cancelled = isolate->call(*spin, {}, std::move(cancellationOptions));
    for (std::thread& worker : workers) {
        worker.join();
    }
    require(!foreignOwnerViolation.load(std::memory_order_acquire),
            "foreign threads can request cancellation but every mutable Isolate API remains owner-only");
    require(!cancelled && cancelled.error().stopReason() == luax::StopReason::cancelled,
            "multi-thread cancellation storm has one stable cancelled outcome");
    auto cancelledSnapshot = isolate->executionSnapshot();
    require(cancelledSnapshot && cancelledSnapshot->cancellationRequested &&
                cancelledSnapshot->stopReason == luax::StopReason::cancelled,
            "cancellation storm publishes one authoritative execution snapshot");

    auto retried = isolate->call(*retry);
    require(retried && retried->values.size() == 1 && retried->values.front().integerIf() != nullptr &&
                *retried->values.front().integerIf() == 42,
            "a cancelled Isolate starts a fresh execution window and remains reusable");

    std::atomic<std::size_t> closeWorkersReady = 0;
    std::atomic<bool> beginCloseRace = false;
    std::array<std::thread, workerCount> closeWorkers;
    for (std::size_t index = 0; index < workerCount; ++index) {
        closeWorkers[index] = std::thread([handle = *cancellation, &closeWorkersReady, &beginCloseRace] {
            closeWorkersReady.fetch_add(1, std::memory_order_release);
            while (!beginCloseRace.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (std::size_t request = 0; request < requestsPerWorker; ++request) {
                handle.requestCancellation();
            }
        });
    }
    while (closeWorkersReady.load(std::memory_order_acquire) != workerCount) {
        std::this_thread::yield();
    }
    beginCloseRace.store(true, std::memory_order_release);
    require(isolate->close().has_value(), "owner close wins safely against late cancellation requests");
    for (std::thread& worker : closeWorkers) {
        worker.join();
    }
    require(!static_cast<bool>(*cancellation), "cancellation handle expires after concurrent close");
    cancellation->requestCancellation();
    require((*runtime)->shutdown().has_value(), "runtime shutdown after cancellation/close race");

    std::cout << "Luax M4 failure/race contract passed\n";
    return 0;
}
