#pragma once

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

enum class MemoryScope : std::uint8_t {
    process,
    service,
    shard,
    generation,
    module,
    invocation,
};

/** Stable subsystem identity orthogonal to the process-to-invocation ledger hierarchy. */
enum class MemoryCategory : std::uint8_t {
    runtime,
    compiler,
    debugger,
    host,
};

inline constexpr std::size_t memoryCategoryCount = 4;

[[nodiscard]] constexpr std::string_view memoryCategoryName(MemoryCategory category) noexcept {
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

[[nodiscard]] constexpr std::size_t memoryCategoryIndex(MemoryCategory category) noexcept {
    return static_cast<std::size_t>(category);
}

struct MemoryCategorySnapshot {
    MemoryCategory category = MemoryCategory::runtime;
    std::size_t liveBytes = 0;
    std::size_t peakBytes = 0;
    std::uint64_t successfulAllocations = 0;
    std::uint64_t deallocations = 0;
    std::uint64_t failedAllocations = 0;
};

[[nodiscard]] constexpr std::array<MemoryCategorySnapshot, memoryCategoryCount>
emptyMemoryCategorySnapshots() noexcept {
    return {MemoryCategorySnapshot{MemoryCategory::runtime}, MemoryCategorySnapshot{MemoryCategory::compiler},
            MemoryCategorySnapshot{MemoryCategory::debugger}, MemoryCategorySnapshot{MemoryCategory::host}};
}

struct MemoryBudgetLimits {
    static constexpr std::size_t unlimited = std::numeric_limits<std::size_t>::max();

    std::size_t softLimitBytes = unlimited;
    std::size_t hardLimitBytes = unlimited;
    std::size_t emergencyReserveBytes = 0;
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
    std::size_t softLimitBytes = MemoryBudgetLimits::unlimited;
    std::size_t hardLimitBytes = MemoryBudgetLimits::unlimited;
    std::size_t normalLimitBytes = MemoryBudgetLimits::unlimited;
    std::size_t emergencyReserveBytes = 0;
    std::size_t emergencyReserveAvailableBytes = 0;
    std::size_t liveBytes = 0;
    std::size_t peakBytes = 0;
    std::size_t emergencyLiveBytes = 0;
    std::size_t emergencyPeakBytes = 0;
    std::size_t lastRejectedRequestBytes = 0;
    std::size_t lastRejectedChargeBytes = 0;
    std::size_t liveBytesAtLastRejection = 0;
    std::uint64_t successfulAllocations = 0;
    std::uint64_t emergencyAllocations = 0;
    std::uint64_t deallocations = 0;
    std::uint64_t failedAllocations = 0;
    std::uint64_t upstreamFailures = 0;
    std::uint64_t softLimitCrossings = 0;
    std::uint64_t hardLimitRejections = 0;
    std::uint64_t reserveProtectedRejections = 0;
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
    [[nodiscard]] static Result<std::shared_ptr<MemoryBudgetGroup>>
    createProcess(MemoryBudgetLimits limits = {}, std::shared_ptr<MemoryResource> resource = {}) noexcept;

    [[nodiscard]] Result<std::shared_ptr<MemoryBudgetGroup>>
    createService(MemoryBudgetLimits limits = {}) const noexcept;

    [[nodiscard]] MemoryScope scope() const noexcept;
    [[nodiscard]] MemoryLedgerSnapshot snapshot() const noexcept;

    MemoryBudgetGroup(const MemoryBudgetGroup&) = delete;
    MemoryBudgetGroup& operator=(const MemoryBudgetGroup&) = delete;
    ~MemoryBudgetGroup();

private:
    friend class detail::MemoryBudgetGroupAccess;

    explicit MemoryBudgetGroup(std::shared_ptr<detail::MemoryBudgetGroupState> state) noexcept;

    std::shared_ptr<detail::MemoryBudgetGroupState> state_;
};

} // namespace luax
