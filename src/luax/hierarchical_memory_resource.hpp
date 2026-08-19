#pragma once

#include <luax/Memory.hpp>

#include "runtime/allocation_domain_resource.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <memory_resource>
#include <mutex>

namespace luax::detail {

class HierarchicalMemoryResource;

class MemoryBudgetLedger final {
public:
    MemoryBudgetLedger(MemoryScope scope, MemoryBudgetLimits limits) noexcept : scope_(scope), limits_(limits) {}

    MemoryBudgetLedger(const MemoryBudgetLedger&) = delete;
    MemoryBudgetLedger& operator=(const MemoryBudgetLedger&) = delete;

    [[nodiscard]] MemoryLedgerSnapshot snapshot() const noexcept;

private:
    friend class HierarchicalMemoryResource;

    [[nodiscard]] MemoryLedgerSnapshot snapshotUnlocked() const noexcept;
    [[nodiscard]] std::size_t normalLimit() const noexcept;
    [[nodiscard]] bool rejects(std::size_t bytes, bool emergency) const noexcept;
    [[nodiscard]] bool protectsReserve(std::size_t bytes) const noexcept;
    void recordFailure(std::size_t requestBytes, std::size_t chargeBytes, MemoryCategory category, bool hardLimit,
                       bool reserveProtected, bool upstreamFailure) noexcept;
    void charge(std::size_t bytes, MemoryCategory category, bool emergency) noexcept;
    void uncharge(std::size_t bytes, MemoryCategory category, bool emergency) noexcept;

    struct CategoryState {
        std::size_t liveBytes = 0;
        std::size_t peakBytes = 0;
        std::uint64_t successfulAllocations = 0;
        std::uint64_t deallocations = 0;
        std::uint64_t failedAllocations = 0;
    };

    mutable std::mutex mutex_;
    MemoryScope scope_;
    MemoryBudgetLimits limits_;
    std::size_t liveBytes_ = 0;
    std::size_t peakBytes_ = 0;
    std::size_t emergencyLiveBytes_ = 0;
    std::size_t emergencyPeakBytes_ = 0;
    std::size_t lastRejectedRequestBytes_ = 0;
    std::size_t lastRejectedChargeBytes_ = 0;
    std::size_t liveBytesAtLastRejection_ = 0;
    std::uint64_t successfulAllocations_ = 0;
    std::uint64_t emergencyAllocations_ = 0;
    std::uint64_t deallocations_ = 0;
    std::uint64_t failedAllocations_ = 0;
    std::uint64_t upstreamFailures_ = 0;
    std::uint64_t softLimitCrossings_ = 0;
    std::uint64_t hardLimitRejections_ = 0;
    std::uint64_t reserveProtectedRejections_ = 0;
    std::array<CategoryState, memoryCategoryCount> categories_{};
};

class ScopedMemoryAttribution final {
public:
    ScopedMemoryAttribution(HierarchicalMemoryResource& resource, std::shared_ptr<MemoryBudgetLedger> module,
                            std::shared_ptr<MemoryBudgetLedger> invocation, bool emergency) noexcept;
    ScopedMemoryAttribution(const ScopedMemoryAttribution&) = delete;
    ScopedMemoryAttribution& operator=(const ScopedMemoryAttribution&) = delete;
    ScopedMemoryAttribution(ScopedMemoryAttribution&&) = delete;
    ScopedMemoryAttribution& operator=(ScopedMemoryAttribution&&) = delete;
    ~ScopedMemoryAttribution();

private:
    HierarchicalMemoryResource* resource_;
    std::shared_ptr<MemoryBudgetLedger> previousModule_;
    std::shared_ptr<MemoryBudgetLedger> previousInvocation_;
    bool previousEmergency_ = false;
};

class HierarchicalMemoryResource final : public MemoryResource, public Lua::AllocationDomainResource {
public:
    using FixedLedgers = std::array<std::shared_ptr<MemoryBudgetLedger>, 4>;

    HierarchicalMemoryResource(std::shared_ptr<MemoryResource> upstream, FixedLedgers ledgers) noexcept;

    HierarchicalMemoryResource(const HierarchicalMemoryResource&) = delete;
    HierarchicalMemoryResource& operator=(const HierarchicalMemoryResource&) = delete;

    [[nodiscard]] static std::shared_ptr<MemoryBudgetLedger> makeLedger(MemoryScope scope, MemoryBudgetLimits limits);
    [[nodiscard]] ScopedMemoryAttribution scopedAttribution(std::shared_ptr<MemoryBudgetLedger> module = {},
                                                            std::shared_ptr<MemoryBudgetLedger> invocation = {},
                                                            bool emergency = false) noexcept;
    void beginOperation() noexcept;
    [[nodiscard]] MemorySnapshot snapshot() const noexcept;
    [[nodiscard]] std::shared_ptr<MemoryBudgetLedger> generationLedger() const noexcept;
    [[nodiscard]] std::shared_ptr<MemoryBudgetLedger> lastRejectedLedger() const noexcept;

    [[nodiscard]] void* allocateInDomain(std::size_t bytes, std::size_t alignment,
                                         Lua::AllocationDomain domain) override;
    void deallocateInDomain(void* pointer, std::size_t bytes, std::size_t alignment,
                            Lua::AllocationDomain domain) override;

private:
    friend class ScopedMemoryAttribution;

    struct AllocationHeader;
    struct NodeSet;

    void restoreAttribution(std::shared_ptr<MemoryBudgetLedger> module, std::shared_ptr<MemoryBudgetLedger> invocation,
                            bool emergency) noexcept;
    [[nodiscard]] NodeSet currentNodes() const noexcept;
    [[nodiscard]] NodeSet nodesForDeallocation(const std::shared_ptr<MemoryBudgetLedger>& module,
                                               const std::shared_ptr<MemoryBudgetLedger>& invocation) const noexcept;
    [[nodiscard]] void* allocateCategorized(std::size_t bytes, std::size_t alignment, MemoryCategory category);
    void deallocateCategorized(void* pointer, std::size_t bytes, std::size_t alignment, MemoryCategory category);
    [[nodiscard]] void* do_allocate(std::size_t bytes, std::size_t alignment) override;
    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override;
    [[nodiscard]] bool do_is_equal(const MemoryResource& other) const noexcept override;

    std::shared_ptr<MemoryResource> ownedUpstream_;
    MemoryResource* upstream_;
    FixedLedgers fixedLedgers_;
    std::shared_ptr<MemoryBudgetLedger> currentModule_;
    std::shared_ptr<MemoryBudgetLedger> currentInvocation_;
    std::shared_ptr<MemoryBudgetLedger> lastRejectedLedger_;
    bool emergency_ = false;
};

struct MemoryBudgetGroupState final {
    MemoryScope scope = MemoryScope::process;
    std::shared_ptr<MemoryResource> upstream;
    std::shared_ptr<MemoryBudgetLedger> process;
    std::shared_ptr<MemoryBudgetLedger> service;
};

class MemoryBudgetGroupAccess final {
public:
    [[nodiscard]] static const MemoryBudgetGroupState& state(const MemoryBudgetGroup& group) noexcept {
        return *group.state_;
    }
};

} // namespace luax::detail
