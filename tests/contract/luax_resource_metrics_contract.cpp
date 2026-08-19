#include <luax/Runtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <type_traits>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax resource-metrics contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

class ToggleMemoryResource final : public luax::MemoryResource {
public:
    void rejectAllocations(bool enabled) noexcept {
        rejectAllocations_ = enabled;
    }

    [[nodiscard]] std::size_t liveBytes() const noexcept {
        return liveBytes_;
    }

private:
    [[nodiscard]] void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (rejectAllocations_) {
            throw std::bad_alloc();
        }
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_ += bytes;
        return result;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        require(bytes <= liveBytes_, "upstream live-byte underflow");
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        liveBytes_ -= bytes;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    std::size_t liveBytes_ = 0;
    bool rejectAllocations_ = false;
};

[[nodiscard]] const luax::MemoryCategorySnapshot& category(const luax::MemoryLedgerSnapshot& snapshot,
                                                           luax::MemoryCategory value) {
    return snapshot.categories[luax::memoryCategoryIndex(value)];
}

void requireCategoryPartition(const luax::MemoryLedgerSnapshot& snapshot, const std::string& message) {
    std::size_t liveBytes = 0;
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    std::uint64_t failures = 0;
    for (const luax::MemoryCategorySnapshot& entry : snapshot.categories) {
        require(entry.peakBytes >= entry.liveBytes, message + " category peak");
        liveBytes += entry.liveBytes;
        allocations += entry.successfulAllocations;
        deallocations += entry.deallocations;
        failures += entry.failedAllocations;
    }
    require(liveBytes == snapshot.liveBytes && allocations == snapshot.successfulAllocations &&
                deallocations == snapshot.deallocations && failures == snapshot.failedAllocations,
            message);
}

void requireGcInvariant(const luax::GcWorkSnapshot& snapshot, const std::string& message) {
    require(snapshot.totalWorkUnits == snapshot.markWorkUnits + snapshot.sweepWorkUnits + snapshot.finalizerWorkUnits,
            message);
}

} // namespace

