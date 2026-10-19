#include "bundle/ed25519.hpp"

#include "third_party/monocypher/monocypher-ed25519.hpp"
#include "third_party/monocypher/monocypher.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace luax::core::BundleCrypto {
namespace {

template <luax::usize Size>
[[nodiscard]] luax::Arr<luax::u8, Size> toUnsigned(const luax::Arr<std::byte, Size>& input) noexcept {
    luax::Arr<luax::u8, Size> result{};
    std::ranges::transform(input, result.begin(), [](std::byte value) { return std::to_integer<luax::u8>(value); });
    return result;
}

template <luax::usize Size>
[[nodiscard]] luax::Arr<std::byte, Size> toBytes(const luax::Arr<luax::u8, Size>& input) noexcept {
    luax::Arr<std::byte, Size> result{};
    std::ranges::transform(input, result.begin(), [](luax::u8 value) { return std::byte(value); });
    return result;
}

} // 命名空间

luax::BundlePublicKey ed25519PublicKey(const Ed25519Seed& seed) noexcept {
    auto mutableSeed = toUnsigned(seed);
    luax::Arr<luax::u8, 64> secretKey{};
    luax::Arr<luax::u8, luax::bundlePublicKeyBytes> publicKey{};
    Crypto::Monocypher::crypto_ed25519_key_pair(secretKey.data(), publicKey.data(), mutableSeed.data());
    Crypto::Monocypher::crypto_wipe(mutableSeed.data(), mutableSeed.size());
    Crypto::Monocypher::crypto_wipe(secretKey.data(), secretKey.size());
    return toBytes(publicKey);
}

luax::BundleSignature ed25519Sign(const Ed25519Seed& seed, luax::Span<const std::byte> message) noexcept {
    auto mutableSeed = toUnsigned(seed);
    luax::Arr<luax::u8, 64> secretKey{};
    luax::Arr<luax::u8, luax::bundlePublicKeyBytes> publicKey{};
    luax::Arr<luax::u8, luax::bundleSignatureBytes> signature{};
    Crypto::Monocypher::crypto_ed25519_key_pair(secretKey.data(), publicKey.data(), mutableSeed.data());
    Crypto::Monocypher::crypto_wipe(mutableSeed.data(), mutableSeed.size());
    const auto* messageBytes = reinterpret_cast<const luax::u8*>(message.data());
    Crypto::Monocypher::crypto_ed25519_sign(signature.data(), secretKey.data(), messageBytes, message.size());
    Crypto::Monocypher::crypto_wipe(secretKey.data(), secretKey.size());
    return toBytes(signature);
}

bool ed25519Verify(const luax::BundlePublicKey& publicKey, luax::Span<const std::byte> message,
                   const luax::BundleSignature& signature) noexcept {
    const auto key = toUnsigned(publicKey);
    const auto signedBytes = toUnsigned(signature);
    const auto* messageBytes = reinterpret_cast<const luax::u8*>(message.data());
    return Crypto::Monocypher::crypto_ed25519_check(signedBytes.data(), key.data(), messageBytes, message.size()) == 0;
}

void secureWipe(luax::Span<std::byte> secret) noexcept {
    Crypto::Monocypher::crypto_wipe(secret.data(), secret.size());
}

} // 命名空间 luax::core::BundleCrypto
