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

[[nodiscard]] ErrorCode errorCodeForRuntimeFault(luax::core::RuntimeFaultKind kind) noexcept {
    switch (kind) {
    case luax::core::RuntimeFaultKind::Runtime:
        return ErrorCode::runtime_error;
    case luax::core::RuntimeFaultKind::IntegerOverflow:
        return ErrorCode::integer_overflow;
    case luax::core::RuntimeFaultKind::PrecisionLoss:
        return ErrorCode::precision_loss;
    case luax::core::RuntimeFaultKind::DivisionByZero:
        return ErrorCode::division_by_zero;
    }
    return ErrorCode::runtime_error;
}

[[nodiscard]] luax::Str runtimeErrorMessage(luax::core::LuaState& state, luax::usize limit) {
    if (state.getTop() < 1) {
        return "Luax execution failed";
    }
    const luax::core::Value& value = state.at(-1);
    if (!value.isString() || value.asString() == nullptr) {
        return "Luax execution failed with a non-string error object";
    }
    return boundedMessage(value.asString()->view(), limit);
}

[[nodiscard]] Error attachRuntimeDiagnostics(Error error, const luax::core::LuaState& state, luax::usize limit) noexcept {
    try {
        const auto& snapshot = state.lastDiagnosticSnapshot();
        luax::Str message = error.message().substr(0, limit);
        luax::usize remaining = limit - message.size();
        bool truncated = snapshot.truncated || error.diagnosticsTruncated() || message.size() < error.message().size();
        luax::Vec<DiagnosticFrame> frames;
        for (luax::usize i = 0; i < snapshot.size; ++i) {
            const auto& frame = snapshot.frames[i];
            const auto bytes = frame.sourceSize + frame.functionSize + sizeof(frame.line);
            if (bytes > remaining) {
                truncated = true;
                break;
            }
            frames.push_back({luax::Str(frame.sourceView()), frame.line, luax::Str(frame.functionView())});
            remaining -= bytes;
        }
        return Error(error.code(), error.phase(), std::move(message), error.stopReason(), error.module(),
                     error.location(), error.cause(), error.budget(), std::move(frames), truncated);
    } catch (...) {
        error.markDiagnosticsTruncated();
        return error;
    }
}

} // 命名空间

[[nodiscard]] luax::Str boundedMessage(luax::StrView message, luax::usize limit) {
    if (message.size() <= limit) {
        return luax::Str(message);
    }
    return luax::Str(message.substr(0, limit));
}

[[nodiscard]] luax::Str boundedCallbackMessage(luax::StrView prefix, luax::StrView detail, luax::usize limit) {
    luax::Str result;
    result.reserve(std::min(limit, prefix.size() + std::min(detail.size(), limit)));
    result.append(prefix.substr(0, limit));
    if (result.size() < limit) {
        result.append(detail.substr(0, limit - result.size()));
    }
    return result;
}

[[nodiscard]] Error makeError(ErrorCode code, ErrorPhase phase, luax::Str message, StopReason stopReason) {
    return Error(code, phase, std::move(message), stopReason);
}

