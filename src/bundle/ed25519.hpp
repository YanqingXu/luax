#pragma once

#include <luax/Bundle.hpp>

#include <array>
#include <cstddef>
#include <span>

namespace luax::core::BundleCrypto {

inline constexpr luax::usize ed25519SeedBytes = 32;
using Ed25519Seed = luax::Arr<std::byte, ed25519SeedBytes>;

[[nodiscard]] luax::BundlePublicKey ed25519PublicKey(const Ed25519Seed& seed) noexcept;
[[nodiscard]] luax::BundleSignature ed25519Sign(const Ed25519Seed& seed, luax::Span<const std::byte> message) noexcept;
[[nodiscard]] bool ed25519Verify(const luax::BundlePublicKey& publicKey, luax::Span<const std::byte> message,
                                 const luax::BundleSignature& signature) noexcept;
void secureWipe(luax::Span<std::byte> secret) noexcept;

} // 命名空间 luax::core::BundleCrypto
