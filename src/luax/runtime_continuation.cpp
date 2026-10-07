#include "luax/runtime_continuation.hpp"

#include "vm/state/lua_state.hpp"
#include "vm/vm.hpp"

#include <limits>
#include <utility>

namespace luax::detail {
namespace {

void incrementSaturating(std::uint64_t& value) noexcept {
    if (value != std::numeric_limits<std::uint64_t>::max()) {
        ++value;
    }
}

} // namespace

ContinuationFrameRoot::ContinuationFrameRoot(Lua::LuaState& state, std::size_t rootedValueSlots) noexcept
    : state_(&state), rootedValueSlots_(rootedValueSlots) {}

ContinuationFrameRoot::~ContinuationFrameRoot() {
    Lua::VM::abortSuspendedCall(state_);
}

void ContinuationFrameRoot::refresh(std::size_t rootedValueSlots) noexcept {
    rootedValueSlots_ = rootedValueSlots;
}

[[nodiscard]] std::size_t ContinuationFrameRoot::rootedValueSlots() const noexcept {
    return rootedValueSlots_;
}

ContinuationTerminalState::ContinuationTerminalState(std::uint32_t generation, std::uint64_t retainedBytes,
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

[[nodiscard]] bool ContinuationTerminalState::beginNextTurn(std::uint32_t generation,
                                                            std::uint64_t retainedBytes) noexcept {
    if (pending() || generation == 0) {
        return false;
    }
    generation_ = generation;
    winner_ = ContinuationTerminalKind::none;
    beginPending(retainedBytes);
    return true;
}

[[nodiscard]] std::uint32_t ContinuationTerminalState::generation() const noexcept {
    return generation_;
}

[[nodiscard]] ContinuationTerminalKind ContinuationTerminalState::winner() const noexcept {
    return winner_;
}

void ContinuationTerminalState::beginPending(std::uint64_t retainedBytes) noexcept {
    metrics_->pendingTurns = 1;
    metrics_->retainedBytes = retainedBytes;
    incrementSaturating(metrics_->suspendedTurns);
}

ContinuationState::ContinuationState(Lua::LuaState& state, std::uint32_t generation, std::uint32_t moduleSlot,
                                     std::uint32_t moduleGeneration, std::uint64_t retainedBytes,
                                     std::shared_ptr<MemoryBudgetLedger> moduleMemory,
                                     std::shared_ptr<MemoryBudgetLedger> invocationMemory,
                                     Lua::ExecutionContinuationControl control, HostBoundarySnapshot hostBoundary,
                                     ContinuationMetricsSnapshot& metrics) noexcept
    : terminal(generation, retainedBytes, metrics), frameRoot(state, state.getAbsoluteTop()), moduleSlot(moduleSlot),
      moduleGeneration(moduleGeneration), retainedBytes(retainedBytes), moduleMemory(std::move(moduleMemory)),
      invocationMemory(std::move(invocationMemory)), control(std::move(control)), hostBoundary(hostBoundary) {}

[[nodiscard]] bool ContinuationState::refreshTurn(std::uint32_t nextGeneration, std::uint64_t nextRetainedBytes,
                                                  std::size_t rootedValueSlots) noexcept {
    if (!terminal.beginNextTurn(nextGeneration, nextRetainedBytes)) {
        return false;
    }
    retainedBytes = nextRetainedBytes;
    frameRoot.refresh(rootedValueSlots);
    return true;
}

} // namespace luax::detail
