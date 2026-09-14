#include <luax/Bundle.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string_view>

namespace {

[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax Bundle manifest contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        fail(message);
    }
}

template <std::size_t Size> [[nodiscard]] std::array<std::byte, Size> bytes(std::uint8_t seed) {
    std::array<std::byte, Size> result{};
    for (std::size_t index = 0; index < result.size(); ++index) {
        result[index] = std::byte(static_cast<std::uint8_t>(seed + static_cast<std::uint8_t>(index)));
    }
    return result;
}

[[nodiscard]] luax::BundleCompatibilityIdentity identity(std::uint32_t version, std::uint8_t seed) {
    return {version, bytes<luax::bundleDigestBytes>(seed)};
}

[[nodiscard]] luax::BundleManifest manifest() {
    luax::BundleManifest result;
    result.compatibility.bundle = identity(luax::currentBundleCompatibilityVersion, 1);
    result.compatibility.bytecode = identity(luax::currentBytecodeCompatibilityVersion, 33);
    result.compatibility.compiler = identity(luax::currentCompilerCompatibilityVersion, 65);
    result.compatibility.runtime = identity(luax::currentRuntimeCompatibilityVersion, 97);
    result.compatibility.language = identity(luax::languageProfileId(luax::LanguageProfile::yan_game_strict_v1), 129);
    result.compatibility.hostApi = identity(luax::currentHostApiCompatibilityVersion, 161);
    result.compatibility.capabilities = identity(luax::currentCapabilityManifestVersion, 193);
    result.compatibility.stateSchema = identity(luax::currentStateSchemaVersion, 17);
    result.compatibility.effectSchema = identity(luax::currentEffectSchemaVersion, 49);
    result.epoch = 0x0102'0304'0506'0708ULL;
    result.sourceDigest = bytes<luax::bundleDigestBytes>(81);
    result.bytecodeDigest = bytes<luax::bundleDigestBytes>(113);
    result.keyId = bytes<luax::bundleKeyIdBytes>(145);
    result.signature = bytes<luax::bundleSignatureBytes>(177);
    return result;
}

void requireError(const luax::BundleManifestStatus& status, luax::BundleManifestErrorCode code,
                  luax::BundleManifestField field, std::string_view message) {
    require(!status.has_value(), message);
    require(status.error() == luax::BundleManifestError{code, field}, message);
}

void requireDecodeError(const luax::BundleManifestResult& result, luax::BundleManifestErrorCode code,
                        luax::BundleManifestField field, std::string_view message) {
    require(!result.has_value(), message);
    require(result.error() == luax::BundleManifestError{code, field}, message);
}

[[nodiscard]] std::uint16_t u16(const luax::EncodedBundleManifest& encoded, std::size_t offset) {
    return static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(encoded[offset])) |
           static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(encoded[offset + 1])) << 8U;
}

[[nodiscard]] std::uint32_t u32(const luax::EncodedBundleManifest& encoded, std::size_t offset) {
    std::uint32_t result = 0;
    for (unsigned index = 0; index < 4; ++index) {
        result |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(encoded[offset + index])) << (index * 8U);
    }
    return result;
}

[[nodiscard]] std::uint64_t u64(const luax::EncodedBundleManifest& encoded, std::size_t offset) {
    std::uint64_t result = 0;
    for (unsigned index = 0; index < 8; ++index) {
        result |= static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(encoded[offset + index])) << (index * 8U);
    }
    return result;
}

[[nodiscard]] std::uint64_t canonicalFingerprint(const luax::EncodedBundleManifest& encoded) {
    std::uint64_t result = 14'695'981'039'346'656'037ULL;
    for (const std::byte value : encoded) {
        result ^= std::to_integer<std::uint8_t>(value);
        result *= 1'099'511'628'211ULL;
    }
    return result;
}

