#include "../support/production_bundle_fixture.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using luax::test::Fixture;
using luax::test::hex;
using luax::test::manifest;
using luax::test::productionConfig;
using luax::test::signBundle;

[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax LUX-506 production Bundle contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        fail(message);
    }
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
    requireConfigError(luax::Runtime::create(std::move(wrongMode)), "production target accepted development mode");

    auto missingKey = productionConfig(fixture);
    missingKey.bundlePolicy->publicKey = {};
    requireConfigError(luax::Runtime::create(std::move(missingKey)), "production policy accepted a missing public key");

    auto missingEpoch = productionConfig(fixture);
    missingEpoch.bundlePolicy->epoch = 0;
    requireConfigError(luax::Runtime::create(std::move(missingEpoch)), "production policy accepted a zero epoch");

    auto unknownVersion = productionConfig(fixture);
    ++unknownVersion.bundlePolicy->compatibility.runtime.version;
    requireConfigError(luax::Runtime::create(std::move(unknownVersion)),
                       "production policy accepted an unknown runtime version");
    auto historicalVersion = productionConfig(fixture);
    historicalVersion.bundlePolicy->compatibility.runtime.version = 1;
    requireConfigError(luax::Runtime::create(std::move(historicalVersion)),
                       "RuntimeV2 accepted a historical RuntimeV1 policy");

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
    auto historicalRuntimeManifest = validManifest;
    historicalRuntimeManifest.compatibility.runtime.version = 1;
    requireBundleError(isolate.loadBundle(signBundle(fixture, historicalRuntimeManifest, fixture.payload)),
                       "compatibility_mismatch:runtime", "RuntimeV2 loaded a signed historical RuntimeV1 Bundle");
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
    require((*wrongCompatibilityRuntime)->shutdown().has_value(), "alternate compatibility runtime shutdown failed");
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
