#include "bundle/ed25519.hpp"
#include "bytecode/opcode.hpp"
#include "core/function.hpp"
#include "runtime/binary_chunk.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"

#include <luax/Runtime.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax LUX-506 production Bundle contract failed: " << message << '\n';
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

[[nodiscard]] luax::BundleCompatibility compatibility() {
    luax::BundleCompatibility result;
    result.bundle = identity(luax::currentBundleCompatibilityVersion, 1);
    result.bytecode = identity(luax::currentBytecodeCompatibilityVersion, 33);
    result.compiler = identity(luax::currentCompilerCompatibilityVersion, 65);
    result.runtime = identity(luax::currentRuntimeCompatibilityVersion, 97);
    result.language =
        identity(luax::languageProfileId(luax::LanguageProfile::yan_game_strict_v1), 129);
    result.hostApi = identity(luax::currentHostApiCompatibilityVersion, 161);
    result.capabilities = identity(luax::currentCapabilityManifestVersion, 193);
    result.stateSchema = identity(luax::currentStateSchemaVersion, 17);
    result.effectSchema = identity(luax::currentEffectSchemaVersion, 49);
    return result;
}

[[nodiscard]] std::vector<std::byte> makePayload() {
    constexpr Lua::LuaInteger exactResult = 9007199254740993LL;
    Lua::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
    context.globalState().setLanguageProfile(Lua::LanguageProfile::YanGameStrictV1);
    Lua::GarbageCollector& gc = context.gc();
    Lua::Proto* proto = gc.createRoot<Lua::Proto>();
    proto->setLanguageProfile(Lua::LanguageProfile::YanGameStrictV1);
    proto->setSource(context.strings().intern("=(production-bundle)"));
    proto->setMaxStackSize(1);
    proto->addInstruction(Lua::CREATE_ABx(Lua::OpCode::LOADK, 0, 0));
    proto->addInstruction(Lua::CREATE_ABC(Lua::OpCode::RETURN, 0, 2, 0));
    (void)proto->appendConstantSlot(Lua::Value(exactResult));
    require(Lua::BytecodeVerifier::verify(*proto).has_value(), "hand-authored production payload is invalid");

    Lua::BinaryChunkWriteLimits limits;
    limits.maxOutputBytes = 4096;
    const Lua::LuaVector<std::byte> encoded = Lua::writeBinaryChunk(*proto, context.globalState(), limits);
    std::vector<std::byte> result(encoded.begin(), encoded.end());
    gc.removeRoot(proto);
    return result;
}