void verifyCanonicalWire() {
    const luax::BundleManifest original = manifest();
    const luax::EncodedBundleManifest encoded = luax::encodeBundleManifest(original);
    require(encoded.size() == 488 && luax::bundleManifestSignatureOffset == 424,
            "manifest and signing-region sizes are not frozen");
    require(std::ranges::equal(luax::bundleManifestMagic, std::span(encoded).first(luax::bundleManifestMagic.size()),
                               [](char expected, std::byte actual) {
                                   return std::byte(static_cast<unsigned char>(expected)) == actual;
                               }),
            "manifest magic is not LUXB");
    require(u16(encoded, 4) == 1 && u16(encoded, 6) == 488 && u16(encoded, 8) == 1 && u16(encoded, 10) == 0,
            "manifest header is not canonical little-endian v1/Ed25519");

    constexpr std::array<std::size_t, luax::bundleCompatibilityIdentityCount> identityOffsets = {
        12, 48, 84, 120, 156, 192, 228, 264, 300,
    };
    const std::array expectedVersions = {
        luax::currentBundleCompatibilityVersion,
        luax::currentBytecodeCompatibilityVersion,
        luax::currentCompilerCompatibilityVersion,
        luax::currentRuntimeCompatibilityVersion,
        luax::languageProfileId(luax::LanguageProfile::yan_game_strict_v1),
        luax::currentHostApiCompatibilityVersion,
        luax::currentCapabilityManifestVersion,
        luax::currentStateSchemaVersion,
        luax::currentEffectSchemaVersion,
    };
    for (std::size_t index = 0; index < identityOffsets.size(); ++index) {
        require(u32(encoded, identityOffsets[index]) == expectedVersions[index],
                "compatibility identity order or version encoding changed");
    }
    require(u64(encoded, 336) == original.epoch, "epoch is not encoded as fixed little-endian u64");
    require(std::ranges::equal(original.sourceDigest, std::span(encoded).subspan(344, 32)),
            "source digest offset changed");
    require(std::ranges::equal(original.bytecodeDigest, std::span(encoded).subspan(376, 32)),
            "bytecode digest offset changed");
    require(std::ranges::equal(original.keyId, std::span(encoded).subspan(408, 16)), "key-id offset changed");
    require(std::ranges::equal(original.signature, std::span(encoded).subspan(424, 64)), "signature offset changed");
    require(canonicalFingerprint(encoded) == 0x10d5'8125'28d5'bc71ULL,
            "canonical RuntimeV2 488-byte manifest fingerprint changed");
    auto historical = original;
    historical.compatibility.runtime.version = 1;
    require(canonicalFingerprint(luax::encodeBundleManifest(historical)) == 0x5fb3'd788'b46c'9cf2ULL,
            "frozen RuntimeV1 manifest wire fingerprint changed");

    const auto decoded = luax::decodeBundleManifest(encoded);
    require(decoded.has_value() && *decoded == original, "canonical manifest round trip changed a field");
    require(luax::bundleManifestSigningBytes(encoded).size() == luax::bundleManifestSignatureOffset,
            "signing message does not end immediately before signature");
    luax::BundleManifest resigned = original;
    resigned.signature[0] ^= std::byte{0xff};
    const auto resignedBytes = luax::encodeBundleManifest(resigned);
    require(
        std::ranges::equal(luax::bundleManifestSigningBytes(encoded), luax::bundleManifestSigningBytes(resignedBytes)),
        "signature bytes are included in their own signed message");
    require(encoded != resignedBytes, "signature field is not serialized");
}

void verifyStructuralDecode() {
    const auto valid = luax::encodeBundleManifest(manifest());
    requireDecodeError(luax::decodeBundleManifest(std::span(valid).first(valid.size() - 1)),
                       luax::BundleManifestErrorCode::invalid_size, luax::BundleManifestField::manifest,
                       "truncated manifest was accepted");
    std::array<std::byte, luax::bundleManifestEncodedBytes + 1> trailing{};
    std::copy(valid.begin(), valid.end(), trailing.begin());
    requireDecodeError(luax::decodeBundleManifest(trailing), luax::BundleManifestErrorCode::invalid_size,
                       luax::BundleManifestField::manifest, "manifest trailing data was accepted");

    auto malformed = valid;
    malformed[0] ^= std::byte{1};
    requireDecodeError(luax::decodeBundleManifest(malformed), luax::BundleManifestErrorCode::invalid_magic,
                       luax::BundleManifestField::manifest, "wrong manifest magic was accepted");
    malformed = valid;
    malformed[4] = std::byte{2};
    requireDecodeError(luax::decodeBundleManifest(malformed), luax::BundleManifestErrorCode::unsupported_encoding,
                       luax::BundleManifestField::manifest, "unknown encoding version was accepted");
    malformed = valid;
    malformed[6] = std::byte{0};
    requireDecodeError(luax::decodeBundleManifest(malformed), luax::BundleManifestErrorCode::unsupported_encoding,
                       luax::BundleManifestField::manifest, "wrong encoded-size identity was accepted");
    malformed = valid;
    malformed[8] = std::byte{2};
    requireDecodeError(luax::decodeBundleManifest(malformed),
                       luax::BundleManifestErrorCode::unsupported_signature_algorithm,
                       luax::BundleManifestField::signature_algorithm, "unknown signature algorithm was accepted");
    malformed = valid;
    malformed[10] = std::byte{1};
    requireDecodeError(luax::decodeBundleManifest(malformed), luax::BundleManifestErrorCode::invalid_reserved,
                       luax::BundleManifestField::manifest, "nonzero reserved bits were accepted");
}

