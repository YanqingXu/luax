#include <luax/Runtime.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <span>
#include <string>
#include <thread>
#include <type_traits>
#include <variant>

namespace {

using namespace std::chrono_literals;

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax continuation-terminal contract failed: " << message << '\n';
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

struct Fixture {
    std::unique_ptr<luax::Runtime> runtime;
    luax::Isolate isolate;
    luax::ModuleHandle module;
    luax::FunctionHandle single;
    luax::FunctionHandle twice;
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
        function single()
            return suspend_host()
        end

        function twice()
            local first = suspend_host()
            local second = suspend_host()
            return first + second
        end

        return true
    )lua",
                                          "=(continuation-terminal)");
    require(module.has_value(), "module compilation");
    fixture.module = *module;
    auto host = fixture.isolate.registerHostFunction(
        fixture.module, "suspend_host",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::suspended(luax::HostSuspend{luax::TimerAwait{1}, 17});
            }));
    require(host.has_value(), "Host suspension registration");
    require(fixture.isolate.call(fixture.module).has_value(), "module initialization");
    auto single = fixture.isolate.findFunction(fixture.module, "single");
    auto twice = fixture.isolate.findFunction(fixture.module, "twice");
    require(single.has_value() && twice.has_value(), "function lookup");
    fixture.single = *single;
    fixture.twice = *twice;
    return fixture;
}

luax::ExecutionSuspended suspend(luax::Result<luax::ExecutionStep>& step, const std::string& message) {
    require(step.has_value(), message + " result");
    auto* pending = std::get_if<luax::ExecutionSuspended>(&*step);
    require(pending != nullptr, message + " kind");
    return *pending;
}

luax::ContinuationMetricsSnapshot metrics(const luax::Isolate& isolate, const std::string& message) {
    auto snapshot = isolate.metricsSnapshot();
    require(snapshot.has_value(), message);
    return snapshot->continuation;
}

class TrackingMemoryResource final : public luax::MemoryResource {
public:
    [[nodiscard]] std::size_t liveBytes() const noexcept {
        return liveBytes_;
    }
    [[nodiscard]] std::uint64_t allocations() const noexcept {
        return allocations_;
    }
    [[nodiscard]] std::uint64_t deallocations() const noexcept {
        return deallocations_;
    }

private:
    [[nodiscard]] void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_ += bytes;
        ++allocations_;
        return result;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        require(bytes <= liveBytes_, "upstream deallocation underflow");
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        liveBytes_ -= bytes;
        ++deallocations_;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    std::size_t liveBytes_ = 0;
    std::uint64_t allocations_ = 0;
    std::uint64_t deallocations_ = 0;
};

} // namespace