int main() {
    static_assert(luax::memoryCategoryCount == 4);
    static_assert(luax::memoryCategoryIndex(luax::MemoryCategory::runtime) == 0);
    static_assert(luax::memoryCategoryIndex(luax::MemoryCategory::compiler) == 1);
    static_assert(luax::memoryCategoryIndex(luax::MemoryCategory::debugger) == 2);
    static_assert(luax::memoryCategoryIndex(luax::MemoryCategory::host) == 3);
    static_assert(luax::memoryCategoryName(luax::MemoryCategory::runtime) == "runtime");
    static_assert(luax::memoryCategoryName(luax::MemoryCategory::compiler) == "compiler");
    static_assert(luax::memoryCategoryName(luax::MemoryCategory::debugger) == "debugger");
    static_assert(luax::memoryCategoryName(luax::MemoryCategory::host) == "host");
    static_assert(std::is_trivially_copyable_v<luax::MemoryCategorySnapshot>);
    static_assert(std::is_trivially_copyable_v<luax::GcWorkSnapshot>);
    static_assert(std::is_trivially_copyable_v<luax::IsolateMetricsSnapshot>);

    auto upstream = std::make_shared<ToggleMemoryResource>();
    luax::RuntimeConfig config;
    config.memoryResource = upstream;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");

    auto initial = isolate->metricsSnapshot();
    require(initial.has_value(), "initial metrics snapshot");
    requireGcInvariant(initial->gc, "initial GC work total is the component sum");
    requireCategoryPartition(initial->memory.process, "initial process category partition");
    requireCategoryPartition(initial->memory.service, "initial service category partition");
    requireCategoryPartition(initial->memory.shard, "initial shard category partition");
    requireCategoryPartition(initial->memory.generation, "initial generation category partition");
    require(category(initial->memory.generation, luax::MemoryCategory::runtime).liveBytes > 0 &&
                category(initial->memory.generation, luax::MemoryCategory::compiler).liveBytes == 0 &&
                category(initial->memory.generation, luax::MemoryCategory::debugger).liveBytes == 0 &&
                category(initial->memory.generation, luax::MemoryCategory::host).liveBytes == 0,
            "initial Isolate storage is runtime-owned and deferred categories start empty");

    auto module = isolate->compile(R"lua(
        function churn(count)
            local values = {}
            for i = 1, count do
                values[1] = {i, string.rep("metric", 8)}
            end
            return count
        end

        function invoke_metric_probe()
            return metric_probe()
        end

        return 1
    )lua",
                                   "=(resource-metrics)");
    require(module.has_value() && isolate->call(*module).has_value(), "metrics module compilation and initialization");

    std::optional<luax::ErrorCode> reentryCode;
    auto registered = isolate->registerHostFunction(
        *module, "metric_probe",
        luax::HostFunction(
            [&](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                auto nested = isolate->metricsSnapshot();
                require(!nested, "Host callback cannot re-enter metricsSnapshot");
                reentryCode = nested.error().code();
                return luax::HostStep::completed();
            }));
    require(registered.has_value(), "metrics probe registration");

    auto churn = isolate->findFunction(*module, "churn");
    auto invokeMetricProbe = isolate->findFunction(*module, "invoke_metric_probe");
    require(churn.has_value() && invokeMetricProbe.has_value(), "metrics function lookup");

    auto beforeCollection = isolate->metricsSnapshot();
    require(beforeCollection.has_value(), "pre-collection metrics snapshot");
    const luax::OwnedValue count = luax::OwnedValue::integer(4096);
    const std::array arguments{count.view()};
    auto churnResult = isolate->call(*churn, arguments);
    if (!churnResult) {
        fail("automatic-GC workload: " + churnResult.error().message());
    }
    require(churnResult && churnResult->values.size() == 1 && churnResult->values[0].integerIf() != nullptr &&
                *churnResult->values[0].integerIf() == 4096,
            "allocation and automatic-GC workload");

    auto afterCollection = isolate->metricsSnapshot();
    require(afterCollection.has_value(), "post-collection metrics snapshot");
    requireGcInvariant(afterCollection->gc, "post-collection GC work total is the component sum");
    require(afterCollection->gc.totalWorkUnits > beforeCollection->gc.totalWorkUnits &&
                afterCollection->gc.markWorkUnits > beforeCollection->gc.markWorkUnits &&
                afterCollection->gc.sweepWorkUnits > beforeCollection->gc.sweepWorkUnits &&
                afterCollection->gc.completedCycles > beforeCollection->gc.completedCycles &&
                afterCollection->gc.collectedObjects > beforeCollection->gc.collectedObjects,
            "automatic collection publishes monotonic object-level GC work");
    require(afterCollection->gc.totalWorkUnits - beforeCollection->gc.totalWorkUnits ==
                (afterCollection->gc.markWorkUnits - beforeCollection->gc.markWorkUnits) +
                    (afterCollection->gc.sweepWorkUnits - beforeCollection->gc.sweepWorkUnits) +
                    (afterCollection->gc.finalizerWorkUnits - beforeCollection->gc.finalizerWorkUnits),
            "ExecutionCell turn delta equals the sum of GC work component deltas");

    const luax::MemoryLedgerSnapshot& generation = afterCollection->memory.generation;
    requireCategoryPartition(generation, "post-workload generation category partition");
    require(category(generation, luax::MemoryCategory::runtime).peakBytes > 0 &&
                category(generation, luax::MemoryCategory::compiler).peakBytes > 0 &&
                category(generation, luax::MemoryCategory::compiler).successfulAllocations > 0 &&
                category(generation, luax::MemoryCategory::debugger).peakBytes == 0 &&
                category(generation, luax::MemoryCategory::host).peakBytes == 0,
            "runtime and compiler categories are observable while Debugger/Host remain honest zeros");
    auto moduleMemory = isolate->moduleMemorySnapshot(*module);
    require(moduleMemory.has_value(), "module category snapshot");
    requireCategoryPartition(*moduleMemory, "module category partition");

    auto standaloneMemory = isolate->memorySnapshot();
    require(standaloneMemory && standaloneMemory->generation.liveBytes == generation.liveBytes &&
                standaloneMemory->generation.peakBytes == generation.peakBytes,
            "combined metrics reuses the authoritative memory ledger snapshot");

    require(isolate->call(*invokeMetricProbe).has_value() && reentryCode == luax::ErrorCode::invalid_state,
            "metrics reentry is rejected with the stable lifecycle error");

    std::optional<luax::ErrorCode> wrongThreadCode;
    std::thread foreign([&] {
        auto snapshot = isolate->metricsSnapshot();
        require(!snapshot, "foreign-thread metrics snapshot is rejected");
        wrongThreadCode = snapshot.error().code();
    });
    foreign.join();
    require(wrongThreadCode == luax::ErrorCode::wrong_thread, "metrics snapshot preserves owner-thread enforcement");

    upstream->rejectAllocations(true);
    auto allocationFreeSnapshot = isolate->metricsSnapshot();
    upstream->rejectAllocations(false);
    require(allocationFreeSnapshot.has_value(), "metrics snapshot does not allocate from the Isolate resource");

    require(isolate->close().has_value(), "isolate close");
    auto stale = isolate->metricsSnapshot();
    require(!stale && stale.error().code() == luax::ErrorCode::stale_handle,
            "closed Isolate rejects metrics snapshots");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    require(upstream->liveBytes() == 0, "metrics workload returns all Isolate storage to the upstream resource");

    std::cout << "Luax resource-metrics contract passed\n";
    return 0;
}
