#include "tools/tool_support.hpp"

#include <luax/Runtime.hpp>

#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t maxInputBytes = 1024 * 1024;
constexpr std::string_view defaultChunkName = "=(luaxc)";
constexpr int usageExitCode = 64;
constexpr int dataExitCode = 65;
constexpr int inputExitCode = 66;
constexpr int internalExitCode = 70;
constexpr int outputExitCode = 73;

struct Options {
    bool help = false;
    bool version = false;
    luax::LanguageProfile profile = luax::LanguageProfile::yan_game_strict_v1;
    std::string chunkName{defaultChunkName};
    std::optional<std::filesystem::path> input;
    std::optional<std::filesystem::path> output;
    std::string error;
};

void usage(std::string_view program) {
    std::cout << "Usage: " << program << " [options] -o output.lux input.lua\n"
              << "Options:\n"
              << "  -h, --help             Show this help\n"
              << "  -v, --version          Show the Luax compiler version\n"
              << "  --profile strict|lua51 Select a stable language profile (default: strict)\n"
              << "  --chunk-name name      Set the serialized source identity (default: =(luaxc))\n"
              << "  -o path                Create the output file; existing files are never replaced\n";
}

[[nodiscard]] Options parse(std::span<char* const> arguments) {
    Options options;
    bool positionalOnly = false;
    auto valueAfter = [&](std::size_t& index, std::string_view option) -> std::optional<std::string_view> {
        if (index + 1 >= arguments.size()) {
            options.error = std::string(option) + " requires a value";
            return std::nullopt;
        }
        ++index;
        return std::string_view(arguments[index] != nullptr ? arguments[index] : "");
    };
    for (std::size_t index = 1; index < arguments.size() && options.error.empty(); ++index) {
        const std::string_view argument = arguments[index] != nullptr ? arguments[index] : "";
        if (!positionalOnly && argument == "--") {
            positionalOnly = true;
        } else if (!positionalOnly && (argument == "-h" || argument == "--help")) {
            options.help = true;
        } else if (!positionalOnly && (argument == "-v" || argument == "--version")) {
            options.version = true;
        } else if (!positionalOnly && argument == "-o") {
            if (auto value = valueAfter(index, argument)) {
                options.output = std::filesystem::path(*value);
            }
        } else if (!positionalOnly && argument == "--chunk-name") {
            if (auto value = valueAfter(index, argument)) {
                options.chunkName = std::string(*value);
            }
        } else if (!positionalOnly && argument == "--profile") {
            if (auto value = valueAfter(index, argument)) {
                if (*value == "strict") {
                    options.profile = luax::LanguageProfile::yan_game_strict_v1;
                } else if (*value == "lua51") {
                    options.profile = luax::LanguageProfile::lua51_compat_v1;
                } else {
                    options.error = "--profile accepts only strict or lua51";
                }
            }
        } else if (!positionalOnly && argument.starts_with('-')) {
            options.error = "unrecognized option: " + std::string(argument);
        } else if (!options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "only one input file may be selected";
        }
    }
    return options;
}

void printError(const luax::Error& error) {
    std::cerr << "luaxc: " << error.message();
    if (error.location()) {
        std::cerr << " (" << error.location()->source << ':' << error.location()->line << ':'
                  << error.location()->column << ')';
    }
    std::cerr << '\n';
}

[[nodiscard]] int compile(const Options& options) {
    if (!options.input || !options.output) {
        std::cerr << "luaxc: an input file and -o output are required\n";
        return usageExitCode;
    }
    std::vector<std::byte> sourceBytes;
    std::string fileError;
    if (!Lua::ToolSupport::readFile(*options.input, maxInputBytes, sourceBytes, fileError)) {
        std::cerr << "luaxc: " << fileError << '\n';
        return inputExitCode;
    }

    luax::RuntimeConfig config;
    config.languageProfile = options.profile;
    auto runtime = luax::Runtime::create(config);
    if (!runtime) {
        printError(runtime.error());
        return internalExitCode;
    }
    auto isolate = (*runtime)->createIsolate();
    if (!isolate) {
        printError(isolate.error());
        return internalExitCode;
    }
    const char empty = '\0';
    const char* sourceData = sourceBytes.empty() ? &empty : reinterpret_cast<const char*>(sourceBytes.data());
    auto module = isolate->compile(std::string_view(sourceData, sourceBytes.size()), options.chunkName);
    if (!module) {
        printError(module.error());
        return dataExitCode;
    }

    std::vector<std::byte> bytecode;
    auto written =
        isolate->writeBytecode(*module, luax::BinarySink([&](std::span<const std::byte> piece) -> luax::Status {
            bytecode.insert(bytecode.end(), piece.begin(), piece.end());
            return {};
        }));
    if (!written) {
        printError(written.error());
        return internalExitCode;
    }
    if (auto closed = isolate->close(); !closed) {
        printError(closed.error());
        return internalExitCode;
    }
    if (auto stopped = (*runtime)->shutdown(); !stopped) {
        printError(stopped.error());
        return internalExitCode;
    }

    if (!Lua::ToolSupport::writeNewFile(*options.output, bytecode, fileError)) {
        std::cerr << "luaxc: " << fileError << '\n';
        return outputExitCode;
    }
    std::cout << "sha256:" << Lua::ToolSupport::sha256Hex(bytecode) << "  " << options.output->generic_string() << '\n';
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> arguments(argv, argc > 0 ? static_cast<std::size_t>(argc) : 0);
    const Options options = parse(arguments);
    const std::string_view program = arguments.empty() || arguments.front() == nullptr ? "luaxc" : arguments.front();
    if (!options.error.empty()) {
        std::cerr << "luaxc: " << options.error << '\n';
        usage(program);
        return usageExitCode;
    }
    if (options.help) {
        usage(program);
        return 0;
    }
    if (options.version) {
        std::cout << "Luax compiler 0.1.0 (LUX3)\n";
        return 0;
    }
    return compile(options);
}