void verifyValidation() {
    const luax::BundleManifest valid = manifest();
    require(luax::validateBundleManifest(valid).has_value(), "valid signed manifest was rejected");
    require(luax::checkBundleCompatibility(valid, valid.compatibility).has_value(),
            "exact compatibility identity was rejected");

    luax::BundleManifest changed = valid;
    changed.compatibility.runtime.version = 1;
    requireError(luax::checkBundleCompatibility(changed, valid.compatibility),
                 luax::BundleManifestErrorCode::compatibility_mismatch, luax::BundleManifestField::runtime,
                 "RuntimeV1 manifest matched a RuntimeV2 policy");
    changed = valid;
    changed.signatureAlgorithm = static_cast<luax::BundleSignatureAlgorithm>(2);
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::unsupported_signature_algorithm,
                 luax::BundleManifestField::signature_algorithm, "unknown in-memory signature algorithm was accepted");
    changed = valid;
    changed.compatibility.bundle.version = 2;
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::unsupported_version,
                 luax::BundleManifestField::bundle, "unknown Bundle format version was accepted");
    changed = valid;
    changed.compatibility.bytecode.version = 2;
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::unsupported_version,
                 luax::BundleManifestField::bytecode, "non-LUX3 bytecode version was accepted");
    changed = valid;
    changed.compatibility.language.version = 0x1234'5678U;
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::invalid_language_profile,
                 luax::BundleManifestField::language, "unknown language profile was accepted");

    using IdentityMember = luax::BundleCompatibilityIdentity luax::BundleCompatibility::*;
    constexpr std::array<IdentityMember, 6> requiredVersionMembers = {
        &luax::BundleCompatibility::compiler,    &luax::BundleCompatibility::runtime,
        &luax::BundleCompatibility::hostApi,     &luax::BundleCompatibility::capabilities,
        &luax::BundleCompatibility::stateSchema, &luax::BundleCompatibility::effectSchema,
    };
    constexpr std::array requiredVersionFields = {
        luax::BundleManifestField::compiler,     luax::BundleManifestField::runtime,
        luax::BundleManifestField::host_api,     luax::BundleManifestField::capabilities,
        luax::BundleManifestField::state_schema, luax::BundleManifestField::effect_schema,
    };
    for (std::size_t index = 0; index < requiredVersionMembers.size(); ++index) {
        changed = valid;
        (changed.compatibility.*requiredVersionMembers[index]).version = 0;
        requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::missing_version,
                     requiredVersionFields[index], "zero compatibility version was accepted");
    }

    constexpr std::array<IdentityMember, luax::bundleCompatibilityIdentityCount> identityMembers = {
        &luax::BundleCompatibility::bundle,       &luax::BundleCompatibility::bytecode,
        &luax::BundleCompatibility::compiler,     &luax::BundleCompatibility::runtime,
        &luax::BundleCompatibility::language,     &luax::BundleCompatibility::hostApi,
        &luax::BundleCompatibility::capabilities, &luax::BundleCompatibility::stateSchema,
        &luax::BundleCompatibility::effectSchema,
    };
    constexpr std::array identityFields = {
        luax::BundleManifestField::bundle,        luax::BundleManifestField::bytecode,
        luax::BundleManifestField::compiler,      luax::BundleManifestField::runtime,
        luax::BundleManifestField::language,      luax::BundleManifestField::host_api,
        luax::BundleManifestField::capabilities,  luax::BundleManifestField::state_schema,
        luax::BundleManifestField::effect_schema,
    };
    for (std::size_t index = 0; index < identityMembers.size(); ++index) {
        changed = valid;
        (changed.compatibility.*identityMembers[index]).hash = {};
        requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::missing_hash,
                     identityFields[index], "zero compatibility hash was accepted");
    }

    changed = valid;
    changed.epoch = 0;
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::missing_epoch,
                 luax::BundleManifestField::epoch, "zero module epoch was accepted");
    changed = valid;
    changed.sourceDigest = {};
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::missing_source_digest,
                 luax::BundleManifestField::source_digest, "zero source digest was accepted");
    changed = valid;
    changed.bytecodeDigest = {};
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::missing_bytecode_digest,
                 luax::BundleManifestField::bytecode_digest, "zero bytecode digest was accepted");
    changed = valid;
    changed.keyId = {};
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::missing_key_id,
                 luax::BundleManifestField::key_id, "zero signing key id was accepted");

    changed = valid;
    changed.signature = {};
    requireError(luax::validateBundleManifest(changed), luax::BundleManifestErrorCode::missing_signature,
                 luax::BundleManifestField::signature, "unsigned manifest passed the secure default");
    require(luax::validateBundleManifest(changed, luax::BundleSignatureRequirement::allow_unsigned).has_value(),
            "explicit unsigned construction flow was rejected");
    require(luax::validateBundleManifest(changed, luax::BundleSignatureRequirement::require_unsigned).has_value(),
            "unsigned-only construction flow was rejected");
    requireError(luax::validateBundleManifest(valid, luax::BundleSignatureRequirement::require_unsigned),
                 luax::BundleManifestErrorCode::unexpected_signature, luax::BundleManifestField::signature,
                 "signed manifest passed an unsigned-only construction flow");

    require(luax::bundleManifestFieldName(luax::BundleManifestField::host_api) == "host_api" &&
                luax::bundleManifestErrorCodeName(luax::BundleManifestErrorCode::compatibility_mismatch) ==
                    "compatibility_mismatch",
            "stable Bundle diagnostic names changed");
}

