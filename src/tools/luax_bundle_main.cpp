#include <luax/Bundle.hpp>
#include <luax/Version.hpp>

#include "bundle/ed25519.hpp"
#include "core/function.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/binary_chunk.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"
#include "tools/tool_support.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t maxSourceBytes = 1024 * 1024;
constexpr std::size_t maxBytecodeBytes = 16 * 1024 * 1024;
constexpr std::size_t maxBundleBytes = maxBytecodeBytes + luax::bundleManifestEncodedBytes;
constexpr int usageExitCode = 64;
constexpr int dataExitCode = 65;
constexpr int inputExitCode = 66;
constexpr int internalExitCode = 70;
constexpr int outputExitCode = 73;

enum class Command { none, build, inspect, sign, verify };

struct HashOptions {
    std::optional<std::string> bundle;
    std::optional<std::string> bytecode;
    std::optional<std::string> compiler;
    std::optional<std::string> runtime;
    std::optional<std::string> language;
    std::optional<std::string> hostApi;
    std::optional<std::string> capabilities;
    std::optional<std::string> state;
    std::optional<std::string> effect;
};

struct Options {
    Command command = Command::none;
    bool help = false;
    bool version = false;
    std::optional<std::filesystem::path> input;
    std::optional<std::filesystem::path> output;
    std::optional<std::filesystem::path> source;
    std::optional<std::filesystem::path> bytecode;
    std::optional<std::filesystem::path> publicKey;
    std::optional<std::filesystem::path> secretKey;
    std::optional<luax::LanguageProfile> profile;
    std::uint64_t epoch = 0;
    bool epochSet = false;
    HashOptions hashes;
    std::string error;
};

struct SecretSeed {
    Lua::BundleCrypto::Ed25519Seed bytes{};

    SecretSeed() = default;
    SecretSeed(const SecretSeed&) = delete;
    SecretSeed& operator=(const SecretSeed&) = delete;
    ~SecretSeed() {
        Lua::BundleCrypto::secureWipe(bytes);
    }
};

void usage(std::string_view program) {
    std::cout << "Usage:\n"
              << "  " << program
              << " build --source SOURCE --bytecode LUX3 --public-key KEY --epoch N --profile strict|lua51\n"
              << "      --bundle-hash HEX --bytecode-hash HEX --compiler-hash HEX --runtime-hash HEX\n"
              << "      --language-hash HEX --host-api-hash HEX --capability-hash HEX\n"
              << "      --state-hash HEX --effect-hash HEX -o OUTPUT\n"
              << "  " << program << " inspect INPUT\n"
              << "  " << program << " sign --secret-key SEED -o OUTPUT INPUT\n"
              << "  " << program << " verify --public-key KEY INPUT\n"
              << "\nRaw Ed25519 SEED and KEY files are exactly 32 bytes. Outputs are create-new.\n";
}

[[nodiscard]] bool setPath(std::optional<std::filesystem::path>& field, std::string_view value, std::string_view name,
                           std::string& error) {
    if (field) {
        error = "duplicate option: " + std::string(name);
        return false;
    }
    field = std::filesystem::path(value);
    return true;
}

[[nodiscard]] bool setString(std::optional<std::string>& field, std::string_view value, std::string_view name,
                             std::string& error) {
    if (field) {
        error = "duplicate option: " + std::string(name);
        return false;
    }
    field = std::string(value);
    return true;
}

[[nodiscard]] std::optional<std::string_view> takeValue(std::span<char* const> arguments, std::size_t& index,
                                                        std::string_view option, std::string& error) {
    if (index + 1 >= arguments.size()) {
        error = std::string(option) + " requires a value";
        return std::nullopt;
    }
    ++index;
    return arguments[index] != nullptr ? std::string_view(arguments[index]) : std::string_view{};
}

