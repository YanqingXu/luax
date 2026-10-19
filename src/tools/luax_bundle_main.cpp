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

constexpr luax::usize maxSourceBytes = 1024 * 1024;
constexpr luax::usize maxBytecodeBytes = 16 * 1024 * 1024;
constexpr luax::usize maxBundleBytes = maxBytecodeBytes + luax::bundleManifestEncodedBytes;
constexpr int usageExitCode = 64;
constexpr int dataExitCode = 65;
constexpr int inputExitCode = 66;
constexpr int internalExitCode = 70;
constexpr int outputExitCode = 73;

enum class Command { none, build, inspect, sign, verify };

struct HashOptions {
    luax::Opt<luax::Str> bundle;
    luax::Opt<luax::Str> bytecode;
    luax::Opt<luax::Str> compiler;
    luax::Opt<luax::Str> runtime;
    luax::Opt<luax::Str> language;
    luax::Opt<luax::Str> hostApi;
    luax::Opt<luax::Str> capabilities;
    luax::Opt<luax::Str> state;
    luax::Opt<luax::Str> effect;
};

struct Options {
    Command command = Command::none;
    bool help = false;
    bool version = false;
    luax::Opt<std::filesystem::path> input;
    luax::Opt<std::filesystem::path> output;
    luax::Opt<std::filesystem::path> source;
    luax::Opt<std::filesystem::path> bytecode;
    luax::Opt<std::filesystem::path> publicKey;
    luax::Opt<std::filesystem::path> secretKey;
    luax::u64 epoch = 0;
    bool epochSet = false;
    HashOptions hashes;
    luax::Str error;
};

struct SecretSeed {
    luax::core::BundleCrypto::Ed25519Seed bytes{};

    SecretSeed() = default;
    SecretSeed(const SecretSeed&) = delete;
    SecretSeed& operator=(const SecretSeed&) = delete;
    ~SecretSeed() {
        luax::core::BundleCrypto::secureWipe(bytes);
    }
};

void usage(luax::StrView program) {
    std::cout << "Usage:\n"
              << "  " << program << " build --source SOURCE --bytecode LUX3 --public-key KEY --epoch N\n"
              << "      --bundle-hash HEX --bytecode-hash HEX --compiler-hash HEX --runtime-hash HEX\n"
              << "      --language-hash HEX --host-api-hash HEX --capability-hash HEX\n"
              << "      --state-hash HEX --effect-hash HEX -o OUTPUT\n"
              << "  " << program << " inspect INPUT\n"
              << "  " << program << " sign --secret-key SEED -o OUTPUT INPUT\n"
              << "  " << program << " verify --public-key KEY INPUT\n"
              << "\nRaw Ed25519 SEED and KEY files are exactly 32 bytes. Outputs are create-new.\n";
}

[[nodiscard]] bool setPath(luax::Opt<std::filesystem::path>& field, luax::StrView value, luax::StrView name,
                           luax::Str& error) {
    if (field) {
        error = "duplicate option: " + luax::Str(name);
        return false;
    }
    field = std::filesystem::path(value);
    return true;
}

[[nodiscard]] bool setString(luax::Opt<luax::Str>& field, luax::StrView value, luax::StrView name,
                             luax::Str& error) {
    if (field) {
        error = "duplicate option: " + luax::Str(name);
        return false;
    }
    field = luax::Str(value);
    return true;
}

[[nodiscard]] luax::Opt<luax::StrView> takeValue(luax::Span<char* const> arguments, luax::usize& index,
                                                        luax::StrView option, luax::Str& error) {
    if (index + 1 >= arguments.size()) {
        error = luax::Str(option) + " requires a value";
        return std::nullopt;
    }
    ++index;
    return arguments[index] != nullptr ? luax::StrView(arguments[index]) : luax::StrView{};
}

