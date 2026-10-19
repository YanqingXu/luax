#pragma once

#include "bundle/ed25519.hpp"
#include "bytecode/opcode.hpp"
#include "core/function.hpp"
#include "runtime/binary_chunk.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"

#include <luax/Runtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <memory_resource>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace luax::test {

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

[[nodiscard]] inline BundleCompatibilityIdentity identity(std::uint32_t version, std::uint8_t seed) {
    return {version, filled<bundleDigestBytes>(seed)};
}

[[nodiscard]] inline BundleCompatibility compatibility() {
    BundleCompatibility result;
    result.bundle = identity(currentBundleCompatibilityVersion, 1);
    result.bytecode = identity(currentBytecodeCompatibilityVersion, 33);
    result.compiler = identity(currentCompilerCompatibilityVersion, 65);
    result.runtime = identity(currentRuntimeCompatibilityVersion, 97);
    result.language = identity(currentLanguageVersion, 129);
    result.hostApi = identity(currentHostApiCompatibilityVersion, 161);
    result.capabilities = identity(currentCapabilityManifestVersion, 193);
    result.stateSchema = identity(currentStateSchemaVersion, 17);
    result.effectSchema = identity(currentEffectSchemaVersion, 49);
    return result;
}

[[nodiscard]] inline std::vector<std::byte> makePayload() {
    constexpr luax::core::LuaInteger exactResult = 9007199254740993LL;
    luax::core::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
    luax::core::GarbageCollector& gc = context.gc();
    luax::core::Proto* proto = gc.createRoot<luax::core::Proto>();
    proto->setLanguageVersion(luax::core::currentLanguageVersion);
    proto->setSource(context.strings().intern("=(production-bundle)"));
    proto->setMaxStackSize(1);
    proto->addInstruction(luax::core::CREATE_ABx(luax::core::OpCode::LOADK, 0, 0));
    proto->addInstruction(luax::core::CREATE_ABC(luax::core::OpCode::RETURN, 0, 2, 0));
    (void)proto->appendConstantSlot(luax::core::Value(exactResult));
    if (!luax::core::BytecodeVerifier::verify(*proto)) {
        throw std::runtime_error("production Bundle fixture payload is invalid");
    }

    luax::core::BinaryChunkWriteLimits limits;
    limits.maxOutputBytes = 4096;
    const luax::core::LuaVector<std::byte> encoded = luax::core::writeBinaryChunk(*proto, context.globalState(), limits);
    std::vector<std::byte> result(encoded.begin(), encoded.end());
    gc.removeRoot(proto);
    return result;
}

struct Fixture {
    luax::core::BundleCrypto::Ed25519Seed seed =
        hex<32>("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    BundlePublicKey publicKey = luax::core::BundleCrypto::ed25519PublicKey(seed);
    BundleCompatibility expected = compatibility();
    std::uint64_t epoch = 42;
    std::vector<std::byte> payload = makePayload();
};

[[nodiscard]] inline std::vector<std::byte> signBundle(const Fixture& fixture, BundleManifest manifest,
                                                       std::span<const std::byte> payload) {
    manifest.bytecodeDigest = bundleDigest(payload);
    manifest.signature = {};
    auto encoded = encodeBundleManifest(manifest);
    manifest.signature = luax::core::BundleCrypto::ed25519Sign(
        fixture.seed, std::span(encoded).first(bundleManifestSignatureOffset));
    encoded = encodeBundleManifest(manifest);
    std::vector<std::byte> result(encoded.begin(), encoded.end());
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

[[nodiscard]] inline BundleManifest manifest(const Fixture& fixture) {
    BundleManifest result;
    result.compatibility = fixture.expected;
    result.epoch = fixture.epoch;
    result.sourceDigest = filled<bundleDigestBytes>(81);
    result.bytecodeDigest = bundleDigest(fixture.payload);
    result.keyId = bundleKeyId(fixture.publicKey);
    return result;
}

[[nodiscard]] inline RuntimeConfig productionConfig(const Fixture& fixture) {
    RuntimeConfig config;
    config.maxModulesPerIsolate = 1;
    config.maxBytecodeBytes = 4096;
    config.bundlePolicy = ProductionBundlePolicy{fixture.publicKey, fixture.expected, fixture.epoch};
    return config;
}

} // 命名空间 luax::test
