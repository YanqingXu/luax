#include "../support/production_bundle_fixture.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

namespace {

using luax::test::Fixture;
using luax::test::manifest;
using luax::test::productionConfig;
using luax::test::signBundle;

void mutatePayload(std::vector<std::byte>& payload, std::span<const std::uint8_t> mutations) {
    for (std::size_t index = 0; index < mutations.size() && !payload.empty(); ++index) {
        const std::size_t offset = (index * 257U + mutations[index]) % payload.size();
        payload[offset] ^= std::byte{static_cast<std::uint8_t>(mutations[index] | 1U)};
    }
}

void mutateCompatibility(luax::BundleManifest& candidate, std::span<const std::uint8_t> mutations) {
    if (mutations.empty()) {
        return;
    }
    luax::BundleCompatibilityIdentity* identities[] = {
        &candidate.compatibility.bundle,       &candidate.compatibility.bytecode,
        &candidate.compatibility.compiler,     &candidate.compatibility.runtime,
        &candidate.compatibility.language,     &candidate.compatibility.hostApi,
        &candidate.compatibility.capabilities, &candidate.compatibility.stateSchema,
        &candidate.compatibility.effectSchema,
    };
    for (std::size_t index = 0; index < mutations.size(); ++index) {
        const std::uint8_t mutation = mutations[index];
        if ((mutation & 1U) == 0) {
            auto& identity = *identities[mutation % std::size(identities)];
            identity.hash[(index + mutation) % identity.hash.size()] ^=
                std::byte{static_cast<std::uint8_t>(mutation | 1U)};
        } else if ((mutation & 2U) == 0) {
            ++identities[mutation % std::size(identities)]->version;
        } else {
            candidate.epoch ^= static_cast<std::uint64_t>(mutation) << ((index % 8U) * 8U);
        }
    }
}

[[nodiscard]] luax::SourceProvider chunkedProvider(std::span<const std::byte> bytes, std::size_t pieceBytes) {
    return luax::SourceProvider([bytes, pieceBytes = std::max<std::size_t>(pieceBytes, 1), offset = std::size_t{0}]()
                                    mutable -> luax::Result<luax::SourceChunk> {
        if (offset == bytes.size()) {
            return luax::SourceChunk::end();
        }
        const std::size_t count = std::min(pieceBytes, bytes.size() - offset);
        const std::span<const std::byte> piece = bytes.subspan(offset, count);
        offset += count;
        return luax::SourceChunk::data(piece);
    });
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t maxInputBytes = 64 * 1024;
    if (data == nullptr || size == 0 || size > maxInputBytes) {
        return 0;
    }

    try {
        static const Fixture fixture;
        luax::RuntimeConfig config = productionConfig(fixture);
        config.maxBytecodeBytes = maxInputBytes;
        config.maxBytecodePieces = 256;
        config.maxBytecodeVerificationWork = maxInputBytes;
        auto runtime = luax::Runtime::create(std::move(config));
        if (!runtime) {
            return 0;
        }
        auto isolate = (*runtime)->createIsolate();
        if (!isolate) {
            return 0;
        }

        const std::uint8_t mode = data[0] & 3U;
        std::span<const std::uint8_t> input(data + 1, size - 1);
        if (std::all_of(input.begin(), input.end(), [](std::uint8_t byte) { return byte == '\r' || byte == '\n'; })) {
            // Text seed files carry a line terminator; mode-only seeds still mean an empty mutation stream.
            input = {};
        }
        const std::span<const std::byte> bytes = std::as_bytes(input);
        luax::Result<luax::ModuleHandle> loaded = std::unexpected(
            luax::Error(luax::ErrorCode::invalid_argument, luax::ErrorPhase::loading, "fuzzer input not dispatched"));
        std::vector<std::byte> candidate;

        if (mode == 0) {
            loaded = isolate->loadBundle(bytes, "=(fuzz-bundle-direct)");
        } else if (mode == 1) {
            candidate = signBundle(fixture, manifest(fixture), bytes);
            loaded = isolate->loadBundle(candidate, "=(fuzz-bundle-signed-arbitrary)");
        } else if (mode == 2) {
            std::vector<std::byte> payload = fixture.payload;
            mutatePayload(payload, input);
            candidate = signBundle(fixture, manifest(fixture), payload);
            loaded = isolate->loadBundle(candidate, "=(fuzz-bundle-signed-payload)");
        } else {
            luax::BundleManifest candidateManifest = manifest(fixture);
            mutateCompatibility(candidateManifest, input);
            candidate = signBundle(fixture, candidateManifest, fixture.payload);
            const std::size_t pieceBytes = input.empty() ? candidate.size() : (input.front() % 64U) + 1U;
            loaded = isolate->loadBundle(chunkedProvider(candidate, pieceBytes), "=(fuzz-bundle-compatibility)");
        }

        if (loaded) {
            (void)isolate->unload(*loaded);
        }
        (void)isolate->close();
        (void)(*runtime)->shutdown();
    } catch (...) {
        // All malformed, resource-limited, and allocation-failure outcomes must fail closed.
    }
    return 0;
}
