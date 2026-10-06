#pragma once

/** @file Bundle.hpp @brief Canonical signed-Bundle compatibility manifest contract. */

#include <luax/Types.hpp>
#include <luax/ByteIo.hpp>
#include <luax/Language.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

namespace luax {

inline constexpr StrView bundleManifestMagic = "LUXB";
inline constexpr u16 bundleManifestEncodingVersion = 1;
inline constexpr usize bundleDigestBytes = 32;
inline constexpr usize bundlePublicKeyBytes = 32;
inline constexpr usize bundleKeyIdBytes = 16;
inline constexpr usize bundleSignatureBytes = 64;
inline constexpr usize bundleCompatibilityIdentityBytes = 36;
inline constexpr usize bundleCompatibilityIdentityCount = 9;
inline constexpr usize bundleManifestHeaderBytes = 12;
inline constexpr usize bundleManifestSignatureOffset = 424;
inline constexpr usize bundleManifestEncodedBytes = 488;

inline constexpr u32 currentBundleCompatibilityVersion = 1;
inline constexpr u32 currentBytecodeCompatibilityVersion = static_cast<u32>(currentBytecodeFormat);
inline constexpr u32 currentCompilerCompatibilityVersion = 1;
inline constexpr u32 currentRuntimeCompatibilityVersion = 2;
inline constexpr u32 currentHostApiCompatibilityVersion = 1;
inline constexpr u32 currentCapabilityManifestVersion = 1;
inline constexpr u32 currentStateSchemaVersion = 1;
inline constexpr u32 currentEffectSchemaVersion = 1;

using BundleDigest = Arr<std::byte, bundleDigestBytes>;
using BundlePublicKey = Arr<std::byte, bundlePublicKeyBytes>;
using BundleKeyId = Arr<std::byte, bundleKeyIdBytes>;
using BundleSignature = Arr<std::byte, bundleSignatureBytes>;
using EncodedBundleManifest = Arr<std::byte, bundleManifestEncodedBytes>;

enum class BundleSignatureAlgorithm : u16 {
    ed25519 = 1,
};

struct BundleCompatibilityIdentity {
    u32 version = 0;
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
    u64 epoch = 0;
    BundleDigest sourceDigest{};
    BundleDigest bytecodeDigest{};
    BundleKeyId keyId{};
    BundleSignatureAlgorithm signatureAlgorithm = BundleSignatureAlgorithm::ed25519;
    BundleSignature signature{};

    friend constexpr bool operator==(const BundleManifest&, const BundleManifest&) noexcept = default;
};

enum class BundleManifestField : u8 {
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

enum class BundleManifestErrorCode : u8 {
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

enum class BundleSignatureRequirement : u8 {
    allow_unsigned,
    require_unsigned,
    require_signed,
};

using BundleManifestResult = Expect<BundleManifest, BundleManifestError>;
using BundleManifestStatus = Expect<void, BundleManifestError>;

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
[[nodiscard]] StrView bundleManifestFieldName(BundleManifestField field) noexcept;
[[nodiscard]] StrView bundleManifestErrorCodeName(BundleManifestErrorCode code) noexcept;

static_assert(bundleManifestSignatureOffset + bundleSignatureBytes == bundleManifestEncodedBytes);
static_assert(bundleManifestHeaderBytes + bundleCompatibilityIdentityCount * bundleCompatibilityIdentityBytes + 8 +
                  bundleDigestBytes * 2 + bundleKeyIdBytes + bundleSignatureBytes ==
              bundleManifestEncodedBytes);

} // namespace luax
