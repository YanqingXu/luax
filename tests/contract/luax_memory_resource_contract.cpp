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
    static_assert(std::is_copy_constructible_v<luax::MemoryLimits>);
    static_assert(std::is_trivially_copyable_v<luax::MemorySnapshot>);
    static_assert(std::is_same_v<decltype(luax::RuntimeConfig::memoryResource), std::shared_ptr<luax::MemoryResource>>);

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
        require(initial && initial->hardLimitBytes == luax::MemoryLimits::unlimited && initial->liveBytes > 0 &&
                    initial->peakBytes >= initial->liveBytes && initial->successfulAllocations > 0,
                "initial isolate ledger snapshot");
        auto observedUpstream = weakUpstream.lock();
        require(observedUpstream && observedUpstream->liveBytes() == initial->liveBytes &&
                    observedUpstream->allocations() == initial->successfulAllocations,
                "typed ledger matches the configured upstream resource");
        baselineLiveBytes = initial->liveBytes;

        auto secondIsolate = runtime->createIsolate();
        require(secondIsolate.has_value(), "second resource-backed isolate creation");
        auto secondInitial = secondIsolate->memorySnapshot();
        require(secondInitial && observedUpstream->liveBytes() == initial->liveBytes + secondInitial->liveBytes &&
                    observedUpstream->allocations() ==
                        initial->successfulAllocations + secondInitial->successfulAllocations,
                "isolates sharing one upstream resource retain independent ledgers");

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
        require(isolate->call(*module).has_value(), "resource-backed module initialization");
        auto finite = isolate->findFunction(*module, "finite");
        auto spin = isolate->findFunction(*module, "spin");
        require(finite && spin, "resource-backed function lookup");

        auto afterCompile = isolate->memorySnapshot();
        require(afterCompile && afterCompile->liveBytes >= initial->liveBytes &&
                    afterCompile->peakBytes >= afterCompile->liveBytes &&
                    afterCompile->successfulAllocations > initial->successfulAllocations,
                "allocator-aware compiler, VM, standard-library, and GC allocations enter the isolate ledger");
        auto secondUnchanged = secondIsolate->memorySnapshot();
        require(secondUnchanged && secondUnchanged->liveBytes == secondInitial->liveBytes &&
                    secondUnchanged->peakBytes == secondInitial->peakBytes &&
                    secondUnchanged->successfulAllocations == secondInitial->successfulAllocations &&
                    secondUnchanged->deallocations == secondInitial->deallocations,
                "one isolate cannot mutate another isolate's memory ledger");
        require(secondIsolate->close().has_value(), "second resource-backed isolate close");
        require(observedUpstream->liveBytes() == afterCompile->liveBytes,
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
        config.isolateMemory.heapBytes = baselineLiveBytes + 512 * 1024;
        const std::size_t hardLimit = config.isolateMemory.heapBytes;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "hard-limit runtime creation");
        std::unique_ptr<luax::Runtime> runtime = std::move(*created);
        auto isolate = runtime->createIsolate();
        require(isolate.has_value(), "hard-limit leaves enough headroom for isolate creation");
        auto beforeFailure = isolate->memorySnapshot();
        require(beforeFailure && beforeFailure->hardLimitBytes == hardLimit && beforeFailure->liveBytes <= hardLimit,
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
        require(afterFailure && afterFailure->liveBytes == beforeFailure->liveBytes &&
                    afterFailure->peakBytes <= hardLimit && afterFailure->failedAllocations > 0 &&
                    afterFailure->hardLimitRejections > 0 && afterFailure->lastRejectedRequestBytes > 0 &&
                    afterFailure->liveBytesAtLastRejection <= hardLimit,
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
        config.isolateMemory.heapBytes = 0;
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
        auto upstream = std::make_shared<TrackingMemoryResource>();
        upstream->failAllocations(true);
        luax::RuntimeConfig config;
        config.memoryResource = upstream;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "throwing upstream does not affect runtime metadata creation");
        std::unique_ptr<luax::Runtime> runtime = std::move(*created);
        auto rejected = runtime->createIsolate();
        require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                    rejected.error().stopReason() == luax::StopReason::memory_limit && upstream->liveBytes() == 0,
                "upstream allocation exceptions normalize to a leak-free memory failure");
        require(runtime->shutdown().has_value(), "throwing-upstream runtime shutdown");
    }

    std::cout << "Luax memory-resource contract passed\n";
    return 0;
}
