#pragma once

#include <luax/Types.hpp>
#include <luax/Host.hpp>
#include <luax/Memory.hpp>

#include <cstdint>
#include <string_view>

namespace luax {

/** 按对象计量、单调且饱和累加的垃圾收集工作计数器。 */
struct GcWorkSnapshot {
    u64 totalWorkUnits = 0;
    u64 markWorkUnits = 0;
    u64 sweepWorkUnits = 0;
    u64 finalizerWorkUnits = 0;
    u64 completedCycles = 0;
    u64 collectedObjects = 0;
};

enum class ContinuationTerminalKind : u8 {
    none,
    completed,
    cancelled,
    timed_out,
    shutdown,
    generation_retired,
    failed,
};

[[nodiscard]] constexpr StrView continuationTerminalKindName(ContinuationTerminalKind kind) noexcept {
    switch (kind) {
    case ContinuationTerminalKind::none:
        return "none";
    case ContinuationTerminalKind::completed:
        return "completed";
    case ContinuationTerminalKind::cancelled:
        return "cancelled";
    case ContinuationTerminalKind::timed_out:
        return "timed_out";
    case ContinuationTerminalKind::shutdown:
        return "shutdown";
    case ContinuationTerminalKind::generation_retired:
        return "generation_retired";
    case ContinuationTerminalKind::failed:
        return "failed";
    }
    return "unknown";
}

/** 所有者轮次终态仲裁及栈帧恰好释放一次的计数器。 */
struct ContinuationMetricsSnapshot {
    u64 activeContinuations = 0;
    u64 pendingTurns = 0;
    u64 retainedBytes = 0;
    u64 suspendedTurns = 0;
    u64 terminalWins = 0;
    u64 terminalLosses = 0;
    u64 continuationReleases = 0;
    u64 completedWins = 0;
    u64 cancelledWins = 0;
    u64 timedOutWins = 0;
    u64 shutdownWins = 0;
    u64 generationRetiredWins = 0;
    u64 failedWins = 0;
    ContinuationTerminalKind lastWinner = ContinuationTerminalKind::none;
    u32 lastGeneration = 0;
};

/** 在所有者线程获取、无需分配内存的快照，供 ExecutionCell 轮次边界使用。 */
struct IsolateMetricsSnapshot {
    MemorySnapshot memory;
    GcWorkSnapshot gc;
    HostBoundaryMetricsSnapshot host;
    ContinuationMetricsSnapshot continuation;
};

} // 命名空间 luax
