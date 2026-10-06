#pragma once

#include <luax/Types.hpp>
#include <luax/Error.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <memory_resource>
#include <string_view>

namespace luax {

/** C++ allocation boundary used by an Isolate. */
using MemoryResource = std::pmr::memory_resource;

enum class MemoryScope : u8 {
    process,
    service,
    shard,
    generation,
    module,
    invocation,
};

/** Stable subsystem identity orthogonal to the process-to-invocation ledger hierarchy. */
enum class MemoryCategory : u8 {
    runtime,
    compiler,
    debugger,
    host,
};

inline constexpr usize memoryCategoryCount = 4;

[[nodiscard]] constexpr StrView memoryCategoryName(MemoryCategory category) noexcept {
    switch (category) {
    case MemoryCategory::runtime:
        return "runtime";
    case MemoryCategory::compiler:
        return "compiler";
    case MemoryCategory::debugger:
        return "debugger";
    case MemoryCategory::host:
        return "host";
    }
    return "unknown";
}

[[nodiscard]] constexpr usize memoryCategoryIndex(MemoryCategory category) noexcept {
    return static_cast<usize>(category);
}

struct MemoryCategorySnapshot {
    MemoryCategory category = MemoryCategory::runtime;
    usize liveBytes = 0;
    usize peakBytes = 0;
    u64 successfulAllocations = 0;
    u64 deallocations = 0;
    u64 failedAllocations = 0;
};

[[nodiscard]] constexpr Arr<MemoryCategorySnapshot, memoryCategoryCount>
emptyMemoryCategorySnapshots() noexcept {
    return {MemoryCategorySnapshot{MemoryCategory::runtime}, MemoryCategorySnapshot{MemoryCategory::compiler},
            MemoryCategorySnapshot{MemoryCategory::debugger}, MemoryCategorySnapshot{MemoryCategory::host}};
}

struct MemoryBudgetLimits {
    static constexpr usize unlimited = std::numeric_limits<usize>::max();

    usize softLimitBytes = unlimited;
    usize hardLimitBytes = unlimited;
    usize emergencyReserveBytes = 0;
};

struct MemoryLimits {
    MemoryBudgetLimits process;
    MemoryBudgetLimits service;
    MemoryBudgetLimits shard;
    MemoryBudgetLimits generation;
    MemoryBudgetLimits module;
    MemoryBudgetLimits invocation;
};

struct MemoryLedgerSnapshot {
    MemoryScope scope = MemoryScope::generation;
    usize softLimitBytes = MemoryBudgetLimits::unlimited;
    usize hardLimitBytes = MemoryBudgetLimits::unlimited;
    usize normalLimitBytes = MemoryBudgetLimits::unlimited;
    usize emergencyReserveBytes = 0;
    usize emergencyReserveAvailableBytes = 0;
    usize liveBytes = 0;
    usize peakBytes = 0;
    usize emergencyLiveBytes = 0;
    usize emergencyPeakBytes = 0;
    usize lastRejectedRequestBytes = 0;
    usize lastRejectedChargeBytes = 0;
    usize liveBytesAtLastRejection = 0;
    u64 successfulAllocations = 0;
    u64 emergencyAllocations = 0;
    u64 deallocations = 0;
    u64 failedAllocations = 0;
    u64 upstreamFailures = 0;
    u64 softLimitCrossings = 0;
    u64 hardLimitRejections = 0;
    u64 reserveProtectedRejections = 0;
    bool softLimitExceeded = false;
    std::array<MemoryCategorySnapshot, memoryCategoryCount> categories = emptyMemoryCategorySnapshots();
};

struct MemorySnapshot {
    MemoryLedgerSnapshot process;
    MemoryLedgerSnapshot service;
    MemoryLedgerSnapshot shard;
    MemoryLedgerSnapshot generation;
};

namespace detail {
struct MemoryBudgetGroupState;
class MemoryBudgetGroupAccess;
} // namespace detail

/** Shared process/service memory owner used to aggregate multiple shard Runtime instances. */
class MemoryBudgetGroup final {
public:
    [[nodiscard]] static Result<Ptr<MemoryBudgetGroup>>
    createProcess(MemoryBudgetLimits limits = {}, Ptr<MemoryResource> resource = {}) noexcept;

    [[nodiscard]] Result<Ptr<MemoryBudgetGroup>>
    createService(MemoryBudgetLimits limits = {}) const noexcept;

    [[nodiscard]] MemoryScope scope() const noexcept;
    [[nodiscard]] MemoryLedgerSnapshot snapshot() const noexcept;

    MemoryBudgetGroup(const MemoryBudgetGroup&) = delete;
    MemoryBudgetGroup& operator=(const MemoryBudgetGroup&) = delete;
    ~MemoryBudgetGroup();

private:
    friend class detail::MemoryBudgetGroupAccess;

    explicit MemoryBudgetGroup(Ptr<detail::MemoryBudgetGroupState> state) noexcept;

    Ptr<detail::MemoryBudgetGroupState> state_;
};

} // namespace luax