struct Fixture {
    Lua::BundleCrypto::Ed25519Seed seed =
        hex<32>("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    luax::BundlePublicKey publicKey = Lua::BundleCrypto::ed25519PublicKey(seed);
    luax::BundleCompatibility expected = compatibility();
    std::uint64_t epoch = 42;
    std::vector<std::byte> payload = makePayload();
};

[[nodiscard]] std::vector<std::byte> signBundle(const Fixture& fixture, luax::BundleManifest manifest,
                                                std::span<const std::byte> payload) {
    manifest.bytecodeDigest = luax::bundleDigest(payload);
    manifest.signature = {};
    auto encoded = luax::encodeBundleManifest(manifest);
    manifest.signature = Lua::BundleCrypto::ed25519Sign(
        fixture.seed, std::span(encoded).first(luax::bundleManifestSignatureOffset));
    encoded = luax::encodeBundleManifest(manifest);
    std::vector<std::byte> result(encoded.begin(), encoded.end());
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

[[nodiscard]] luax::BundleManifest manifest(const Fixture& fixture) {
    luax::BundleManifest result;
    result.compatibility = fixture.expected;
    result.epoch = fixture.epoch;
    result.sourceDigest = filled<luax::bundleDigestBytes>(81);
    result.bytecodeDigest = luax::bundleDigest(fixture.payload);
    result.keyId = luax::bundleKeyId(fixture.publicKey);
    return result;
}

[[nodiscard]] luax::RuntimeConfig productionConfig(const Fixture& fixture) {
    luax::RuntimeConfig config;
    config.maxModulesPerIsolate = 1;
    config.maxBytecodeBytes = 4096;
    config.bundlePolicy = luax::ProductionBundlePolicy{fixture.publicKey, fixture.expected, fixture.epoch};
    return config;
}

void requireConfigError(luax::Result<std::unique_ptr<luax::Runtime>> result, std::string_view message) {
    require(!result && result.error().code() == luax::ErrorCode::invalid_argument &&
                result.error().phase() == luax::ErrorPhase::configuration,
            message);
}

void requireBundleError(const luax::Result<luax::ModuleHandle>& result, std::string_view token,
                        std::string_view message) {
    require(!result && result.error().code() == luax::ErrorCode::bundle_rejected &&
                result.error().phase() == luax::ErrorPhase::loading &&
                result.error().stopReason() == luax::StopReason::bundle_rejection &&
                result.error().message().find(token) != std::string::npos,
            message);
}

[[nodiscard]] luax::SourceProvider countedProvider(std::span<const std::byte> bytes, std::size_t& reads) {
    return luax::SourceProvider([bytes, &reads, sent = false]() mutable -> luax::Result<luax::SourceChunk> {
        ++reads;
        if (sent) {
            return luax::SourceChunk::end();
        }
        sent = true;
        return luax::SourceChunk::data(bytes);
    });
}

void verifyConfiguration(const Fixture& fixture) {
    static_assert(luax::linkedRuntimeMode == luax::RuntimeMode::production);
    requireConfigError(luax::Runtime::create(), "production runtime accepted a missing Bundle policy");

    auto wrongMode = productionConfig(fixture);
    wrongMode.mode = luax::RuntimeMode::development;
    requireConfigError(luax::Runtime::create(std::move(wrongMode)),
                       "production target accepted development mode");

    auto missingKey = productionConfig(fixture);
    missingKey.bundlePolicy->publicKey = {};
    requireConfigError(luax::Runtime::create(std::move(missingKey)),
                       "production policy accepted a missing public key");

    auto missingEpoch = productionConfig(fixture);
    missingEpoch.bundlePolicy->epoch = 0;
    requireConfigError(luax::Runtime::create(std::move(missingEpoch)),
                       "production policy accepted a zero epoch");

    auto unknownVersion = productionConfig(fixture);
    ++unknownVersion.bundlePolicy->compatibility.runtime.version;
    requireConfigError(luax::Runtime::create(std::move(unknownVersion)),
                       "production policy accepted an unknown runtime version");

    auto missingHash = productionConfig(fixture);
    missingHash.bundlePolicy->compatibility.hostApi.hash = {};
    requireConfigError(luax::Runtime::create(std::move(missingHash)),
                       "production policy accepted a missing compatibility hash");

    auto wrongProfile = productionConfig(fixture);
    wrongProfile.bundlePolicy->compatibility.language.version =
        luax::languageProfileId(luax::LanguageProfile::lua51_compat_v1);
    requireConfigError(luax::Runtime::create(std::move(wrongProfile)),
                       "production policy accepted a language profile mismatch");
}

void verifyProductionGate(const Fixture& fixture) {
    auto created = luax::Runtime::create(productionConfig(fixture));
    require(created.has_value(), "valid production runtime configuration was rejected");
    auto isolateResult = (*created)->createIsolate();
    require(isolateResult.has_value(), "production isolate creation failed");
    luax::Isolate isolate = *isolateResult;

    std::size_t sourceReads = 0;
    const std::array source = {std::byte{'r'}};
    auto sourceRejected = isolate.compile(countedProvider(source, sourceReads), "=(forbidden-source)");
    require(!sourceRejected && sourceRejected.error().code() == luax::ErrorCode::bundle_rejected &&
                sourceRejected.error().phase() == luax::ErrorPhase::compilation && sourceReads == 0,
            "production source rejection invoked its provider or used the wrong error");

    std::size_t bytecodeReads = 0;
    auto bytecodeRejected =
        isolate.loadBytecode(countedProvider(fixture.payload, bytecodeReads), "=(forbidden-bytecode)");
    requireBundleError(bytecodeRejected, "raw bytecode", "production raw bytecode was accepted");
    require(bytecodeReads == 0, "production raw bytecode rejection invoked its provider");

    const auto validManifest = manifest(fixture);
    const auto validBundle = signBundle(fixture, validManifest, fixture.payload);

    auto unsignedBundle = validBundle;
    std::fill(unsignedBundle.begin() + static_cast<std::ptrdiff_t>(luax::bundleManifestSignatureOffset),
              unsignedBundle.begin() + static_cast<std::ptrdiff_t>(luax::bundleManifestEncodedBytes), std::byte{0});
    requireBundleError(isolate.loadBundle(unsignedBundle), "missing_signature:signature",
                       "unsigned Bundle was accepted");

    auto payloadTamper = validBundle;
    payloadTamper.back() ^= std::byte{1};
    requireBundleError(isolate.loadBundle(payloadTamper), "bytecode_digest_mismatch:bytecode_digest",
                       "payload tamper was accepted");

    auto signatureTamper = validBundle;
    signatureTamper[luax::bundleManifestSignatureOffset] ^= std::byte{1};
    requireBundleError(isolate.loadBundle(signatureTamper), "invalid_signature:signature",
                       "signature tamper was accepted");

    auto unknownVersionManifest = validManifest;
    ++unknownVersionManifest.compatibility.compiler.version;
    requireBundleError(isolate.loadBundle(signBundle(fixture, unknownVersionManifest, fixture.payload)),
                       "compatibility_mismatch:compiler", "unknown compiler version was accepted");

    auto wrongProfileManifest = validManifest;
    wrongProfileManifest.compatibility.language.version =
        luax::languageProfileId(luax::LanguageProfile::lua51_compat_v1);
    requireBundleError(isolate.loadBundle(signBundle(fixture, wrongProfileManifest, fixture.payload)),
                       "compatibility_mismatch:language", "Bundle language mismatch was accepted");

    auto wrongHashManifest = validManifest;
    wrongHashManifest.compatibility.capabilities.hash[0] ^= std::byte{1};
    requireBundleError(isolate.loadBundle(signBundle(fixture, wrongHashManifest, fixture.payload)),
                       "compatibility_mismatch:capabilities", "Bundle compatibility hash mismatch was accepted");

    auto wrongEpochManifest = validManifest;
    ++wrongEpochManifest.epoch;
    requireBundleError(isolate.loadBundle(signBundle(fixture, wrongEpochManifest, fixture.payload)),
                       "compatibility_mismatch:epoch", "Bundle epoch mismatch was accepted");

    const std::array malformedPayload = {std::byte{'L'}, std::byte{'U'}, std::byte{'X'}, std::byte{'3'}, std::byte{1}};
    const auto malformedBundle = signBundle(fixture, validManifest, malformedPayload);
    const auto malformed = isolate.loadBundle(malformedBundle);
    require(!malformed && malformed.error().code() == luax::ErrorCode::bytecode_rejected &&
                malformed.error().stopReason() == luax::StopReason::verifier_rejection,
            "signed malformed LUX3 bypassed the structural verifier");

    std::size_t validReads = 0;
    auto loaded = isolate.loadBundle(countedProvider(validBundle, validReads), "=(signed-production)");
    require(loaded.has_value() && validReads == 2,
            "valid signed Bundle failed or did not consume its provider exactly once");
    const auto called = isolate.call(*loaded);
    require(called && called->values.size() == 1 && called->values[0].kind() == luax::ValueKind::integer &&
                called->values[0].integerIf() != nullptr && *called->values[0].integerIf() == 9007199254740993LL,
            "production Runtime did not execute the verified Bundle payload exactly");

    require(isolate.unload(*loaded).has_value(), "production module unload failed");
    require(isolate.close().has_value(), "production isolate close failed");
    require((*created)->shutdown().has_value(), "production runtime shutdown failed");
}

void verifyPolicyMismatch(const Fixture& fixture) {
    const auto validBundle = signBundle(fixture, manifest(fixture), fixture.payload);

    auto wrongKeyConfig = productionConfig(fixture);
    wrongKeyConfig.bundlePolicy->publicKey =
        hex<32>("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    auto wrongKeyRuntime = luax::Runtime::create(std::move(wrongKeyConfig));
    require(wrongKeyRuntime.has_value(), "alternate public key policy construction failed");
    auto wrongKeyIsolate = (*wrongKeyRuntime)->createIsolate();
    require(wrongKeyIsolate.has_value(), "alternate-key isolate creation failed");
    requireBundleError(wrongKeyIsolate->loadBundle(validBundle), "key_id_mismatch:key_id",
                       "unknown Bundle key was accepted");
    require(wrongKeyIsolate->close().has_value(), "alternate-key isolate close failed");
    require((*wrongKeyRuntime)->shutdown().has_value(), "alternate-key runtime shutdown failed");

    auto wrongCompatibilityConfig = productionConfig(fixture);
    wrongCompatibilityConfig.bundlePolicy->compatibility.runtime.hash[0] ^= std::byte{1};
    auto wrongCompatibilityRuntime = luax::Runtime::create(std::move(wrongCompatibilityConfig));
    require(wrongCompatibilityRuntime.has_value(), "alternate compatibility policy construction failed");
    auto wrongCompatibilityIsolate = (*wrongCompatibilityRuntime)->createIsolate();
    require(wrongCompatibilityIsolate.has_value(), "alternate compatibility isolate creation failed");
    requireBundleError(wrongCompatibilityIsolate->loadBundle(validBundle), "compatibility_mismatch:runtime",
                       "unknown Bundle compatibility hash was accepted");
    require(wrongCompatibilityIsolate->close().has_value(), "alternate compatibility isolate close failed");
    require((*wrongCompatibilityRuntime)->shutdown().has_value(),
            "alternate compatibility runtime shutdown failed");
}

} // namespace

int main() {
    const Fixture fixture;
    verifyConfiguration(fixture);
    verifyProductionGate(fixture);
    verifyPolicyMismatch(fixture);
    std::cout << "Luax LUX-506 production Bundle gate contract passed.\n";
    return 0;
}
