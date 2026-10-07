#include "luax/runtime_errors.hpp"

#include "common/lua_error.hpp"
#include "gc/garbage_collector.hpp"
#include "luax/hierarchical_memory_resource.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm_constants.hpp"

#include <algorithm>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <utility>
#include <vector>

namespace luax::detail {
namespace {

[[nodiscard]] ErrorCode errorCodeForRuntimeFault(Lua::RuntimeFaultKind kind) noexcept {
    switch (kind) {
    case Lua::RuntimeFaultKind::Runtime:
        return ErrorCode::runtime_error;
    case Lua::RuntimeFaultKind::IntegerOverflow:
        return ErrorCode::integer_overflow;
    case Lua::RuntimeFaultKind::PrecisionLoss:
        return ErrorCode::precision_loss;
    case Lua::RuntimeFaultKind::DivisionByZero:
        return ErrorCode::division_by_zero;
    }
    return ErrorCode::runtime_error;
}

[[nodiscard]] std::string runtimeErrorMessage(Lua::LuaState& state, std::size_t limit) {
    if (state.getTop() < 1) {
        return "Luax execution failed";
    }
    const Lua::Value& value = state.at(-1);
    if (!value.isString() || value.asString() == nullptr) {
        return "Luax execution failed with a non-string error object";
    }
    return boundedMessage(value.asString()->view(), limit);
}

[[nodiscard]] Error attachRuntimeDiagnostics(Error error, const Lua::LuaState& state, std::size_t limit) noexcept {
    try {
        const auto& snapshot = state.lastDiagnosticSnapshot();
        std::string message = error.message().substr(0, limit);
        std::size_t remaining = limit - message.size();
        bool truncated = snapshot.truncated || error.diagnosticsTruncated() || message.size() < error.message().size();
        std::vector<DiagnosticFrame> frames;
        for (std::size_t i = 0; i < snapshot.size; ++i) {
            const auto& frame = snapshot.frames[i];
            const auto bytes = frame.sourceSize + frame.functionSize + sizeof(frame.line);
            if (bytes > remaining) {
                truncated = true;
                break;
            }
            frames.push_back({std::string(frame.sourceView()), frame.line, std::string(frame.functionView())});
            remaining -= bytes;
        }
        return Error(error.code(), error.phase(), std::move(message), error.stopReason(), error.module(),
                     error.location(), error.cause(), error.budget(), std::move(frames), truncated);
    } catch (...) {
        error.markDiagnosticsTruncated();
        return error;
    }
}

} // namespace

[[nodiscard]] std::string boundedMessage(std::string_view message, std::size_t limit) {
    if (message.size() <= limit) {
        return std::string(message);
    }
    return std::string(message.substr(0, limit));
}

[[nodiscard]] std::string boundedCallbackMessage(std::string_view prefix, std::string_view detail, std::size_t limit) {
    std::string result;
    result.reserve(std::min(limit, prefix.size() + std::min(detail.size(), limit)));
    result.append(prefix.substr(0, limit));
    if (result.size() < limit) {
        result.append(detail.substr(0, limit - result.size()));
    }
    return result;
}

[[nodiscard]] Error makeError(ErrorCode code, ErrorPhase phase, std::string message, StopReason stopReason) {
    return Error(code, phase, std::move(message), stopReason);
}

[[nodiscard]] Error makeMemoryLimitError(ErrorPhase phase, std::string message,
                                         const HierarchicalMemoryResource* resource) {
    std::optional<BudgetSnapshot> budget;
    if (resource != nullptr) {
        std::shared_ptr<MemoryBudgetLedger> ledger = resource->lastRejectedLedger();
        if (ledger == nullptr) {
            ledger = resource->generationLedger();
        }
        const MemoryLedgerSnapshot snapshot = ledger->snapshot();
        if (snapshot.normalLimitBytes != MemoryBudgetLimits::unlimited) {
            const std::size_t consumed =
                snapshot.failedAllocations == 0 ? snapshot.liveBytes : snapshot.liveBytesAtLastRejection;
            budget = BudgetSnapshot{static_cast<std::uint64_t>(snapshot.normalLimitBytes),
                                    static_cast<std::uint64_t>(consumed)};
        }
    }
    return Error(ErrorCode::resource_limit, phase, std::move(message), StopReason::memory_limit, {}, {}, {}, budget);
}

[[nodiscard]] Error wrongThreadError() {
    return makeError(ErrorCode::wrong_thread, ErrorPhase::lifecycle,
                     "Luax runtime operation must execute on its owner thread");
}

[[nodiscard]] Error staleIsolateError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::lifecycle,
                     "Luax isolate handle is closed, foreign, or stale");
}

[[nodiscard]] Error staleModuleError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::loading, "Luax module handle is unloaded, foreign, or stale");
}

[[nodiscard]] Error staleFunctionError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                     "Luax function handle is unloaded, foreign, or stale");
}

[[nodiscard]] Error boundaryReentrancyError(ErrorPhase phase) {
    return makeError(ErrorCode::invalid_state, phase,
                     "Luax runtime operations cannot re-enter from a HostFunction, byte-I/O, or observer callback");
}

[[nodiscard]] StopReason publicStopReason(Lua::ExecutionStopReason reason) noexcept {
    switch (reason) {
    case Lua::ExecutionStopReason::None:
        return StopReason::none;
    case Lua::ExecutionStopReason::InstructionBudgetExceeded:
        return StopReason::instruction_limit;
    case Lua::ExecutionStopReason::NativeWorkBudgetExceeded:
        return StopReason::native_work_limit;
    case Lua::ExecutionStopReason::DeadlineExceeded:
        return StopReason::deadline;
    case Lua::ExecutionStopReason::Cancelled:
        return StopReason::cancelled;
    }
    return StopReason::runtime_fault;
}

