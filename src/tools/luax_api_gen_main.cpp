#include "tools/tool_support.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t maxSchemaBytes = 1024 * 1024;
constexpr int usageExitCode = 64;
constexpr int dataExitCode = 65;
constexpr int inputExitCode = 66;
constexpr int outputExitCode = 73;

enum class Format {
    declarations,
    completions,
    markdown,
    mock,
    identity,
};

struct Options {
    bool help = false;
    bool version = false;
    Format format = Format::declarations;
    std::optional<std::filesystem::path> input;
    std::optional<std::filesystem::path> output;
    std::string error;
};

void usage(std::string_view program) {
    std::cout << "Usage: " << program << " --format declarations|completions|markdown|mock|identity -o OUTPUT SCHEMA\n"
              << "Generate deterministic declarations, completions, documentation, mock handlers, or API identity.\n"
              << "Existing output files are never replaced.\n";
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
        } else if (!positionalOnly && argument == "--format") {
            if (auto value = valueAfter(index, argument)) {
                if (*value == "declarations") {
                    options.format = Format::declarations;
                } else if (*value == "completions") {
                    options.format = Format::completions;
                } else if (*value == "markdown") {
                    options.format = Format::markdown;
                } else if (*value == "mock") {
                    options.format = Format::mock;
                } else if (*value == "identity") {
                    options.format = Format::identity;
                } else {
                    options.error = "unknown output format";
                }
            }
        } else if (!positionalOnly && argument.starts_with('-')) {
            options.error = "unrecognized option: " + std::string(argument);
        } else if (!options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "only one schema file may be selected";
        }
    }
    return options;
}

[[nodiscard]] std::string markdownEscape(std::string_view input) {
    std::string result;
    for (const char character : input) {
        if (character == '|' || character == '\\') {
            result += '\\';
        }
        result += character;
    }
    return result;
}

