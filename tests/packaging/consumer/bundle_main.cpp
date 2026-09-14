#include <luax/Bundle.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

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

[[nodiscard]] constexpr std::uint8_t nibble(char value) {
    return value >= '0' && value <= '9' ? static_cast<std::uint8_t>(value - '0')
                                        : static_cast<std::uint8_t>(value - 'a' + 10);
}

template <std::size_t Size> [[nodiscard]] constexpr std::array<std::byte, Size> hex(std::string_view text) {
    std::array<std::byte, Size> result{};
    for (std::size_t index = 0; index < Size; ++index) {
        result[index] =
            std::byte(static_cast<std::uint8_t>((nibble(text[index * 2]) << 4U) | nibble(text[index * 2 + 1])));
    }
    return result;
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
    constexpr std::array payload = {std::byte{'L'}, std::byte{'U'}, std::byte{'X'}, std::byte{'3'}, std::byte{1}};
    constexpr auto publicKey =
        hex<luax::bundlePublicKeyBytes>("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    manifest.bytecodeDigest = luax::bundleDigest(payload);
    manifest.keyId = luax::bundleKeyId(publicKey);

    const auto encoded = luax::encodeBundleManifest(manifest);
    const auto decoded = luax::decodeBundleManifest(encoded);
    if (!decoded || *decoded != manifest || luax::bundleManifestSigningBytes(encoded).size() != 424) {
        return 1;
    }
    if (!luax::validateBundleManifest(*decoded, luax::BundleSignatureRequirement::require_unsigned)) {
        return 2;
    }
    if (!luax::checkBundleCompatibility(*decoded, manifest.compatibility,
                                        luax::BundleSignatureRequirement::require_unsigned)) {
        return 3;
    }
    manifest.signature =
        hex<luax::bundleSignatureBytes>("dee9a5368d9d7a31baf69b3f486ade116f5a7f2d07cd94aa6ede4d0347f100ed0"
                                        "b549427e104eebe8ef3f2ffeab1f9a9bd69fc56d15520c9a4fb8cb171dd3408");
    const auto signedManifest = luax::encodeBundleManifest(manifest);
    std::vector<std::byte> bundle(signedManifest.begin(), signedManifest.end());
    bundle.insert(bundle.end(), payload.begin(), payload.end());
    const auto verified = luax::verifySignedBundle(bundle, publicKey);
    if (!verified || *verified != manifest) {
        return 4;
    }
    if (luax::bundleDigest(bundle) !=
        hex<luax::bundleDigestBytes>("34a52b1917b5227a71f4f05e379ea42a5c7ca764ccfec17e91c2ddc864228392")) {
        return 5;
    }
    auto historical = manifest;
    historical.compatibility.runtime.version = 1;
    historical.signature =
        hex<luax::bundleSignatureBytes>("c3fd7ba91b29eb759d6bc75881810295f45d49ffed8372ba3bfe16aa8e3efe58"
                                        "806bb4f7cb236de2339b1bfd4e16eba4bee14cfc94a871e4f6444d625c8fe109");
    const auto historicalManifest = luax::encodeBundleManifest(historical);
    std::vector<std::byte> historicalBundle(historicalManifest.begin(), historicalManifest.end());
    historicalBundle.insert(historicalBundle.end(), payload.begin(), payload.end());
    if (!luax::verifySignedBundle(historicalBundle, publicKey) ||
        luax::bundleDigest(historicalBundle) !=
            hex<luax::bundleDigestBytes>("e540619a6facd396cd0155cc87014c0d9f2b0be019d8ba33d3e18d5fbe8d4958")) {
        return 6;
    }
    const auto rejected = luax::checkBundleCompatibility(historical, manifest.compatibility);
    if (rejected || rejected.error().code != luax::BundleManifestErrorCode::compatibility_mismatch ||
        rejected.error().field != luax::BundleManifestField::runtime) {
        return 7;
    }
    return 0;
}
