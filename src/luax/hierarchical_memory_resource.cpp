#include "luax/hierarchical_memory_resource.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <utility>

namespace luax::detail {

namespace {

[[nodiscard]] std::uint64_t increment(std::uint64_t value) noexcept {
    return value == std::numeric_limits<std::uint64_t>::max() ? value : value + 1;
}

[[nodiscard]] std::size_t reserveAvailable(const MemoryBudgetLimits& limits, std::size_t liveBytes) noexcept {
    if (limits.hardLimitBytes == MemoryBudgetLimits::unlimited || liveBytes >= limits.hardLimitBytes) {
        return 0;
    }
    return std::min(limits.emergencyReserveBytes, limits.hardLimitBytes - liveBytes);
}

[[nodiscard]] constexpr MemoryCategory categoryForDomain(Lua::AllocationDomain domain) noexcept {
    switch (domain) {
    case Lua::AllocationDomain::Runtime:
        return MemoryCategory::runtime;
    case Lua::AllocationDomain::Compiler:
        return MemoryCategory::compiler;
    case Lua::AllocationDomain::Debugger:
        return MemoryCategory::debugger;
    case Lua::AllocationDomain::Host:
        return MemoryCategory::host;
    }
    return MemoryCategory::runtime;
}

} // namespace

std::size_t MemoryBudgetLedger::normalLimit() const noexcept {
    if (limits_.hardLimitBytes == MemoryBudgetLimits::unlimited) {
        return MemoryBudgetLimits::unlimited;
    }
    return limits_.hardLimitBytes - limits_.emergencyReserveBytes;
}

bool MemoryBudgetLedger::rejects(std::size_t bytes, bool emergency) const noexcept {
    const std::size_t limit = emergency ? limits_.hardLimitBytes : normalLimit();
    return limit != MemoryBudgetLimits::unlimited && (liveBytes_ > limit || bytes > limit - liveBytes_);
}

bool MemoryBudgetLedger::protectsReserve(std::size_t bytes) const noexcept {
    if (limits_.hardLimitBytes == MemoryBudgetLimits::unlimited || liveBytes_ > limits_.hardLimitBytes) {
        return false;
    }
    return bytes <= limits_.hardLimitBytes - liveBytes_;
}

void MemoryBudgetLedger::recordFailure(std::size_t requestBytes, std::size_t chargeBytes, MemoryCategory category,
                                       bool hardLimit, bool reserveProtected, bool upstreamFailure) noexcept {
    lastRejectedRequestBytes_ = requestBytes;
    lastRejectedChargeBytes_ = chargeBytes;
    liveBytesAtLastRejection_ = liveBytes_;
    failedAllocations_ = increment(failedAllocations_);
    CategoryState& categoryState = categories_[memoryCategoryIndex(category)];
    categoryState.failedAllocations = increment(categoryState.failedAllocations);
    if (hardLimit) {
        hardLimitRejections_ = increment(hardLimitRejections_);
    }
    if (reserveProtected) {
        reserveProtectedRejections_ = increment(reserveProtectedRejections_);
    }
    if (upstreamFailure) {
        upstreamFailures_ = increment(upstreamFailures_);
    }
}

void MemoryBudgetLedger::charge(std::size_t bytes, MemoryCategory category, bool emergency) noexcept {
    const bool belowSoftLimit =
        limits_.softLimitBytes == MemoryBudgetLimits::unlimited || liveBytes_ <= limits_.softLimitBytes;
    liveBytes_ += bytes;
    peakBytes_ = std::max(peakBytes_, liveBytes_);
    successfulAllocations_ = increment(successfulAllocations_);
    CategoryState& categoryState = categories_[memoryCategoryIndex(category)];
    categoryState.liveBytes += bytes;
    categoryState.peakBytes = std::max(categoryState.peakBytes, categoryState.liveBytes);
    categoryState.successfulAllocations = increment(categoryState.successfulAllocations);
    if (emergency) {
        emergencyLiveBytes_ += bytes;
        emergencyPeakBytes_ = std::max(emergencyPeakBytes_, emergencyLiveBytes_);
        emergencyAllocations_ = increment(emergencyAllocations_);
    }
    if (belowSoftLimit && limits_.softLimitBytes != MemoryBudgetLimits::unlimited &&
        liveBytes_ > limits_.softLimitBytes) {
        softLimitCrossings_ = increment(softLimitCrossings_);
    }
}

void MemoryBudgetLedger::uncharge(std::size_t bytes, MemoryCategory category, bool emergency) noexcept {
    CategoryState& categoryState = categories_[memoryCategoryIndex(category)];
    if (bytes > liveBytes_ || bytes > categoryState.liveBytes || (emergency && bytes > emergencyLiveBytes_)) {
        std::terminate();
    }
    liveBytes_ -= bytes;
    categoryState.liveBytes -= bytes;
    categoryState.deallocations = increment(categoryState.deallocations);
    if (emergency) {
        emergencyLiveBytes_ -= bytes;
    }
    deallocations_ = increment(deallocations_);
}

MemoryLedgerSnapshot MemoryBudgetLedger::snapshotUnlocked() const noexcept {
    const std::size_t normal = normalLimit();
    MemoryLedgerSnapshot snapshot{scope_,
                                  limits_.softLimitBytes,
                                  limits_.hardLimitBytes,
                                  normal,
                                  limits_.emergencyReserveBytes,
                                  reserveAvailable(limits_, liveBytes_),
                                  liveBytes_,
                                  peakBytes_,
                                  emergencyLiveBytes_,
                                  emergencyPeakBytes_,
                                  lastRejectedRequestBytes_,
                                  lastRejectedChargeBytes_,
                                  liveBytesAtLastRejection_,
                                  successfulAllocations_,
                                  emergencyAllocations_,
                                  deallocations_,
                                  failedAllocations_,
                                  upstreamFailures_,
                                  softLimitCrossings_,
                                  hardLimitRejections_,
                                  reserveProtectedRejections_,
                                  limits_.softLimitBytes != MemoryBudgetLimits::unlimited &&
                                      liveBytes_ > limits_.softLimitBytes};
    for (std::size_t index = 0; index < categories_.size(); ++index) {
        const CategoryState& category = categories_[index];
        MemoryCategorySnapshot& published = snapshot.categories[index];
        published.liveBytes = category.liveBytes;
        published.peakBytes = category.peakBytes;
        published.successfulAllocations = category.successfulAllocations;
        published.deallocations = category.deallocations;
        published.failedAllocations = category.failedAllocations;
    }
    return snapshot;
}

MemoryLedgerSnapshot MemoryBudgetLedger::snapshot() const noexcept {
    std::scoped_lock lock(mutex_);
    return snapshotUnlocked();
}

struct HierarchicalMemoryResource::NodeSet {
    std::array<std::shared_ptr<MemoryBudgetLedger>, 6> nodes;
    std::size_t count = 0;
};

struct alignas(std::max_align_t) HierarchicalMemoryResource::AllocationHeader {
    static constexpr std::uint64_t liveCookie = 0x4c555841584d454dULL;

