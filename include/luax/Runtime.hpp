#pragma once

#include <luax/Bundle.hpp>
#include <luax/Error.hpp>
#include <luax/Isolate.hpp>
#include <luax/Language.hpp>
#include <luax/Memory.hpp>
#include <luax/Value.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace luax {

enum class RuntimeMode : std::uint8_t {
    production,
    development,
};

#if defined(LUAX_DEVELOPMENT_RUNTIME)
inline constexpr RuntimeMode linkedRuntimeMode = RuntimeMode::development;
#else
inline constexpr RuntimeMode linkedRuntimeMode = RuntimeMode::production;
#endif

struct ProductionBundlePolicy {
    BundlePublicKey publicKey{};
    BundleCompatibility compatibility;
    std::uint64_t epoch = 0;
};

struct RuntimeConfig {
    RuntimeMode mode = linkedRuntimeMode;
    std::optional<ProductionBundlePolicy> bundlePolicy;
    LanguageProfile languageProfile = LanguageProfile::yan_game_strict_v1;
    std::size_t maxIsolates = 64;
    std::size_t maxModulesPerIsolate = 1024;
    std::size_t maxFunctionsPerModule = 1024;
    std::size_t maxNamespacesPerModule = 256;
    std::size_t maxNamespaceEntries = 256;
    std::size_t maxClassesPerModule = 256;
    std::size_t maxClassMembers = 256;
    std::size_t maxRetainedValuesPerModule = 4096;
    std::uint64_t maxRetainedValueBytesPerModule = 1024 * 1024;
    std::size_t maxSourceBytes = 1024 * 1024;
    std::size_t maxSourcePieces = 1024 * 1024;
    std::size_t maxBytecodeBytes = 1024 * 1024;
    std::size_t maxBytecodePieces = 1024 * 1024;
    std::size_t maxBytecodeVerificationWork = 4'100'000;
    std::size_t maxChunkNameBytes = 1024;
    std::size_t maxExportNameBytes = 1024;
    std::size_t maxArguments = 64;
    std::size_t maxArgumentStringBytes = 1024 * 1024;
    std::size_t maxArgumentBufferBytes = 1024 * 1024;
    std::size_t maxResults = 64;
    std::size_t maxResultStringBytes = 1024 * 1024;
    std::size_t maxResultBufferBytes = 1024 * 1024;
    std::size_t maxDiagnosticBytes = 4096;
    StandardLibraryLimits standardLibraries;
    HostBoundaryLimits hostBoundary;
    AwaitRequestLimits awaitRequests;
    std::size_t maxTaggedScalarTypes = 256;
    std::size_t maxTaggedScalarTypeNameBytes = 128;
    std::size_t maxTaggedScalarTypeNameTotalBytes = 16 * 1024;
    std::shared_ptr<MemoryBudgetGroup> memoryBudget;
    std::shared_ptr<MemoryResource> memoryResource;
    MemoryLimits memory;
    std::vector<TaggedScalarType> taggedScalarTypes;
};

namespace detail {
struct RuntimeControl;
class RuntimeImpl;
} // namespace detail

class Runtime {
public:
    [[nodiscard]] static Result<std::unique_ptr<Runtime>> create(RuntimeConfig config = {}) noexcept;

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    Runtime(Runtime&&) = delete;
    Runtime& operator=(Runtime&&) = delete;

    ~Runtime() noexcept;

    [[nodiscard]] Result<Isolate> createIsolate() noexcept;
    [[nodiscard]] Status shutdown() noexcept;

private:
    explicit Runtime(RuntimeConfig config);

    std::shared_ptr<detail::RuntimeControl> control_;
    std::unique_ptr<detail::RuntimeImpl> impl_;
};

} // namespace luax
