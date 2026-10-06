#pragma once

#include <luax/Types.hpp>
#include <luax/Host.hpp>
#include <luax/Memory.hpp>

#include <cstdint>
#include <string_view>

namespace luax {

/** Monotonic, saturating object-level garbage-collector work counters. */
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

/** Owner-turn terminal arbitration and exactly-once frame-release counters. */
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

/** Allocation-free owner-thread snapshot intended for an ExecutionCell turn boundary. */
struct IsolateMetricsSnapshot {
    MemorySnapshot memory;
    GcWorkSnapshot gc;
    HostBoundaryMetricsSnapshot host;
    ContinuationMetricsSnapshot continuation;
};

} // namespace luax