[[nodiscard]] std::string generate(const Lua::ToolSupport::HostApiSchema& schema, Format format) {
    std::string result;
    if (format == Format::identity) {
        if (schema.semanticBytes.empty()) {
            result = "luax.host-api.legacy\n";
            for (const auto& entry : schema.entries)
                result += std::to_string(static_cast<unsigned>(entry.kind)) + '\t' + entry.name + '\t' +
                          entry.capability + '\t' + entry.modeOrType + '\t' + entry.signatureOrValue + '\n';
            return Lua::ToolSupport::sha256Hex(std::as_bytes(std::span(result.data(), result.size()))) + '\n';
        }
        return Lua::ToolSupport::sha256Hex(schema.semanticBytes) + '\n';
    }
    if (format == Format::mock) {
        result =
            "// Generated handler scaffold. Supply behavior before registering.\n#include <luax/Host.hpp>\n#include "
            "<map>\n#include <string>\n\n"
            "inline auto makeMockHandlers() {\n    std::map<std::string, luax::HostFunction::Callback> handlers;\n";
        std::set<std::string> bindings;
        for (const auto& entry : schema.entries) {
            if (entry.kind == Lua::ToolSupport::HostApiKind::function)
                bindings.insert(entry.name);
            bindings.insert(entry.memberBindings.begin(), entry.memberBindings.end());
        }
        for (const auto& name : bindings) {
            result +=
                "    handlers.emplace(\"" + Lua::ToolSupport::jsonEscape(name) +
                "\", [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {\n"
                "        return std::unexpected(luax::Error(luax::ErrorCode::invalid_state, "
                "luax::ErrorPhase::execution, \"unimplemented mock: " +
                Lua::ToolSupport::jsonEscape(name) + "\"));\n    });\n";
        }
        return result + "    return handlers;\n}\n";
    }
    if (format == Format::declarations) {
        result = "-- generated by luax-api-gen; do not edit\nluax-host-declarations " + std::to_string(schema.version) +
                 "\n";
        for (const auto& entry : schema.entries) {
            result += entry.kind == Lua::ToolSupport::HostApiKind::function     ? "declare function "
                      : entry.kind == Lua::ToolSupport::HostApiKind::class_type ? "declare class "
                                                                                : "declare constant ";
            result += entry.name;
            if (entry.kind == Lua::ToolSupport::HostApiKind::function) {
                result +=
                    ' ' + entry.signatureOrValue + " capability=" + entry.capability + " mode=" + entry.modeOrType;
            } else {
                result += ": " + entry.modeOrType + " = " + entry.signatureOrValue + " capability=" + entry.capability;
            }
            result += "\n";
        }
        return result;
    }
    if (format == Format::completions) {
        result = "{\n  \"schemaVersion\": " + std::to_string(schema.version) + ",\n  \"items\": [\n";
        for (std::size_t index = 0; index < schema.entries.size(); ++index) {
            const auto& entry = schema.entries[index];
            const std::string kind = entry.kind == Lua::ToolSupport::HostApiKind::function     ? "function"
                                     : entry.kind == Lua::ToolSupport::HostApiKind::class_type ? "class"
                                                                                               : "constant";
            result += "    {\"label\":\"" + Lua::ToolSupport::jsonEscape(entry.name) + "\",\"kind\":\"" + kind +
                      "\",\"capability\":\"" + Lua::ToolSupport::jsonEscape(entry.capability) + "\",\"detail\":\"" +
                      Lua::ToolSupport::jsonEscape(entry.modeOrType + " " + entry.signatureOrValue) +
                      "\",\"documentation\":\"" + Lua::ToolSupport::jsonEscape(entry.summary) + "\"}";
            result += index + 1 == schema.entries.size() ? "\n" : ",\n";
        }
        result += "  ]\n}\n";
        return result;
    }
    result = "<!-- generated by luax-api-gen; do not edit -->\n# Luax Host API\n\n"
             "| Name | Kind | Capability | Type / mode | Signature / value | Summary |\n"
             "|---|---|---|---|---|---|\n";
    for (const auto& entry : schema.entries) {
        result += "| `" + markdownEscape(entry.name) + "` | " +
                  (entry.kind == Lua::ToolSupport::HostApiKind::function     ? "function"
                   : entry.kind == Lua::ToolSupport::HostApiKind::class_type ? "class"
                                                                             : "constant") +
                  " | `" + markdownEscape(entry.capability) + "` | " + markdownEscape(entry.modeOrType) + " | `" +
                  markdownEscape(entry.signatureOrValue) + "` | " + markdownEscape(entry.summary) + " |\n";
    }
    return result;
}

[[nodiscard]] int run(const Options& options) {
    if (!options.input || !options.output) {
        std::cerr << "luax-api-gen: a schema and -o output are required\n";
        return usageExitCode;
    }
    std::vector<std::byte> input;
    std::string error;
    if (!Lua::ToolSupport::readFile(*options.input, maxSchemaBytes, input, error)) {
        std::cerr << "luax-api-gen: " << error << '\n';
        return inputExitCode;
    }
    Lua::ToolSupport::HostApiSchema schema;
    if (!Lua::ToolSupport::parseHostApiSchema(input, schema, error)) {
        std::cerr << "luax-api-gen: " << error << '\n';
        return dataExitCode;
    }
    const std::string output = generate(schema, options.format);
    const auto bytes = std::as_bytes(std::span(output.data(), output.size()));
    if (!Lua::ToolSupport::writeNewFile(*options.output, bytes, error)) {
        std::cerr << "luax-api-gen: " << error << '\n';
        return outputExitCode;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> arguments(argv, argc > 0 ? static_cast<std::size_t>(argc) : 0);
    const Options options = parse(arguments);
    const std::string_view program =
        arguments.empty() || arguments.front() == nullptr ? "luax-api-gen" : arguments.front();
    if (!options.error.empty()) {
        std::cerr << "luax-api-gen: " << options.error << '\n';
        usage(program);
        return usageExitCode;
    }
    if (options.help) {
        usage(program);
        return 0;
    }
    if (options.version) {
        std::cout << "luax-api-gen 0.1.0 (host-api-schema 1,2)\n";
        return 0;
    }
    return run(options);
}
