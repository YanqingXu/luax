#pragma once

#include <luax/Runtime.hpp>
#include <luax/bind/Bind.hpp>
#include <luax/HostApiCatalog.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace reference {
inline constexpr luax::TypeTag playerTag{101, 1};
inline constexpr luax::TypeTag requestTag{102, 1};
inline constexpr std::uint64_t readCapability = 1;
inline constexpr std::uint64_t effectCapability = 2;
inline constexpr std::uint64_t timerCapability = 4;
struct PlayerId {
    std::uint64_t bits;
};
struct RequestId {
    std::uint64_t bits;
};
inline PlayerId playerFromBits(std::uint64_t bits) noexcept {
    return {bits};
}
inline RequestId requestFromBits(std::uint64_t bits) noexcept {
    return {bits};
}
inline std::uint64_t playerBits(const PlayerId& id) noexcept {
    return id.bits;
}
inline std::uint64_t requestBits(const RequestId& id) noexcept {
    return id.bits;
}

template <typename T> T take(luax::Result<T> value) {
    if (!value)
        throw std::runtime_error(value.error().message());
    return std::move(*value);
}
inline void check(luax::Status value) {
    if (!value)
        throw std::runtime_error(value.error().message());
}
inline luax::Error error(std::string message) {
    return {luax::ErrorCode::invalid_state, luax::ErrorPhase::execution, std::move(message)};
}
inline luax::Buffer read(const std::filesystem::path& path, std::size_t limit = 16 * 1024 * 1024) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input)
        throw std::runtime_error("cannot read " + path.string());
    const auto size = input.tellg();
    if (size < 0 || static_cast<std::uint64_t>(size) > limit)
        throw std::runtime_error("input size limit");
    luax::Buffer bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("incomplete input");
    return bytes;
}
inline void write(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output ||
        !output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("cannot write " + path.string());
}
inline luax::BundleDigest digest(std::string_view text) {
    return luax::bundleDigest(std::as_bytes(std::span(text.data(), text.size())));
}
inline std::string hex(std::span<const std::byte> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (const auto byte : bytes) {
        auto value = std::to_integer<unsigned>(byte);
        result += digits[value >> 4];
        result += digits[value & 15];
    }
    return result;
}
inline luax::BundleDigest runtimeDigest() {
    const std::string_view text = LUAX_REFERENCE_RUNTIME_HASH;
    luax::BundleDigest result{};
    const auto nibble = [](char c) { return static_cast<unsigned>(c <= '9' ? c - '0' : c - 'a' + 10); };
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] = std::byte((nibble(text[i * 2]) << 4) | nibble(text[i * 2 + 1]));
    return result;
}
// Reference-specific schemas. RuntimeV2's identity comes from its canonical descriptor.
inline luax::BundlePublicKey publicKey(const std::filesystem::path& assets) {
    auto bytes = read(assets / "reference.pub", luax::bundlePublicKeyBytes);
    if (bytes.size() != luax::bundlePublicKeyBytes)
        throw std::runtime_error("public key size");
    luax::BundlePublicKey key{};
    std::copy(bytes.begin(), bytes.end(), key.begin());
    return key;
}
} // namespace reference

namespace luax::bind {
template <>
struct ValueCodec<reference::PlayerId>
    : TaggedScalarCodec<reference::PlayerId, reference::playerTag, reference::playerFromBits, reference::playerBits> {};
template <>
struct ValueCodec<reference::RequestId> : TaggedScalarCodec<reference::RequestId, reference::requestTag,
                                                            reference::requestFromBits, reference::requestBits> {};
} // namespace luax::bind

namespace reference {
inline luax::HostFunction profileLoad() {
    return luax::bind::function({"profile.load", readCapability, 1}, [](PlayerId player) {
        return luax::bind::AsyncReturn<std::tuple<std::int64_t, std::int64_t>>(
            luax::RepositoryAwait{"profiles", "load", luax::TransferValue::taggedScalar(playerTag, player.bits)});
    });
}
inline luax::HostFunction timerWait() {
    return luax::bind::function(
        {"timer.wait_ms", timerCapability, 1}, [](std::int64_t milliseconds) -> luax::bind::AsyncReturn<void> {
            if (milliseconds < 0 || milliseconds > 2000)
                throw std::runtime_error("timer delay must be 0..2000 ms");
            return luax::bind::AsyncReturn<void>(luax::TimerAwait{static_cast<std::uint64_t>(milliseconds) * 1000000});
        });
}
template <typename Callback> luax::HostFunction rewardStage(Callback&& callback) {
    return luax::bind::function({"reward.stage", effectCapability, 1}, std::forward<Callback>(callback));
}
inline luax::HostApiCatalog catalog() {
    luax::HostApiCatalog result;
    check(result.addType({playerTag, "PlayerId", 64}));
    check(result.addType({requestTag, "RequestId", 64}));
    check(result.addCapability(readCapability, "Repository"));
    check(result.addCapability(effectCapability, "Effect"));
    check(result.addCapability(timerCapability, "Timer"));
    check(result.addFunction(timerWait().descriptor(),
                             {{"milliseconds"}, "Await a bounded owner timer without occupying a repository worker."}));
    check(result.addFunction(profileLoad().descriptor(),
                             {{"playerId"}, "Await the player's exact balance and state version."}));
    auto stage = rewardStage([](PlayerId, std::int64_t, std::int64_t) -> luax::Status { return {}; });
    check(result.addFunction(
        stage.descriptor(), {{"playerId", "expectedVersion", "balance"}, "Stage one reward for atomic owner commit."}));
    return result;
}
inline luax::BundleCompatibility compatibility() {
    auto descriptors = catalog();
    return {{luax::currentBundleCompatibilityVersion, digest("reference.bundle.v1")},
            {luax::currentBytecodeCompatibilityVersion, digest("reference.LUX3")},
            {luax::currentCompilerCompatibilityVersion, digest("reference.compiler.v1")},
            {luax::currentRuntimeCompatibilityVersion, runtimeDigest()},
            {luax::languageProfileId(luax::LanguageProfile::yan_game_strict_v1), digest("reference.strict.v1")},
            {luax::currentHostApiCompatibilityVersion, luax::bundleDigest(take(descriptors.compatibilityBytes()))},
            {luax::currentCapabilityManifestVersion, luax::bundleDigest(take(descriptors.capabilityBytes()))},
            {luax::currentStateSchemaVersion, digest("reference.balance.version.v1")},
            {luax::currentEffectSchemaVersion, digest("reference.reward.v1")}};
}
} // namespace reference
