#include <luax/Runtime.hpp>

#include <array>
#include <atomic>
#include <barrier>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <variant>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax continuation-race contract failed: " << message << '\n';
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

struct Program {
    luax::Isolate isolate;
    luax::ModuleHandle module;
    luax::FunctionHandle single;
    luax::FunctionHandle twice;
    luax::FunctionHandle plain;
};

Program publishProgram(luax::Runtime& runtime) {
    Program program;
    auto isolate = runtime.createIsolate();
    require(isolate.has_value(), "isolate creation");
    program.isolate = *isolate;
    auto module = program.isolate.compile(R"lua(
        function single()
            return suspend_host()
        end

        function twice()
            local first = suspend_host()
            local second = suspend_host()
            return first + second
        end

        function plain()
            return 42
        end

        return true
    )lua",
                                          "=(continuation-race)");
    require(module.has_value(), "module compilation");
    program.module = *module;
    auto host = program.isolate.registerHostFunction(
        program.module, "suspend_host",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::suspended(luax::HostSuspend{luax::TimerAwait{1}, 17});
            }));
    require(host.has_value(), "Host suspension registration");
    require(program.isolate.call(program.module).has_value(), "module initialization");
    const auto single = program.isolate.findFunction(program.module, "single");
    const auto twice = program.isolate.findFunction(program.module, "twice");
    const auto plain = program.isolate.findFunction(program.module, "plain");
    require(single && twice && plain, "function lookup");
    program.single = *single;
    program.twice = *twice;
    program.plain = *plain;
    return program;
}

struct Fixture {
    std::unique_ptr<luax::Runtime> runtime;
    Program program;
};

Fixture makeFixture(luax::RuntimeConfig config = {}) {
    Fixture fixture;
    auto runtime = luax::Runtime::create(std::move(config));
    require(runtime.has_value(), "runtime creation");
    fixture.runtime = std::move(*runtime);
    fixture.program = publishProgram(*fixture.runtime);
    return fixture;
}

luax::ExecutionSuspended suspend(luax::Result<luax::ExecutionStep>& step, const std::string& message) {
    require(step.has_value(), message + " result");
    const auto* pending = std::get_if<luax::ExecutionSuspended>(&*step);
    require(pending != nullptr, message + " kind");
    return *pending;
}

luax::ContinuationMetricsSnapshot metrics(const luax::Isolate& isolate, const std::string& message) {
    const auto snapshot = isolate.metricsSnapshot();
    require(snapshot.has_value(), message);
    return snapshot->continuation;
}

class TrackingMemoryResource final : public luax::MemoryResource {
public:
    [[nodiscard]] std::size_t liveBytes() const noexcept {
        return liveBytes_.load(std::memory_order_acquire);
    }

    [[nodiscard]] std::uint64_t allocations() const noexcept {
        return allocations_.load(std::memory_order_acquire);
    }

    [[nodiscard]] std::uint64_t deallocations() const noexcept {
        return deallocations_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool underflowed() const noexcept {
        return underflowed_.load(std::memory_order_acquire);
    }

private:
    [[nodiscard]] void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_.fetch_add(bytes, std::memory_order_release);
        allocations_.fetch_add(1, std::memory_order_release);
        return result;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        const std::size_t previous = liveBytes_.fetch_sub(bytes, std::memory_order_acq_rel);
        if (bytes > previous) {
            underflowed_.store(true, std::memory_order_release);
        }
        deallocations_.fetch_add(1, std::memory_order_release);
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    std::atomic<std::size_t> liveBytes_ = 0;
    std::atomic<std::uint64_t> allocations_ = 0;
    std::atomic<std::uint64_t> deallocations_ = 0;
    std::atomic<bool> underflowed_ = false;
};

} // namespace

