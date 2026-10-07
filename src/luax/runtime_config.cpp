#include "luax/runtime_config.hpp"

#include <luax/Runtime.hpp>

#include "luax/runtime_errors.hpp"

#include <algorithm>
#include <string>

#if defined(LUAX_DEVELOPMENT_RUNTIME) == defined(LUAX_PRODUCTION_RUNTIME)
#error "Exactly one Luax Runtime build mode must be selected"
#endif

namespace luax::detail {
namespace {
#if defined(LUAX_DEVELOPMENT_RUNTIME)
constexpr RuntimeMode runtimeBuildMode = RuntimeMode::development;
#else
constexpr RuntimeMode runtimeBuildMode = RuntimeMode::production;
#endif
} // namespace

[[nodiscard]] std::optional<Error> validateConfig(const RuntimeConfig& config) {
    constexpr std::size_t maxIsolates = 65536;
    constexpr std::size_t maxModules = 1024 * 1024;
    constexpr std::size_t maxFunctions = 1024 * 1024;
    constexpr std::size_t maxNamespaces = 64 * 1024;
    constexpr std::size_t maxNamespaceEntries = 64 * 1024;
    constexpr std::size_t maxClasses = 64 * 1024;
    constexpr std::size_t maxClassMembers = 64 * 1024;
    constexpr std::size_t maxRetainedValues = 1024 * 1024;
    constexpr std::size_t maxSourceBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxSourcePieces = 1024 * 1024;
    constexpr std::size_t maxBytecodeBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxBytecodePieces = 1024 * 1024;
    constexpr std::size_t maxBytecodeVerificationWork = 64 * 1024 * 1024;
    constexpr std::size_t maxChunkNameBytes = 64 * 1024;
    constexpr std::size_t maxExportNameBytes = 64 * 1024;
    constexpr std::size_t maxArguments = 4096;
    constexpr std::size_t maxArgumentStringBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxArgumentBufferBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxResults = 4096;
    constexpr std::size_t maxResultStringBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxResultBufferBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxDiagnosticBytes = 64 * 1024;
    if (config.standardLibraries.jsonInputBytes == 0 || config.standardLibraries.jsonInputBytes > 64 * 1024 * 1024 ||
        config.standardLibraries.jsonOutputBytes == 0 || config.standardLibraries.jsonOutputBytes > 64 * 1024 * 1024 ||
        config.standardLibraries.jsonDepth == 0 || config.standardLibraries.jsonDepth > 64 ||
        config.standardLibraries.jsonNodes == 0 || config.standardLibraries.jsonNodes > 1024 * 1024) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration, "Invalid standard-library limits");
    }
    constexpr std::uint64_t maxHostBoundaryBytes = 256ULL * 1024 * 1024;
    constexpr std::uint64_t maxTransferNodes = 1024 * 1024;
    constexpr std::uint32_t maxTransferDepth = 64;
    constexpr std::uint64_t maxTransferCollectionEntries = 1024 * 1024;
    constexpr std::uint64_t maxTransferNameBytes = 64 * 1024;
    constexpr std::size_t maxTaggedScalarTypes = 4096;
    constexpr std::size_t maxTaggedScalarTypeNameBytes = 1024;
    constexpr std::size_t maxTaggedScalarTypeNameTotalBytes = 1024 * 1024;

    if (config.mode != runtimeBuildMode) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig mode does not match the linked Luax Runtime target");
    }
    if (config.mode == RuntimeMode::production && !config.bundlePolicy) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "Production RuntimeConfig requires a signed Bundle policy");
    }

    if (config.languageProfile != LanguageProfile::lua51_compat_v1 &&
        config.languageProfile != LanguageProfile::yan_game_strict_v1) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig contains an unknown language profile");
    }

    if (config.bundlePolicy) {
        const ProductionBundlePolicy& policy = *config.bundlePolicy;
        const bool missingPublicKey =
            std::ranges::all_of(policy.publicKey, [](std::byte value) { return value == std::byte{0}; });
        if (missingPublicKey || policy.epoch == 0) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig Bundle policy requires a public key and nonzero epoch");
        }
        const BundleCompatibility& compatibility = policy.compatibility;
        if (compatibility.bundle.version != currentBundleCompatibilityVersion ||
            compatibility.bytecode.version != currentBytecodeCompatibilityVersion ||
            compatibility.compiler.version != currentCompilerCompatibilityVersion ||
            compatibility.runtime.version != currentRuntimeCompatibilityVersion ||
            compatibility.language.version != languageProfileId(config.languageProfile) ||
            compatibility.hostApi.version != currentHostApiCompatibilityVersion ||
            compatibility.capabilities.version != currentCapabilityManifestVersion ||
            compatibility.stateSchema.version != currentStateSchemaVersion ||
            compatibility.effectSchema.version != currentEffectSchemaVersion) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig Bundle policy contains an unknown compatibility version");
        }
        BundleManifest probe;
        probe.compatibility = compatibility;
        probe.epoch = policy.epoch;
        probe.sourceDigest.fill(std::byte{1});
        probe.bytecodeDigest.fill(std::byte{1});
        probe.keyId = bundleKeyId(policy.publicKey);
        probe.signature.fill(std::byte{1});
        if (const auto valid = validateBundleManifest(probe); !valid) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig Bundle policy is incomplete at " +
                                 std::string(bundleManifestFieldName(valid.error().field)));
        }
    }

    const auto invalidHostBoundaryLimit = [maxHostBoundaryBytes](std::uint64_t limit) noexcept {
        return limit == 0 || (limit != HostBoundaryLimits::unlimited && limit > maxHostBoundaryBytes);
    };

    if (config.maxIsolates == 0 || config.maxIsolates > maxIsolates || config.maxModulesPerIsolate == 0 ||
        config.maxModulesPerIsolate > maxModules || config.maxFunctionsPerModule == 0 ||
        config.maxFunctionsPerModule > maxFunctions || config.maxNamespacesPerModule == 0 ||
        config.maxNamespacesPerModule > maxNamespaces || config.maxNamespaceEntries == 0 ||
        config.maxNamespaceEntries > maxNamespaceEntries || config.maxClassesPerModule == 0 ||
        config.maxClassesPerModule > maxClasses || config.maxClassMembers == 0 ||
        config.maxClassMembers > maxClassMembers || config.maxRetainedValuesPerModule == 0 ||
        config.maxRetainedValuesPerModule > maxRetainedValues || config.maxRetainedValueBytesPerModule == 0 ||
        config.maxRetainedValueBytesPerModule > maxHostBoundaryBytes || config.maxSourceBytes == 0 ||
        config.maxSourceBytes > maxSourceBytes || config.maxSourcePieces == 0 ||
        config.maxSourcePieces > maxSourcePieces || config.maxBytecodeBytes == 0 ||
        config.maxBytecodeBytes > maxBytecodeBytes || config.maxBytecodePieces == 0 ||
        config.maxBytecodePieces > maxBytecodePieces || config.maxBytecodeVerificationWork == 0 ||
        config.maxBytecodeVerificationWork > maxBytecodeVerificationWork || config.maxChunkNameBytes == 0 ||
        config.maxChunkNameBytes > maxChunkNameBytes || config.maxExportNameBytes == 0 ||
        config.maxExportNameBytes > maxExportNameBytes || config.maxArguments == 0 ||
        config.maxArguments > maxArguments || config.maxArgumentStringBytes == 0 ||
        config.maxArgumentStringBytes > maxArgumentStringBytes || config.maxArgumentBufferBytes == 0 ||
        config.maxArgumentBufferBytes > maxArgumentBufferBytes || config.maxResults == 0 ||
        config.maxResults > maxResults || config.maxResultStringBytes == 0 ||
        config.maxResultStringBytes > maxResultStringBytes || config.maxResultBufferBytes == 0 ||
        config.maxResultBufferBytes > maxResultBufferBytes || config.maxDiagnosticBytes == 0 ||
        config.maxDiagnosticBytes > maxDiagnosticBytes || config.maxTaggedScalarTypes == 0 ||
        config.maxTaggedScalarTypes > maxTaggedScalarTypes || config.maxTaggedScalarTypeNameBytes == 0 ||
        config.maxTaggedScalarTypeNameBytes > maxTaggedScalarTypeNameBytes ||
        config.maxTaggedScalarTypeNameTotalBytes == 0 ||
        config.maxTaggedScalarTypeNameTotalBytes > maxTaggedScalarTypeNameTotalBytes ||
        invalidHostBoundaryLimit(config.hostBoundary.argumentBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.resultBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.copyBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.conversionBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.retainedBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.effectBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.diagnosticBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.descriptorBytes) || config.awaitRequests.maxRequestBytes == 0 ||
        config.awaitRequests.maxRequestBytes > maxHostBoundaryBytes || config.awaitRequests.maxNameBytes == 0 ||
        config.awaitRequests.maxNameBytes > maxTransferNameBytes ||
        config.awaitRequests.transferValue.maxTotalBytes == 0 ||
        config.awaitRequests.transferValue.maxTotalBytes > config.awaitRequests.maxRequestBytes ||
        config.awaitRequests.transferValue.maxNodes == 0 ||
        config.awaitRequests.transferValue.maxNodes > maxTransferNodes ||
        config.awaitRequests.transferValue.maxDepth == 0 ||
        config.awaitRequests.transferValue.maxDepth > maxTransferDepth ||
        config.awaitRequests.transferValue.maxStringBytes == 0 ||
        config.awaitRequests.transferValue.maxStringBytes > maxHostBoundaryBytes ||
        config.awaitRequests.transferValue.maxBufferBytes == 0 ||
        config.awaitRequests.transferValue.maxBufferBytes > maxHostBoundaryBytes ||
        config.awaitRequests.transferValue.maxArrayElements == 0 ||
        config.awaitRequests.transferValue.maxArrayElements > maxTransferCollectionEntries ||
        config.awaitRequests.transferValue.maxObjectEntries == 0 ||
        config.awaitRequests.transferValue.maxObjectEntries > maxTransferCollectionEntries ||
        config.awaitRequests.transferValue.maxObjectKeyBytes == 0 ||
        config.awaitRequests.transferValue.maxObjectKeyBytes > maxTransferNameBytes) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig contains a zero or unsupported bound");
    }

    const auto validMemoryBudget = [](const MemoryBudgetLimits& limits) noexcept {
        if (limits.hardLimitBytes == MemoryBudgetLimits::unlimited) {
            return limits.emergencyReserveBytes == 0;
        }
        if (limits.emergencyReserveBytes > limits.hardLimitBytes) {
            return false;
        }
        const std::size_t normalLimit = limits.hardLimitBytes - limits.emergencyReserveBytes;
        return limits.softLimitBytes == MemoryBudgetLimits::unlimited || limits.softLimitBytes <= normalLimit;
    };
    if (!validMemoryBudget(config.memory.process) || !validMemoryBudget(config.memory.service) ||
        !validMemoryBudget(config.memory.shard) || !validMemoryBudget(config.memory.generation) ||
        !validMemoryBudget(config.memory.module) || !validMemoryBudget(config.memory.invocation)) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig memory limits require soft <= hard - reserve and a finite reserve owner");
    }
    const auto defaultMemoryBudget = [](const MemoryBudgetLimits& limits) noexcept {
        return limits.softLimitBytes == MemoryBudgetLimits::unlimited &&
               limits.hardLimitBytes == MemoryBudgetLimits::unlimited && limits.emergencyReserveBytes == 0;
    };
    if (config.memoryBudget != nullptr &&
        (config.memoryBudget->scope() != MemoryScope::service || config.memoryResource != nullptr ||
         !defaultMemoryBudget(config.memory.process) || !defaultMemoryBudget(config.memory.service))) {
        return makeError(
            ErrorCode::invalid_argument, ErrorPhase::configuration,
            "RuntimeConfig shared memoryBudget must be a service group and exclusively owns process/service policy");
    }

    if (config.taggedScalarTypes.size() > config.maxTaggedScalarTypes) {
        return makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                         "RuntimeConfig TaggedScalar type registry exceeds its entry limit");
    }

    const auto validTypeName = [](std::string_view name) {
        const auto asciiLetter = [](char value) {
            return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
        };
        const auto asciiDigit = [](char value) { return value >= '0' && value <= '9'; };
        if (name.empty() || !asciiLetter(name.front())) {
            return false;
        }
        return std::ranges::all_of(
            name, [&](char value) { return asciiLetter(value) || asciiDigit(value) || value == '_' || value == '.'; });
    };

    std::size_t typeNameBytes = 0;
    for (std::size_t index = 0; index < config.taggedScalarTypes.size(); ++index) {
        const TaggedScalarType& entry = config.taggedScalarTypes[index];
        if (entry.type.id == 0 || entry.type.version == 0) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type tags must have non-zero id and version");
        }
        if (entry.bitWidth == 0 || entry.bitWidth > 64) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar bit width must be in [1, 64]");
        }
        if (entry.name.size() > config.maxTaggedScalarTypeNameBytes || !validTypeName(entry.name)) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type name is invalid or exceeds its byte limit");
        }
        if (entry.name.size() > config.maxTaggedScalarTypeNameTotalBytes - typeNameBytes) {
            return makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type names exceed their total byte limit");
        }
        typeNameBytes += entry.name.size();
        for (std::size_t previous = 0; previous < index; ++previous) {
            const TaggedScalarType& existing = config.taggedScalarTypes[previous];
            if (entry.type == existing.type) {
                return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                 "RuntimeConfig TaggedScalar type tags must be unique");
            }
            if (entry.name == existing.name) {
                return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                 "RuntimeConfig TaggedScalar type names must be unique");
            }
        }
    }
    return std::nullopt;
}

} // namespace luax::detail
