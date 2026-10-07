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

/** Isolate 使用的 C++ 分配边界。 */
using MemoryResource = std::pmr::memory_resource;

enum class MemoryScope : u8 {
    process,
    service,
    shard,
    generation,
    module,
    invocation,
};

/** 稳定的子系统标识，与进程到调用的分层账本相互独立。 */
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
} // 命名空间 detail

/** 共享的进程或服务内存所有者，用于汇总多个分片 Runtime 实例。 */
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

} // 命名空间 luax
