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
#include <utility>
#include <vector>

namespace {

using luax::test::Fixture;
using luax::test::manifest;
using luax::test::productionConfig;
using luax::test::signBundle;

[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax LUX-507 Bundle loader hardening contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        fail(message);
    }
}

void close(luax::Runtime& runtime, luax::Isolate& isolate) {
    require(isolate.close().has_value(), "hardened Bundle isolate close failed");
    require(runtime.shutdown().has_value(), "hardened Bundle Runtime shutdown failed");
}

[[nodiscard]] luax::SourceProvider bytePieces(std::span<const std::byte> bytes, std::size_t& reads) {
    return luax::SourceProvider([bytes, &reads, offset = std::size_t{0}]() mutable
                                    -> luax::Result<luax::SourceChunk> {
        ++reads;
        if (offset == bytes.size()) {
            return luax::SourceChunk::end();
        }
        return luax::SourceChunk::data(bytes.subspan(offset++, 1));
    });
}

void verifyAuthenticatedMutationCorpus(const Fixture& fixture) {
    auto created = luax::Runtime::create(productionConfig(fixture));
    require(created.has_value(), "mutation Runtime creation failed");
    auto isolateResult = (*created)->createIsolate();
    require(isolateResult.has_value(), "mutation isolate creation failed");
    luax::Isolate isolate = *isolateResult;

    const std::vector<std::byte> valid = signBundle(fixture, manifest(fixture), fixture.payload);
    for (std::size_t offset = 0; offset < valid.size(); ++offset) {
        std::vector<std::byte> mutated = valid;
        mutated[offset] ^= std::byte{static_cast<std::uint8_t>(1U << (offset % 8U))};
        const auto rejected = isolate.loadBundle(mutated, "=(authenticated-mutation)");
        require(!rejected && rejected.error().code() == luax::ErrorCode::bundle_rejected,
                "single-byte signed-Bundle mutation escaped authentication");
    }

    auto loaded = isolate.loadBundle(valid, "=(post-authentication-mutation)");
    require(loaded.has_value(), "authentication failures consumed the only module slot");
    require(isolate.unload(*loaded).has_value(), "post-authentication module unload failed");
    close(**created, isolate);
}

void verifyResignedPayloadMutationCorpus(const Fixture& fixture) {
    auto created = luax::Runtime::create(productionConfig(fixture));
    require(created.has_value(), "re-signed mutation Runtime creation failed");
    auto isolateResult = (*created)->createIsolate();
    require(isolateResult.has_value(), "re-signed mutation isolate creation failed");
    luax::Isolate isolate = *isolateResult;

    std::size_t accepted = 0;
    std::size_t rejected = 0;
    for (std::size_t offset = 0; offset < fixture.payload.size(); ++offset) {
        std::vector<std::byte> payload = fixture.payload;
        payload[offset] ^= std::byte{static_cast<std::uint8_t>(1U << (offset % 8U))};
        const std::vector<std::byte> candidate = signBundle(fixture, manifest(fixture), payload);
        auto loaded = isolate.loadBundle(candidate, "=(resigned-payload-mutation)");
        if (loaded) {
            ++accepted;
            require(isolate.unload(*loaded).has_value(), "accepted re-signed mutation could not unload");
        } else {
            ++rejected;
            require(loaded.error().code() == luax::ErrorCode::bytecode_rejected &&
                        loaded.error().stopReason() == luax::StopReason::verifier_rejection,
                    "authenticated malformed LUX3 used the wrong rejection boundary");
        }
    }
    require(accepted != 0 && rejected != 0,
            "re-signed mutation corpus did not cover both valid rewrites and structural rejection");

    auto loaded = isolate.loadBundle(signBundle(fixture, manifest(fixture), fixture.payload),
                                     "=(post-resigned-mutation)");
    require(loaded.has_value(), "re-signed mutation failures poisoned the production loader");
    require(isolate.unload(*loaded).has_value(), "post-re-signed mutation unload failed");
    close(**created, isolate);
}

