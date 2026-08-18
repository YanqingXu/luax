#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory_resource>

namespace luax {

/** C++ allocation boundary used by an Isolate. */
using MemoryResource = std::pmr::memory_resource;

struct MemoryLimits {
    static constexpr std::size_t unlimited = std::numeric_limits<std::size_t>::max();

    std::size_t heapBytes = unlimited;
};

struct MemorySnapshot {
    std::size_t hardLimitBytes = MemoryLimits::unlimited;
    std::size_t liveBytes = 0;
    std::size_t peakBytes = 0;
    std::size_t lastRejectedRequestBytes = 0;
    std::size_t liveBytesAtLastRejection = 0;
    std::uint64_t successfulAllocations = 0;
    std::uint64_t deallocations = 0;
    std::uint64_t failedAllocations = 0;
    std::uint64_t hardLimitRejections = 0;
};

} // namespace luax
