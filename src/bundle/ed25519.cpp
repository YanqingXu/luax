#include "bundle/ed25519.hpp"

#include "third_party/monocypher/monocypher-ed25519.hpp"
#include "third_party/monocypher/monocypher.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace Lua::BundleCrypto {
namespace {

template <std::size_t Size>
[[nodiscard]] std::array<std::uint8_t, Size> toUnsigned(const std::array<std::byte, Size>& input) noexcept {
    std::array<std::uint8_t, Size> result{};
    std::ranges::transform(input, result.begin(), [](std::byte value) { return std::to_integer<std::uint8_t>(value); });
    return result;
}

template <std::size_t Size>
[[nodiscard]] std::array<std::byte, Size> toBytes(const std::array<std::uint8_t, Size>& input) noexcept {
    std::array<std::byte, Size> result{};
    std::ranges::transform(input, result.begin(), [](std::uint8_t value) { return std::byte(value); });
    return result;
}

} // namespace

luax::BundlePublicKey ed25519PublicKey(const Ed25519Seed& seed) noexcept {
    auto mutableSeed = toUnsigned(seed);
    std::array<std::uint8_t, 64> secretKey{};
    std::array<std::uint8_t, luax::bundlePublicKeyBytes> publicKey{};
    Crypto::Monocypher::crypto_ed25519_key_pair(secretKey.data(), publicKey.data(), mutableSeed.data());
    Crypto::Monocypher::crypto_wipe(mutableSeed.data(), mutableSeed.size());
    Crypto::Monocypher::crypto_wipe(secretKey.data(), secretKey.size());
    return toBytes(publicKey);
}

luax::BundleSignature ed25519Sign(const Ed25519Seed& seed, std::span<const std::byte> message) noexcept {
    auto mutableSeed = toUnsigned(seed);
    std::array<std::uint8_t, 64> secretKey{};
    std::array<std::uint8_t, luax::bundlePublicKeyBytes> publicKey{};
    std::array<std::uint8_t, luax::bundleSignatureBytes> signature{};
    Crypto::Monocypher::crypto_ed25519_key_pair(secretKey.data(), publicKey.data(), mutableSeed.data());
    Crypto::Monocypher::crypto_wipe(mutableSeed.data(), mutableSeed.size());
    const auto* messageBytes = reinterpret_cast<const std::uint8_t*>(message.data());
    Crypto::Monocypher::crypto_ed25519_sign(signature.data(), secretKey.data(), messageBytes, message.size());
    Crypto::Monocypher::crypto_wipe(secretKey.data(), secretKey.size());
    return toBytes(signature);
}

bool ed25519Verify(const luax::BundlePublicKey& publicKey, std::span<const std::byte> message,
                   const luax::BundleSignature& signature) noexcept {
    const auto key = toUnsigned(publicKey);
    const auto signedBytes = toUnsigned(signature);
    const auto* messageBytes = reinterpret_cast<const std::uint8_t*>(message.data());
    return Crypto::Monocypher::crypto_ed25519_check(signedBytes.data(), key.data(), messageBytes, message.size()) == 0;
}

void secureWipe(std::span<std::byte> secret) noexcept {
    Crypto::Monocypher::crypto_wipe(secret.data(), secret.size());
}

} // namespace Lua::BundleCrypto
