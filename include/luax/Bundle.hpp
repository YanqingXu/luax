#pragma once

/** @file Bundle.hpp @brief Canonical signed-Bundle compatibility manifest contract. */

#include <luax/ByteIo.hpp>
#include <luax/Language.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

namespace luax {

inline constexpr std::string_view bundleManifestMagic = "LUXB";
inline constexpr std::uint16_t bundleManifestEncodingVersion = 1;
inline constexpr std::size_t bundleDigestBytes = 32;
inline constexpr std::size_t bundlePublicKeyBytes = 32;
inline constexpr std::size_t bundleKeyIdBytes = 16;
inline constexpr std::size_t bundleSignatureBytes = 64;
inline constexpr std::size_t bundleCompatibilityIdentityBytes = 36;
inline constexpr std::size_t bundleCompatibilityIdentityCount = 9;
inline constexpr std::size_t bundleManifestHeaderBytes = 12;
inline constexpr std::size_t bundleManifestSignatureOffset = 424;
inline constexpr std::size_t bundleManifestEncodedBytes = 488;

inline constexpr std::uint32_t currentBundleCompatibilityVersion = 1;
inline constexpr std::uint32_t currentBytecodeCompatibilityVersion = static_cast<std::uint32_t>(currentBytecodeFormat);
inline constexpr std::uint32_t currentCompilerCompatibilityVersion = 1;
inline constexpr std::uint32_t currentRuntimeCompatibilityVersion = 1;
inline constexpr std::uint32_t currentHostApiCompatibilityVersion = 1;
inline constexpr std::uint32_t currentCapabilityManifestVersion = 1;
inline constexpr std::uint32_t currentStateSchemaVersion = 1;
inline constexpr std::uint32_t currentEffectSchemaVersion = 1;

using BundleDigest = std::array<std::byte, bundleDigestBytes>;
using BundlePublicKey = std::array<std::byte, bundlePublicKeyBytes>;
using BundleKeyId = std::array<std::byte, bundleKeyIdBytes>;
using BundleSignature = std::array<std::byte, bundleSignatureBytes>;
using EncodedBundleManifest = std::array<std::byte, bundleManifestEncodedBytes>;

enum class BundleSignatureAlgorithm : std::uint16_t {
    ed25519 = 1,
};

struct BundleCompatibilityIdentity {
    std::uint32_t version = 0;
    BundleDigest hash{};

    friend constexpr bool operator==(const BundleCompatibilityIdentity&,
                                     const BundleCompatibilityIdentity&) noexcept = default;
};

struct BundleCompatibility {
    BundleCompatibilityIdentity bundle;
    BundleCompatibilityIdentity bytecode;
    BundleCompatibilityIdentity compiler;
    BundleCompatibilityIdentity runtime;
    BundleCompatibilityIdentity language;
    BundleCompatibilityIdentity hostApi;
    BundleCompatibilityIdentity capabilities;
    BundleCompatibilityIdentity stateSchema;
    BundleCompatibilityIdentity effectSchema;

    friend constexpr bool operator==(const BundleCompatibility&, const BundleCompatibility&) noexcept = default;
};

struct BundleManifest {
    BundleCompatibility compatibility;
    std::uint64_t epoch = 0;
    BundleDigest sourceDigest{};
    BundleDigest bytecodeDigest{};
    BundleKeyId keyId{};
    BundleSignatureAlgorithm signatureAlgorithm = BundleSignatureAlgorithm::ed25519;
    BundleSignature signature{};

    friend constexpr bool operator==(const BundleManifest&, const BundleManifest&) noexcept = default;
};

enum class BundleManifestField : std::uint8_t {
    manifest,
    bundle,
    bytecode,
    compiler,
    runtime,
    language,
    host_api,
    capabilities,
    state_schema,
    effect_schema,
    epoch,
    source_digest,
    bytecode_digest,
    key_id,
    signature_algorithm,
    signature,
};

enum class BundleManifestErrorCode : std::uint8_t {
    invalid_size,
    invalid_magic,
    unsupported_encoding,
    invalid_reserved,
    unsupported_signature_algorithm,
    unsupported_version,
    missing_version,
    missing_hash,
    invalid_language_profile,
    missing_epoch,
    missing_source_digest,
    missing_bytecode_digest,
    missing_key_id,
    missing_signature,
    unexpected_signature,
    compatibility_mismatch,
    missing_payload,
    bytecode_digest_mismatch,
    key_id_mismatch,
    invalid_signature,
};

struct BundleManifestError {
    BundleManifestErrorCode code = BundleManifestErrorCode::invalid_size;
    BundleManifestField field = BundleManifestField::manifest;

    friend constexpr bool operator==(const BundleManifestError&, const BundleManifestError&) noexcept = default;
};

enum class BundleSignatureRequirement : std::uint8_t {
    allow_unsigned,
    require_unsigned,
    require_signed,
};

using BundleManifestResult = std::expected<BundleManifest, BundleManifestError>;
using BundleManifestStatus = std::expected<void, BundleManifestError>;

[[nodiscard]] EncodedBundleManifest encodeBundleManifest(const BundleManifest& manifest) noexcept;
[[nodiscard]] BundleManifestResult decodeBundleManifest(std::span<const std::byte> encoded) noexcept;
[[nodiscard]] BundleManifestStatus validateBundleManifest(
    const BundleManifest& manifest,
    BundleSignatureRequirement signatureRequirement = BundleSignatureRequirement::require_signed) noexcept;
[[nodiscard]] BundleManifestStatus checkBundleCompatibility(
    const BundleManifest& manifest, const BundleCompatibility& expected,
    BundleSignatureRequirement signatureRequirement = BundleSignatureRequirement::require_signed) noexcept;
/** SHA-256 of exact bytes; used for whole-Bundle and compatibility identities. */
[[nodiscard]] BundleDigest bundleDigest(std::span<const std::byte> bytes) noexcept;
/** Stable key id: the first 16 bytes of SHA-256 over a raw 32-byte Ed25519 public key. */
[[nodiscard]] BundleKeyId bundleKeyId(const BundlePublicKey& publicKey) noexcept;
/**
 * Verifies the canonical manifest, payload digest, key id, and Ed25519 signature.
 * LUX3 structural/profile verification and runtime compatibility remain separate gates.
 */
[[nodiscard]] BundleManifestResult verifySignedBundle(std::span<const std::byte> encodedBundle,
                                                      const BundlePublicKey& publicKey) noexcept;
[[nodiscard]] std::span<const std::byte> bundleManifestSigningBytes(const EncodedBundleManifest& encoded) noexcept;
[[nodiscard]] std::string_view bundleManifestFieldName(BundleManifestField field) noexcept;
[[nodiscard]] std::string_view bundleManifestErrorCodeName(BundleManifestErrorCode code) noexcept;

static_assert(bundleManifestSignatureOffset + bundleSignatureBytes == bundleManifestEncodedBytes);
static_assert(bundleManifestHeaderBytes + bundleCompatibilityIdentityCount * bundleCompatibilityIdentityBytes + 8 +
                  bundleDigestBytes * 2 + bundleKeyIdBytes + bundleSignatureBytes ==
              bundleManifestEncodedBytes);

} // namespace luax
