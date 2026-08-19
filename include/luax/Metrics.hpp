#pragma once

#include <luax/Host.hpp>
#include <luax/Memory.hpp>

#include <cstdint>
#include <string_view>

namespace luax {

/** Monotonic, saturating object-level garbage-collector work counters. */
struct GcWorkSnapshot {
    std::uint64_t totalWorkUnits = 0;
    std::uint64_t markWorkUnits = 0;
    std::uint64_t sweepWorkUnits = 0;
    std::uint64_t finalizerWorkUnits = 0;
    std::uint64_t completedCycles = 0;
    std::uint64_t collectedObjects = 0;
};

enum class ContinuationTerminalKind : std::uint8_t {
    none,
    completed,
    cancelled,
    timed_out,
    shutdown,
    generation_retired,
    failed,
};

[[nodiscard]] constexpr std::string_view continuationTerminalKindName(ContinuationTerminalKind kind) noexcept {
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
    std::uint64_t activeContinuations = 0;
    std::uint64_t pendingTurns = 0;
    std::uint64_t retainedBytes = 0;
    std::uint64_t suspendedTurns = 0;
    std::uint64_t terminalWins = 0;
    std::uint64_t terminalLosses = 0;
    std::uint64_t continuationReleases = 0;
    std::uint64_t completedWins = 0;
    std::uint64_t cancelledWins = 0;
    std::uint64_t timedOutWins = 0;
    std::uint64_t shutdownWins = 0;
    std::uint64_t generationRetiredWins = 0;
    std::uint64_t failedWins = 0;
    ContinuationTerminalKind lastWinner = ContinuationTerminalKind::none;
    std::uint32_t lastGeneration = 0;
};

/** Allocation-free owner-thread snapshot intended for an ExecutionCell turn boundary. */
struct IsolateMetricsSnapshot {
    MemorySnapshot memory;
    GcWorkSnapshot gc;
    HostBoundaryMetricsSnapshot host;
    ContinuationMetricsSnapshot continuation;
};

} // namespace luax
