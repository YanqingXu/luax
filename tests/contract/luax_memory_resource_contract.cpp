#include <luax/Runtime.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax memory-resource contract failed: " << message << '\n';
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

    [[nodiscard]] std::size_t peakBytes() const noexcept {
        return peakBytes_;
    }

    [[nodiscard]] std::uint64_t allocations() const noexcept {
        return allocations_;
    }

    [[nodiscard]] std::uint64_t deallocations() const noexcept {
        return deallocations_;
    }

    void failAllocations(bool enabled) noexcept {
        failAllocations_ = enabled;
    }

private:
    [[nodiscard]] void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (failAllocations_) {
            throw std::runtime_error("injected upstream allocation failure");
        }
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_ += bytes;
        peakBytes_ = std::max(peakBytes_, liveBytes_);
        ++allocations_;
        return result;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        require(bytes <= liveBytes_, "upstream deallocation size exceeds live bytes");
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        liveBytes_ -= bytes;
        ++deallocations_;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    std::size_t liveBytes_ = 0;
    std::size_t peakBytes_ = 0;
    std::uint64_t allocations_ = 0;
    std::uint64_t deallocations_ = 0;
    bool failAllocations_ = false;
};

} // namespace

int main() {
    static_assert(std::is_same_v<luax::MemoryResource, std::pmr::memory_resource>);
    static_assert(std::is_copy_constructible_v<luax::MemoryBudgetLimits>);
    static_assert(std::is_copy_constructible_v<luax::MemoryLimits>);
    static_assert(std::is_trivially_copyable_v<luax::MemoryLedgerSnapshot>);
    static_assert(std::is_trivially_copyable_v<luax::MemorySnapshot>);
    static_assert(std::is_same_v<decltype(luax::RuntimeConfig::memoryResource), std::shared_ptr<luax::MemoryResource>>);
    static_assert(std::is_same_v<decltype(luax::RuntimeConfig::memoryBudget),
                                 std::shared_ptr<luax::MemoryBudgetGroup>>);
    static_assert(std::is_same_v<decltype(luax::RuntimeConfig::memory), luax::MemoryLimits>);

    std::size_t baselineLiveBytes = 0;
    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        std::weak_ptr<TrackingMemoryResource> weakUpstream = upstream;
        luax::RuntimeConfig config;
        config.memoryResource = upstream;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "runtime accepts an owned C++ memory resource");
        std::unique_ptr<luax::Runtime> runtime = std::move(*created);
        upstream.reset();
        require(!weakUpstream.expired(), "runtime retains the configured memory resource");

        auto isolate = runtime->createIsolate();
        require(isolate.has_value(), "resource-backed isolate creation");
        auto initial = isolate->memorySnapshot();
        require(initial && initial->process.scope == luax::MemoryScope::process &&
                    initial->service.scope == luax::MemoryScope::service &&
                    initial->shard.scope == luax::MemoryScope::shard &&
                    initial->generation.scope == luax::MemoryScope::generation &&
                    initial->generation.hardLimitBytes == luax::MemoryBudgetLimits::unlimited &&
                    initial->generation.liveBytes > 0 &&
                    initial->generation.peakBytes >= initial->generation.liveBytes &&
                    initial->generation.successfulAllocations > 0,
                "initial process/service/shard/generation ledger snapshot");
        auto observedUpstream = weakUpstream.lock();
        require(observedUpstream && observedUpstream->liveBytes() == initial->process.liveBytes &&
                    observedUpstream->allocations() == initial->process.successfulAllocations &&
                    initial->process.liveBytes == initial->service.liveBytes &&
                    initial->service.liveBytes == initial->generation.liveBytes,
                "top-level typed ledgers match the configured upstream resource");
        baselineLiveBytes = initial->generation.liveBytes;

        auto secondIsolate = runtime->createIsolate();
        require(secondIsolate.has_value(), "second resource-backed isolate creation");
        auto secondInitial = secondIsolate->memorySnapshot();
        auto aggregateAfterSecond = isolate->memorySnapshot();
        require(secondInitial && aggregateAfterSecond &&
                    observedUpstream->liveBytes() == aggregateAfterSecond->process.liveBytes &&
                    aggregateAfterSecond->process.liveBytes == aggregateAfterSecond->service.liveBytes &&
                    aggregateAfterSecond->process.liveBytes ==
                        aggregateAfterSecond->generation.liveBytes + secondInitial->generation.liveBytes &&
                    aggregateAfterSecond->generation.liveBytes == initial->generation.liveBytes,
                "process/service aggregate sibling isolates while generation ledgers remain independent");

        auto module = isolate->compile(R"lua(
            function finite(n)
                local total = 0
                for i = 1, n do total = total + i end
                return total
            end
            function spin() while true do end end
            return 17
        )lua",
                                       "=(memory-resource)");
        require(module.has_value(), "resource-backed compilation");
        auto moduleMemory = isolate->moduleMemorySnapshot(*module);
        require(moduleMemory && moduleMemory->scope == luax::MemoryScope::module && moduleMemory->liveBytes > 0 &&
                    moduleMemory->successfulAllocations > 0,
                "module compilation is attributed to a stable module ledger");
        require(isolate->call(*module).has_value(), "resource-backed module initialization");
        auto invocationMemory = isolate->lastInvocationMemorySnapshot();
        require(invocationMemory && invocationMemory->scope == luax::MemoryScope::invocation &&
                    invocationMemory->successfulAllocations > 0,
                "module execution publishes its invocation ledger");
        auto finite = isolate->findFunction(*module, "finite");
        auto spin = isolate->findFunction(*module, "spin");
        require(finite && spin, "resource-backed function lookup");

        auto afterCompile = isolate->memorySnapshot();
        require(afterCompile && afterCompile->generation.liveBytes >= initial->generation.liveBytes &&
                    afterCompile->generation.peakBytes >= afterCompile->generation.liveBytes &&
                    afterCompile->generation.successfulAllocations > initial->generation.successfulAllocations,
                "allocator-aware compiler, VM, standard-library, and GC allocations enter the isolate ledger");
        auto secondUnchanged = secondIsolate->memorySnapshot();
        require(secondUnchanged && secondUnchanged->generation.liveBytes == secondInitial->generation.liveBytes &&
                    secondUnchanged->generation.peakBytes == secondInitial->generation.peakBytes &&
                    secondUnchanged->generation.successfulAllocations ==
                        secondInitial->generation.successfulAllocations &&
                    secondUnchanged->generation.deallocations == secondInitial->generation.deallocations,
                "one isolate cannot mutate another generation ledger");
        require(secondIsolate->close().has_value(), "second resource-backed isolate close");
        require(observedUpstream->liveBytes() == afterCompile->generation.liveBytes,
                "closing one isolate returns only that isolate's resource-owned bytes");

        std::optional<luax::ErrorCode> reentryCode;
        luax::ExecutionOptions observed;
        observed.observerInterval = 1;
        observed.observer = luax::ExecutionObserver([&](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
            auto nested = isolate->memorySnapshot();
            if (!nested) {
                reentryCode = nested.error().code();
            }
            return luax::SafepointAction::cancel_execution;
        });
        auto stopped = isolate->call(*spin, {}, std::move(observed));
        require(!stopped && stopped.error().stopReason() == luax::StopReason::cancelled &&
                    reentryCode == luax::ErrorCode::invalid_state,
                "memory observation cannot re-enter an active execution callback");

        std::optional<luax::ErrorCode> wrongThreadCode;
        std::thread foreign([copy = *isolate, &wrongThreadCode] {
            auto snapshot = copy.memorySnapshot();
            if (!snapshot) {
                wrongThreadCode = snapshot.error().code();
            }
        });
        foreign.join();
        require(wrongThreadCode == luax::ErrorCode::wrong_thread, "memory snapshot remains owner-thread only");

        require(isolate->close().has_value(), "resource-backed isolate close");
        auto staleSnapshot = isolate->memorySnapshot();
        require(!staleSnapshot && staleSnapshot.error().code() == luax::ErrorCode::stale_handle,
                "closed isolate rejects memory observation as a stale handle");
        require(observedUpstream->liveBytes() == 0 &&
                    observedUpstream->allocations() == observedUpstream->deallocations(),
                "isolate close returns every resource-owned byte");
        require(runtime->shutdown().has_value(), "resource-backed runtime shutdown");
        runtime.reset();
        observedUpstream.reset();
        require(weakUpstream.expired(), "runtime releases owned memory resource lifetime");
    }

    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        luax::RuntimeConfig config;
        config.memoryResource = upstream;
        config.memory.generation.hardLimitBytes = baselineLiveBytes + 512 * 1024;
        const std::size_t hardLimit = config.memory.generation.hardLimitBytes;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "hard-limit runtime creation");
        std::unique_ptr<luax::Runtime> runtime = std::move(*created);
        auto isolate = runtime->createIsolate();
        require(isolate.has_value(), "hard-limit leaves enough headroom for isolate creation");
        auto beforeFailure = isolate->memorySnapshot();
        require(beforeFailure && beforeFailure->generation.hardLimitBytes == hardLimit &&
                    beforeFailure->generation.normalLimitBytes == hardLimit &&
                    beforeFailure->generation.liveBytes <= hardLimit,
                "finite hard limit is visible before execution");

        std::string oversized = "return '";
        oversized.append(768 * 1024, 'x');
        oversized.push_back('\'');
        auto rejected = isolate->compile(oversized, "=(memory-hard-limit)");
        require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                    rejected.error().stopReason() == luax::StopReason::memory_limit && rejected.error().budget() &&
                    rejected.error().budget()->limit == hardLimit,
                "hard-limit rejection has stable memory classification and budget evidence");
        auto afterFailure = isolate->memorySnapshot();
        require(afterFailure && afterFailure->generation.liveBytes == beforeFailure->generation.liveBytes &&
                    afterFailure->generation.peakBytes <= hardLimit &&
                    afterFailure->generation.failedAllocations > 0 &&
                    afterFailure->generation.hardLimitRejections > 0 &&
                    afterFailure->generation.lastRejectedRequestBytes > 0 &&
                    afterFailure->generation.lastRejectedChargeBytes >=
                        afterFailure->generation.lastRejectedRequestBytes &&
                    afterFailure->generation.liveBytesAtLastRejection <= hardLimit,
                "failed growth is transactional and the ledger never exceeds its hard limit");

        auto retry = isolate->compile("return 7", "=(memory-retry)");
        require(retry && isolate->call(*retry).has_value(), "isolate remains usable after a heap rejection");
        require(isolate->close().has_value(), "hard-limit isolate close");
        require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
                "hard-limit rejection and close leak no upstream bytes");
        require(runtime->shutdown().has_value(), "hard-limit runtime shutdown");
    }

    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        luax::RuntimeConfig config;
        config.memoryResource = upstream;
        config.memory.generation.hardLimitBytes = 0;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "zero heap budget is a valid fail-closed runtime policy");
        std::unique_ptr<luax::Runtime> runtime = std::move(*created);
        auto rejected = runtime->createIsolate();
        require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                    rejected.error().stopReason() == luax::StopReason::memory_limit && rejected.error().budget() &&
                    rejected.error().budget()->limit == 0 && upstream->liveBytes() == 0,
                "zero heap budget rejects isolate creation without partial ownership");
        require(runtime->shutdown().has_value(), "zero-budget runtime shutdown");
    }

    {
        luax::RuntimeConfig invalidReserve;
        invalidReserve.memory.generation.emergencyReserveBytes = 1;
        auto rejectedReserve = luax::Runtime::create(std::move(invalidReserve));
        require(!rejectedReserve && rejectedReserve.error().code() == luax::ErrorCode::invalid_argument,
                "an emergency reserve requires a finite hard-limit owner");

        luax::RuntimeConfig invalidSoftLimit;
        invalidSoftLimit.memory.module.hardLimitBytes = 1024;
        invalidSoftLimit.memory.module.emergencyReserveBytes = 256;
        invalidSoftLimit.memory.module.softLimitBytes = 769;
        auto rejectedSoftLimit = luax::Runtime::create(std::move(invalidSoftLimit));
        require(!rejectedSoftLimit && rejectedSoftLimit.error().code() == luax::ErrorCode::invalid_argument,
                "soft limit cannot exceed normal hard-limit capacity after reserve");
    }

    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        luax::MemoryBudgetLimits processLimits;
        processLimits.hardLimitBytes = baselineLiveBytes * 2 + baselineLiveBytes / 2;
        const std::size_t processLimit = processLimits.hardLimitBytes;
        auto process = luax::MemoryBudgetGroup::createProcess(processLimits, upstream);
        require(process.has_value() && (*process)->scope() == luax::MemoryScope::process,
                "shared process memory group creation");
        auto service = (*process)->createService();
        require(service.has_value() && (*service)->scope() == luax::MemoryScope::service,
                "shared service memory group creation");
        auto invalidGrandchild = (*service)->createService();
        require(!invalidGrandchild && invalidGrandchild.error().code() == luax::ErrorCode::invalid_state,
                "service groups cannot create an ambiguous service grandchild");

        luax::RuntimeConfig firstConfig;
        firstConfig.memoryBudget = *service;
        luax::RuntimeConfig secondConfig;
        secondConfig.memoryBudget = *service;
        luax::RuntimeConfig thirdConfig;
        thirdConfig.memoryBudget = *service;
        auto firstCreated = luax::Runtime::create(std::move(firstConfig));
        auto secondCreated = luax::Runtime::create(std::move(secondConfig));
        auto thirdCreated = luax::Runtime::create(std::move(thirdConfig));
        require(firstCreated && secondCreated && thirdCreated, "three shard Runtime instances share one service group");
        std::unique_ptr<luax::Runtime> firstRuntime = std::move(*firstCreated);
        std::unique_ptr<luax::Runtime> secondRuntime = std::move(*secondCreated);
        std::unique_ptr<luax::Runtime> thirdRuntime = std::move(*thirdCreated);
        auto first = firstRuntime->createIsolate();
        auto second = secondRuntime->createIsolate();
        require(first && second, "shared process limit admits two shard generations");
        auto firstAggregate = first->memorySnapshot();
        auto secondAggregate = second->memorySnapshot();
        require(firstAggregate && secondAggregate &&
                    firstAggregate->process.liveBytes == secondAggregate->process.liveBytes &&
                    firstAggregate->service.liveBytes == firstAggregate->process.liveBytes &&
                    firstAggregate->process.liveBytes ==
                        firstAggregate->generation.liveBytes + secondAggregate->generation.liveBytes &&
                    (*process)->snapshot().liveBytes == upstream->liveBytes() &&
                    (*service)->snapshot().liveBytes == upstream->liveBytes(),
                "process/service snapshots aggregate live bytes across shard Runtime instances");

        auto third = thirdRuntime->createIsolate();
        require(!third && third.error().code() == luax::ErrorCode::resource_limit &&
                    third.error().stopReason() == luax::StopReason::memory_limit && third.error().budget() &&
                    third.error().budget()->limit == processLimit,
                "shared process hard limit rejects a third Runtime generation with stable budget evidence");
        auto afterRejection = first->memorySnapshot();
        require(afterRejection && afterRejection->process.hardLimitRejections > 0 &&
                    afterRejection->generation.hardLimitRejections == 0 &&
                    upstream->liveBytes() == afterRejection->process.liveBytes,
                "failed cross-Runtime creation rolls back process charges without blaming a live generation");
        require(second->close().has_value() && first->close().has_value() && upstream->liveBytes() == 0,
                "shared process ledger returns to zero after both shard generations close");
        require(firstRuntime->shutdown().has_value() && secondRuntime->shutdown().has_value() &&
                    thirdRuntime->shutdown().has_value(),
                "shared-budget Runtime shutdown");
    }

    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        luax::RuntimeConfig config;
        config.memoryResource = upstream;
        config.memory.generation.softLimitBytes = 1;
        config.memory.module.hardLimitBytes = 0;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "module-limit runtime creation");
        std::unique_ptr<luax::Runtime> runtime = std::move(*created);
        auto isolate = runtime->createIsolate();
        require(isolate.has_value(), "module limit does not reject generation construction");
        auto before = isolate->memorySnapshot();
        require(before && before->generation.softLimitExceeded && before->generation.softLimitCrossings == 1,
                "soft limit is observable but does not reject a generation allocation");
        auto rejected = isolate->compile("return 1", "=(module-memory-limit)");
        require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                    rejected.error().stopReason() == luax::StopReason::memory_limit && rejected.error().budget() &&
                    rejected.error().budget()->limit == 0,
                "module hard limit rejects module-attributed compiler storage");
        auto after = isolate->memorySnapshot();
        require(after && after->generation.liveBytes == before->generation.liveBytes,
                "module hard-limit failure commits no module slot or generation bytes");
        require(isolate->close().has_value() && upstream->liveBytes() == 0,
                "module rejection leaves the isolate closable and leak free");
        require(runtime->shutdown().has_value(), "module-limit runtime shutdown");
    }

    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        luax::RuntimeConfig config;
        config.memoryResource = upstream;
        config.memory.invocation.hardLimitBytes = 0;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "invocation-limit runtime creation");
        std::unique_ptr<luax::Runtime> runtime = std::move(*created);
        auto isolate = runtime->createIsolate();
        require(isolate.has_value(), "invocation limit does not reject generation construction");
        auto module = isolate->compile("return string.rep('x', 4096)", "=(invocation-memory-limit)");
        require(module.has_value(), "invocation-limited module compilation");
        auto rejected = isolate->call(*module);
        require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                    rejected.error().stopReason() == luax::StopReason::memory_limit && rejected.error().budget() &&
                    rejected.error().budget()->limit == 0,
                "invocation hard limit rejects runtime storage with stable budget evidence");
        auto invocation = isolate->lastInvocationMemorySnapshot();
        require(invocation && invocation->scope == luax::MemoryScope::invocation && invocation->liveBytes == 0 &&
                    invocation->hardLimitRejections > 0,
                "failed invocation publishes its rolled-back invocation ledger");
        auto retryModule = isolate->compile("return 7", "=(invocation-memory-retry)");
        require(retryModule.has_value(), "generation remains usable for non-invocation work after rejection");
        require(isolate->close().has_value() && upstream->liveBytes() == 0,
                "invocation rejection and close leak no upstream bytes");
        require(runtime->shutdown().has_value(), "invocation-limit runtime shutdown");
    }

    {
        auto upstream = std::make_shared<TrackingMemoryResource>();
        upstream->failAllocations(true);
        luax::RuntimeConfig config;
        config.maxIsolates = 1;
        config.memoryResource = upstream;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "throwing upstream does not affect runtime metadata creation");
        std::unique_ptr<luax::Runtime> runtime = std::move(*created);
        auto rejected = runtime->createIsolate();
        require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                    rejected.error().stopReason() == luax::StopReason::memory_limit && upstream->liveBytes() == 0,
                "upstream allocation exceptions normalize to a leak-free memory failure");
        upstream->failAllocations(false);
        auto retry = runtime->createIsolate();
        require(retry.has_value(), "failed Isolate construction leaves its bounded control-plane slot reusable");
        auto capacityRejected = runtime->createIsolate();
        require(!capacityRejected && capacityRejected.error().code() == luax::ErrorCode::resource_limit,
                "a successful retry consumes exactly one bounded Isolate slot");
        require(retry->close().has_value() && upstream->liveBytes() == 0,
                "retried Isolate creation and close return every configured Runtime byte");
        require(runtime->shutdown().has_value(), "throwing-upstream runtime shutdown");
    }

    std::cout << "Luax memory-resource contract passed\n";
    return 0;
}
