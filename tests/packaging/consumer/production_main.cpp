#include <luax/Runtime.hpp>

#include <algorithm>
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
    result.language = identity(luax::currentLanguageVersion, 129);
    result.hostApi = identity(luax::currentHostApiCompatibilityVersion, 161);
    result.capabilities = identity(luax::currentCapabilityManifestVersion, 193);
    result.stateSchema = identity(luax::currentStateSchemaVersion, 17);
    result.effectSchema = identity(luax::currentEffectSchemaVersion, 49);
    return result;
}

[[nodiscard]] std::vector<std::byte> signedBundle(bool historicalV1 = false) {
    constexpr std::string_view encoded =
        "4c5558420100e80101000000010000000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20"
        "030000002122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f40010000004142434445464748"
        "494a4b4c4d4e4f505152535455565758595a5b5c5d5e5f60020000006162636465666768696a6b6c6d6e6f7071727374"
        "75767778797a7b7c7d7e7f80010000008182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9fa0"
        "01000000a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebfc001000000c1c2c3c4c5c6c7c8"
        "c9cacbcccdcecfd0d1d2d3d4d5d6d7d8d9dadbdcdddedfe0010000001112131415161718191a1b1c1d1e1f2021222324"
        "25262728292a2b2c2d2e2f30010000003132333435363738393a3b3c3d3e3f404142434445464748494a4b4c4d4e4f50"
        "2a000000000000005152535455565758595a5b5c5d5e5f606162636465666768696a6b6c6d6e6f709e654ca8beb1d496"
        "ba81826f1ea2fec648b8ba8906b18ce81ab922d827be4a2121fe31dfa154a261626bf854046fd22701c082f9b21e8b23"
        "411eef0ab9c95d52f88eb84fe3f7faa85985f7fae27a46e6007cf96d1a2ae865ec158a4d020aea42b8c00b1c647f16b5"
        "452384c400879a091b4c756151030108040408034c55583301000000140000003d2870726f64756374696f6e2d62756e"
        "646c652900000000000000000000010002000000010000001e0000010100000009010000000000200000000000000000"
        "000000000000000000";
    std::vector<std::byte> result;
    result.reserve(encoded.size() / 2);
    for (std::size_t index = 0; index < encoded.size(); index += 2) {
        result.push_back(
            std::byte(static_cast<std::uint8_t>((nibble(encoded[index]) << 4U) | nibble(encoded[index + 1]))));
    }
    if (historicalV1) {
        // 默认产物面向 V2，同时保留旧签名夹具。
        result[120] = std::byte{1};
        constexpr auto signature =
            hex<luax::bundleSignatureBytes>("4e52d6b07bf94800302388760e3833ccbba69196dd8c0d5f6494fac10b55bddddb98b2aa06"
                                            "3890e39a4fbc67c9a924b3f3c864c5093ead1290a48f130016890a");
        std::copy(signature.begin(), signature.end(), result.begin() + luax::bundleManifestSignatureOffset);
    }
    return result;
}

} // 命名空间

int main() {
    static_assert(luax::linkedRuntimeMode == luax::RuntimeMode::production);
    constexpr auto publicKey = hex<32>("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    luax::RuntimeConfig config;
    config.maxBytecodeBytes = 4096;
    config.bundlePolicy = luax::ProductionBundlePolicy{
        publicKey,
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
    const auto historical = signedBundle(true);
    if (!luax::verifySignedBundle(historical, publicKey) ||
        luax::bundleDigest(historical) != hex<32>("1838923060fc4db383d2da349ac0ae9df47434a6fc6e91b969ee0a8cb097eb43")) {
        return 6;
    }
    const auto rejected = isolate->loadBundle(historical, "=(installed-historical-v1)");
    if (rejected || rejected.error().code() != luax::ErrorCode::bundle_rejected ||
        rejected.error().message().find("compatibility_mismatch:runtime") == std::string_view::npos) {
        return 7;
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
