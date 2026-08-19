#pragma once

#include <luax/Bundle.hpp>

#include <array>
#include <cstddef>
#include <span>

namespace Lua::BundleCrypto {

inline constexpr std::size_t ed25519SeedBytes = 32;
using Ed25519Seed = std::array<std::byte, ed25519SeedBytes>;

[[nodiscard]] luax::BundlePublicKey ed25519PublicKey(const Ed25519Seed& seed) noexcept;
[[nodiscard]] luax::BundleSignature ed25519Sign(const Ed25519Seed& seed, std::span<const std::byte> message) noexcept;
[[nodiscard]] bool ed25519Verify(const luax::BundlePublicKey& publicKey, std::span<const std::byte> message,
                                 const luax::BundleSignature& signature) noexcept;
void secureWipe(std::span<std::byte> secret) noexcept;

} // namespace Lua::BundleCrypto
