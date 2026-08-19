#include <luax/Bundle.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace luax {
namespace {

void writeU16(EncodedBundleManifest& output, std::size_t& position, std::uint16_t value) noexcept {
    output[position++] = std::byte(value & 0xffU);
    output[position++] = std::byte((value >> 8U) & 0xffU);
}

void writeU32(EncodedBundleManifest& output, std::size_t& position, std::uint32_t value) noexcept {
    for (unsigned index = 0; index < 4; ++index) {
        output[position++] = std::byte((value >> (index * 8U)) & 0xffU);
    }
}

void writeU64(EncodedBundleManifest& output, std::size_t& position, std::uint64_t value) noexcept {
    for (unsigned index = 0; index < 8; ++index) {
        output[position++] = std::byte((value >> (index * 8U)) & 0xffU);
    }
}

template <std::size_t Size>
void writeBytes(EncodedBundleManifest& output, std::size_t& position,
                const std::array<std::byte, Size>& bytes) noexcept {
    std::copy(bytes.begin(), bytes.end(), output.begin() + static_cast<std::ptrdiff_t>(position));
    position += Size;
}

void writeIdentity(EncodedBundleManifest& output, std::size_t& position,
                   const BundleCompatibilityIdentity& identity) noexcept {
    writeU32(output, position, identity.version);
    writeBytes(output, position, identity.hash);
}

[[nodiscard]] std::uint16_t readU16(std::span<const std::byte> input, std::size_t& position) noexcept {
    const std::uint16_t value = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(input[position])) |
                                static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(input[position + 1])) << 8U;
    position += 2;
    return value;
}

[[nodiscard]] std::uint32_t readU32(std::span<const std::byte> input, std::size_t& position) noexcept {
    std::uint32_t value = 0;
    for (unsigned index = 0; index < 4; ++index) {
        value |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(input[position++])) << (index * 8U);
    }
    return value;
}

[[nodiscard]] std::uint64_t readU64(std::span<const std::byte> input, std::size_t& position) noexcept {
    std::uint64_t value = 0;
    for (unsigned index = 0; index < 8; ++index) {
        value |= static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(input[position++])) << (index * 8U);
    }
    return value;
}

template <std::size_t Size>
[[nodiscard]] std::array<std::byte, Size> readBytes(std::span<const std::byte> input, std::size_t& position) noexcept {
    std::array<std::byte, Size> result{};
    std::copy_n(input.begin() + static_cast<std::ptrdiff_t>(position), Size, result.begin());
    position += Size;
    return result;
}

[[nodiscard]] BundleCompatibilityIdentity readIdentity(std::span<const std::byte> input,
                                                       std::size_t& position) noexcept {
    BundleCompatibilityIdentity result;
    result.version = readU32(input, position);
    result.hash = readBytes<bundleDigestBytes>(input, position);
    return result;
}

template <std::size_t Size> [[nodiscard]] bool isZero(const std::array<std::byte, Size>& value) noexcept {
    return std::ranges::all_of(value, [](std::byte byte) { return byte == std::byte{0}; });
}

struct IdentityView {
    const BundleCompatibilityIdentity* identity;
    BundleManifestField field;
};

[[nodiscard]] std::array<IdentityView, bundleCompatibilityIdentityCount>
identityViews(const BundleCompatibility& compatibility) noexcept {
    return {{{&compatibility.bundle, BundleManifestField::bundle},
             {&compatibility.bytecode, BundleManifestField::bytecode},
             {&compatibility.compiler, BundleManifestField::compiler},
             {&compatibility.runtime, BundleManifestField::runtime},
             {&compatibility.language, BundleManifestField::language},
             {&compatibility.hostApi, BundleManifestField::host_api},
             {&compatibility.capabilities, BundleManifestField::capabilities},
             {&compatibility.stateSchema, BundleManifestField::state_schema},
             {&compatibility.effectSchema, BundleManifestField::effect_schema}}};
}

[[nodiscard]] BundleManifestStatus failure(BundleManifestErrorCode code, BundleManifestField field) noexcept {
    return std::unexpected(BundleManifestError{code, field});
}

[[nodiscard]] bool knownLanguageProfileVersion(std::uint32_t version) noexcept {
    return version == languageProfileId(LanguageProfile::lua51_compat_v1) ||
           version == languageProfileId(LanguageProfile::yan_game_strict_v1);
}

} // namespace

