#include "luax/runtime_continuation.hpp"

#include "vm/state/lua_state.hpp"
#include "vm/vm.hpp"

#include <limits>
#include <utility>

namespace luax::detail {
namespace {

void incrementSaturating(luax::u64& value) noexcept {
    if (value != std::numeric_limits<luax::u64>::max()) {
        ++value;
    }
}

} // 命名空间

ContinuationFrameRoot::ContinuationFrameRoot(luax::core::LuaState& state, luax::usize rootedValueSlots) noexcept
    : state_(&state), rootedValueSlots_(rootedValueSlots) {}

ContinuationFrameRoot::~ContinuationFrameRoot() {
    luax::core::VM::abortSuspendedCall(state_);
}

void ContinuationFrameRoot::refresh(luax::usize rootedValueSlots) noexcept {
    rootedValueSlots_ = rootedValueSlots;
}

[[nodiscard]] luax::usize ContinuationFrameRoot::rootedValueSlots() const noexcept {
    return rootedValueSlots_;
}

ContinuationTerminalState::ContinuationTerminalState(luax::u32 generation, luax::u64 retainedBytes,
                                                     ContinuationMetricsSnapshot& metrics) noexcept
    : generation_(generation), metrics_(&metrics) {
    metrics_->activeContinuations = 1;
    beginPending(retainedBytes);
}

ContinuationTerminalState::~ContinuationTerminalState() {
    if (pending()) {
        (void)tryWin(ContinuationTerminalKind::failed);
    }
    metrics_->activeContinuations = 0;
    metrics_->pendingTurns = 0;
    metrics_->retainedBytes = 0;
    incrementSaturating(metrics_->continuationReleases);
}

[[nodiscard]] bool ContinuationTerminalState::pending() const noexcept {
    return winner_ == ContinuationTerminalKind::none;
}

[[nodiscard]] bool ContinuationTerminalState::tryWin(ContinuationTerminalKind kind) noexcept {
    if (kind == ContinuationTerminalKind::none) {
        return false;
    }
    if (!pending()) {
        incrementSaturating(metrics_->terminalLosses);
        return false;
    }
    winner_ = kind;
    metrics_->pendingTurns = 0;
    metrics_->retainedBytes = 0;
    metrics_->lastWinner = kind;
    metrics_->lastGeneration = generation_;
    incrementSaturating(metrics_->terminalWins);
    switch (kind) {
    case ContinuationTerminalKind::completed:
        incrementSaturating(metrics_->completedWins);
        break;
    case ContinuationTerminalKind::cancelled:
        incrementSaturating(metrics_->cancelledWins);
        break;
    case ContinuationTerminalKind::timed_out:
        incrementSaturating(metrics_->timedOutWins);
        break;
    case ContinuationTerminalKind::shutdown:
        incrementSaturating(metrics_->shutdownWins);
        break;
    case ContinuationTerminalKind::generation_retired:
        incrementSaturating(metrics_->generationRetiredWins);
        break;
    case ContinuationTerminalKind::failed:
        incrementSaturating(metrics_->failedWins);
        break;
    case ContinuationTerminalKind::none:
        break;
    }
    return true;
}

[[nodiscard]] bool ContinuationTerminalState::beginNextTurn(luax::u32 generation,
                                                            luax::u64 retainedBytes) noexcept {
    if (pending() || generation == 0) {
        return false;
    }
    generation_ = generation;
    winner_ = ContinuationTerminalKind::none;
    beginPending(retainedBytes);
    return true;
}

[[nodiscard]] luax::u32 ContinuationTerminalState::generation() const noexcept {
    return generation_;
}

[[nodiscard]] ContinuationTerminalKind ContinuationTerminalState::winner() const noexcept {
    return winner_;
}

void ContinuationTerminalState::beginPending(luax::u64 retainedBytes) noexcept {
    metrics_->pendingTurns = 1;
    metrics_->retainedBytes = retainedBytes;
    incrementSaturating(metrics_->suspendedTurns);
}

ContinuationState::ContinuationState(luax::core::LuaState& state, luax::u32 generation, luax::u32 moduleSlot,
                                     luax::u32 moduleGeneration, luax::u64 retainedBytes,
                                     luax::Ptr<MemoryBudgetLedger> moduleMemory,
                                     luax::Ptr<MemoryBudgetLedger> invocationMemory,
                                     luax::core::ExecutionContinuationControl control, HostBoundarySnapshot hostBoundary,
                                     ContinuationMetricsSnapshot& metrics) noexcept
    : terminal(generation, retainedBytes, metrics), frameRoot(state, state.getAbsoluteTop()), moduleSlot(moduleSlot),
      moduleGeneration(moduleGeneration), retainedBytes(retainedBytes), moduleMemory(std::move(moduleMemory)),
      invocationMemory(std::move(invocationMemory)), control(std::move(control)), hostBoundary(hostBoundary) {}

[[nodiscard]] bool ContinuationState::refreshTurn(luax::u32 nextGeneration, luax::u64 nextRetainedBytes,
                                                  luax::usize rootedValueSlots) noexcept {
    if (!terminal.beginNextTurn(nextGeneration, nextRetainedBytes)) {
        return false;
    }
    retainedBytes = nextRetainedBytes;
    frameRoot.refresh(rootedValueSlots);
    return true;
}

} // 命名空间 luax::detail
