#include "tools/tool_support.hpp"

#include <luax/Runtime.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

constexpr int usageExitCode = 64;
constexpr int benchmarkExitCode = 70;
constexpr int outputExitCode = 73;

struct Options {
    bool help = false;
    bool version = false;
    std::size_t samples = 31;
    std::size_t iterations = 10'000;
    std::optional<std::filesystem::path> output;
    std::string error;
};

struct Distribution {
    std::string name;
    std::string unit;
    std::vector<double> values;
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
    std::cout << "Usage: " << program << " [--samples N] [--iterations N] [--json OUTPUT]\n"
              << "Run the public-C++23 Luax compiler/VM/Host/GC benchmark. JSON outputs use create-new semantics.\n";
}

[[nodiscard]] std::optional<std::size_t> positiveSize(std::string_view text) {
    std::size_t result = 0;
    if (text.empty()) {
        return std::nullopt;
    }
    for (const unsigned char character : text) {
        if (character < '0' || character > '9') {
            return std::nullopt;
        }
        const std::size_t digit = static_cast<std::size_t>(character - '0');
        if (result > (1'000'000 - digit) / 10) {
            return std::nullopt;
        }
        result = result * 10 + digit;
    }
    return result == 0 ? std::nullopt : std::optional(result);
}

[[nodiscard]] Options parse(std::span<char* const> arguments) {
    Options options;
    auto valueAfter = [&](std::size_t& index, std::string_view option) -> std::optional<std::string_view> {
        if (index + 1 >= arguments.size()) {
            options.error = std::string(option) + " requires a value";
            return std::nullopt;
        }
        ++index;
        return std::string_view(arguments[index] != nullptr ? arguments[index] : "");
    };
    for (std::size_t index = 1; index < arguments.size() && options.error.empty(); ++index) {
        const std::string_view argument = arguments[index] != nullptr ? arguments[index] : "";
        if (argument == "-h" || argument == "--help") {
            options.help = true;
        } else if (argument == "-v" || argument == "--version") {
            options.version = true;
        } else if (argument == "--samples" || argument == "--iterations") {
            if (auto value = valueAfter(index, argument)) {
                const auto parsed = positiveSize(*value);
                if (!parsed || (argument == "--samples" && (*parsed < 3 || *parsed > 101)) ||
                    (argument == "--iterations" && (*parsed < 100 || *parsed > 1'000'000))) {
                    options.error = argument == "--samples" ? "--samples must be in [3, 101]"
                                                             : "--iterations must be in [100, 1000000]";
                } else if (argument == "--samples") {
                    options.samples = *parsed;
                } else {
                    options.iterations = *parsed;
                }
            }
        } else if (argument == "--json") {
            if (auto value = valueAfter(index, argument)) {
                options.output = std::filesystem::path(*value);
            }
        } else {
            options.error = "unrecognized argument: " + std::string(argument);
        }
    }
    return options;
}

[[nodiscard]] double percentile(std::vector<double> values, double requested) {
    require(!values.empty(), "cannot summarize an empty distribution");
    std::ranges::sort(values);
    const std::size_t rank = static_cast<std::size_t>(std::ceil(requested * static_cast<double>(values.size())));
    return values[std::min(values.size() - 1, rank - 1)];
}

[[nodiscard]] double elapsedNanoseconds(Clock::time_point start, Clock::time_point end) {
    return std::chrono::duration<double, std::nano>(end - start).count();
}

[[nodiscard]] std::string compilerIdentity() {
#if defined(_MSC_VER)
    return "MSVC " + std::to_string(_MSC_VER);
#elif defined(__clang__)
    return "Clang " + std::string(__clang_version__);
#elif defined(__GNUC__)
    return "GCC " + std::string(__VERSION__);
#else
    return "unknown";
#endif
}

[[nodiscard]] std::string operatingSystem() {
#if defined(_WIN32)
    return "Windows";
#elif defined(__linux__)
    return "Linux";
#elif defined(__APPLE__)
    return "macOS";
#else
    return "unknown";
#endif
}