void parseBuildOption(Options& options, std::span<char* const> arguments, std::size_t& index,
                      std::string_view argument) {
    const auto value = takeValue(arguments, index, argument, options.error);
    if (!value) {
        return;
    }
    if (argument == "--source") {
        (void)setPath(options.source, *value, argument, options.error);
    } else if (argument == "--bytecode") {
        (void)setPath(options.bytecode, *value, argument, options.error);
    } else if (argument == "--public-key") {
        (void)setPath(options.publicKey, *value, argument, options.error);
    } else if (argument == "-o" || argument == "--output") {
        (void)setPath(options.output, *value, argument, options.error);
    } else if (argument == "--profile") {
        if (options.profile) {
            options.error = "duplicate option: --profile";
        } else if (*value == "strict") {
            options.profile = luax::LanguageProfile::yan_game_strict_v1;
        } else if (*value == "lua51") {
            options.profile = luax::LanguageProfile::lua51_compat_v1;
        } else {
            options.error = "--profile must be strict or lua51";
        }
    } else if (argument == "--epoch") {
        if (options.epochSet) {
            options.error = "duplicate option: --epoch";
        } else {
            options.epochSet = true;
            const char* begin = value->data();
            const char* end = begin + value->size();
            const auto parsed = std::from_chars(begin, end, options.epoch);
            if (parsed.ec != std::errc{} || parsed.ptr != end || options.epoch == 0) {
                options.error = "--epoch must be a nonzero decimal uint64";
            }
        }
    } else if (argument == "--bundle-hash") {
        (void)setString(options.hashes.bundle, *value, argument, options.error);
    } else if (argument == "--bytecode-hash") {
        (void)setString(options.hashes.bytecode, *value, argument, options.error);
    } else if (argument == "--compiler-hash") {
        (void)setString(options.hashes.compiler, *value, argument, options.error);
    } else if (argument == "--runtime-hash") {
        (void)setString(options.hashes.runtime, *value, argument, options.error);
    } else if (argument == "--language-hash") {
        (void)setString(options.hashes.language, *value, argument, options.error);
    } else if (argument == "--host-api-hash") {
        (void)setString(options.hashes.hostApi, *value, argument, options.error);
    } else if (argument == "--capability-hash") {
        (void)setString(options.hashes.capabilities, *value, argument, options.error);
    } else if (argument == "--state-hash") {
        (void)setString(options.hashes.state, *value, argument, options.error);
    } else if (argument == "--effect-hash") {
        (void)setString(options.hashes.effect, *value, argument, options.error);
    }
}

[[nodiscard]] bool isBuildValueOption(std::string_view argument) {
    constexpr std::array options = {
        "--source",        "--bytecode",        "--public-key",   "-o",
        "--output",        "--profile",         "--epoch",        "--bundle-hash",
        "--bytecode-hash", "--compiler-hash",   "--runtime-hash", "--language-hash",
        "--host-api-hash", "--capability-hash", "--state-hash",   "--effect-hash",
    };
    return std::ranges::find(options, argument) != options.end();
}

[[nodiscard]] Options parse(std::span<char* const> arguments) {
    Options options;
    if (arguments.size() < 2) {
        options.error = "a command is required";
        return options;
    }
    const std::string_view command = arguments[1] != nullptr ? arguments[1] : "";
    if (command == "-h" || command == "--help") {
        options.help = true;
        return options;
    }
    if (command == "-v" || command == "--version") {
        options.version = true;
        return options;
    }
    if (command == "build") {
        options.command = Command::build;
    } else if (command == "inspect") {
        options.command = Command::inspect;
    } else if (command == "sign") {
        options.command = Command::sign;
    } else if (command == "verify") {
        options.command = Command::verify;
    } else {
        options.error = "unknown command: " + std::string(command);
        return options;
    }

    bool positionalOnly = false;
    for (std::size_t index = 2; index < arguments.size() && options.error.empty(); ++index) {
        const std::string_view argument = arguments[index] != nullptr ? arguments[index] : "";
        if (!positionalOnly && argument == "--") {
            positionalOnly = true;
        } else if (options.command == Command::build && !positionalOnly && isBuildValueOption(argument)) {
            parseBuildOption(options, arguments, index, argument);
        } else if (options.command == Command::sign && !positionalOnly && argument == "--secret-key") {
            const auto value = takeValue(arguments, index, argument, options.error);
            if (value) {
                (void)setPath(options.secretKey, *value, argument, options.error);
            }
        } else if (options.command == Command::verify && !positionalOnly && argument == "--public-key") {
            const auto value = takeValue(arguments, index, argument, options.error);
            if (value) {
                (void)setPath(options.publicKey, *value, argument, options.error);
            }
        } else if (options.command == Command::sign && !positionalOnly &&
                   (argument == "-o" || argument == "--output")) {
            const auto value = takeValue(arguments, index, argument, options.error);
            if (value) {
                (void)setPath(options.output, *value, argument, options.error);
            }
        } else if (!positionalOnly && argument.starts_with('-')) {
            options.error = "unrecognized option: " + std::string(argument);
        } else if (options.command != Command::build && !options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "unexpected positional argument: " + std::string(argument);
        }
    }
    return options;
}

