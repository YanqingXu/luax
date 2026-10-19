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
    [[nodiscard]] luax::usize normalLimit() const noexcept;
    [[nodiscard]] bool rejects(luax::usize bytes, bool emergency) const noexcept;
    [[nodiscard]] bool protectsReserve(luax::usize bytes) const noexcept;
    void recordFailure(luax::usize requestBytes, luax::usize chargeBytes, MemoryCategory category, bool hardLimit,
                       bool reserveProtected, bool upstreamFailure) noexcept;
    void charge(luax::usize bytes, MemoryCategory category, bool emergency) noexcept;
    void uncharge(luax::usize bytes, MemoryCategory category, bool emergency) noexcept;

    struct CategoryState {
        luax::usize liveBytes = 0;
        luax::usize peakBytes = 0;
        luax::u64 successfulAllocations = 0;
        luax::u64 deallocations = 0;
        luax::u64 failedAllocations = 0;
    };

    mutable luax::Mtx mutex_;
    MemoryScope scope_;
    MemoryBudgetLimits limits_;
    luax::usize liveBytes_ = 0;
    luax::usize peakBytes_ = 0;
    luax::usize emergencyLiveBytes_ = 0;
    luax::usize emergencyPeakBytes_ = 0;
    luax::usize lastRejectedRequestBytes_ = 0;
    luax::usize lastRejectedChargeBytes_ = 0;
    luax::usize liveBytesAtLastRejection_ = 0;
    luax::u64 successfulAllocations_ = 0;
    luax::u64 emergencyAllocations_ = 0;
    luax::u64 deallocations_ = 0;
    luax::u64 failedAllocations_ = 0;
    luax::u64 upstreamFailures_ = 0;
    luax::u64 softLimitCrossings_ = 0;
    luax::u64 hardLimitRejections_ = 0;
    luax::u64 reserveProtectedRejections_ = 0;
    luax::Arr<CategoryState, memoryCategoryCount> categories_{};
};

class ScopedMemoryAttribution final {
public:
    ScopedMemoryAttribution(HierarchicalMemoryResource& resource, luax::Ptr<MemoryBudgetLedger> module,
                            luax::Ptr<MemoryBudgetLedger> invocation, bool emergency) noexcept;
    ScopedMemoryAttribution(const ScopedMemoryAttribution&) = delete;
    ScopedMemoryAttribution& operator=(const ScopedMemoryAttribution&) = delete;
    ScopedMemoryAttribution(ScopedMemoryAttribution&&) = delete;
    ScopedMemoryAttribution& operator=(ScopedMemoryAttribution&&) = delete;
    ~ScopedMemoryAttribution();

private:
    HierarchicalMemoryResource* resource_;
    luax::Ptr<MemoryBudgetLedger> previousModule_;
    luax::Ptr<MemoryBudgetLedger> previousInvocation_;
    bool previousEmergency_ = false;
};

class HierarchicalMemoryResource final : public MemoryResource, public luax::core::AllocationDomainResource {
public:
    using FixedLedgers = luax::Arr<luax::Ptr<MemoryBudgetLedger>, 4>;

    HierarchicalMemoryResource(luax::Ptr<MemoryResource> upstream, FixedLedgers ledgers) noexcept;

    HierarchicalMemoryResource(const HierarchicalMemoryResource&) = delete;
    HierarchicalMemoryResource& operator=(const HierarchicalMemoryResource&) = delete;

    [[nodiscard]] static luax::Ptr<MemoryBudgetLedger> makeLedger(MemoryScope scope, MemoryBudgetLimits limits);
    [[nodiscard]] ScopedMemoryAttribution scopedAttribution(luax::Ptr<MemoryBudgetLedger> module = {},
                                                            luax::Ptr<MemoryBudgetLedger> invocation = {},
                                                            bool emergency = false) noexcept;
    void beginOperation() noexcept;
    [[nodiscard]] MemorySnapshot snapshot() const noexcept;
    [[nodiscard]] luax::Ptr<MemoryBudgetLedger> generationLedger() const noexcept;
    [[nodiscard]] luax::Ptr<MemoryBudgetLedger> lastRejectedLedger() const noexcept;

    [[nodiscard]] void* allocateInDomain(luax::usize bytes, luax::usize alignment,
                                         luax::core::AllocationDomain domain) override;
    void deallocateInDomain(void* pointer, luax::usize bytes, luax::usize alignment,
                            luax::core::AllocationDomain domain) override;

private:
    friend class ScopedMemoryAttribution;

    struct AllocationHeader;
    struct NodeSet;

    void restoreAttribution(luax::Ptr<MemoryBudgetLedger> module, luax::Ptr<MemoryBudgetLedger> invocation,
                            bool emergency) noexcept;
    [[nodiscard]] NodeSet currentNodes() const noexcept;
    [[nodiscard]] NodeSet nodesForDeallocation(const luax::Ptr<MemoryBudgetLedger>& module,
                                               const luax::Ptr<MemoryBudgetLedger>& invocation) const noexcept;
    [[nodiscard]] void* allocateCategorized(luax::usize bytes, luax::usize alignment, MemoryCategory category);
    void deallocateCategorized(void* pointer, luax::usize bytes, luax::usize alignment, MemoryCategory category);
    [[nodiscard]] void* do_allocate(luax::usize bytes, luax::usize alignment) override;
    void do_deallocate(void* pointer, luax::usize bytes, luax::usize alignment) override;
    [[nodiscard]] bool do_is_equal(const MemoryResource& other) const noexcept override;

    luax::Ptr<MemoryResource> ownedUpstream_;
    MemoryResource* upstream_;
    FixedLedgers fixedLedgers_;
    luax::Ptr<MemoryBudgetLedger> currentModule_;
    luax::Ptr<MemoryBudgetLedger> currentInvocation_;
    luax::Ptr<MemoryBudgetLedger> lastRejectedLedger_;
    bool emergency_ = false;
};

struct MemoryBudgetGroupState final {
    MemoryScope scope = MemoryScope::process;
    luax::Ptr<MemoryResource> upstream;
    luax::Ptr<MemoryBudgetLedger> process;
    luax::Ptr<MemoryBudgetLedger> service;
};

class MemoryBudgetGroupAccess final {
public:
    [[nodiscard]] static const MemoryBudgetGroupState& state(const MemoryBudgetGroup& group) noexcept {
        return *group.state_;
    }
};

} // 命名空间 luax::detail
