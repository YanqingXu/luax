#include "tools/tool_support.hpp"
#include "tools/ast_lint.hpp"

#include <cctype>
#include <filesystem>
#include <iostream>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr luax::usize maxInputBytes = 1024 * 1024;
constexpr int usageExitCode = 64;
constexpr int inputExitCode = 66;
constexpr int internalExitCode = 70;

struct Options {
    bool help = false;
    bool version = false;
    luax::Opt<std::filesystem::path> api;
    luax::Opt<std::filesystem::path> input;
    luax::Set<luax::Str, std::less<>> capabilities;
    luax::Str error;
};

void usage(luax::StrView program) {
    std::cout << "Usage: " << program << " --api SCHEMA [--capability NAME ...] SOURCE\n"
              << "Strictly lint implicit globals, forbidden/nondeterministic APIs, unhandled async calls,\n"
              << "ID arithmetic, and declaration-driven capability authorization.\n";
}

[[nodiscard]] bool identifier(luax::StrView value) {
    if (value.empty() || !(std::isalpha(static_cast<unsigned char>(value.front())) != 0 || value.front() == '_')) {
        return false;
    }
    for (const unsigned char character : value.substr(1)) {
        if (std::isalnum(character) == 0 && character != '_') {
            return false;
        }
    }
    return true;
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
        } else if (!positionalOnly && argument == "--api") {
            if (auto value = valueAfter(index, argument)) {
                options.api = std::filesystem::path(*value);
            }
        } else if (!positionalOnly && argument == "--capability") {
            if (auto value = valueAfter(index, argument)) {
                if (!identifier(*value) || *value == "none") {
                    options.error = "--capability requires a non-reserved identifier";
                } else {
                    options.capabilities.emplace(*value);
                }
            }
        } else if (!positionalOnly && argument.starts_with('-')) {
            options.error = "unrecognized option: " + luax::Str(argument);
        } else if (!options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "only one source file may be selected";
        }
    }
    return options;
}

[[nodiscard]] int run(const Options& options) {
    if (!options.api || !options.input) {
        std::cerr << "luax-lint: --api schema and one source file are required\n";
        return usageExitCode;
    }
    luax::Vec<std::byte> schemaBytes;
    luax::Vec<std::byte> sourceBytes;
    luax::Str error;
    if (!luax::core::ToolSupport::readFile(*options.api, maxInputBytes, schemaBytes, error) ||
        !luax::core::ToolSupport::readFile(*options.input, maxInputBytes, sourceBytes, error)) {
        std::cerr << "luax-lint: " << error << '\n';
        return inputExitCode;
    }
    luax::core::ToolSupport::HostApiSchema schema;
    if (!luax::core::ToolSupport::parseHostApiSchema(schemaBytes, schema, error)) {
        std::cerr << "luax-lint: " << error << '\n';
        return inputExitCode;
    }
    const luax::StrView source(reinterpret_cast<luax::CharPtr>(sourceBytes.data()), sourceBytes.size());
    const auto diagnostics = luax::core::ToolSupport::lintAst(source, schema, options.capabilities);
    for (const auto& diagnostic : diagnostics) {
        std::cerr << options.input->generic_string() << ':' << diagnostic.line << ':' << diagnostic.column << ": error "
                  << diagnostic.code << ": " << diagnostic.message << '\n';
    }
    if (!diagnostics.empty()) {
        return diagnostics.front().code == "LX1099" ? internalExitCode : 1;
    }
    std::cout << options.input->generic_string() << ": strict lint passed\n";
    return 0;
}

} // 命名空间

int main(int argc, char** argv) {
    const luax::Span<char* const> arguments(argv, argc > 0 ? static_cast<luax::usize>(argc) : 0);
    const Options options = parse(arguments);
    const luax::StrView program =
        arguments.empty() || arguments.front() == nullptr ? "luax-lint" : arguments.front();
    if (!options.error.empty()) {
        std::cerr << "luax-lint: " << options.error << '\n';
        usage(program);
        return usageExitCode;
    }
    if (options.help) {
        usage(program);
        return 0;
    }
    if (options.version) {
        std::cout << "luax-lint 0.1.0 (AST strict-rules 2; host-api-schema 1,2)\n";
        return 0;
    }
    return run(options);
}
