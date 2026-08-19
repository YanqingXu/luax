#include <luax/Bundle.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace {

template <std::size_t Size> [[nodiscard]] std::array<std::byte, Size> filled(std::uint8_t seed) {
    std::array<std::byte, Size> result{};
    for (std::size_t index = 0; index < Size; ++index) {
        result[index] = std::byte(static_cast<std::uint8_t>(seed + static_cast<std::uint8_t>(index)));
    }
    return result;
}

[[nodiscard]] luax::BundleCompatibilityIdentity identity(std::uint32_t version, std::uint8_t seed) {
    return {version, filled<luax::bundleDigestBytes>(seed)};
}

} // namespace

int main() {
    luax::BundleManifest manifest;
    manifest.compatibility.bundle = identity(luax::currentBundleCompatibilityVersion, 1);
    manifest.compatibility.bytecode = identity(luax::currentBytecodeCompatibilityVersion, 2);
    manifest.compatibility.compiler = identity(luax::currentCompilerCompatibilityVersion, 3);
    manifest.compatibility.runtime = identity(luax::currentRuntimeCompatibilityVersion, 4);
    manifest.compatibility.language = identity(luax::languageProfileId(luax::LanguageProfile::yan_game_strict_v1), 5);
    manifest.compatibility.hostApi = identity(luax::currentHostApiCompatibilityVersion, 6);
    manifest.compatibility.capabilities = identity(luax::currentCapabilityManifestVersion, 7);
    manifest.compatibility.stateSchema = identity(luax::currentStateSchemaVersion, 8);
    manifest.compatibility.effectSchema = identity(luax::currentEffectSchemaVersion, 9);
    manifest.epoch = 1;
    manifest.sourceDigest = filled<luax::bundleDigestBytes>(10);
    manifest.bytecodeDigest = filled<luax::bundleDigestBytes>(11);
    manifest.keyId = filled<luax::bundleKeyIdBytes>(12);

    const auto encoded = luax::encodeBundleManifest(manifest);
    const auto decoded = luax::decodeBundleManifest(encoded);
    if (!decoded || *decoded != manifest || luax::bundleManifestSigningBytes(encoded).size() != 424) {
        return 1;
    }
    if (!luax::validateBundleManifest(*decoded, luax::BundleSignatureRequirement::require_unsigned)) {
        return 2;
    }
    return luax::checkBundleCompatibility(*decoded, manifest.compatibility,
                                          luax::BundleSignatureRequirement::require_unsigned)
               ? 0
               : 3;
}