[[nodiscard]] std::optional<std::string> missingBuildOption(const Options& options) {
    if (!options.source)
        return "--source";
    if (!options.bytecode)
        return "--bytecode";
    if (!options.publicKey)
        return "--public-key";
    if (!options.output)
        return "--output";
    if (!options.epochSet)
        return "--epoch";
    if (!options.profile)
        return "--profile";
    if (!options.hashes.bundle)
        return "--bundle-hash";
    if (!options.hashes.bytecode)
        return "--bytecode-hash";
    if (!options.hashes.compiler)
        return "--compiler-hash";
    if (!options.hashes.runtime)
        return "--runtime-hash";
    if (!options.hashes.language)
        return "--language-hash";
    if (!options.hashes.hostApi)
        return "--host-api-hash";
    if (!options.hashes.capabilities)
        return "--capability-hash";
    if (!options.hashes.state)
        return "--state-hash";
    if (!options.hashes.effect)
        return "--effect-hash";
    return std::nullopt;
}

[[nodiscard]] std::uint8_t hexNibble(char value) noexcept {
    if (value >= '0' && value <= '9')
        return static_cast<std::uint8_t>(value - '0');
    if (value >= 'a' && value <= 'f')
        return static_cast<std::uint8_t>(value - 'a' + 10);
    if (value >= 'A' && value <= 'F')
        return static_cast<std::uint8_t>(value - 'A' + 10);
    return 0xff;
}

[[nodiscard]] bool parseDigest(std::string_view text, luax::BundleDigest& output) noexcept {
    if (text.size() != output.size() * 2) {
        return false;
    }
    for (std::size_t index = 0; index < output.size(); ++index) {
        const std::uint8_t high = hexNibble(text[index * 2]);
        const std::uint8_t low = hexNibble(text[index * 2 + 1]);
        if (high == 0xff || low == 0xff) {
            return false;
        }
        output[index] = std::byte(static_cast<std::uint8_t>((high << 4U) | low));
    }
    return true;
}

[[nodiscard]] std::string hexBytes(std::span<const std::byte> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result(bytes.size() * 2, '0');
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        const unsigned value = std::to_integer<unsigned char>(bytes[index]);
        result[index * 2] = digits[value >> 4U];
        result[index * 2 + 1] = digits[value & 0x0fU];
    }
    return result;
}

template <std::size_t Size>
[[nodiscard]] bool readExactFile(const std::filesystem::path& path, std::array<std::byte, Size>& output,
                                 std::string& error, bool secret = false) {
    std::vector<std::byte> bytes;
    const bool read = Lua::ToolSupport::readFile(path, Size, bytes, error);
    if (!read || bytes.size() != Size) {
        if (read) {
            error = "key file must contain exactly " + std::to_string(Size) + " raw bytes";
        }
        if (secret && !bytes.empty()) {
            Lua::BundleCrypto::secureWipe(bytes);
        }
        return false;
    }
    std::copy(bytes.begin(), bytes.end(), output.begin());
    if (secret) {
        Lua::BundleCrypto::secureWipe(bytes);
    }
    return true;
}

[[nodiscard]] bool validateLux3(std::span<const std::byte> bytes, luax::LanguageProfile expected, std::string& error) {
    Lua::Proto* root = nullptr;
    try {
        const Lua::LanguageProfile profile = Lua::inspectBinaryChunkLanguageProfile(bytes);
        if (Lua::languageProfileWireId(profile) != luax::languageProfileId(expected)) {
            error = "outer language profile does not match the LUX3 payload";
            return false;
        }
        Lua::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
        root = Lua::readBinaryChunk(bytes, context.globalState(), profile);
        const auto verified = Lua::BytecodeVerifier::verify(*root);
        if (!verified) {
            error = "bytecode verification failed: ";
            error.append(verified.error().data(), verified.error().size());
            context.gc().removeRoot(root);
            return false;
        }
        context.gc().removeRoot(root);
        return true;
    } catch (const Lua::BinaryChunkError& exception) {
        error = "rejected LUX3 payload: " + std::string(exception.what());
        return false;
    } catch (const std::exception& exception) {
        error = "payload validation failed: " + std::string(exception.what());
        return false;
    }
}