void verifyPreAuthenticationAllocationOrdering(const Fixture& fixture) {
    luax::RuntimeConfig config = productionConfig(fixture);
    config.memory.module.hardLimitBytes = 0;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "zero-module-budget Runtime creation failed");
    auto isolateResult = (*created)->createIsolate();
    require(isolateResult.has_value(), "zero-module-budget isolate creation failed");
    luax::Isolate isolate = *isolateResult;

    std::vector<std::byte> invalid = signBundle(fixture, manifest(fixture), fixture.payload);
    invalid[luax::bundleManifestSignatureOffset] ^= std::byte{1};
    const auto authentication = isolate.loadBundle(invalid, "=(pre-authentication-allocation)");
    require(!authentication && authentication.error().code() == luax::ErrorCode::bundle_rejected &&
                authentication.error().stopReason() == luax::StopReason::bundle_rejection,
            "module allocation ran before Bundle authentication");

    const auto allocation = isolate.loadBundle(signBundle(fixture, manifest(fixture), fixture.payload),
                                               "=(post-authentication-allocation)");
    require(!allocation && allocation.error().code() == luax::ErrorCode::resource_limit &&
                allocation.error().stopReason() == luax::StopReason::memory_limit && allocation.error().budget() &&
                allocation.error().budget()->limit == 0,
            "authenticated LUX3 did not enter the bounded module allocation ledger");
    close(**created, isolate);
}

void verifyProviderBounds(const Fixture& fixture) {
    const std::vector<std::byte> valid = signBundle(fixture, manifest(fixture), fixture.payload);
    {
        luax::RuntimeConfig config = productionConfig(fixture);
        config.maxBytecodePieces = 4;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "piece-bound Runtime creation failed");
        auto isolateResult = (*created)->createIsolate();
        require(isolateResult.has_value(), "piece-bound isolate creation failed");
        luax::Isolate isolate = *isolateResult;
        std::size_t reads = 0;
        const auto rejected = isolate.loadBundle(bytePieces(valid, reads), "=(piece-bound-bundle)");
        require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit && reads == 5,
                "Bundle piece limit did not stop provider work at maxPieces + 1 reads");
        auto loaded = isolate.loadBundle(valid, "=(piece-bound-retry)");
        require(loaded.has_value(), "piece-limit failure consumed a module slot or poisoned retry");
        require(isolate.unload(*loaded).has_value(), "piece-bound retry unload failed");
        close(**created, isolate);
    }
    {
        luax::RuntimeConfig config = productionConfig(fixture);
        config.maxBytecodeBytes = fixture.payload.size() - 1;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "byte-bound Runtime creation failed");
        auto isolateResult = (*created)->createIsolate();
        require(isolateResult.has_value(), "byte-bound isolate creation failed");
        luax::Isolate isolate = *isolateResult;
        const auto rejected = isolate.loadBundle(valid, "=(byte-bound-bundle)");
        require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                    rejected.error().stopReason() == luax::StopReason::memory_limit,
                "Bundle byte limit did not reject before authentication");
        close(**created, isolate);
    }
}

void verifyVerificationWorkBound(const Fixture& fixture) {
    {
        luax::RuntimeConfig config = productionConfig(fixture);
        config.maxBytecodeVerificationWork = 2;
        auto created = luax::Runtime::create(std::move(config));
        require(created.has_value(), "work-bound Runtime creation failed");
        auto isolateResult = (*created)->createIsolate();
        require(isolateResult.has_value(), "work-bound isolate creation failed");
        luax::Isolate isolate = *isolateResult;
        const auto rejected = isolate.loadBundle(signBundle(fixture, manifest(fixture), fixture.payload),
                                                 "=(work-bound-bundle)");
        require(!rejected && rejected.error().code() == luax::ErrorCode::bytecode_rejected &&
                    rejected.error().message().find("verification work limit exceeded") != std::string::npos,
                "production Runtime did not propagate the verifier total-work budget");
        close(**created, isolate);
    }
    {
        luax::RuntimeConfig zero = productionConfig(fixture);
        zero.maxBytecodeVerificationWork = 0;
        const auto rejectedZero = luax::Runtime::create(std::move(zero));
        require(!rejectedZero && rejectedZero.error().code() == luax::ErrorCode::invalid_argument,
                "zero verification-work configuration was accepted");

        luax::RuntimeConfig excessive = productionConfig(fixture);
        excessive.maxBytecodeVerificationWork = 64 * 1024 * 1024 + 1;
        const auto rejectedExcessive = luax::Runtime::create(std::move(excessive));
        require(!rejectedExcessive && rejectedExcessive.error().code() == luax::ErrorCode::invalid_argument,
                "excessive verification-work configuration was accepted");
    }
}

} // namespace

int main() {
    const Fixture fixture;
    verifyAuthenticatedMutationCorpus(fixture);
    verifyResignedPayloadMutationCorpus(fixture);
    verifyPreAuthenticationAllocationOrdering(fixture);
    verifyProviderBounds(fixture);
    verifyVerificationWorkBound(fixture);
    std::cout << "Luax LUX-507 Bundle loader hardening contract passed.\n";
    return 0;
}
