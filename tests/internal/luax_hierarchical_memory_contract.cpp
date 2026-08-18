#include "luax/hierarchical_memory_resource.hpp"

#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax hierarchical-memory contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

class TrackingMemoryResource final : public luax::MemoryResource {
public:
    [[nodiscard]] std::size_t liveBytes() const noexcept {
        return liveBytes_;
    }

    void failAllocations(bool enabled) noexcept {
        failAllocations_ = enabled;
    }

private:
    [[nodiscard]] void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (failAllocations_) {
            throw std::runtime_error("injected hierarchical upstream failure");
        }
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_ += bytes;
        return result;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        require(bytes <= liveBytes_, "upstream deallocation exceeds live bytes");
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        liveBytes_ -= bytes;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    std::size_t liveBytes_ = 0;
    bool failAllocations_ = false;
};

using Ledger = luax::detail::MemoryBudgetLedger;
using Resource = luax::detail::HierarchicalMemoryResource;

[[nodiscard]] std::shared_ptr<Ledger> ledger(luax::MemoryScope scope, luax::MemoryBudgetLimits limits = {}) {
    return Resource::makeLedger(scope, limits);
}

[[nodiscard]] Resource::FixedLedgers fixed(const std::shared_ptr<Ledger>& process,
                                           const std::shared_ptr<Ledger>& service) {
    return Resource::FixedLedgers{process, service, ledger(luax::MemoryScope::shard),
                                  ledger(luax::MemoryScope::generation)};
}

} // namespace