[[nodiscard]] luax::LanguageProfile manifestProfile(const luax::BundleManifest& manifest) noexcept {
    return static_cast<luax::LanguageProfile>(manifest.compatibility.language.version);
}

[[nodiscard]] bool decodeContainer(std::span<const std::byte> bundle, luax::BundleManifest& manifest,
                                   luax::BundleSignatureRequirement signatureRequirement, std::string& error) {
    if (bundle.size() <= luax::bundleManifestEncodedBytes) {
        error = "Bundle must contain a 488-byte manifest and a nonempty LUX3 payload";
        return false;
    }
    auto decoded = luax::decodeBundleManifest(bundle.first(luax::bundleManifestEncodedBytes));
    if (!decoded) {
        error = std::string(luax::bundleManifestErrorCodeName(decoded.error().code)) + ":" +
                std::string(luax::bundleManifestFieldName(decoded.error().field));
        return false;
    }
    if (auto valid = luax::validateBundleManifest(*decoded, signatureRequirement); !valid) {
        error = std::string(luax::bundleManifestErrorCodeName(valid.error().code)) + ":" +
                std::string(luax::bundleManifestFieldName(valid.error().field));
        return false;
    }
    const auto payload = bundle.subspan(luax::bundleManifestEncodedBytes);
    if (luax::bundleDigest(payload) != decoded->bytecodeDigest) {
        error = "bytecode_digest_mismatch:bytecode_digest";
        return false;
    }
    if (!validateLux3(payload, manifestProfile(*decoded), error)) {
        return false;
    }
    manifest = *decoded;
    return true;
}

[[nodiscard]] bool assignIdentity(luax::BundleCompatibilityIdentity& identity, std::uint32_t version,
                                  const std::optional<std::string>& hash, std::string_view option, std::string& error) {
    identity.version = version;
    if (!hash || !parseDigest(*hash, identity.hash)) {
        error = std::string(option) + " must contain exactly 64 hexadecimal digits";
        return false;
    }
    return true;
}

[[nodiscard]] bool setCompatibility(const Options& options, luax::BundleManifest& manifest, std::string& error) {
    return assignIdentity(manifest.compatibility.bundle, luax::currentBundleCompatibilityVersion, options.hashes.bundle,
                          "--bundle-hash", error) &&
           assignIdentity(manifest.compatibility.bytecode, luax::currentBytecodeCompatibilityVersion,
                          options.hashes.bytecode, "--bytecode-hash", error) &&
           assignIdentity(manifest.compatibility.compiler, luax::currentCompilerCompatibilityVersion,
                          options.hashes.compiler, "--compiler-hash", error) &&
           assignIdentity(manifest.compatibility.runtime, luax::currentRuntimeCompatibilityVersion,
                          options.hashes.runtime, "--runtime-hash", error) &&
           assignIdentity(manifest.compatibility.language, luax::languageProfileId(*options.profile),
                          options.hashes.language, "--language-hash", error) &&
           assignIdentity(manifest.compatibility.hostApi, luax::currentHostApiCompatibilityVersion,
                          options.hashes.hostApi, "--host-api-hash", error) &&
           assignIdentity(manifest.compatibility.capabilities, luax::currentCapabilityManifestVersion,
                          options.hashes.capabilities, "--capability-hash", error) &&
           assignIdentity(manifest.compatibility.stateSchema, luax::currentStateSchemaVersion, options.hashes.state,
                          "--state-hash", error) &&
           assignIdentity(manifest.compatibility.effectSchema, luax::currentEffectSchemaVersion, options.hashes.effect,
                          "--effect-hash", error);
}

