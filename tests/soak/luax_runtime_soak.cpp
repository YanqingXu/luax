#include "tools/tool_support.hpp"
#include "soak_clock.hpp"

#include <luax/Runtime.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

constexpr int usageExitCode = 64;
constexpr int soakExitCode = 70;
constexpr int outputExitCode = 73;

struct Options {
    bool help = false;
    bool version = false;
    std::uint64_t durationSeconds = std::uint64_t{24} * 60 * 60;
    std::optional<std::filesystem::path> output;
    std::string error;
};

class CountingResource final : public std::pmr::memory_resource {
public:
    [[nodiscard]] std::size_t liveBytes() const noexcept {
        return live_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::size_t peakBytes() const noexcept {
        return peak_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t allocations() const noexcept {
        return allocations_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t deallocations() const noexcept {
        return deallocations_.load(std::memory_order_relaxed);
    }

private:
    [[nodiscard]] void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        const std::size_t live = live_.fetch_add(bytes, std::memory_order_relaxed) + bytes;
        std::size_t peak = peak_.load(std::memory_order_relaxed);
        while (peak < live && !peak_.compare_exchange_weak(peak, live, std::memory_order_relaxed)) {
        }
        allocations_.fetch_add(1, std::memory_order_relaxed);
        return result;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        live_.fetch_sub(bytes, std::memory_order_relaxed);
        deallocations_.fetch_add(1, std::memory_order_relaxed);
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    std::atomic<std::size_t> live_{0};
    std::atomic<std::size_t> peak_{0};
    std::atomic<std::uint64_t> allocations_{0};
    std::atomic<std::uint64_t> deallocations_{0};
};

[[noreturn]] void fail(std::string message) {
    throw std::runtime_error(std::move(message));
}

void require(bool condition, std::string message) {
    if (!condition) {
        fail(std::move(message));
    }
}

void usage(std::string_view program) {
    std::cout << "Usage: " << program << " [--duration-seconds N] [--json OUTPUT]\n"
              << "Run the compiler/VM/GC/cancellation/generation lifecycle soak (86400s candidate, 259200s RC).\n";
}

[[nodiscard]] std::optional<std::uint64_t> duration(std::string_view value) {
    std::uint64_t result = 0;
    if (value.empty()) {
        return std::nullopt;
    }
    for (const unsigned char character : value) {
        if (character < '0' || character > '9') {
            return std::nullopt;
        }
        result = result * 10 + static_cast<std::uint64_t>(character - '0');
        if (result > 259'200) {
            return std::nullopt;
        }
    }
    return result == 0 ? std::nullopt : std::optional(result);
}

[[nodiscard]] Options parse(std::span<char* const> arguments) {
    Options options;
    for (std::size_t index = 1; index < arguments.size() && options.error.empty(); ++index) {
        const std::string_view argument = arguments[index] != nullptr ? arguments[index] : "";
        if (argument == "-h" || argument == "--help") {
            options.help = true;
        } else if (argument == "-v" || argument == "--version") {
            options.version = true;
        } else if (argument == "--duration-seconds" || argument == "--json") {
            if (++index >= arguments.size()) {
                options.error = std::string(argument) + " requires a value";
                break;
            }
            const std::string_view value = arguments[index] != nullptr ? arguments[index] : "";
            if (argument == "--duration-seconds") {
                auto parsed = duration(value);
                if (!parsed) {
                    options.error = "--duration-seconds must be in [1, 259200]";
                } else {
                    options.durationSeconds = *parsed;
                }
            } else {
                options.output = std::filesystem::path(value);
            }
        } else {
            options.error = "unrecognized argument: " + std::string(argument);
        }
    }
    return options;
}

struct Totals {
    std::uint64_t iterations = 0;
    std::uint64_t runtimesCreated = 0;
    std::uint64_t isolatesClosed = 0;
    std::uint64_t modulesLoaded = 0;
    std::uint64_t modulesUnloaded = 0;
    std::uint64_t callsCompleted = 0;
    std::uint64_t cancellationsObserved = 0;
    std::uint64_t gcCycles = 0;
    std::uint64_t totalAllocations = 0;
    std::uint64_t totalDeallocations = 0;
    std::size_t maxPeakBytes = 0;
};

void oneIteration(Totals& totals) {
    auto resource = std::make_shared<CountingResource>();
    luax::RuntimeConfig config;
    config.memoryResource = resource;
    auto created = luax::Runtime::create(config);
    if (!created) {
        fail("Runtime creation failed: " + created.error().message());
    }
    ++totals.runtimesCreated;
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);
    auto isolate = runtime->createIsolate();
    if (!isolate) {
        fail("Isolate creation failed: " + isolate.error().message());
    }
    constexpr std::string_view source = R"lua(
        function churn(count)
            local values = {}
            for i = 1, count do values[1] = {i, i + 1, "soak"} end
            return count
        end
        function spin() while true do end end
        return 1
    )lua";
    auto active = isolate->compile(source, "=(soak-active)");
    if (!active) {
        fail("active generation compilation failed: " + active.error().message());
    }
    ++totals.modulesLoaded;
    require(isolate->call(*active).has_value(), "active generation initialization failed");
    auto churn = isolate->findFunction(*active, "churn");
    auto spin = isolate->findFunction(*active, "spin");
    require(churn && spin, "active generation function lookup failed");
    const luax::OwnedValue count = luax::OwnedValue::integer(256);
    const std::array arguments{count.view()};
    require(isolate->call(*churn, arguments).has_value(), "GC churn call failed");
    ++totals.callsCompleted;

    auto candidate = isolate->compile("return 2\n", "=(soak-candidate)");
    if (!candidate) {
        fail("candidate generation compilation failed: " + candidate.error().message());
    }
    ++totals.modulesLoaded;
    require(isolate->call(*candidate).has_value(), "candidate generation call failed");
    ++totals.callsCompleted;
    auto metrics = isolate->metricsSnapshot();
    require(metrics.has_value(), "soak metrics snapshot failed");
    totals.gcCycles += metrics->gc.completedCycles;
    totals.maxPeakBytes = (std::max)(totals.maxPeakBytes, metrics->memory.generation.peakBytes);
    require(isolate->unload(*candidate).has_value(), "candidate generation unload failed");
    ++totals.modulesUnloaded;

    auto cancellation = isolate->cancellationHandle();
    require(cancellation && static_cast<bool>(*cancellation), "cancellation handle creation failed");
    std::atomic<bool> entered = false;
    luax::ExecutionOptions cancellable;
    cancellable.observerInterval = 1;
    cancellable.observer =
        luax::ExecutionObserver([&entered](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
            entered.store(true, std::memory_order_release);
            return luax::SafepointAction::continue_execution;
        });
    std::thread canceller([handle = *cancellation, &entered] {
        while (!entered.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        handle.requestCancellation();
    });
    auto cancelled = isolate->call(*spin, {}, std::move(cancellable));
    canceller.join();
    require(!cancelled && cancelled.error().stopReason() == luax::StopReason::cancelled,
            "cross-thread cancellation was not observed");
    ++totals.cancellationsObserved;
    *cancellation = luax::CancellationHandle{};

    require(isolate->close().has_value(), "Isolate close failed");
    ++totals.modulesUnloaded;
    ++totals.isolatesClosed;
    require(runtime->shutdown().has_value(), "Runtime shutdown failed");
    require(resource->liveBytes() == 0, "Runtime lifecycle leaked upstream bytes");
    require(resource->allocations() == resource->deallocations(), "allocation/deallocation count drifted");
    totals.totalAllocations += resource->allocations();
    totals.totalDeallocations += resource->deallocations();
}

[[nodiscard]] int run(const Options& options) {
    const auto sampleClocks = []() {
        return luax::soak::ClockSample{std::chrono::steady_clock::now(), std::chrono::system_clock::now()};
    };
    const auto started = sampleClocks();
    luax::soak::ClockMonitor clock(started, std::chrono::seconds(options.durationSeconds));
    Totals totals;
    const auto logProgress = [&](std::string_view event, const auto& sample, const auto& observation) {
        std::cerr << "luax-runtime-soak: " << event << " iterations=" << totals.iterations << " steady_elapsed_ms="
                  << std::chrono::duration_cast<std::chrono::milliseconds>(observation.steadyElapsed).count()
                  << " wall_elapsed_ms="
                  << std::chrono::duration_cast<std::chrono::milliseconds>(observation.wallElapsed).count()
                  << " drift_ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(observation.drift).count()
                  << " wall_unix_ms="
                  << std::chrono::duration_cast<std::chrono::milliseconds>(sample.wall.time_since_epoch()).count()
                  << '\n';
    };
    auto observation = clock.observe(started);
    logProgress("started", started, observation);
    auto nextHeartbeat = started.steady + std::chrono::minutes(1);
    do {
        oneIteration(totals);
        ++totals.iterations;
        const auto now = sampleClocks();
        observation = clock.observe(now);
        if (observation.failure != luax::soak::ClockFailure::none) {
            logProgress("clock-error", now, observation);
            fail("clock check failed: " + std::string(luax::soak::failureName(observation.failure)));
        }
        if (now.steady >= nextHeartbeat) {
            logProgress("heartbeat", now, observation);
            nextHeartbeat = now.steady + std::chrono::minutes(1);
        }
        if (observation.complete) {
            logProgress("completed", now, observation);
        }
    } while (!observation.complete);
    const auto durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(observation.steadyElapsed).count();
    require(totals.iterations > 0 && totals.runtimesCreated == totals.iterations &&
                totals.isolatesClosed == totals.iterations && totals.modulesLoaded == 2 * totals.iterations &&
                totals.modulesUnloaded == totals.modulesLoaded && totals.callsCompleted == 2 * totals.iterations &&
                totals.cancellationsObserved == totals.iterations &&
                totals.totalAllocations == totals.totalDeallocations && totals.maxPeakBytes > 0,
            "soak aggregate invariant failed");
    std::ostringstream json;
    json << "{\n"
         << "  \"schemaVersion\": 1,\n"
         << "  \"status\": \"passed\",\n"
         << "  \"sourceRevision\": \"" << LUAX_SOAK_SOURCE_REVISION << "\",\n"
         << "  \"requestedDurationSeconds\": " << options.durationSeconds << ",\n"
         << "  \"durationMilliseconds\": " << durationMs << ",\n"
         << "  \"iterations\": " << totals.iterations << ",\n"
         << "  \"runtimesCreated\": " << totals.runtimesCreated << ",\n"
         << "  \"isolatesClosed\": " << totals.isolatesClosed << ",\n"
         << "  \"modulesLoaded\": " << totals.modulesLoaded << ",\n"
         << "  \"modulesUnloaded\": " << totals.modulesUnloaded << ",\n"
         << "  \"callsCompleted\": " << totals.callsCompleted << ",\n"
         << "  \"cancellationsObserved\": " << totals.cancellationsObserved << ",\n"
         << "  \"gcCycles\": " << totals.gcCycles << ",\n"
         << "  \"totalAllocations\": " << totals.totalAllocations << ",\n"
         << "  \"totalDeallocations\": " << totals.totalDeallocations << ",\n"
         << "  \"maxPeakBytes\": " << totals.maxPeakBytes << ",\n"
         << "  \"finalLiveBytes\": 0\n"
         << "}\n";
    if (options.output) {
        std::string error;
        const std::string value = json.str();
        if (!luax::core::ToolSupport::writeNewFile(*options.output,
                                                   std::as_bytes(std::span(value.data(), value.size())), error)) {
            std::cerr << "luax-runtime-soak: " << error << '\n';
            return outputExitCode;
        }
    } else {
        std::cout << json.str();
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> arguments(argv, argc > 0 ? static_cast<std::size_t>(argc) : 0);
    const Options options = parse(arguments);
    const std::string_view program =
        arguments.empty() || arguments.front() == nullptr ? "luax-runtime-soak" : arguments.front();
    if (!options.error.empty()) {
        std::cerr << "luax-runtime-soak: " << options.error << '\n';
        usage(program);
        return usageExitCode;
    }
    if (options.help) {
        usage(program);
        return 0;
    }
    if (options.version) {
        std::cout << "luax-runtime-soak 0.1.0 (schema 1)\n";
        return 0;
    }
    try {
        return run(options);
    } catch (const std::exception& error) {
        std::cerr << "luax-runtime-soak: " << error.what() << '\n';
        return soakExitCode;
    }
}