int main() {
    static_assert(std::is_trivially_copyable_v<luax::ContinuationMetricsSnapshot>);
    static_assert(luax::continuationTerminalKindName(luax::ContinuationTerminalKind::generation_retired) ==
                  "generation_retired");

    {
        Fixture fixture = makeFixture();
        auto step = fixture.isolate.dispatch(fixture.single);
        const luax::ExecutionSuspended pending = suspend(step, "completion suspension");
        const auto suspended = metrics(fixture.isolate, "suspended metrics");
        require(suspended.activeContinuations == 1 && suspended.pendingTurns == 1 &&
                    suspended.retainedBytes == pending.retainedBytes && suspended.suspendedTurns == 1 &&
                    suspended.terminalWins == 0 && suspended.continuationReleases == 0,
                "pending continuation metrics");

        requireCode(fixture.isolate.cancel(pending.continuation,
                                           luax::Error(luax::ErrorCode::invalid_state, luax::ErrorPhase::execution, {},
                                                       luax::StopReason::completed)),
                    luax::ErrorCode::invalid_argument, "non-terminal cancellation reason rejection");
        const std::array invalid{luax::TransferValue::taggedScalar(luax::TypeTag{0xffff'fff0U, 1}, 1)};
        requireCode(fixture.isolate.resume(pending.continuation, invalid), luax::ErrorCode::invalid_argument,
                    "completion validation rejection");
        require(metrics(fixture.isolate, "validation metrics").terminalWins == 0,
                "validation failure is not a terminal candidate");

        const std::array completion{luax::TransferValue::integer(7)};
        auto completed = fixture.isolate.resume(pending.continuation, completion);
        require(completed.has_value() && std::holds_alternative<luax::ExecutionCompleted>(*completed),
                "completion wins terminal arbitration");
        auto terminal = metrics(fixture.isolate, "completion metrics");
        require(terminal.activeContinuations == 0 && terminal.pendingTurns == 0 && terminal.terminalWins == 1 &&
                    terminal.completedWins == 1 && terminal.continuationReleases == 1 &&
                    terminal.lastWinner == luax::ContinuationTerminalKind::completed,
                "completion winner and exactly-once release metrics");
        requireCode(fixture.isolate.resume(pending.continuation), luax::ErrorCode::stale_handle,
                    "duplicate completion loses");
        requireCode(fixture.isolate.cancel(pending.continuation), luax::ErrorCode::stale_handle,
                    "late cancellation loses");
        terminal = metrics(fixture.isolate, "loser metrics");
        require(terminal.terminalLosses == 2 && terminal.continuationReleases == 1,
                "losers cannot release the frame twice");
        require(fixture.isolate.close().has_value() && fixture.runtime->shutdown().has_value(),
                "completion fixture shutdown");
    }

    {
        Fixture fixture = makeFixture();
        auto step = fixture.isolate.dispatch(fixture.twice);
        const luax::ExecutionSuspended first = suspend(step, "first turn");
        const std::array firstValue{luax::TransferValue::integer(20)};
        auto resuspended = fixture.isolate.resume(first.continuation, firstValue);
        const luax::ExecutionSuspended second = suspend(resuspended, "second turn");
        auto turn = metrics(fixture.isolate, "resuspension metrics");
        require(turn.activeContinuations == 1 && turn.pendingTurns == 1 && turn.suspendedTurns == 2 &&
                    turn.terminalWins == 1 && turn.completedWins == 1 && turn.continuationReleases == 0,
                "resuspension starts a fresh pending generation without releasing the frame");
        requireCode(fixture.isolate.resume(first.continuation), luax::ErrorCode::stale_handle,
                    "old-generation completion loses");
        requireCode(fixture.isolate.unload(fixture.module), luax::ErrorCode::invalid_state,
                    "referenced generation cannot unload before retirement wins");
        require(fixture.isolate
                    .cancel(second.continuation,
                            luax::Error(luax::ErrorCode::stale_handle, luax::ErrorPhase::lifecycle,
                                        "module generation retired", luax::StopReason::generation_retired))
                    .has_value(),
                "generation retirement wins");
        turn = metrics(fixture.isolate, "generation retirement metrics");
        require(turn.terminalWins == 2 && turn.generationRetiredWins == 1 && turn.continuationReleases == 1 &&
                    turn.terminalLosses == 1 && turn.lastWinner == luax::ContinuationTerminalKind::generation_retired,
                "old-generation retirement winner metrics");
        requireCode(fixture.isolate.resume(second.continuation), luax::ErrorCode::stale_handle,
                    "late reply after generation retirement loses");
        require(fixture.isolate.unload(fixture.module).has_value(),
                "retired generation unloads after terminal release");
        require(fixture.isolate.close().has_value() && fixture.runtime->shutdown().has_value(),
                "generation fixture shutdown");
    }

    {
        Fixture fixture = makeFixture();
        auto step = fixture.isolate.dispatch(fixture.single);
        const luax::ExecutionSuspended pending = suspend(step, "owner cancellation suspension");
        require(fixture.isolate.cancel(pending.continuation).has_value(), "owner cancellation wins");
        auto terminal = metrics(fixture.isolate, "owner cancellation metrics");
        require(terminal.cancelledWins == 1 && terminal.terminalWins == 1 && terminal.continuationReleases == 1 &&
                    terminal.lastWinner == luax::ContinuationTerminalKind::cancelled,
                "owner cancellation winner metrics");
        requireCode(fixture.isolate.resume(pending.continuation), luax::ErrorCode::stale_handle,
                    "late completion after owner cancellation loses");
        terminal = metrics(fixture.isolate, "owner cancellation loser metrics");
        require(terminal.terminalLosses == 1 && terminal.continuationReleases == 1,
                "owner cancellation loser cannot release twice");
        require(fixture.isolate.close().has_value() && fixture.runtime->shutdown().has_value(),
                "owner cancellation fixture shutdown");
    }

    {
        Fixture fixture = makeFixture();
        auto cancellation = fixture.isolate.cancellationHandle();
        require(cancellation.has_value(), "foreign cancellation handle");
        auto step = fixture.isolate.dispatch(fixture.single);
        const luax::ExecutionSuspended pending = suspend(step, "foreign cancellation suspension");
        std::thread foreign([handle = *cancellation] { handle.requestCancellation(); });
        foreign.join();
        const std::array invalid{luax::TransferValue::taggedScalar(luax::TypeTag{0xffff'fff0U, 1}, 1)};
        auto cancelled = fixture.isolate.resume(pending.continuation, invalid);
        requireCode(cancelled, luax::ErrorCode::resource_limit,
                    "foreign cancellation beats completion materialization");
        require(cancelled.error().stopReason() == luax::StopReason::cancelled, "foreign cancellation stop reason");
        const auto terminal = metrics(fixture.isolate, "foreign cancellation metrics");
        require(terminal.cancelledWins == 1 && terminal.completedWins == 0 && terminal.continuationReleases == 1,
                "foreign signal is serialized to one owner-turn winner");
        require(fixture.isolate.close().has_value() && fixture.runtime->shutdown().has_value(),
                "foreign cancellation fixture shutdown");
    }

    {
        Fixture fixture = makeFixture();
        luax::ExecutionOptions options;
        options.limits.deadline = std::chrono::steady_clock::now() + 10ms;
        auto step = fixture.isolate.dispatch(fixture.single, {}, std::move(options));
        const luax::ExecutionSuspended pending = suspend(step, "timeout suspension");
        std::this_thread::sleep_for(30ms);
        auto timedOut = fixture.isolate.resume(pending.continuation);
        requireCode(timedOut, luax::ErrorCode::resource_limit, "timeout wins");
        require(timedOut.error().stopReason() == luax::StopReason::deadline, "timeout stop reason");
        const auto terminal = metrics(fixture.isolate, "timeout metrics");
        require(terminal.timedOutWins == 1 && terminal.completedWins == 0 && terminal.continuationReleases == 1,
                "timeout winner metrics");
        require(fixture.isolate.close().has_value() && fixture.runtime->shutdown().has_value(),
                "timeout fixture shutdown");
    }

    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        luax::RuntimeConfig config;
        config.memoryResource = upstream;
        Fixture fixture = makeFixture(std::move(config));
        auto step = fixture.isolate.dispatch(fixture.single);
        const luax::ExecutionSuspended pending = suspend(step, "shutdown suspension");
        require(fixture.runtime->shutdown().has_value(), "shutdown wins with a pending continuation");
        requireCode(fixture.isolate.resume(pending.continuation), luax::ErrorCode::stale_handle,
                    "late completion after shutdown loses closed-runtime validation");
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                "shutdown releases the continuation frame and all isolate storage exactly once");
    }

    std::cout << "Luax continuation-terminal contract passed\n";
    return 0;
}