[[nodiscard]] std::string reportJson(const Options& options, const std::vector<Distribution>& distributions,
                                     const luax::IsolateMetricsSnapshot& metrics,
                                     std::uint64_t hostCalls, std::uint64_t gcCycles) {
    std::ostringstream output;
    output << std::setprecision(17)
           << "{\n"
           << "  \"schemaVersion\": 1,\n"
           << "  \"success\": true,\n"
           << "  \"runtime\": \"Luax\",\n"
           << "  \"sourceRevision\": \"" << LUAX_BENCHMARK_SOURCE_REVISION << "\",\n"
           << "  \"compiler\": \"" << luax::core::ToolSupport::jsonEscape(compilerIdentity()) << "\",\n"
           << "  \"os\": \"" << operatingSystem() << "\",\n"
           << "  \"samples\": " << options.samples << ",\n"
           << "  \"iterationsPerSample\": " << options.iterations << ",\n"
           << "  \"distributions\": [\n";
    for (std::size_t index = 0; index < distributions.size(); ++index) {
        const auto& distribution = distributions[index];
        output << "    {\"name\":\"" << distribution.name << "\",\"unit\":\"" << distribution.unit
               << "\",\"p50\":" << percentile(distribution.values, 0.50)
               << ",\"p95\":" << percentile(distribution.values, 0.95)
               << ",\"p99\":" << percentile(distribution.values, 0.99)
               << ",\"min\":" << *std::ranges::min_element(distribution.values)
               << ",\"max\":" << *std::ranges::max_element(distribution.values) << ",\"raw\":[";
        for (std::size_t sample = 0; sample < distribution.values.size(); ++sample) {
            output << (sample == 0 ? "" : ",") << distribution.values[sample];
        }
        output << "]}" << (index + 1 == distributions.size() ? "\n" : ",\n");
    }
    output << "  ],\n"
           << "  \"throughput\": {\n"
           << "    \"vmOperationsPerSecondP50\": "
           << 1'000'000'000.0 / percentile(distributions[1].values, 0.50) << ",\n"
           << "    \"hostCallsPerSecondP50\": "
           << 1'000'000'000.0 / percentile(distributions[2].values, 0.50) << ",\n"
           << "    \"gcAllocationsPerSecondP50\": "
           << 1'000'000'000.0 / percentile(distributions[3].values, 0.50) << "\n"
           << "  },\n"
           << "  \"memory\": {\"hardLimitBytes\":" << metrics.memory.generation.hardLimitBytes
           << ",\"peakHeapBytes\":" << metrics.memory.generation.peakBytes
           << ",\"liveHeapBytes\":" << metrics.memory.generation.liveBytes
           << ",\"hardLimitRejections\":" << metrics.memory.generation.hardLimitRejections
           << ",\"successfulAllocations\":" << metrics.memory.generation.successfulAllocations << "},\n"
           << "  \"work\": {\"completedHostCalls\":" << hostCalls
           << ",\"completedGcCycles\":" << gcCycles
           << ",\"gcWorkUnits\":" << metrics.gc.totalWorkUnits << "}\n"
           << "}\n";
    return output.str();
}