EncodedBundleManifest encodeBundleManifest(const BundleManifest& manifest) noexcept {
    EncodedBundleManifest output{};
    std::size_t position = 0;
    for (char byte : bundleManifestMagic) {
        output[position++] = std::byte(static_cast<unsigned char>(byte));
    }
    writeU16(output, position, bundleManifestEncodingVersion);
    writeU16(output, position, static_cast<std::uint16_t>(bundleManifestEncodedBytes));
    writeU16(output, position, static_cast<std::uint16_t>(manifest.signatureAlgorithm));
    writeU16(output, position, 0);

    writeIdentity(output, position, manifest.compatibility.bundle);
    writeIdentity(output, position, manifest.compatibility.bytecode);
    writeIdentity(output, position, manifest.compatibility.compiler);
    writeIdentity(output, position, manifest.compatibility.runtime);
    writeIdentity(output, position, manifest.compatibility.language);
    writeIdentity(output, position, manifest.compatibility.hostApi);
    writeIdentity(output, position, manifest.compatibility.capabilities);
    writeIdentity(output, position, manifest.compatibility.stateSchema);
    writeIdentity(output, position, manifest.compatibility.effectSchema);
    writeU64(output, position, manifest.epoch);
    writeBytes(output, position, manifest.sourceDigest);
    writeBytes(output, position, manifest.bytecodeDigest);
    writeBytes(output, position, manifest.keyId);
    writeBytes(output, position, manifest.signature);
    return output;
}

BundleManifestResult decodeBundleManifest(std::span<const std::byte> encoded) noexcept {
    if (encoded.size() != bundleManifestEncodedBytes) {
        return std::unexpected(
            BundleManifestError{BundleManifestErrorCode::invalid_size, BundleManifestField::manifest});
    }
    for (std::size_t index = 0; index < bundleManifestMagic.size(); ++index) {
        if (encoded[index] != std::byte(static_cast<unsigned char>(bundleManifestMagic[index]))) {
            return std::unexpected(
                BundleManifestError{BundleManifestErrorCode::invalid_magic, BundleManifestField::manifest});
        }
    }

    std::size_t position = bundleManifestMagic.size();
    if (readU16(encoded, position) != bundleManifestEncodingVersion ||
        readU16(encoded, position) != bundleManifestEncodedBytes) {
        return std::unexpected(
            BundleManifestError{BundleManifestErrorCode::unsupported_encoding, BundleManifestField::manifest});
    }
    const auto signatureAlgorithm = static_cast<BundleSignatureAlgorithm>(readU16(encoded, position));
    if (signatureAlgorithm != BundleSignatureAlgorithm::ed25519) {
        return std::unexpected(BundleManifestError{BundleManifestErrorCode::unsupported_signature_algorithm,
                                                   BundleManifestField::signature_algorithm});
    }
    if (readU16(encoded, position) != 0) {
        return std::unexpected(
            BundleManifestError{BundleManifestErrorCode::invalid_reserved, BundleManifestField::manifest});
    }

    BundleManifest result;
    result.signatureAlgorithm = signatureAlgorithm;
    result.compatibility.bundle = readIdentity(encoded, position);
    result.compatibility.bytecode = readIdentity(encoded, position);
    result.compatibility.compiler = readIdentity(encoded, position);
    result.compatibility.runtime = readIdentity(encoded, position);
    result.compatibility.language = readIdentity(encoded, position);
    result.compatibility.hostApi = readIdentity(encoded, position);
    result.compatibility.capabilities = readIdentity(encoded, position);
    result.compatibility.stateSchema = readIdentity(encoded, position);
    result.compatibility.effectSchema = readIdentity(encoded, position);
    result.epoch = readU64(encoded, position);
    result.sourceDigest = readBytes<bundleDigestBytes>(encoded, position);
    result.bytecodeDigest = readBytes<bundleDigestBytes>(encoded, position);
    result.keyId = readBytes<bundleKeyIdBytes>(encoded, position);
    result.signature = readBytes<bundleSignatureBytes>(encoded, position);
    return result;
}

BundleManifestStatus validateBundleManifest(const BundleManifest& manifest,
                                            BundleSignatureRequirement signatureRequirement) noexcept {
    if (manifest.signatureAlgorithm != BundleSignatureAlgorithm::ed25519) {
        return failure(BundleManifestErrorCode::unsupported_signature_algorithm,
                       BundleManifestField::signature_algorithm);
    }
    if (manifest.compatibility.bundle.version != currentBundleCompatibilityVersion) {
        return failure(BundleManifestErrorCode::unsupported_version, BundleManifestField::bundle);
    }
    if (manifest.compatibility.bytecode.version != currentBytecodeCompatibilityVersion) {
        return failure(BundleManifestErrorCode::unsupported_version, BundleManifestField::bytecode);
    }
    if (!knownLanguageProfileVersion(manifest.compatibility.language.version)) {
        return failure(BundleManifestErrorCode::invalid_language_profile, BundleManifestField::language);
    }
    for (const IdentityView view : identityViews(manifest.compatibility)) {
        if (view.identity->version == 0) {
            return failure(BundleManifestErrorCode::missing_version, view.field);
        }
        if (isZero(view.identity->hash)) {
            return failure(BundleManifestErrorCode::missing_hash, view.field);
        }
    }
    if (manifest.epoch == 0) {
        return failure(BundleManifestErrorCode::missing_epoch, BundleManifestField::epoch);
    }
    if (isZero(manifest.sourceDigest)) {
        return failure(BundleManifestErrorCode::missing_source_digest, BundleManifestField::source_digest);
    }
    if (isZero(manifest.bytecodeDigest)) {
        return failure(BundleManifestErrorCode::missing_bytecode_digest, BundleManifestField::bytecode_digest);
    }
    if (isZero(manifest.keyId)) {
        return failure(BundleManifestErrorCode::missing_key_id, BundleManifestField::key_id);
    }
    const bool signedManifest = !isZero(manifest.signature);
    if (signatureRequirement == BundleSignatureRequirement::require_signed && !signedManifest) {
        return failure(BundleManifestErrorCode::missing_signature, BundleManifestField::signature);
    }
    if (signatureRequirement == BundleSignatureRequirement::require_unsigned && signedManifest) {
        return failure(BundleManifestErrorCode::unexpected_signature, BundleManifestField::signature);
    }
    return {};
}