    std::uint64_t cookie = liveCookie;
    void* upstreamPointer = nullptr;
    std::size_t upstreamBytes = 0;
    std::size_t upstreamAlignment = 0;
    std::size_t requestBytes = 0;
    std::size_t requestAlignment = 0;
    std::shared_ptr<MemoryBudgetLedger> module;
    std::shared_ptr<MemoryBudgetLedger> invocation;
    MemoryCategory category = MemoryCategory::runtime;
    bool emergency = false;
};

ScopedMemoryAttribution::ScopedMemoryAttribution(HierarchicalMemoryResource& resource,
                                                 std::shared_ptr<MemoryBudgetLedger> module,
                                                 std::shared_ptr<MemoryBudgetLedger> invocation,
                                                 bool emergency) noexcept
    : resource_(&resource), previousModule_(std::move(resource.currentModule_)),
      previousInvocation_(std::move(resource.currentInvocation_)), previousEmergency_(resource.emergency_) {
    resource.currentModule_ = std::move(module);
    resource.currentInvocation_ = std::move(invocation);
    resource.emergency_ = emergency;
}

ScopedMemoryAttribution::~ScopedMemoryAttribution() {
    resource_->restoreAttribution(std::move(previousModule_), std::move(previousInvocation_), previousEmergency_);
}

HierarchicalMemoryResource::HierarchicalMemoryResource(std::shared_ptr<MemoryResource> upstream,
                                                       FixedLedgers ledgers) noexcept
    : ownedUpstream_(std::move(upstream)),
      upstream_(ownedUpstream_ != nullptr ? ownedUpstream_.get() : std::pmr::new_delete_resource()),
      fixedLedgers_(std::move(ledgers)) {}

std::shared_ptr<MemoryBudgetLedger> HierarchicalMemoryResource::makeLedger(MemoryScope scope,
                                                                           MemoryBudgetLimits limits) {
    return std::make_shared<MemoryBudgetLedger>(scope, limits);
}

ScopedMemoryAttribution HierarchicalMemoryResource::scopedAttribution(std::shared_ptr<MemoryBudgetLedger> module,
                                                                      std::shared_ptr<MemoryBudgetLedger> invocation,
                                                                      bool emergency) noexcept {
    return ScopedMemoryAttribution(*this, std::move(module), std::move(invocation), emergency);
}

void HierarchicalMemoryResource::beginOperation() noexcept {
    lastRejectedLedger_.reset();
}

void HierarchicalMemoryResource::restoreAttribution(std::shared_ptr<MemoryBudgetLedger> module,
                                                    std::shared_ptr<MemoryBudgetLedger> invocation,
                                                    bool emergency) noexcept {
    currentModule_ = std::move(module);
    currentInvocation_ = std::move(invocation);
    emergency_ = emergency;
}

HierarchicalMemoryResource::NodeSet HierarchicalMemoryResource::currentNodes() const noexcept {
    return nodesForDeallocation(currentModule_, currentInvocation_);
}

HierarchicalMemoryResource::NodeSet
HierarchicalMemoryResource::nodesForDeallocation(const std::shared_ptr<MemoryBudgetLedger>& module,
                                                 const std::shared_ptr<MemoryBudgetLedger>& invocation) const noexcept {
    NodeSet result;
    for (const std::shared_ptr<MemoryBudgetLedger>& ledger : fixedLedgers_) {
        result.nodes[result.count++] = ledger;
    }
    if (module != nullptr) {
        result.nodes[result.count++] = module;
    }
    if (invocation != nullptr) {
        result.nodes[result.count++] = invocation;
    }
    return result;
}

MemorySnapshot HierarchicalMemoryResource::snapshot() const noexcept {
    std::array<std::unique_lock<std::mutex>, 4> locks;
    for (std::size_t index = 0; index < fixedLedgers_.size(); ++index) {
        locks[index] = std::unique_lock(fixedLedgers_[index]->mutex_);
    }
    return MemorySnapshot{fixedLedgers_[0]->snapshotUnlocked(), fixedLedgers_[1]->snapshotUnlocked(),
                          fixedLedgers_[2]->snapshotUnlocked(), fixedLedgers_[3]->snapshotUnlocked()};
}

std::shared_ptr<MemoryBudgetLedger> HierarchicalMemoryResource::generationLedger() const noexcept {
    return fixedLedgers_[3];
}

std::shared_ptr<MemoryBudgetLedger> HierarchicalMemoryResource::lastRejectedLedger() const noexcept {
    return lastRejectedLedger_;
}

void* HierarchicalMemoryResource::allocateInDomain(std::size_t bytes, std::size_t alignment,
                                                   Lua::AllocationDomain domain) {
    return allocateCategorized(bytes, alignment, categoryForDomain(domain));
}

void HierarchicalMemoryResource::deallocateInDomain(void* pointer, std::size_t bytes, std::size_t alignment,
                                                    Lua::AllocationDomain domain) {
    deallocateCategorized(pointer, bytes, alignment, categoryForDomain(domain));
}

void* HierarchicalMemoryResource::allocateCategorized(std::size_t bytes, std::size_t alignment,
                                                      MemoryCategory category) {
    NodeSet ledgers = currentNodes();
    std::array<std::unique_lock<std::mutex>, 6> locks;
    for (std::size_t index = 0; index < ledgers.count; ++index) {
        locks[index] = std::unique_lock(ledgers.nodes[index]->mutex_);
    }

    const std::size_t effectiveAlignment = std::max(alignment, alignof(AllocationHeader));
    if (!std::has_single_bit(effectiveAlignment) ||
        bytes > std::numeric_limits<std::size_t>::max() - sizeof(AllocationHeader) - (effectiveAlignment - 1)) {
        for (std::size_t index = 0; index < ledgers.count; ++index) {
            ledgers.nodes[index]->recordFailure(bytes, 0, category, false, false, false);
        }
        lastRejectedLedger_ = ledgers.nodes[ledgers.count - 1];
        throw std::bad_alloc();
    }
    const std::size_t chargeBytes = sizeof(AllocationHeader) + bytes + (effectiveAlignment - 1);

    std::shared_ptr<MemoryBudgetLedger> limitingLedger;
    for (std::size_t index = 0; index < ledgers.count; ++index) {
        if (ledgers.nodes[index]->rejects(chargeBytes, emergency_)) {
            limitingLedger = ledgers.nodes[index];
        }
    }
    if (limitingLedger != nullptr) {
        for (std::size_t index = 0; index < ledgers.count; ++index) {
            const bool rejected = ledgers.nodes[index]->rejects(chargeBytes, emergency_);
            const bool protectedReserve = rejected && !emergency_ && ledgers.nodes[index]->protectsReserve(chargeBytes);
            ledgers.nodes[index]->recordFailure(bytes, chargeBytes, category, rejected, protectedReserve, false);
        }
        lastRejectedLedger_ = std::move(limitingLedger);
        throw std::bad_alloc();
    }

    void* upstreamPointer = nullptr;
    try {
        upstreamPointer = upstream_->allocate(chargeBytes, effectiveAlignment);
    } catch (...) {
        for (std::size_t index = 0; index < ledgers.count; ++index) {
            ledgers.nodes[index]->recordFailure(bytes, chargeBytes, category, false, false, true);
        }
        lastRejectedLedger_ = ledgers.nodes[ledgers.count - 1];
        throw std::bad_alloc();
    }
    if (upstreamPointer == nullptr) {
        for (std::size_t index = 0; index < ledgers.count; ++index) {
            ledgers.nodes[index]->recordFailure(bytes, chargeBytes, category, false, false, true);
        }
        lastRejectedLedger_ = ledgers.nodes[ledgers.count - 1];
        throw std::bad_alloc();
    }

    void* aligned = static_cast<std::byte*>(upstreamPointer) + sizeof(AllocationHeader);
    std::size_t space = chargeBytes - sizeof(AllocationHeader);
    if (std::align(effectiveAlignment, bytes, aligned, space) == nullptr) {
        try {
            upstream_->deallocate(upstreamPointer, chargeBytes, effectiveAlignment);
        } catch (...) {
            std::terminate();
        }
        for (std::size_t index = 0; index < ledgers.count; ++index) {
            ledgers.nodes[index]->recordFailure(bytes, chargeBytes, category, false, false, false);
        }
        lastRejectedLedger_ = ledgers.nodes[ledgers.count - 1];
        throw std::bad_alloc();
    }

    auto* header = reinterpret_cast<AllocationHeader*>(static_cast<std::byte*>(aligned) - sizeof(AllocationHeader));
    std::construct_at(header,
                      AllocationHeader{AllocationHeader::liveCookie, upstreamPointer, chargeBytes, effectiveAlignment,
                                       bytes, alignment, currentModule_, currentInvocation_, category, emergency_});
    for (std::size_t index = 0; index < ledgers.count; ++index) {
        ledgers.nodes[index]->charge(chargeBytes, category, emergency_);
    }
    return aligned;
}

void HierarchicalMemoryResource::deallocateCategorized(void* pointer, std::size_t bytes, std::size_t alignment,
                                                       MemoryCategory category) {
    if (pointer == nullptr) {
        return;
    }
    auto* header = reinterpret_cast<AllocationHeader*>(static_cast<std::byte*>(pointer) - sizeof(AllocationHeader));
    if (header->cookie != AllocationHeader::liveCookie || header->requestBytes != bytes ||
        header->requestAlignment != alignment || header->category != category) {
        std::terminate();
    }

    void* upstreamPointer = header->upstreamPointer;
    const std::size_t chargeBytes = header->upstreamBytes;
    const std::size_t upstreamAlignment = header->upstreamAlignment;
    const MemoryCategory allocationCategory = header->category;
    const bool emergency = header->emergency;
    std::shared_ptr<MemoryBudgetLedger> module = header->module;
    std::shared_ptr<MemoryBudgetLedger> invocation = header->invocation;
    NodeSet ledgers = nodesForDeallocation(module, invocation);
    std::array<std::unique_lock<std::mutex>, 6> locks;
    for (std::size_t index = 0; index < ledgers.count; ++index) {
        locks[index] = std::unique_lock(ledgers.nodes[index]->mutex_);
    }

    header->cookie = 0;
    std::destroy_at(header);
    try {
        upstream_->deallocate(upstreamPointer, chargeBytes, upstreamAlignment);
    } catch (...) {
        std::terminate();
    }
    for (std::size_t index = 0; index < ledgers.count; ++index) {
        ledgers.nodes[index]->uncharge(chargeBytes, allocationCategory, emergency);
    }
}

void* HierarchicalMemoryResource::do_allocate(std::size_t bytes, std::size_t alignment) {
    return allocateCategorized(bytes, alignment, MemoryCategory::runtime);
}

void HierarchicalMemoryResource::do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) {
    deallocateCategorized(pointer, bytes, alignment, MemoryCategory::runtime);
}

bool HierarchicalMemoryResource::do_is_equal(const MemoryResource& other) const noexcept {
    return this == std::addressof(other);
}

} // namespace luax::detail
