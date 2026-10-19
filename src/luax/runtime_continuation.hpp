#pragma once

#include <luax/Host.hpp>
#include <luax/Metrics.hpp>

#include "runtime/execution_policy.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace luax::core {
class LuaState;
}

namespace luax::detail {

class MemoryBudgetLedger;

/** 持有挂起栈帧可达的所有 VM 值，直到其上值与调用全部关闭。 */
class ContinuationFrameRoot final {
public:
    ContinuationFrameRoot(luax::core::LuaState& state, luax::usize rootedValueSlots) noexcept;
    ContinuationFrameRoot(const ContinuationFrameRoot&) = delete;
    ContinuationFrameRoot& operator=(const ContinuationFrameRoot&) = delete;
    ContinuationFrameRoot(ContinuationFrameRoot&&) = delete;
    ContinuationFrameRoot& operator=(ContinuationFrameRoot&&) = delete;
    ~ContinuationFrameRoot();

    void refresh(luax::usize rootedValueSlots) noexcept;
    [[nodiscard]] luax::usize rootedValueSlots() const noexcept;

private:
    luax::core::LuaState* state_;
    luax::usize rootedValueSlots_ = 0;
};

/** 在所有者线程仲裁，确保每个挂起轮次只有一个终态胜出者。 */
class ContinuationTerminalState final {
public:
    ContinuationTerminalState(luax::u32 generation, luax::u64 retainedBytes,
                              ContinuationMetricsSnapshot& metrics) noexcept;
    ContinuationTerminalState(const ContinuationTerminalState&) = delete;
    ContinuationTerminalState& operator=(const ContinuationTerminalState&) = delete;
    ~ContinuationTerminalState();

    [[nodiscard]] bool pending() const noexcept;
    [[nodiscard]] bool tryWin(ContinuationTerminalKind kind) noexcept;
    [[nodiscard]] bool beginNextTurn(luax::u32 generation, luax::u64 retainedBytes) noexcept;
    [[nodiscard]] luax::u32 generation() const noexcept;
    [[nodiscard]] ContinuationTerminalKind winner() const noexcept;

private:
    void beginPending(luax::u64 retainedBytes) noexcept;

    luax::u32 generation_ = 0;
    ContinuationTerminalKind winner_ = ContinuationTerminalKind::none;
    ContinuationMetricsSnapshot* metrics_ = nullptr;
};

struct ContinuationTerminalRecord {
    luax::u32 moduleSlot = 0;
    luax::u32 moduleGeneration = 0;
    luax::u32 continuationGeneration = 0;
    ContinuationTerminalKind winner = ContinuationTerminalKind::none;
    bool valid = false;
};

/** 挂起栈帧及其根、世代、控制状态和账本的统一原子所有者。 */
struct ContinuationState final {
    ContinuationState(luax::core::LuaState& state, luax::u32 generation, luax::u32 moduleSlot,
                      luax::u32 moduleGeneration, luax::u64 retainedBytes,
                      luax::Ptr<MemoryBudgetLedger> moduleMemory,
                      luax::Ptr<MemoryBudgetLedger> invocationMemory, luax::core::ExecutionContinuationControl control,
                      HostBoundarySnapshot hostBoundary, ContinuationMetricsSnapshot& metrics) noexcept;
    ContinuationState(const ContinuationState&) = delete;
    ContinuationState& operator=(const ContinuationState&) = delete;
    ContinuationState(ContinuationState&&) = delete;
    ContinuationState& operator=(ContinuationState&&) = delete;

    [[nodiscard]] bool refreshTurn(luax::u32 nextGeneration, luax::u64 nextRetainedBytes,
                                   luax::usize rootedValueSlots) noexcept;

    ContinuationTerminalState terminal;
    ContinuationFrameRoot frameRoot;
    luax::u32 moduleSlot = 0;
    luax::u32 moduleGeneration = 0;
    luax::u64 retainedBytes = 0;
    luax::Ptr<MemoryBudgetLedger> moduleMemory;
    luax::Ptr<MemoryBudgetLedger> invocationMemory;
    luax::core::ExecutionContinuationControl control;
    HostBoundarySnapshot hostBoundary;
};

} // 命名空间 luax::detail