[[nodiscard]] ExecutionSnapshot publicExecutionSnapshot(const Lua::ExecutionPolicySnapshot& snapshot) noexcept {
    return ExecutionSnapshot{
        snapshot.initialInstructions,      snapshot.remainingInstructions,
        snapshot.consumedInstructions,     snapshot.initialNativeWork,
        snapshot.remainingNativeWork,      snapshot.consumedNativeWork,
        snapshot.consumedGcWork,           snapshot.reachedSafepoints,
        snapshot.nativeWorkSafepoints,     snapshot.gcAssistSafepoints,
        snapshot.debugInterruptSafepoints, snapshot.observerNotifications,
        snapshot.deadlineConfigured,       snapshot.cancellationRequested,
        snapshot.debugInterruptRequested,  publicStopReason(snapshot.stopReason),
    };
}

[[nodiscard]] SafepointKind publicSafepointKind(Lua::ExecutionSafepointKind kind) noexcept {
    switch (kind) {
    case Lua::ExecutionSafepointKind::Instruction:
        return SafepointKind::instruction;
    case Lua::ExecutionSafepointKind::NativeWork:
        return SafepointKind::native_work;
    case Lua::ExecutionSafepointKind::GcAssist:
        return SafepointKind::gc_assist;
    case Lua::ExecutionSafepointKind::DebugInterrupt:
        return SafepointKind::debug_interrupt;
    case Lua::ExecutionSafepointKind::Poll:
        return SafepointKind::instruction;
    }
    return SafepointKind::instruction;
}

[[nodiscard]] GcWorkSnapshot publicGcWorkSnapshot(const Lua::GCWorkStatistics& snapshot) noexcept {
    return GcWorkSnapshot{snapshot.totalWorkUnits,     snapshot.markWorkUnits,   snapshot.sweepWorkUnits,
                          snapshot.finalizerWorkUnits, snapshot.completedCycles, snapshot.collectedObjects};
}

[[nodiscard]] Error executionStopError(const Lua::ExecutionPolicySnapshot& snapshot, std::string message) {
    const StopReason stopReason = publicStopReason(snapshot.stopReason);
    std::optional<BudgetSnapshot> budget;
    if (snapshot.stopReason == Lua::ExecutionStopReason::InstructionBudgetExceeded) {
        budget = BudgetSnapshot{snapshot.initialInstructions, snapshot.consumedInstructions};
    } else if (snapshot.stopReason == Lua::ExecutionStopReason::NativeWorkBudgetExceeded) {
        budget = BudgetSnapshot{snapshot.initialNativeWork, snapshot.consumedNativeWork};
    }
    return Error(ErrorCode::resource_limit, ErrorPhase::execution, std::move(message), stopReason, {}, {}, {}, budget);
}

[[nodiscard]] Error translateExecutionFailure(Lua::LuaState& state, std::int32_t callStatus,
                                              const Lua::ExecutionPolicySnapshot& execution,
                                              const HierarchicalMemoryResource* memory, std::size_t diagnosticLimit) {
    if (std::optional<Error> hostError = state.takeLastHostError()) {
        return attachRuntimeDiagnostics(std::move(*hostError), state, diagnosticLimit);
    }
    if (execution.stopReason != Lua::ExecutionStopReason::None) {
        return attachRuntimeDiagnostics(executionStopError(execution, runtimeErrorMessage(state, diagnosticLimit)),
                                        state, diagnosticLimit);
    }
    if (callStatus == Lua::LUA_ERRMEM) {
        return attachRuntimeDiagnostics(
            makeMemoryLimitError(ErrorPhase::execution, runtimeErrorMessage(state, diagnosticLimit), memory), state,
            diagnosticLimit);
    }
    return attachRuntimeDiagnostics(Error(errorCodeForRuntimeFault(state.getLastRuntimeFaultKind()),
                                          ErrorPhase::execution, runtimeErrorMessage(state, diagnosticLimit),
                                          StopReason::runtime_fault),
                                    state, diagnosticLimit);
}

[[nodiscard]] Error translateExecutionException(ExecutionOperationKind operation,
                                                const ExecutionErrorContext& context) {
    try {
        throw;
    } catch (const std::bad_alloc&) {
        return makeMemoryLimitError(ErrorPhase::execution,
                                    operation == ExecutionOperationKind::call ? "Luax call allocation failed"
                                                                              : "Luax resume allocation failed",
                                    context.memory);
    } catch (const Lua::MemoryError& error) {
        return makeMemoryLimitError(ErrorPhase::execution, boundedMessage(error.what(), context.diagnosticLimit),
                                    context.memory);
    } catch (const Lua::RuntimeError& error) {
        return makeError(ErrorCode::runtime_error, ErrorPhase::execution,
                         boundedMessage(error.what(), context.diagnosticLimit), StopReason::runtime_fault);
    } catch (const std::exception& error) {
        return makeError(ErrorCode::internal_error, ErrorPhase::execution,
                         boundedMessage(error.what(), context.diagnosticLimit), StopReason::runtime_fault);
    } catch (...) {
        return makeError(ErrorCode::internal_error, ErrorPhase::execution,
                         operation == ExecutionOperationKind::call ? "Unknown Luax execution failure"
                                                                   : "Unknown Luax continuation resume failure",
                         StopReason::runtime_fault);
    }
}

} // namespace luax::detail
