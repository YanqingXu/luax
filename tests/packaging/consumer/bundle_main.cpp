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

} // 命名空间

int main() {
    luax::BundleManifest manifest;
    manifest.compatibility.bundle = identity(luax::currentBundleCompatibilityVersion, 1);
    manifest.compatibility.bytecode = identity(luax::currentBytecodeCompatibilityVersion, 2);
    manifest.compatibility.compiler = identity(luax::currentCompilerCompatibilityVersion, 3);
    manifest.compatibility.runtime = identity(luax::currentRuntimeCompatibilityVersion, 4);
    manifest.compatibility.language = identity(luax::currentLanguageVersion, 5);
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
        hex<luax::bundleSignatureBytes>("a4bf45afb9ea9c5cea3bdb207ac8c5c2058fdf45b1f6b0084bd842acd1e80aa315cc70a1a951e4"
                                        "53cdae34599c23c08f3f68d138b16e4b800a8c8b2695f5010a");
    const auto signedManifest = luax::encodeBundleManifest(manifest);
    std::vector<std::byte> bundle(signedManifest.begin(), signedManifest.end());
    bundle.insert(bundle.end(), payload.begin(), payload.end());
    const auto verified = luax::verifySignedBundle(bundle, publicKey);
    if (!verified || *verified != manifest) {
        return 4;
    }
    if (luax::bundleDigest(bundle) !=
        hex<luax::bundleDigestBytes>("d05c30218fe10aac9204c3da1b8754e5d785e1ba7310402af6c870c0bf2f32bf")) {
        return 5;
    }
    auto historical = manifest;
    historical.compatibility.runtime.version = 1;
    historical.signature =
        hex<luax::bundleSignatureBytes>("429938e5d75fbd4c41644041f50f5e13568ac0ea1d5c9316f0c008ffeef11da766676b56f86468"
                                        "15730fea482a4d290ace134e3b17816cf48dced7ecedc28500");
    const auto historicalManifest = luax::encodeBundleManifest(historical);
    std::vector<std::byte> historicalBundle(historicalManifest.begin(), historicalManifest.end());
    historicalBundle.insert(historicalBundle.end(), payload.begin(), payload.end());
    if (!luax::verifySignedBundle(historicalBundle, publicKey) ||
        luax::bundleDigest(historicalBundle) !=
            hex<luax::bundleDigestBytes>("a0c824ec21690d5035b2cbb9a90a5c45eca4d67a790ba4d62e98d2aa47606a41")) {
        return 6;
    }
    const auto rejected = luax::checkBundleCompatibility(historical, manifest.compatibility);
    if (rejected || rejected.error().code != luax::BundleManifestErrorCode::compatibility_mismatch ||
        rejected.error().field != luax::BundleManifestField::runtime) {
        return 7;
    }
    return 0;
}