void parseBuildOption(Options& options, luax::Span<char* const> arguments, luax::usize& index,
                      luax::StrView argument) {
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
    } else if (argument == "--epoch") {
        if (options.epochSet) {
            options.error = "duplicate option: --epoch";
        } else {
            options.epochSet = true;
            luax::CharPtr begin = value->data();
            luax::CharPtr end = begin + value->size();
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

[[nodiscard]] bool isBuildValueOption(luax::StrView argument) {
    constexpr luax::Arr<luax::CharPtr, 15> options = {
        "--source",          "--bytecode",     "--public-key",    "-o",
        "--output",          "--epoch",        "--bundle-hash",   "--bytecode-hash",
        "--compiler-hash",   "--runtime-hash", "--language-hash", "--host-api-hash",
        "--capability-hash", "--state-hash",   "--effect-hash",
    };
    return std::ranges::find(options, argument) != options.end();
}

[[nodiscard]] Options parse(luax::Span<char* const> arguments) {
    Options options;
    if (arguments.size() < 2) {
        options.error = "a command is required";
        return options;
    }
    const luax::StrView command = arguments[1] != nullptr ? arguments[1] : "";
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
        options.error = "unknown command: " + luax::Str(command);
        return options;
    }

    bool positionalOnly = false;
    for (luax::usize index = 2; index < arguments.size() && options.error.empty(); ++index) {
        const luax::StrView argument = arguments[index] != nullptr ? arguments[index] : "";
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
            options.error = "unrecognized option: " + luax::Str(argument);
        } else if (options.command != Command::build && !options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "unexpected positional argument: " + luax::Str(argument);
        }
    }
    return options;
}

