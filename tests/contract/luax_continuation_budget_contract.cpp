#include <luax/Runtime.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <variant>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax continuation-budget contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

luax::FunctionHandle find(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), std::string(name) + " lookup");
    return *function;
}

luax::ExecutionSuspended suspend(luax::Result<luax::ExecutionStep>& step, const std::string& message) {
    require(step.has_value(), message + " result");
    const auto* suspended = std::get_if<luax::ExecutionSuspended>(&*step);
    require(suspended != nullptr, message + " kind");
    return *suspended;
}

struct Fixture {
    std::unique_ptr<luax::Runtime> runtime;
    luax::Isolate isolate;
    luax::ModuleHandle module;
    luax::FunctionHandle instructionBudget;
    luax::FunctionHandle nativeBudget;
    luax::FunctionHandle twice;
    luax::FunctionHandle heapBudget;
};

constexpr std::uint64_t hostRetainedBytes = 13;

Fixture makeFixture(luax::RuntimeConfig config = {}) {
    Fixture fixture;
    auto runtime = luax::Runtime::create(std::move(config));
    require(runtime.has_value(), "runtime creation");
    fixture.runtime = std::move(*runtime);
    auto isolate = fixture.runtime->createIsolate();
    require(isolate.has_value(), "isolate creation");
    fixture.isolate = *isolate;

    auto module = fixture.isolate.compile(R"lua(
        function instruction_budget()
            local total = 0
            for i = 1, 24 do total = total + i end
            suspend_host()
            for i = 1, 240 do total = total + i end
            return total
        end

        function native_budget()
            suspend_work()
            return finish_work()
        end

        function twice()
            suspend_host()
            suspend_host()
            return 7
        end

        function heap_budget()
            local first = string.rep('a', 24576)
            suspend_host()
            local second = string.rep('b', 24576)
            return #first + #second
        end

        return true
    )lua",
                                          "=(continuation-budget)");
    require(module.has_value(), "module compilation");
    fixture.module = *module;

    const luax::AwaitRequest request = luax::TimerAwait{1};
    auto suspendHost = fixture.isolate.registerHostFunction(
        fixture.module, "suspend_host",
        luax::HostFunction([request](luax::HostCallContext&, std::span<const luax::ValueView>)
                               -> luax::Result<luax::HostStep> {
            return luax::HostStep::suspended(luax::HostSuspend{request, hostRetainedBytes});
        }));
    require(suspendHost.has_value(), "suspend_host registration");

    auto suspendWork = fixture.isolate.registerHostFunction(
        fixture.module, "suspend_work",
        luax::HostFunction([request](luax::HostCallContext& context, std::span<const luax::ValueView>)
                               -> luax::Result<luax::HostStep> {
            if (auto status = context.consumeNativeWork(2); !status) {
                return std::unexpected(std::move(status).error());
            }
            return luax::HostStep::suspended(luax::HostSuspend{request, hostRetainedBytes});
        }));
    require(suspendWork.has_value(), "suspend_work registration");

    auto finishWork = fixture.isolate.registerHostFunction(
        fixture.module, "finish_work",
        luax::HostFunction([](luax::HostCallContext& context, std::span<const luax::ValueView>)
                               -> luax::Result<luax::HostStep> {
            if (auto status = context.consumeNativeWork(2); !status) {
                return std::unexpected(std::move(status).error());
            }
            return luax::HostStep::completed({luax::OwnedValue::integer(7)});
        }));
    require(finishWork.has_value(), "finish_work registration");

    require(fixture.isolate.call(fixture.module).has_value(), "module initialization");
    fixture.instructionBudget = find(fixture.isolate, fixture.module, "instruction_budget");
    fixture.nativeBudget = find(fixture.isolate, fixture.module, "native_budget");
    fixture.twice = find(fixture.isolate, fixture.module, "twice");
    fixture.heapBudget = find(fixture.isolate, fixture.module, "heap_budget");
    return fixture;
}

void close(Fixture& fixture) {
    require(fixture.isolate.close().has_value(), "isolate close");
    require(fixture.runtime->shutdown().has_value(), "runtime shutdown");
}

} // namespace

