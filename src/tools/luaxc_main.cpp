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

constexpr luax::usize maxInputBytes = 1024 * 1024;
constexpr luax::StrView defaultChunkName = "=(luaxc)";
constexpr int usageExitCode = 64;
constexpr int dataExitCode = 65;
constexpr int inputExitCode = 66;
constexpr int internalExitCode = 70;
constexpr int outputExitCode = 73;

struct Options {
    bool help = false;
    bool version = false;
    luax::Str chunkName{defaultChunkName};
    luax::Opt<std::filesystem::path> input;
    luax::Opt<std::filesystem::path> output;
    luax::Str error;
};

void usage(luax::StrView program) {
    std::cout << "Usage: " << program << " [options] -o output.lux input.lua\n"
              << "Options:\n"
              << "  -h, --help             Show this help\n"
              << "  -v, --version          Show the Luax compiler version\n"
              << "  --chunk-name name      Set the serialized source identity (default: =(luaxc))\n"
              << "  -o path                Create the output file; existing files are never replaced\n";
}

[[nodiscard]] Options parse(luax::Span<char* const> arguments) {
    Options options;
    bool positionalOnly = false;
    auto valueAfter = [&](luax::usize& index, luax::StrView option) -> luax::Opt<luax::StrView> {
        if (index + 1 >= arguments.size()) {
            options.error = luax::Str(option) + " requires a value";
            return std::nullopt;
        }
        ++index;
        return luax::StrView(arguments[index] != nullptr ? arguments[index] : "");
    };
    for (luax::usize index = 1; index < arguments.size() && options.error.empty(); ++index) {
        const luax::StrView argument = arguments[index] != nullptr ? arguments[index] : "";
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
                options.chunkName = luax::Str(*value);
            }
        } else if (!positionalOnly && argument.starts_with('-')) {
            options.error = "unrecognized option: " + luax::Str(argument);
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
    luax::Vec<std::byte> sourceBytes;
    luax::Str fileError;
    if (!luax::core::ToolSupport::readFile(*options.input, maxInputBytes, sourceBytes, fileError)) {
        std::cerr << "luaxc: " << fileError << '\n';
        return inputExitCode;
    }

    luax::RuntimeConfig config;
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
    luax::CharPtr sourceData = sourceBytes.empty() ? &empty : reinterpret_cast<luax::CharPtr>(sourceBytes.data());
    auto module = isolate->compile(luax::StrView(sourceData, sourceBytes.size()), options.chunkName);
    if (!module) {
        printError(module.error());
        return dataExitCode;
    }

    luax::Vec<std::byte> bytecode;
    auto written =
        isolate->writeBytecode(*module, luax::BinarySink([&](luax::Span<const std::byte> piece) -> luax::Status {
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

    if (!luax::core::ToolSupport::writeNewFile(*options.output, bytecode, fileError)) {
        std::cerr << "luaxc: " << fileError << '\n';
        return outputExitCode;
    }
    std::cout << "sha256:" << luax::core::ToolSupport::sha256Hex(bytecode) << "  " << options.output->generic_string() << '\n';
    return 0;
}

} // 命名空间

int main(int argc, char** argv) {
    const luax::Span<char* const> arguments(argv, argc > 0 ? static_cast<luax::usize>(argc) : 0);
    const Options options = parse(arguments);
    const luax::StrView program = arguments.empty() || arguments.front() == nullptr ? "luaxc" : arguments.front();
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