[[nodiscard]] Error makeMemoryLimitError(ErrorPhase phase, luax::Str message,
                                         const HierarchicalMemoryResource* resource) {
    luax::Opt<BudgetSnapshot> budget;
    if (resource != nullptr) {
        luax::Ptr<MemoryBudgetLedger> ledger = resource->lastRejectedLedger();
        if (ledger == nullptr) {
            ledger = resource->generationLedger();
        }
        const MemoryLedgerSnapshot snapshot = ledger->snapshot();
        if (snapshot.normalLimitBytes != MemoryBudgetLimits::unlimited) {
            const luax::usize consumed =
                snapshot.failedAllocations == 0 ? snapshot.liveBytes : snapshot.liveBytesAtLastRejection;
            budget = BudgetSnapshot{static_cast<luax::u64>(snapshot.normalLimitBytes),
                                    static_cast<luax::u64>(consumed)};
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

[[nodiscard]] StopReason publicStopReason(luax::core::ExecutionStopReason reason) noexcept {
    switch (reason) {
    case luax::core::ExecutionStopReason::None:
        return StopReason::none;
    case luax::core::ExecutionStopReason::InstructionBudgetExceeded:
        return StopReason::instruction_limit;
    case luax::core::ExecutionStopReason::NativeWorkBudgetExceeded:
        return StopReason::native_work_limit;
    case luax::core::ExecutionStopReason::DeadlineExceeded:
        return StopReason::deadline;
    case luax::core::ExecutionStopReason::Cancelled:
        return StopReason::cancelled;
    }
    return StopReason::runtime_fault;
}

[[nodiscard]] ExecutionSnapshot publicExecutionSnapshot(const luax::core::ExecutionPolicySnapshot& snapshot) noexcept {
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

[[nodiscard]] SafepointKind publicSafepointKind(luax::core::ExecutionSafepointKind kind) noexcept {
    switch (kind) {
    case luax::core::ExecutionSafepointKind::Instruction:
        return SafepointKind::instruction;
    case luax::core::ExecutionSafepointKind::NativeWork:
        return SafepointKind::native_work;
    case luax::core::ExecutionSafepointKind::GcAssist:
        return SafepointKind::gc_assist;
    case luax::core::ExecutionSafepointKind::DebugInterrupt:
        return SafepointKind::debug_interrupt;
    case luax::core::ExecutionSafepointKind::Poll:
        return SafepointKind::instruction;
    }
    return SafepointKind::instruction;
}

[[nodiscard]] GcWorkSnapshot publicGcWorkSnapshot(const luax::core::GCWorkStatistics& snapshot) noexcept {
    return GcWorkSnapshot{snapshot.totalWorkUnits,     snapshot.markWorkUnits,   snapshot.sweepWorkUnits,
                          snapshot.finalizerWorkUnits, snapshot.completedCycles, snapshot.collectedObjects};
}

[[nodiscard]] Error executionStopError(const luax::core::ExecutionPolicySnapshot& snapshot, luax::Str message) {
    const StopReason stopReason = publicStopReason(snapshot.stopReason);
    luax::Opt<BudgetSnapshot> budget;
    if (snapshot.stopReason == luax::core::ExecutionStopReason::InstructionBudgetExceeded) {
        budget = BudgetSnapshot{snapshot.initialInstructions, snapshot.consumedInstructions};
    } else if (snapshot.stopReason == luax::core::ExecutionStopReason::NativeWorkBudgetExceeded) {
        budget = BudgetSnapshot{snapshot.initialNativeWork, snapshot.consumedNativeWork};
    }
    return Error(ErrorCode::resource_limit, ErrorPhase::execution, std::move(message), stopReason, {}, {}, {}, budget);
}

[[nodiscard]] Error translateExecutionFailure(luax::core::LuaState& state, luax::i32 callStatus,
                                              const luax::core::ExecutionPolicySnapshot& execution,
                                              const HierarchicalMemoryResource* memory, luax::usize diagnosticLimit) {
    if (luax::Opt<Error> hostError = state.takeLastHostError()) {
        return attachRuntimeDiagnostics(std::move(*hostError), state, diagnosticLimit);
    }
    if (execution.stopReason != luax::core::ExecutionStopReason::None) {
        return attachRuntimeDiagnostics(executionStopError(execution, runtimeErrorMessage(state, diagnosticLimit)),
                                        state, diagnosticLimit);
    }
    if (callStatus == luax::core::LUA_ERRMEM) {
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
    } catch (const luax::core::MemoryError& error) {
        return makeMemoryLimitError(ErrorPhase::execution, boundedMessage(error.what(), context.diagnosticLimit),
                                    context.memory);
    } catch (const luax::core::RuntimeError& error) {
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

} // 命名空间 luax::detail
