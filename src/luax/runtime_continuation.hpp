#pragma once

#include <luax/Host.hpp>
#include <luax/Metrics.hpp>

#include "runtime/execution_policy.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace Lua {
class LuaState;
}

namespace luax::detail {

class MemoryBudgetLedger;

/** Owns every VM value reachable from a suspended frame until its upvalues and calls are closed. */
class ContinuationFrameRoot final {
public:
    ContinuationFrameRoot(Lua::LuaState& state, std::size_t rootedValueSlots) noexcept;
    ContinuationFrameRoot(const ContinuationFrameRoot&) = delete;
    ContinuationFrameRoot& operator=(const ContinuationFrameRoot&) = delete;
    ContinuationFrameRoot(ContinuationFrameRoot&&) = delete;
    ContinuationFrameRoot& operator=(ContinuationFrameRoot&&) = delete;
    ~ContinuationFrameRoot();

    void refresh(std::size_t rootedValueSlots) noexcept;
    [[nodiscard]] std::size_t rootedValueSlots() const noexcept;

private:
    Lua::LuaState* state_;
    std::size_t rootedValueSlots_ = 0;
};

/** Owner-thread arbitration for exactly one terminal winner per suspended turn. */
class ContinuationTerminalState final {
public:
    ContinuationTerminalState(std::uint32_t generation, std::uint64_t retainedBytes,
                              ContinuationMetricsSnapshot& metrics) noexcept;
    ContinuationTerminalState(const ContinuationTerminalState&) = delete;
    ContinuationTerminalState& operator=(const ContinuationTerminalState&) = delete;
    ~ContinuationTerminalState();

    [[nodiscard]] bool pending() const noexcept;
    [[nodiscard]] bool tryWin(ContinuationTerminalKind kind) noexcept;
    [[nodiscard]] bool beginNextTurn(std::uint32_t generation, std::uint64_t retainedBytes) noexcept;
    [[nodiscard]] std::uint32_t generation() const noexcept;
    [[nodiscard]] ContinuationTerminalKind winner() const noexcept;

private:
    void beginPending(std::uint64_t retainedBytes) noexcept;

    std::uint32_t generation_ = 0;
    ContinuationTerminalKind winner_ = ContinuationTerminalKind::none;
    ContinuationMetricsSnapshot* metrics_ = nullptr;
};

struct ContinuationTerminalRecord {
    std::uint32_t moduleSlot = 0;
    std::uint32_t moduleGeneration = 0;
    std::uint32_t continuationGeneration = 0;
    ContinuationTerminalKind winner = ContinuationTerminalKind::none;
    bool valid = false;
};

/** One atomic owner for a suspended frame, its roots, epoch, control state, and ledgers. */
struct ContinuationState final {
    ContinuationState(Lua::LuaState& state, std::uint32_t generation, std::uint32_t moduleSlot,
                      std::uint32_t moduleGeneration, std::uint64_t retainedBytes,
                      std::shared_ptr<MemoryBudgetLedger> moduleMemory,
                      std::shared_ptr<MemoryBudgetLedger> invocationMemory, Lua::ExecutionContinuationControl control,
                      HostBoundarySnapshot hostBoundary, ContinuationMetricsSnapshot& metrics) noexcept;
    ContinuationState(const ContinuationState&) = delete;
    ContinuationState& operator=(const ContinuationState&) = delete;
    ContinuationState(ContinuationState&&) = delete;
    ContinuationState& operator=(ContinuationState&&) = delete;

    [[nodiscard]] bool refreshTurn(std::uint32_t nextGeneration, std::uint64_t nextRetainedBytes,
                                   std::size_t rootedValueSlots) noexcept;

    ContinuationTerminalState terminal;
    ContinuationFrameRoot frameRoot;
    std::uint32_t moduleSlot = 0;
    std::uint32_t moduleGeneration = 0;
    std::uint64_t retainedBytes = 0;
    std::shared_ptr<MemoryBudgetLedger> moduleMemory;
    std::shared_ptr<MemoryBudgetLedger> invocationMemory;
    Lua::ExecutionContinuationControl control;
    HostBoundarySnapshot hostBoundary;
};

} // namespace luax::detail