[[nodiscard]] int benchmark(const Options& options) {
    luax::RuntimeConfig config;
    config.maxModulesPerIsolate = options.samples + 4;
    config.memory.generation.hardLimitBytes = 64 * 1024 * 1024;
    auto runtime = luax::Runtime::create(config);
    if (!runtime) {
        fail("Runtime creation failed: " + runtime.error().message());
    }
    auto isolate = (*runtime)->createIsolate();
    if (!isolate) {
        fail("Isolate creation failed: " + isolate.error().message());
    }

    constexpr std::string_view source = R"lua(
        function vm_loop(count)
            local sum = 0
            for i = 1, count do sum = sum + i end
            return sum
        end
        function host_loop(count)
            local value = 0
            for i = 1, count do value = host_increment(value) end
            return value
        end
        function gc_churn(count)
            local values = {}
            for i = 1, count do values[1] = {i, i + 1, "benchmark"} end
            return count
        end
        return true
    )lua";
    auto module = isolate->compile(source, "=(luax-runtime-benchmark)");
    if (!module) {
        fail("benchmark module compilation failed: " + module.error().message());
    }
    std::uint64_t hostCallbackCount = 0;
    auto host = isolate->registerHostFunction(
        *module, "host_increment",
        luax::HostFunction([&hostCallbackCount](luax::HostCallContext&, std::span<const luax::ValueView> arguments)
                               -> luax::Result<luax::HostStep> {
            if (arguments.size() != 1 || arguments[0].integerIf() == nullptr) {
                return std::unexpected(luax::Error(luax::ErrorCode::invalid_argument, luax::ErrorPhase::execution,
                                                   "host_increment expects one integer"));
            }
            ++hostCallbackCount;
            return luax::HostStep::completed({luax::OwnedValue::integer(*arguments[0].integerIf() + 1)});
        }));
    if (!host) {
        fail("Host registration failed: " + host.error().message());
    }
    require(isolate->call(*module).has_value(), "benchmark module initialization failed");
    auto vm = isolate->findFunction(*module, "vm_loop");
    auto hostLoop = isolate->findFunction(*module, "host_loop");
    auto gc = isolate->findFunction(*module, "gc_churn");
    require(vm && hostLoop && gc, "benchmark function lookup failed");
    const luax::OwnedValue count = luax::OwnedValue::integer(static_cast<std::int64_t>(options.iterations));
    const std::array arguments{count.view()};

    std::vector<double> compileNs;
    std::vector<double> vmNs;
    std::vector<double> hostNs;
    std::vector<double> gcNs;
    compileNs.reserve(options.samples);
    vmNs.reserve(options.samples);
    hostNs.reserve(options.samples);
    gcNs.reserve(options.samples);
    const auto before = isolate->metricsSnapshot();
    require(before.has_value(), "initial metrics snapshot failed");
    constexpr std::string_view compilerFixture =
        "local sum = 0\nfor i = 1, 64 do sum = sum + i end\nreturn sum\n";
    for (std::size_t sample = 0; sample < options.samples; ++sample) {
        auto start = Clock::now();
        auto compiled = isolate->compile(compilerFixture, "=(compiler-benchmark)");
        auto end = Clock::now();
        if (!compiled) {
            fail("compiler sample failed: " + compiled.error().message());
        }
        compileNs.push_back(elapsedNanoseconds(start, end));
        require(isolate->unload(*compiled).has_value(), "compiler sample unload failed");

        start = Clock::now();
        auto vmResult = isolate->call(*vm, arguments);
        end = Clock::now();
        if (!vmResult) {
            fail("VM sample failed: " + vmResult.error().message());
        }
        vmNs.push_back(elapsedNanoseconds(start, end) / static_cast<double>(options.iterations));

        start = Clock::now();
        auto hostResult = isolate->call(*hostLoop, arguments);
        end = Clock::now();
        if (!hostResult) {
            fail("Host sample failed: " + hostResult.error().message());
        }
        hostNs.push_back(elapsedNanoseconds(start, end) / static_cast<double>(options.iterations));

        start = Clock::now();
        auto gcResult = isolate->call(*gc, arguments);
        end = Clock::now();
        if (!gcResult) {
            fail("GC sample failed: " + gcResult.error().message());
        }
        gcNs.push_back(elapsedNanoseconds(start, end) / static_cast<double>(options.iterations));
    }
    const auto after = isolate->metricsSnapshot();
    require(after.has_value(), "final metrics snapshot failed");
    const std::uint64_t hostCalls = hostCallbackCount;
    const std::uint64_t gcCycles = after->gc.completedCycles - before->gc.completedCycles;
    require(hostCalls == options.samples * options.iterations,
            "Host call counter does not match workload: observed=" + std::to_string(hostCalls) +
                " expected=" + std::to_string(options.samples * options.iterations));
    require(after->memory.generation.peakBytes > 0 && after->memory.generation.successfulAllocations > 0,
            "memory evidence is empty");

    const std::vector distributions{
        Distribution{"compiler_compile_ns", "ns/compile", std::move(compileNs)},
        Distribution{"vm_integer_loop_ns", "ns/operation", std::move(vmNs)},
        Distribution{"host_typed_call_ns", "ns/call", std::move(hostNs)},
        Distribution{"gc_table_churn_ns", "ns/allocation", std::move(gcNs)},
    };
    const std::string json = reportJson(options, distributions, *after, hostCalls, gcCycles);
    if (options.output) {
        std::string error;
        if (!luax::core::ToolSupport::writeNewFile(*options.output,
                                             std::as_bytes(std::span(json.data(), json.size())), error)) {
            std::cerr << "luax-runtime-benchmark: " << error << '\n';
            return outputExitCode;
        }
    } else {
        std::cout << json;
    }
    require(isolate->close().has_value(), "Isolate close failed");
    require((*runtime)->shutdown().has_value(), "Runtime shutdown failed");
    return 0;
}

} // 命名空间

int main(int argc, char** argv) {
    const std::span<char* const> arguments(argv, argc > 0 ? static_cast<std::size_t>(argc) : 0);
    const Options options = parse(arguments);
    const std::string_view program = arguments.empty() || arguments.front() == nullptr
                                         ? "luax-runtime-benchmark"
                                         : arguments.front();
    if (!options.error.empty()) {
        std::cerr << "luax-runtime-benchmark: " << options.error << '\n';
        usage(program);
        return usageExitCode;
    }
    if (options.help) {
        usage(program);
        return 0;
    }
    if (options.version) {
        std::cout << "luax-runtime-benchmark 0.1.0 (schema 1)\n";
        return 0;
    }
    try {
        return benchmark(options);
    } catch (const std::exception& error) {
        std::cerr << "luax-runtime-benchmark: " << error.what() << '\n';
        return benchmarkExitCode;
    }
}