[[nodiscard]] luax::Opt<luax::Str> missingBuildOption(const Options& options) {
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

[[nodiscard]] luax::u8 hexNibble(char value) noexcept {
    if (value >= '0' && value <= '9')
        return static_cast<luax::u8>(value - '0');
    if (value >= 'a' && value <= 'f')
        return static_cast<luax::u8>(value - 'a' + 10);
    if (value >= 'A' && value <= 'F')
        return static_cast<luax::u8>(value - 'A' + 10);
    return 0xff;
}

[[nodiscard]] bool parseDigest(luax::StrView text, luax::BundleDigest& output) noexcept {
    if (text.size() != output.size() * 2) {
        return false;
    }
    for (luax::usize index = 0; index < output.size(); ++index) {
        const luax::u8 high = hexNibble(text[index * 2]);
        const luax::u8 low = hexNibble(text[index * 2 + 1]);
        if (high == 0xff || low == 0xff) {
            return false;
        }
        output[index] = std::byte(static_cast<luax::u8>((high << 4U) | low));
    }
    return true;
}

[[nodiscard]] luax::Str hexBytes(luax::Span<const std::byte> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    luax::Str result(bytes.size() * 2, '0');
    for (luax::usize index = 0; index < bytes.size(); ++index) {
        const unsigned value = std::to_integer<unsigned char>(bytes[index]);
        result[index * 2] = digits[value >> 4U];
        result[index * 2 + 1] = digits[value & 0x0fU];
    }
    return result;
}

template <luax::usize Size>
[[nodiscard]] bool readExactFile(const std::filesystem::path& path, luax::Arr<std::byte, Size>& output,
                                 luax::Str& error, bool secret = false) {
    luax::Vec<std::byte> bytes;
    const bool read = luax::core::ToolSupport::readFile(path, Size, bytes, error);
    if (!read || bytes.size() != Size) {
        if (read) {
            error = "key file must contain exactly " + std::to_string(Size) + " raw bytes";
        }
        if (secret && !bytes.empty()) {
            luax::core::BundleCrypto::secureWipe(bytes);
        }
        return false;
    }
    std::copy(bytes.begin(), bytes.end(), output.begin());
    if (secret) {
        luax::core::BundleCrypto::secureWipe(bytes);
    }
    return true;
}

[[nodiscard]] bool validateLux3(luax::Span<const std::byte> bytes, luax::u32 expectedVersion, luax::Str& error) {
    luax::core::Proto* root = nullptr;
    try {
        if (luax::core::inspectBinaryChunkLanguageVersion(bytes) != expectedVersion) {
            error = "outer Luax language version does not match the LUX3 payload";
            return false;
        }
        luax::core::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
        root = luax::core::readBinaryChunk(bytes, context.globalState());
        const auto verified = luax::core::BytecodeVerifier::verify(*root);
        if (!verified) {
            error = "bytecode verification failed: ";
            error.append(verified.error().data(), verified.error().size());
            context.gc().removeRoot(root);
            return false;
        }
        context.gc().removeRoot(root);
        return true;
    } catch (const luax::core::BinaryChunkError& exception) {
        error = "rejected LUX3 payload: " + luax::Str(exception.what());
        return false;
    } catch (const std::exception& exception) {
        error = "payload validation failed: " + luax::Str(exception.what());
        return false;
    }
}

[[nodiscard]] bool decodeContainer(luax::Span<const std::byte> bundle, luax::BundleManifest& manifest,
                                   luax::BundleSignatureRequirement signatureRequirement, luax::Str& error) {
    if (bundle.size() <= luax::bundleManifestEncodedBytes) {
        error = "Bundle must contain a 488-byte manifest and a nonempty LUX3 payload";
        return false;
    }
    auto decoded = luax::decodeBundleManifest(bundle.first(luax::bundleManifestEncodedBytes));
    if (!decoded) {
        error = luax::Str(luax::bundleManifestErrorCodeName(decoded.error().code)) + ":" +
                luax::Str(luax::bundleManifestFieldName(decoded.error().field));
        return false;
    }
    if (auto valid = luax::validateBundleManifest(*decoded, signatureRequirement); !valid) {
        error = luax::Str(luax::bundleManifestErrorCodeName(valid.error().code)) + ":" +
                luax::Str(luax::bundleManifestFieldName(valid.error().field));
        return false;
    }
    const auto payload = bundle.subspan(luax::bundleManifestEncodedBytes);
    if (luax::bundleDigest(payload) != decoded->bytecodeDigest) {
        error = "bytecode_digest_mismatch:bytecode_digest";
        return false;
    }
    if (!validateLux3(payload, decoded->compatibility.language.version, error)) {
        return false;
    }
    manifest = *decoded;
    return true;
}

[[nodiscard]] bool assignIdentity(luax::BundleCompatibilityIdentity& identity, luax::u32 version,
                                  const luax::Opt<luax::Str>& hash, luax::StrView option, luax::Str& error) {
    identity.version = version;
    if (!hash || !parseDigest(*hash, identity.hash)) {
        error = luax::Str(option) + " must contain exactly 64 hexadecimal digits";
        return false;
    }
    return true;
}

[[nodiscard]] bool setCompatibility(const Options& options, luax::BundleManifest& manifest, luax::Str& error) {
    return assignIdentity(manifest.compatibility.bundle, luax::currentBundleCompatibilityVersion, options.hashes.bundle,
                          "--bundle-hash", error) &&
           assignIdentity(manifest.compatibility.bytecode, luax::currentBytecodeCompatibilityVersion,
                          options.hashes.bytecode, "--bytecode-hash", error) &&
           assignIdentity(manifest.compatibility.compiler, luax::currentCompilerCompatibilityVersion,
                          options.hashes.compiler, "--compiler-hash", error) &&
           assignIdentity(manifest.compatibility.runtime, luax::currentRuntimeCompatibilityVersion,
                          options.hashes.runtime, "--runtime-hash", error) &&
           assignIdentity(manifest.compatibility.language, luax::currentLanguageVersion, options.hashes.language,
                          "--language-hash", error) &&
           assignIdentity(manifest.compatibility.hostApi, luax::currentHostApiCompatibilityVersion,
                          options.hashes.hostApi, "--host-api-hash", error) &&
           assignIdentity(manifest.compatibility.capabilities, luax::currentCapabilityManifestVersion,
                          options.hashes.capabilities, "--capability-hash", error) &&
           assignIdentity(manifest.compatibility.stateSchema, luax::currentStateSchemaVersion, options.hashes.state,
                          "--state-hash", error) &&
           assignIdentity(manifest.compatibility.effectSchema, luax::currentEffectSchemaVersion, options.hashes.effect,
                          "--effect-hash", error);
}

[[nodiscard]] luax::Vec<std::byte> joinBundle(const luax::EncodedBundleManifest& manifest,
                                                luax::Span<const std::byte> payload) {
    luax::Vec<std::byte> result;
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
    luax::Vec<std::byte> source;
    luax::Vec<std::byte> bytecode;
    luax::Str error;
    if (!luax::core::ToolSupport::readFile(*options.source, maxSourceBytes, source, error) ||
        !luax::core::ToolSupport::readFile(*options.bytecode, maxBytecodeBytes, bytecode, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return inputExitCode;
    }
    if (!validateLux3(bytecode, luax::currentLanguageVersion, error)) {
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
    if (!luax::core::ToolSupport::writeNewFile(*options.output, bundle, error)) {
        std::cerr << "luax-bundle: " << error << '\n';
        return outputExitCode;
    }
    std::cout << "sha256:" << hexBytes(luax::bundleDigest(bundle)) << "  " << options.output->string() << '\n';
    return 0;
}

void printIdentity(luax::StrView name, const luax::BundleCompatibilityIdentity& identity) {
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
    luax::Vec<std::byte> bundle;
    luax::Str error;
    if (!luax::core::ToolSupport::readFile(*options.input, maxBundleBytes, bundle, error)) {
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
    luax::Vec<std::byte> bundle;
    luax::Str error;
    if (!luax::core::ToolSupport::readFile(*options.input, maxBundleBytes, bundle, error)) {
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
    const luax::BundlePublicKey publicKey = luax::core::BundleCrypto::ed25519PublicKey(seed.bytes);
    if (luax::bundleKeyId(publicKey) != manifest.keyId) {
        std::cerr << "luax-bundle: secret key does not match manifest key_id\n";
        return dataExitCode;
    }
    manifest.signature =
        luax::core::BundleCrypto::ed25519Sign(seed.bytes, luax::Span<std::byte>(bundle).first(luax::bundleManifestSignatureOffset));
    luax::core::BundleCrypto::secureWipe(seed.bytes);
    const auto encoded = luax::encodeBundleManifest(manifest);
    std::copy(encoded.begin(), encoded.end(), bundle.begin());
    if (const auto verified = luax::verifySignedBundle(bundle, publicKey); !verified) {
        std::cerr << "luax-bundle: internal signature self-check failed\n";
        return internalExitCode;
    }
    if (!luax::core::ToolSupport::writeNewFile(*options.output, bundle, error)) {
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
    luax::Vec<std::byte> bundle;
    luax::Str error;
    if (!luax::core::ToolSupport::readFile(*options.input, maxBundleBytes, bundle, error)) {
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
    if (!validateLux3(luax::Span<std::byte>(bundle).subspan(luax::bundleManifestEncodedBytes),
                      verified->compatibility.language.version, error)) {
        std::cerr << "luax-bundle: verification failed: " << error << '\n';
        return dataExitCode;
    }
    std::cout << "verified=LUXB key_id=" << hexBytes(verified->keyId)
              << " sha256=" << hexBytes(luax::bundleDigest(bundle)) << '\n';
    return 0;
}

} // 命名空间

int main(int argc, char** argv) {
    const luax::Span<char* const> arguments(argv, argc > 0 ? static_cast<luax::usize>(argc) : 0);
    const Options options = parse(arguments);
    const luax::StrView program =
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