void verifyCompatibilityMatrix() {
    const luax::BundleManifest valid = manifest();
    using IdentityMember = luax::BundleCompatibilityIdentity luax::BundleCompatibility::*;
    constexpr std::array<IdentityMember, luax::bundleCompatibilityIdentityCount> identityMembers = {
        &luax::BundleCompatibility::bundle,       &luax::BundleCompatibility::bytecode,
        &luax::BundleCompatibility::compiler,     &luax::BundleCompatibility::runtime,
        &luax::BundleCompatibility::language,     &luax::BundleCompatibility::hostApi,
        &luax::BundleCompatibility::capabilities, &luax::BundleCompatibility::stateSchema,
        &luax::BundleCompatibility::effectSchema,
    };
    constexpr std::array fields = {
        luax::BundleManifestField::bundle,        luax::BundleManifestField::bytecode,
        luax::BundleManifestField::compiler,      luax::BundleManifestField::runtime,
        luax::BundleManifestField::language,      luax::BundleManifestField::host_api,
        luax::BundleManifestField::capabilities,  luax::BundleManifestField::state_schema,
        luax::BundleManifestField::effect_schema,
    };
    for (std::size_t index = 0; index < identityMembers.size(); ++index) {
        luax::BundleCompatibility expected = valid.compatibility;
        (expected.*identityMembers[index]).hash[0] ^= std::byte{0xff};
        requireError(luax::checkBundleCompatibility(valid, expected),
                     luax::BundleManifestErrorCode::compatibility_mismatch, fields[index],
                     "compatibility hash mismatch was accepted");
        expected = valid.compatibility;
        ++(expected.*identityMembers[index]).version;
        requireError(luax::checkBundleCompatibility(valid, expected),
                     luax::BundleManifestErrorCode::compatibility_mismatch, fields[index],
                     "compatibility version mismatch was accepted");
    }
}

} // namespace

int main() {
    static_assert(luax::bundleManifestEncodedBytes == 488);
    static_assert(luax::currentBytecodeCompatibilityVersion == 3);
    verifyCanonicalWire();
    verifyStructuralDecode();
    verifyValidation();
    verifyCompatibilityMatrix();
    std::cout << "Luax LUX-504 Bundle manifest contract passed.\n";
    return 0;
}