int main() {
    static_assert(std::is_trivially_copyable_v<luax::ExecutionSnapshot>);
    static_assert(std::is_trivially_copyable_v<luax::HostBoundarySnapshot>);
    static_assert(std::is_trivially_copyable_v<luax::MemoryLedgerSnapshot>);

    const auto requestStats = luax::validateAwaitRequest(luax::TimerAwait{1});
    const auto integerStats = luax::validateTransferValue(luax::TransferValue::integer(1));
    require(requestStats.has_value() && integerStats.has_value(), "public logical budget calibration");
    const std::uint64_t retainedPerAwait = hostRetainedBytes + requestStats->logicalBytes;
    const std::uint64_t integerBytes = integerStats->logicalBytes;

    {
        Fixture fixture = makeFixture();
        auto probeStep = fixture.isolate.dispatch(fixture.instructionBudget);
        const luax::ExecutionSuspended probe = suspend(probeStep, "instruction probe suspension");
        const auto firstTurn = fixture.isolate.executionSnapshot();
        require(firstTurn && firstTurn->consumedInstructions > 0, "first-turn instruction observation");
        auto probeCompletion = fixture.isolate.resume(probe.continuation);
        require(probeCompletion && std::holds_alternative<luax::ExecutionCompleted>(*probeCompletion),
                "instruction probe completion");
        const auto allTurns = fixture.isolate.executionSnapshot();
        require(allTurns && allTurns->consumedInstructions > firstTurn->consumedInstructions + 1,
                "cumulative instruction probe");

        const std::uint64_t boundedInstructions =
            firstTurn->consumedInstructions + (allTurns->consumedInstructions - firstTurn->consumedInstructions) / 2;
        luax::ExecutionOptions options;
        options.limits.instructionBudget = boundedInstructions;
        auto boundedStep = fixture.isolate.dispatch(fixture.instructionBudget, {}, std::move(options));
        const luax::ExecutionSuspended bounded = suspend(boundedStep, "bounded instruction suspension");
        const auto beforeResume = fixture.isolate.executionSnapshot();
        require(beforeResume && beforeResume->initialInstructionBudget == boundedInstructions &&
                    beforeResume->remainingInstructionBudget == boundedInstructions - beforeResume->consumedInstructions,
                "instruction budget remaining at suspension");
        auto rejected = fixture.isolate.resume(bounded.continuation);
        require(!rejected && rejected.error().stopReason() == luax::StopReason::instruction_limit &&
                    rejected.error().budget() && rejected.error().budget()->limit == boundedInstructions &&
                    rejected.error().budget()->consumed == boundedInstructions,
                "resume inherits and exhausts the original instruction limit");
        const auto exhausted = fixture.isolate.executionSnapshot();
        require(exhausted && exhausted->initialInstructionBudget == boundedInstructions &&
                    exhausted->remainingInstructionBudget == 0 &&
                    exhausted->consumedInstructions == boundedInstructions,
                "instruction snapshot remains cumulative after resume");
        close(fixture);
    }

    {
        Fixture fixture = makeFixture();
        luax::ExecutionOptions options;
        options.limits.nativeWorkBudget = 5;
        auto firstStep = fixture.isolate.dispatch(fixture.nativeBudget, {}, std::move(options));
        const luax::ExecutionSuspended first = suspend(firstStep, "native-work suspension");
        const auto beforeResume = fixture.isolate.executionSnapshot();
        require(beforeResume && beforeResume->initialNativeWorkBudget == 5 &&
                    beforeResume->consumedNativeWork == 3 && beforeResume->remainingNativeWorkBudget == 2 &&
                    first.hostBoundary.nativeWorkUnits == 3,
                "native work remaining at suspension");
        auto rejected = fixture.isolate.resume(first.continuation);
        require(!rejected && rejected.error().stopReason() == luax::StopReason::native_work_limit &&
                    rejected.error().budget() && rejected.error().budget()->limit == 5 &&
                    rejected.error().budget()->consumed == 5,
                "resume inherits and exhausts original native-work limit");
        const auto exhausted = fixture.isolate.executionSnapshot();
        const auto host = fixture.isolate.lastHostBoundarySnapshot();
        require(exhausted && exhausted->initialNativeWorkBudget == 5 && exhausted->remainingNativeWorkBudget == 0 &&
                    exhausted->consumedNativeWork == 5 && host && host->nativeWorkUnits == 5,
                "native-work execution and Host ledgers remain cumulative");
        close(fixture);
    }

    {
        luax::RuntimeConfig config;
        config.hostBoundary.resultBytes = integerBytes * 2 - 1;
        Fixture fixture = makeFixture(std::move(config));
        const auto metricsBefore = fixture.isolate.metricsSnapshot();
        auto firstStep = fixture.isolate.dispatch(fixture.twice);
        const luax::ExecutionSuspended first = suspend(firstStep, "first cumulative Host suspension");
        const std::array completion{luax::TransferValue::integer(1)};
        auto secondStep = fixture.isolate.resume(first.continuation, completion);
        const luax::ExecutionSuspended second = suspend(secondStep, "second cumulative Host suspension");
        require(second.hostBoundary.resultBytes == integerBytes &&
                    second.hostBoundary.retainedBytes == retainedPerAwait * 2 &&
                    second.retainedBytes == retainedPerAwait,
                "Host ledger is cumulative while current-await retained bytes stay turn-local");
        const auto metricsAfter = fixture.isolate.metricsSnapshot();
        require(metricsBefore && metricsAfter &&
                    metricsAfter->host.resultBytes - metricsBefore->host.resultBytes == integerBytes &&
                    metricsAfter->host.retainedBytes - metricsBefore->host.retainedBytes == retainedPerAwait * 2,
                "inherited Host counters are not double-counted in monotonic metrics");

        auto firstRejection = fixture.isolate.resume(second.continuation, completion);
        require(!firstRejection && firstRejection.error().stopReason() == luax::StopReason::memory_limit &&
                    firstRejection.error().budget() &&
                    firstRejection.error().budget()->limit == integerBytes * 2 - 1,
                "cumulative Host result budget rejects the second completion");
        const auto rejectedOnce = fixture.isolate.lastHostBoundarySnapshot();
        require(rejectedOnce && rejectedOnce->resultBytes == integerBytes && rejectedOnce->rejectedCharges == 1,
                "failed resume preserves the consumed Host result ledger");
        auto secondRejection = fixture.isolate.resume(second.continuation, completion);
        require(!secondRejection && secondRejection.error().stopReason() == luax::StopReason::memory_limit,
                "failed Host charge preserves the pending continuation for retry");
        const auto rejectedTwice = fixture.isolate.lastHostBoundarySnapshot();
        require(rejectedTwice && rejectedTwice->resultBytes == integerBytes && rejectedTwice->rejectedCharges == 2,
                "Host rejection count also survives resume retries");
        require(fixture.isolate.cancel(second.continuation).has_value(), "result-budget continuation cancellation");
        close(fixture);
    }

    {
        luax::RuntimeConfig config;
        config.hostBoundary.retainedBytes = retainedPerAwait * 2 - 1;
        Fixture fixture = makeFixture(std::move(config));
        auto firstStep = fixture.isolate.dispatch(fixture.twice);
        const luax::ExecutionSuspended first = suspend(firstStep, "retained-budget suspension");
        auto rejected = fixture.isolate.resume(first.continuation);
        require(!rejected && rejected.error().stopReason() == luax::StopReason::memory_limit &&
                    rejected.error().budget() && rejected.error().budget()->limit == retainedPerAwait * 2 - 1 &&
                    rejected.error().budget()->consumed == retainedPerAwait * 2,
                "second await inherits and exhausts cumulative Host retained budget");
        const auto host = fixture.isolate.lastHostBoundarySnapshot();
        require(host && host->retainedBytes == retainedPerAwait + hostRetainedBytes && host->rejectedCharges == 1,
                "retained ledger publishes only successful charges before rejection");
        close(fixture);
    }

    std::size_t suspendedHeapPeak = 0;
    std::size_t completedHeapPeak = 0;
    {
        Fixture fixture = makeFixture();
        auto firstStep = fixture.isolate.dispatch(fixture.heapBudget);
        const luax::ExecutionSuspended first = suspend(firstStep, "heap probe suspension");
        const auto suspendedMemory = fixture.isolate.lastInvocationMemorySnapshot();
        require(suspendedMemory && suspendedMemory->liveBytes > 0 && suspendedMemory->peakBytes > 0,
                "suspended invocation ledger observation");
        suspendedHeapPeak = suspendedMemory->peakBytes;
        auto completed = fixture.isolate.resume(first.continuation);
        require(completed && std::holds_alternative<luax::ExecutionCompleted>(*completed), "heap probe completion");
        const auto completedMemory = fixture.isolate.lastInvocationMemorySnapshot();
        require(completedMemory && completedMemory->peakBytes > suspendedHeapPeak + 4096,
                "heap probe spans allocation work on both continuation turns (suspended peak " +
                    std::to_string(suspendedHeapPeak) + ", completed peak " +
                    std::to_string(completedMemory ? completedMemory->peakBytes : 0) + ")");
        completedHeapPeak = completedMemory->peakBytes;
        close(fixture);
    }

    {
        const std::size_t inheritedHeapLimit =
            suspendedHeapPeak + (completedHeapPeak - suspendedHeapPeak) / 2;
        luax::RuntimeConfig config;
        config.memory.invocation.hardLimitBytes = inheritedHeapLimit;
        Fixture fixture = makeFixture(std::move(config));
        auto firstStep = fixture.isolate.dispatch(fixture.heapBudget);
        const luax::ExecutionSuspended first = suspend(firstStep, "bounded heap suspension");
        const auto beforeResume = fixture.isolate.lastInvocationMemorySnapshot();
        require(beforeResume && beforeResume->hardLimitBytes == inheritedHeapLimit &&
                    beforeResume->peakBytes <= inheritedHeapLimit && beforeResume->liveBytes > 0,
                "original invocation heap ledger remains live while suspended");
        auto rejected = fixture.isolate.resume(first.continuation);
        require(!rejected && rejected.error().stopReason() == luax::StopReason::memory_limit,
                "resume consumes the original invocation heap headroom");
        const auto afterResume = fixture.isolate.lastInvocationMemorySnapshot();
        require(afterResume && afterResume->hardLimitBytes == inheritedHeapLimit &&
                    afterResume->peakBytes <= inheritedHeapLimit && afterResume->hardLimitRejections > 0,
                "terminal heap rejection remains attributed to the inherited ledger");
        close(fixture);
    }

    std::cout << "Luax continuation-budget contract passed\n";
    return 0;
}
