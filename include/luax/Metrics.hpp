#pragma once

#include <luax/Host.hpp>
#include <luax/Memory.hpp>

#include <cstdint>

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

/** Allocation-free owner-thread snapshot intended for an ExecutionCell turn boundary. */
struct IsolateMetricsSnapshot {
    MemorySnapshot memory;
    GcWorkSnapshot gc;
    HostBoundaryMetricsSnapshot host;
};

} // namespace luax