int main() {
    constexpr std::size_t generationRounds = 512;
    {
        Fixture fixture = makeFixture();
        const std::array firstValue{luax::TransferValue::integer(20)};
        const std::array secondValue{luax::TransferValue::integer(22)};
        for (std::size_t round = 0; round < generationRounds; ++round) {
            auto firstStep = fixture.program.isolate.dispatch(fixture.program.twice);
            const luax::ExecutionSuspended first = suspend(firstStep, "generation first suspension");
            auto secondStep = fixture.program.isolate.resume(first.continuation, firstValue);
            const luax::ExecutionSuspended second = suspend(secondStep, "generation second suspension");

            requireCode(fixture.program.isolate.resume(first.continuation), luax::ErrorCode::stale_handle,
                        "stale generation resume pressure");
            requireCode(fixture.program.isolate.cancel(first.continuation), luax::ErrorCode::stale_handle,
                        "stale generation cancel pressure");

            auto completed = fixture.program.isolate.resume(second.continuation, secondValue);
            require(completed && std::holds_alternative<luax::ExecutionCompleted>(*completed),
                    "generation completion");
            const auto& result = std::get<luax::ExecutionCompleted>(*completed).result;
            require(result.values.size() == 1 && result.values[0].integerIf() != nullptr &&
                        *result.values[0].integerIf() == 42,
                    "generation completion value");
            requireCode(fixture.program.isolate.resume(second.continuation), luax::ErrorCode::stale_handle,
                        "duplicate resume pressure");
            requireCode(fixture.program.isolate.cancel(second.continuation), luax::ErrorCode::stale_handle,
                        "late cancel pressure");
        }
        const auto terminal = metrics(fixture.program.isolate, "generation pressure metrics");
        require(terminal.activeContinuations == 0 && terminal.pendingTurns == 0 &&
                    terminal.suspendedTurns == generationRounds * 2 &&
                    terminal.terminalWins == generationRounds * 2 &&
                    terminal.completedWins == generationRounds * 2 &&
                    terminal.terminalLosses == generationRounds * 4 &&
                    terminal.continuationReleases == generationRounds && terminal.retainedBytes == 0,
                "stale/duplicate generations preserve one winner and one frame release per invocation");
        require(fixture.program.isolate.close().has_value() && fixture.runtime->shutdown().has_value(),
                "generation pressure shutdown");
    }

    constexpr std::size_t cancellationWorkers = 8;
    constexpr std::size_t cancellationRounds = 64;
    constexpr std::size_t cancellationRequestsPerWorker = 512;
    {
        Fixture fixture = makeFixture();
        auto cancellationResult = fixture.program.isolate.cancellationHandle();
        require(cancellationResult.has_value(), "continuation cancellation handle");
        const luax::CancellationHandle cancellation = *cancellationResult;
        luax::ContinuationHandle current;
        std::mutex currentMutex;
        std::atomic<std::size_t> armed = 0;
        std::atomic<bool> foreignOwnerViolation = false;
        std::barrier start(static_cast<std::ptrdiff_t>(cancellationWorkers + 1));
        std::barrier finish(static_cast<std::ptrdiff_t>(cancellationWorkers + 1));
        std::array<std::thread, cancellationWorkers> workers;
        for (std::size_t worker = 0; worker < cancellationWorkers; ++worker) {
            workers[worker] = std::thread([&, isolate = fixture.program.isolate, cancellation] {
                for (std::size_t round = 0; round < cancellationRounds; ++round) {
                    start.arrive_and_wait();
                    const std::array queuedCompletion{luax::TransferValue::integer(static_cast<std::int64_t>(round))};
                    cancellation.requestCancellation();
                    armed.fetch_add(1, std::memory_order_release);
                    luax::ContinuationHandle roundContinuation;
                    {
                        const std::scoped_lock lock(currentMutex);
                        roundContinuation = current;
                    }
                    const auto foreignResume = isolate.resume(roundContinuation, queuedCompletion);
                    const auto foreignCancel = isolate.cancel(roundContinuation);
                    const auto foreignClose = isolate.close();
                    if (foreignResume || foreignResume.error().code() != luax::ErrorCode::wrong_thread ||
                        foreignCancel || foreignCancel.error().code() != luax::ErrorCode::wrong_thread ||
                        foreignClose || foreignClose.error().code() != luax::ErrorCode::wrong_thread) {
                        foreignOwnerViolation.store(true, std::memory_order_release);
                    }
                    for (std::size_t request = 1; request < cancellationRequestsPerWorker; ++request) {
                        cancellation.requestCancellation();
                    }
                    finish.arrive_and_wait();
                }
            });
        }

        for (std::size_t round = 0; round < cancellationRounds; ++round) {
            auto step = fixture.program.isolate.dispatch(fixture.program.single);
            const luax::ExecutionSuspended pending = suspend(step, "cancellation storm suspension");
            {
                const std::scoped_lock lock(currentMutex);
                current = pending.continuation;
            }
            armed.store(0, std::memory_order_release);
            start.arrive_and_wait();
            while (armed.load(std::memory_order_acquire) != cancellationWorkers) {
                std::this_thread::yield();
            }
            const std::array queuedCompletion{luax::TransferValue::integer(7)};
            auto cancelled = fixture.program.isolate.resume(current, queuedCompletion);
            require(!cancelled && cancelled.error().stopReason() == luax::StopReason::cancelled,
                    "cancellation storm owner outcome");
            finish.arrive_and_wait();
            requireCode(fixture.program.isolate.resume(current), luax::ErrorCode::stale_handle,
                        "cancellation storm late completion");
            requireCode(fixture.program.isolate.cancel(current), luax::ErrorCode::stale_handle,
                        "cancellation storm duplicate cancel");
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
        require(!foreignOwnerViolation.load(std::memory_order_acquire),
                "foreign completion threads remain producer-only under pressure");
        const auto terminal = metrics(fixture.program.isolate, "cancellation storm metrics");
        require(terminal.activeContinuations == 0 && terminal.pendingTurns == 0 &&
                    terminal.suspendedTurns == cancellationRounds && terminal.terminalWins == cancellationRounds &&
                    terminal.cancelledWins == cancellationRounds && terminal.completedWins == 0 &&
                    terminal.terminalLosses == cancellationRounds * 2 &&
                    terminal.continuationReleases == cancellationRounds && terminal.retainedBytes == 0,
                "cancellation storm has one cancelled winner and release per pending continuation");
        const auto reusable = fixture.program.isolate.call(fixture.program.plain);
        require(reusable && reusable->values.size() == 1 && reusable->values[0].integerIf() != nullptr &&
                    *reusable->values[0].integerIf() == 42,
                "owner remains reusable after repeated continuation cancellation storms");
        require(fixture.program.isolate.close().has_value() && fixture.runtime->shutdown().has_value(),
                "cancellation pressure shutdown");
    }

    constexpr std::size_t closeWorkers = 4;
    constexpr std::size_t closeRounds = 64;
    constexpr std::size_t lateCancellationRequests = 256;
    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        luax::RuntimeConfig config;
        config.memoryResource = upstream;
        auto runtimeResult = luax::Runtime::create(std::move(config));
        require(runtimeResult.has_value(), "close-race runtime creation");
        std::unique_ptr<luax::Runtime> runtime = std::move(*runtimeResult);
        const std::size_t runtimeBaseline = upstream->liveBytes();

        luax::Isolate sharedIsolate;
        luax::ContinuationHandle sharedContinuation;
        luax::CancellationHandle sharedCancellation;
        std::atomic<std::size_t> closeArmed = 0;
        std::atomic<bool> closePublished = false;
        std::atomic<bool> closeOwnerViolation = false;
        std::barrier start(static_cast<std::ptrdiff_t>(closeWorkers + 1));
        std::barrier finish(static_cast<std::ptrdiff_t>(closeWorkers + 1));
        std::array<std::thread, closeWorkers> workers;
        for (std::size_t worker = 0; worker < closeWorkers; ++worker) {
            workers[worker] = std::thread([&] {
                for (std::size_t round = 0; round < closeRounds; ++round) {
                    start.arrive_and_wait();
                    {
                        const luax::Isolate isolate = sharedIsolate;
                        const luax::ContinuationHandle continuation = sharedContinuation;
                        const luax::CancellationHandle cancellation = sharedCancellation;
                        cancellation.requestCancellation();
                        closeArmed.fetch_add(1, std::memory_order_release);
                        while (!closePublished.load(std::memory_order_acquire)) {
                            cancellation.requestCancellation();
                            std::this_thread::yield();
                        }
                        for (std::size_t request = 0; request < lateCancellationRequests; ++request) {
                            cancellation.requestCancellation();
                        }
                        const auto foreignResume = isolate.resume(continuation);
                        const auto foreignCancel = isolate.cancel(continuation);
                        const auto foreignClose = isolate.close();
                        if (foreignResume || foreignResume.error().code() != luax::ErrorCode::wrong_thread ||
                            foreignCancel || foreignCancel.error().code() != luax::ErrorCode::wrong_thread ||
                            foreignClose || foreignClose.error().code() != luax::ErrorCode::wrong_thread) {
                            closeOwnerViolation.store(true, std::memory_order_release);
                        }
                    }
                    finish.arrive_and_wait();
                }
            });
        }

        luax::ContinuationHandle previousContinuation;
        bool hasPreviousContinuation = false;
        for (std::size_t round = 0; round < closeRounds; ++round) {
            Program program = publishProgram(*runtime);
            if (hasPreviousContinuation) {
                requireCode(program.isolate.resume(previousContinuation), luax::ErrorCode::stale_handle,
                            "new Isolate generation rejects prior continuation");
                requireCode(program.isolate.cancel(previousContinuation), luax::ErrorCode::stale_handle,
                            "new Isolate generation rejects prior cancellation");
            }
            auto cancellation = program.isolate.cancellationHandle();
            require(cancellation.has_value(), "close-race cancellation handle");
            sharedCancellation = std::move(*cancellation);
            auto step = program.isolate.dispatch(program.single);
            const luax::ExecutionSuspended pending = suspend(step, "close-race suspension");
            require(metrics(program.isolate, "close-race pending metrics").activeContinuations == 1,
                    "close race starts with one pending continuation");
            sharedIsolate = program.isolate;
            sharedContinuation = pending.continuation;
            closeArmed.store(0, std::memory_order_release);
            closePublished.store(false, std::memory_order_release);
            start.arrive_and_wait();
            while (closeArmed.load(std::memory_order_acquire) != closeWorkers) {
                std::this_thread::yield();
            }
            require(program.isolate.close().has_value(), "owner close wins with a pending continuation");
            closePublished.store(true, std::memory_order_release);
            finish.arrive_and_wait();
            require(!static_cast<bool>(sharedCancellation), "cancellation signal expires after pending close");
            sharedCancellation = luax::CancellationHandle{};

            requireCode(program.isolate.resume(pending.continuation), luax::ErrorCode::stale_handle,
                        "late completion after close is stale");
            requireCode(program.isolate.cancel(pending.continuation), luax::ErrorCode::stale_handle,
                        "late cancellation after close is stale");
            requireCode(program.isolate.close(), luax::ErrorCode::stale_handle,
                        "duplicate close remains stale");
            require(upstream->liveBytes() == runtimeBaseline && !upstream->underflowed(),
                    "close-with-pending returns all Isolate storage to the upstream baseline");
            previousContinuation = pending.continuation;
            hasPreviousContinuation = true;
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
        require(!closeOwnerViolation.load(std::memory_order_acquire),
                "close race rejects every foreign Runtime entry");
        sharedCancellation = luax::CancellationHandle{};
        sharedIsolate = luax::Isolate{};
        require(runtime->shutdown().has_value(), "close-race runtime shutdown");
        runtime.reset();
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations() &&
                    !upstream->underflowed(),
                "close-with-pending stress releases all upstream storage exactly once");
    }

    std::cout << "Luax continuation-race contract passed\n";
    return 0;
}