[[nodiscard]] std::vector<std::byte> joinBundle(const luax::EncodedBundleManifest& manifest,
                                                std::span<const std::byte> payload) {
    std::vector<std::byte> result;
    result.reserve(manifest.size() + payload.size());
    result.insert(result.end(), manifest.begin(), manifest.end());
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

[[nodiscard]] int build(const Options& options) {
    if (const auto missing = missingBuildOption(options)) {
        std::cerr << "luax-bundle: build requires " << *missing << '\n';
        return usageExitCode;
    }
    std::vector<std::byte> source;
    std::vector<std::byte> bytecode;
    std::string error;
    if (!Lua::ToolSupport::readFile(*options.source, maxSourceBytes, source, error) ||
        !Lua::ToolSupport::readFile(*options.bytecode, maxBytecodeBytes, bytecode, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return inputExitCode;
    }
    if (!validateLux3(bytecode, *options.profile, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return dataExitCode;
    }
    luax::BundlePublicKey publicKey{};
    if (!readExactFile(*options.publicKey, publicKey, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return inputExitCode;
    }
    luax::BundleManifest manifest;
    if (!setCompatibility(options, manifest, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return usageExitCode;
    }
    manifest.epoch = options.epoch;
    manifest.sourceDigest = luax::bundleDigest(source);
    manifest.bytecodeDigest = luax::bundleDigest(bytecode);
    manifest.keyId = luax::bundleKeyId(publicKey);
    if (auto valid = luax::validateBundleManifest(manifest, luax::BundleSignatureRequirement::require_unsigned);
        !valid) {
        std::cerr << "luax-bundle: invalid manifest: " << luax::bundleManifestErrorCodeName(valid.error().code) << ':'
                  << luax::bundleManifestFieldName(valid.error().field) << '\n';
        return dataExitCode;
    }
    const auto bundle = joinBundle(luax::encodeBundleManifest(manifest), bytecode);
    if (!Lua::ToolSupport::writeNewFile(*options.output, bundle, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return outputExitCode;
    }
    std::cout << "sha256:" << hexBytes(luax::bundleDigest(bundle)) << "  " << options.output->string() << '\n';
    return 0;
}

void printIdentity(std::string_view name, const luax::BundleCompatibilityIdentity& identity) {
    std::cout << name << "_version=" << identity.version << '\n' << name << "_hash=" << hexBytes(identity.hash) << '\n';
}

[[nodiscard]] bool isSigned(const luax::BundleSignature& signature) noexcept {
    return std::ranges::any_of(signature, [](std::byte value) { return value != std::byte{0}; });
}

[[nodiscard]] int inspect(const Options& options) {
    if (!options.input) {
        std::cerr << "luax-bundle: inspect requires one input file\n";
        return usageExitCode;
    }
    std::vector<std::byte> bundle;
    std::string error;
    if (!Lua::ToolSupport::readFile(*options.input, maxBundleBytes, bundle, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return inputExitCode;
    }
    luax::BundleManifest manifest;
    if (!decodeContainer(bundle, manifest, luax::BundleSignatureRequirement::allow_unsigned, error)) {
        std::cerr << "luax-bundle: rejected Bundle: " << error << '\n';
        return dataExitCode;
    }
    std::cout << "format=LUXB\nmanifest_encoding=" << luax::bundleManifestEncodingVersion
              << "\nsignature_algorithm=ed25519\nsignature_state="
              << (isSigned(manifest.signature) ? "signed-unverified" : "unsigned") << '\n';
    printIdentity("bundle", manifest.compatibility.bundle);
    printIdentity("bytecode", manifest.compatibility.bytecode);
    printIdentity("compiler", manifest.compatibility.compiler);
    printIdentity("runtime", manifest.compatibility.runtime);
    printIdentity("language", manifest.compatibility.language);
    printIdentity("host_api", manifest.compatibility.hostApi);
    printIdentity("capabilities", manifest.compatibility.capabilities);
    printIdentity("state_schema", manifest.compatibility.stateSchema);
    printIdentity("effect_schema", manifest.compatibility.effectSchema);
    std::cout << "epoch=" << manifest.epoch << '\n'
              << "source_sha256=" << hexBytes(manifest.sourceDigest) << '\n'
              << "bytecode_sha256=" << hexBytes(manifest.bytecodeDigest) << '\n'
              << "key_id=" << hexBytes(manifest.keyId) << '\n'
              << "payload_bytes=" << bundle.size() - luax::bundleManifestEncodedBytes << '\n'
              << "bundle_sha256=" << hexBytes(luax::bundleDigest(bundle)) << '\n';
    return 0;
}

[[nodiscard]] int sign(const Options& options) {
    if (!options.input || !options.output || !options.secretKey) {
        std::cerr << "luax-bundle: sign requires --secret-key, --output, and one input file\n";
        return usageExitCode;
    }
    std::vector<std::byte> bundle;
    std::string error;
    if (!Lua::ToolSupport::readFile(*options.input, maxBundleBytes, bundle, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return inputExitCode;
    }
    luax::BundleManifest manifest;
    if (!decodeContainer(bundle, manifest, luax::BundleSignatureRequirement::require_unsigned, error)) {
        std::cerr << "luax-bundle: rejected unsigned Bundle: " << error << '\n';
        return dataExitCode;
    }
    SecretSeed seed;
    if (!readExactFile(*options.secretKey, seed.bytes, error, true)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return inputExitCode;
    }
    const luax::BundlePublicKey publicKey = Lua::BundleCrypto::ed25519PublicKey(seed.bytes);
    if (luax::bundleKeyId(publicKey) != manifest.keyId) {
        std::cerr << "luax-bundle: secret key does not match manifest key_id\n";
        return dataExitCode;
    }
    manifest.signature =
        Lua::BundleCrypto::ed25519Sign(seed.bytes, std::span(bundle).first(luax::bundleManifestSignatureOffset));
    Lua::BundleCrypto::secureWipe(seed.bytes);
    const auto encoded = luax::encodeBundleManifest(manifest);
    std::copy(encoded.begin(), encoded.end(), bundle.begin());
    if (const auto verified = luax::verifySignedBundle(bundle, publicKey); !verified) {
        std::cerr << "luax-bundle: internal signature self-check failed\n";
        return internalExitCode;
    }
    if (!Lua::ToolSupport::writeNewFile(*options.output, bundle, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return outputExitCode;
    }
    std::cout << "sha256:" << hexBytes(luax::bundleDigest(bundle)) << "  " << options.output->string() << '\n';
    return 0;
}

[[nodiscard]] int verify(const Options& options) {
    if (!options.input || !options.publicKey) {
        std::cerr << "luax-bundle: verify requires --public-key and one input file\n";
        return usageExitCode;
    }
    std::vector<std::byte> bundle;
    std::string error;
    if (!Lua::ToolSupport::readFile(*options.input, maxBundleBytes, bundle, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return inputExitCode;
    }
    luax::BundlePublicKey publicKey{};
    if (!readExactFile(*options.publicKey, publicKey, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return inputExitCode;
    }
    const auto verified = luax::verifySignedBundle(bundle, publicKey);
    if (!verified) {
        std::cerr << "luax-bundle: verification failed: " << luax::bundleManifestErrorCodeName(verified.error().code)
                  << ':' << luax::bundleManifestFieldName(verified.error().field) << '\n';
        return dataExitCode;
    }
    if (!validateLux3(std::span(bundle).subspan(luax::bundleManifestEncodedBytes), manifestProfile(*verified), error)) {
        std::cerr << "luax-bundle: verification failed: " << error << '\n';
        return dataExitCode;
    }
    std::cout << "verified=LUXB key_id=" << hexBytes(verified->keyId)
              << " sha256=" << hexBytes(luax::bundleDigest(bundle)) << '\n';
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> arguments(argv, argc > 0 ? static_cast<std::size_t>(argc) : 0);
    const Options options = parse(arguments);
    const std::string_view program =
        arguments.empty() || arguments.front() == nullptr ? "luax-bundle" : arguments.front();
    if (!options.error.empty()) {
        std::cerr << "luax-bundle: " << options.error << '\n';
        usage(program);
        return usageExitCode;
    }
    if (options.help) {
        usage(program);
        return 0;
    }
    if (options.version) {
        std::cout << "Luax Bundle " << luax::version << " (LUXB v1, Ed25519)\n";
        return 0;
    }
    switch (options.command) {
    case Command::build:
        return build(options);
    case Command::inspect:
        return inspect(options);
    case Command::sign:
        return sign(options);
    case Command::verify:
        return verify(options);
    case Command::none:
        break;
    }
    usage(program);
    return usageExitCode;
}
