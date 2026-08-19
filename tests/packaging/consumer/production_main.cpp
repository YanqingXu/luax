#include <luax/Runtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {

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
    result.language = identity(luax::languageProfileId(luax::LanguageProfile::yan_game_strict_v1), 129);
    result.hostApi = identity(luax::currentHostApiCompatibilityVersion, 161);
    result.capabilities = identity(luax::currentCapabilityManifestVersion, 193);
    result.stateSchema = identity(luax::currentStateSchemaVersion, 17);
    result.effectSchema = identity(luax::currentEffectSchemaVersion, 49);
    return result;
}

[[nodiscard]] std::vector<std::byte> signedBundle() {
    constexpr std::string_view encoded =
        "4c5558420100e80101000000010000000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20"
        "030000002122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f4001000000414243444546474849"
        "4a4b4c4d4e4f505152535455565758595a5b5c5d5e5f60010000006162636465666768696a6b6c6d6e6f70717273747576"
        "7778797a7b7c7d7e7f80010002008182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9fa0010000"
        "00a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebfc001000000c1c2c3c4c5c6c7c8c9ca"
        "cbcccdcecfd0d1d2d3d4d5d6d7d8d9dadbdcdddedfe0010000001112131415161718191a1b1c1d1e1f2021222324252627"
        "28292a2b2c2d2e2f30010000003132333435363738393a3b3c3d3e3f404142434445464748494a4b4c4d4e4f502a000000"
        "000000005152535455565758595a5b5c5d5e5f606162636465666768696a6b6c6d6e6f7043a3050e797bee882f4252f35e"
        "ad259efb1b413a2d4363d545d2a32508a460ed21fe31dfa154a261626bf854046fd227dc73656245ee3cd60ac6de5304839"
        "8d4f864999d754c65994c52fa624998bc1ba41139f3282563628096c8c29c0fae55d367dbc8a565e015099583093ed75201"
        "1b4c756151030108040408034c55583301000200140000003d2870726f64756374696f6e2d62756e646c65290000000000"
        "0000000000010002000000010000001e0000010100000009010000000000200000000000000000000000000000000000";
    std::vector<std::byte> result;
    result.reserve(encoded.size() / 2);
    for (std::size_t index = 0; index < encoded.size(); index += 2) {
        result.push_back(std::byte(static_cast<std::uint8_t>((nibble(encoded[index]) << 4U) |
                                                            nibble(encoded[index + 1]))));
    }
    return result;
}

} // namespace

int main() {
    static_assert(luax::linkedRuntimeMode == luax::RuntimeMode::production);
    luax::RuntimeConfig config;
    config.maxBytecodeBytes = 4096;
    config.bundlePolicy = luax::ProductionBundlePolicy{
        hex<32>("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"),
        compatibility(),
        42,
    };
    auto runtime = luax::Runtime::create(std::move(config));
    if (!runtime) {
        return 1;
    }
    auto isolate = (*runtime)->createIsolate();
    if (!isolate) {
        return 2;
    }
    const auto bundle = signedBundle();
    auto module = isolate->loadBundle(std::span<const std::byte>(bundle), "=(installed-production)");
    if (!module) {
        return 3;
    }
    const auto result = isolate->call(*module);
    if (!result || result->values.size() != 1 || result->values[0].integerIf() == nullptr ||
        *result->values[0].integerIf() != 9007199254740993LL) {
        return 4;
    }
    if (!isolate->unload(*module) || !isolate->close() || !(*runtime)->shutdown()) {
        return 5;
    }
    return 0;
}