BundleManifestStatus checkBundleCompatibility(const BundleManifest& manifest, const BundleCompatibility& expected,
                                              BundleSignatureRequirement signatureRequirement) noexcept {
    if (auto valid = validateBundleManifest(manifest, signatureRequirement); !valid) {
        return valid;
    }
    const auto actualViews = identityViews(manifest.compatibility);
    const auto expectedViews = identityViews(expected);
    for (std::size_t index = 0; index < actualViews.size(); ++index) {
        if (*actualViews[index].identity != *expectedViews[index].identity) {
            return failure(BundleManifestErrorCode::compatibility_mismatch, actualViews[index].field);
        }
    }
    return {};
}

std::span<const std::byte> bundleManifestSigningBytes(const EncodedBundleManifest& encoded) noexcept {
    return std::span<const std::byte>(encoded.data(), bundleManifestSignatureOffset);
}

std::string_view bundleManifestFieldName(BundleManifestField field) noexcept {
    switch (field) {
    case BundleManifestField::manifest:
        return "manifest";
    case BundleManifestField::bundle:
        return "bundle";
    case BundleManifestField::bytecode:
        return "bytecode";
    case BundleManifestField::compiler:
        return "compiler";
    case BundleManifestField::runtime:
        return "runtime";
    case BundleManifestField::language:
        return "language";
    case BundleManifestField::host_api:
        return "host_api";
    case BundleManifestField::capabilities:
        return "capabilities";
    case BundleManifestField::state_schema:
        return "state_schema";
    case BundleManifestField::effect_schema:
        return "effect_schema";
    case BundleManifestField::epoch:
        return "epoch";
    case BundleManifestField::source_digest:
        return "source_digest";
    case BundleManifestField::bytecode_digest:
        return "bytecode_digest";
    case BundleManifestField::key_id:
        return "key_id";
    case BundleManifestField::signature_algorithm:
        return "signature_algorithm";
    case BundleManifestField::signature:
        return "signature";
    }
    return "unknown";
}

std::string_view bundleManifestErrorCodeName(BundleManifestErrorCode code) noexcept {
    switch (code) {
    case BundleManifestErrorCode::invalid_size:
        return "invalid_size";
    case BundleManifestErrorCode::invalid_magic:
        return "invalid_magic";
    case BundleManifestErrorCode::unsupported_encoding:
        return "unsupported_encoding";
    case BundleManifestErrorCode::invalid_reserved:
        return "invalid_reserved";
    case BundleManifestErrorCode::unsupported_signature_algorithm:
        return "unsupported_signature_algorithm";
    case BundleManifestErrorCode::unsupported_version:
        return "unsupported_version";
    case BundleManifestErrorCode::missing_version:
        return "missing_version";
    case BundleManifestErrorCode::missing_hash:
        return "missing_hash";
    case BundleManifestErrorCode::invalid_language_profile:
        return "invalid_language_profile";
    case BundleManifestErrorCode::missing_epoch:
        return "missing_epoch";
    case BundleManifestErrorCode::missing_source_digest:
        return "missing_source_digest";
    case BundleManifestErrorCode::missing_bytecode_digest:
        return "missing_bytecode_digest";
    case BundleManifestErrorCode::missing_key_id:
        return "missing_key_id";
    case BundleManifestErrorCode::missing_signature:
        return "missing_signature";
    case BundleManifestErrorCode::unexpected_signature:
        return "unexpected_signature";
    case BundleManifestErrorCode::compatibility_mismatch:
        return "compatibility_mismatch";
    case BundleManifestErrorCode::missing_payload:
        return "missing_payload";
    case BundleManifestErrorCode::bytecode_digest_mismatch:
        return "bytecode_digest_mismatch";
    case BundleManifestErrorCode::key_id_mismatch:
        return "key_id_mismatch";
    case BundleManifestErrorCode::invalid_signature:
        return "invalid_signature";
    }
    return "unknown";
}

} // namespace luax