int main() {
    auto upstream = std::make_shared<TrackingMemoryResource>();
    luax::MemoryBudgetLimits processLimits;
    processLimits.softLimitBytes = 1;
    auto process = ledger(luax::MemoryScope::process, processLimits);
    auto service = ledger(luax::MemoryScope::service);
    Resource first(upstream, fixed(process, service));
    Resource second(upstream, fixed(process, service));

    void* firstBlock = first.allocate(64, alignof(std::max_align_t));
    const luax::MemorySnapshot firstSnapshot = first.snapshot();
    const std::size_t physicalCharge = firstSnapshot.generation.liveBytes;
    require(physicalCharge > 64 && firstSnapshot.process.liveBytes == upstream->liveBytes() &&
                firstSnapshot.service.liveBytes == physicalCharge && firstSnapshot.shard.liveBytes == physicalCharge &&
                firstSnapshot.generation.liveBytes == physicalCharge && firstSnapshot.process.softLimitExceeded &&
                firstSnapshot.process.softLimitCrossings == 1,
            "one allocation atomically charges every fixed hierarchy level including physical metadata");

    void* secondBlock = second.allocate(32, alignof(std::max_align_t));
    const luax::MemorySnapshot secondSnapshot = second.snapshot();
    require(secondSnapshot.process.liveBytes == upstream->liveBytes() &&
                secondSnapshot.process.liveBytes > firstSnapshot.process.liveBytes &&
                secondSnapshot.service.liveBytes == secondSnapshot.process.liveBytes &&
                secondSnapshot.generation.liveBytes < secondSnapshot.process.liveBytes &&
                first.snapshot().generation.liveBytes == physicalCharge,
            "process and service aggregate sibling isolates while shard and generation remain independent");

    auto module = ledger(luax::MemoryScope::module);
    auto invocation = ledger(luax::MemoryScope::invocation);
    void* attributed = nullptr;
    {
        auto scope = first.scopedAttribution(module, invocation);
        attributed = first.allocate(48, alignof(std::max_align_t));
    }
    require(module->snapshot().liveBytes > 0 && invocation->snapshot().liveBytes > 0,
            "module and invocation retain the allocation origin after the active scope exits");
    first.deallocate(attributed, 48, alignof(std::max_align_t));
    require(module->snapshot().liveBytes == 0 && invocation->snapshot().liveBytes == 0,
            "delayed deallocation returns bytes to the original module and invocation ledgers");

    luax::MemoryBudgetLimits reserveLimits;
    reserveLimits.hardLimitBytes = physicalCharge;
    reserveLimits.emergencyReserveBytes = physicalCharge;
    auto reserveModule = ledger(luax::MemoryScope::module, reserveLimits);
    bool normalRejected = false;
    try {
        auto scope = first.scopedAttribution(reserveModule);
        (void)first.allocate(64, alignof(std::max_align_t));
    } catch (const std::bad_alloc&) {
        normalRejected = true;
    }
    const luax::MemoryLedgerSnapshot protectedSnapshot = reserveModule->snapshot();
    require(normalRejected && protectedSnapshot.liveBytes == 0 && protectedSnapshot.hardLimitRejections == 1 &&
                protectedSnapshot.reserveProtectedRejections == 1 &&
                protectedSnapshot.emergencyReserveAvailableBytes == physicalCharge,
            "normal allocation cannot consume the emergency reserve");

    void* emergencyBlock = nullptr;
    {
        auto scope = first.scopedAttribution(reserveModule, {}, true);
        emergencyBlock = first.allocate(64, alignof(std::max_align_t));
    }
    const luax::MemoryLedgerSnapshot emergencySnapshot = reserveModule->snapshot();
    require(emergencySnapshot.liveBytes == physicalCharge && emergencySnapshot.emergencyLiveBytes == physicalCharge &&
                emergencySnapshot.emergencyAllocations == 1 &&
                emergencySnapshot.liveBytes <= emergencySnapshot.hardLimitBytes,
            "explicit emergency allocation may consume reserve without crossing the hard limit");
    first.deallocate(emergencyBlock, 64, alignof(std::max_align_t));
    require(reserveModule->snapshot().liveBytes == 0 && reserveModule->snapshot().emergencyLiveBytes == 0,
            "emergency deallocation restores both live counters");

    auto failureModule = ledger(luax::MemoryScope::module);
    upstream->failAllocations(true);
    bool upstreamRejected = false;
    try {
        auto scope = first.scopedAttribution(failureModule);
        (void)first.allocate(24, alignof(std::max_align_t));
    } catch (const std::bad_alloc&) {
        upstreamRejected = true;
    }
    upstream->failAllocations(false);
    const luax::MemoryLedgerSnapshot failureSnapshot = failureModule->snapshot();
    require(upstreamRejected && failureSnapshot.liveBytes == 0 && failureSnapshot.failedAllocations == 1 &&
                failureSnapshot.upstreamFailures == 1 && failureSnapshot.hardLimitRejections == 0,
            "upstream failure records no logical charge and is distinct from a hard-limit rejection");

    const auto churn = [](Resource& resource, std::size_t bytes) {
        for (std::size_t index = 0; index < 1000; ++index) {
            void* block = resource.allocate(bytes, alignof(std::max_align_t));
            resource.deallocate(block, bytes, alignof(std::max_align_t));
        }
    };
    std::thread firstOwner(churn, std::ref(first), 40);
    std::thread secondOwner(churn, std::ref(second), 56);
    firstOwner.join();
    secondOwner.join();
    require(process->snapshot().liveBytes == first.snapshot().generation.liveBytes +
                                                        second.snapshot().generation.liveBytes,
            "shared process lock serializes sibling owner threads and preserves exact aggregate accounting");

    first.deallocate(firstBlock, 64, alignof(std::max_align_t));
    second.deallocate(secondBlock, 32, alignof(std::max_align_t));
    require(upstream->liveBytes() == 0 && process->snapshot().liveBytes == 0 && service->snapshot().liveBytes == 0 &&
                first.snapshot().generation.liveBytes == 0 && second.snapshot().generation.liveBytes == 0,
            "all hierarchy levels return to zero after sibling resources close");

    std::cout << "Luax hierarchical-memory contract passed\n";
    return 0;
}
