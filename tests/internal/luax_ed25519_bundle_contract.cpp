#include "bundle/ed25519.hpp"

#include <luax/Bundle.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string_view>
#include <vector>

namespace {

[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax Ed25519 Bundle contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        fail(message);
    }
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

[[nodiscard]] luax::BundleManifest manifest(const luax::BundlePublicKey& publicKey,
                                            std::span<const std::byte> payload) {
    luax::BundleManifest result;
    result.compatibility.bundle = identity(luax::currentBundleCompatibilityVersion, 1);
    result.compatibility.bytecode = identity(luax::currentBytecodeCompatibilityVersion, 2);
    result.compatibility.compiler = identity(luax::currentCompilerCompatibilityVersion, 3);
    result.compatibility.runtime = identity(luax::currentRuntimeCompatibilityVersion, 4);
    result.compatibility.language = identity(luax::currentLanguageVersion, 5);
    result.compatibility.hostApi = identity(luax::currentHostApiCompatibilityVersion, 6);
    result.compatibility.capabilities = identity(luax::currentCapabilityManifestVersion, 7);
    result.compatibility.stateSchema = identity(luax::currentStateSchemaVersion, 8);
    result.compatibility.effectSchema = identity(luax::currentEffectSchemaVersion, 9);
    result.epoch = 42;
    result.sourceDigest = filled<luax::bundleDigestBytes>(10);
    result.bytecodeDigest = luax::bundleDigest(payload);
    result.keyId = luax::bundleKeyId(publicKey);
    return result;
}

void verifyRfc8032Vectors() {
    constexpr auto seed1 = hex<32>("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    constexpr auto public1 = hex<32>("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    constexpr auto signature1 = hex<64>("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                                        "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    require(luax::core::BundleCrypto::ed25519PublicKey(seed1) == public1, "RFC 8032 test 1 public key mismatch");
    require(luax::core::BundleCrypto::ed25519Sign(seed1, {}) == signature1, "RFC 8032 test 1 signature mismatch");
    require(luax::core::BundleCrypto::ed25519Verify(public1, {}, signature1), "RFC 8032 test 1 verify failed");

    constexpr auto seed2 = hex<32>("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb");
    constexpr auto public2 = hex<32>("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    constexpr auto signature2 = hex<64>("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
                                        "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00");
    constexpr std::array message2 = {std::byte{0x72}};
    require(luax::core::BundleCrypto::ed25519PublicKey(seed2) == public2, "RFC 8032 test 2 public key mismatch");
    require(luax::core::BundleCrypto::ed25519Sign(seed2, message2) == signature2, "RFC 8032 test 2 signature mismatch");
    require(luax::core::BundleCrypto::ed25519Verify(public2, message2, signature2), "RFC 8032 test 2 verify failed");
    auto forged = signature2;
    forged[17] ^= std::byte{0x80};
    require(!luax::core::BundleCrypto::ed25519Verify(public2, message2, forged), "forged RFC signature was accepted");
}

void verifySignedBundleGate() {
    constexpr auto seed = hex<32>("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    const luax::BundlePublicKey publicKey = luax::core::BundleCrypto::ed25519PublicKey(seed);
    const std::array payload = {std::byte{'L'}, std::byte{'U'}, std::byte{'X'}, std::byte{'3'}, std::byte{1}};
    luax::BundleManifest signedManifest = manifest(publicKey, payload);
    auto encodedManifest = luax::encodeBundleManifest(signedManifest);
    signedManifest.signature =
        luax::core::BundleCrypto::ed25519Sign(seed, std::span(encodedManifest).first(luax::bundleManifestSignatureOffset));
    encodedManifest = luax::encodeBundleManifest(signedManifest);
    std::vector<std::byte> bundle(encodedManifest.begin(), encodedManifest.end());
    bundle.insert(bundle.end(), payload.begin(), payload.end());

    const auto verified = luax::verifySignedBundle(bundle, publicKey);
    require(verified && *verified == signedManifest, "valid signed Bundle was rejected");

    auto tampered = bundle;
    tampered.back() ^= std::byte{1};
    auto rejected = luax::verifySignedBundle(tampered, publicKey);
    require(!rejected && rejected.error().code == luax::BundleManifestErrorCode::bytecode_digest_mismatch,
            "tampered payload was not rejected by its digest");

    tampered = bundle;
    tampered[luax::bundleManifestSignatureOffset] ^= std::byte{1};
    rejected = luax::verifySignedBundle(tampered, publicKey);
    require(!rejected && rejected.error().code == luax::BundleManifestErrorCode::invalid_signature,
            "tampered signature was accepted");

    auto wrongKey = publicKey;
    wrongKey[0] ^= std::byte{1};
    rejected = luax::verifySignedBundle(bundle, wrongKey);
    require(!rejected && rejected.error().code == luax::BundleManifestErrorCode::key_id_mismatch,
            "wrong public key was accepted");

    rejected = luax::verifySignedBundle(std::span(bundle).first(luax::bundleManifestEncodedBytes), publicKey);
    require(!rejected && rejected.error().code == luax::BundleManifestErrorCode::missing_payload,
            "manifest without payload was accepted");

    constexpr std::array abc = {std::byte{'a'}, std::byte{'b'}, std::byte{'c'}};
    require(luax::bundleDigest(abc) == hex<32>("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
            "public Bundle SHA-256 failed the abc vector");
}

} // 命名空间

int main() {
    verifyRfc8032Vectors();
    verifySignedBundleGate();
    std::cout << "Luax LUX-505 RFC 8032 and signed Bundle contract passed.\n";
    return 0;
}
