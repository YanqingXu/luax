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

constexpr luax::usize maxSchemaBytes = 1024 * 1024;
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
    luax::Opt<std::filesystem::path> input;
    luax::Opt<std::filesystem::path> output;
    luax::Str error;
};

void usage(luax::StrView program) {
    std::cout << "Usage: " << program << " --format declarations|completions|markdown|mock|identity -o OUTPUT SCHEMA\n"
              << "Generate deterministic declarations, completions, documentation, mock handlers, or API identity.\n"
              << "Existing output files are never replaced.\n";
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
            options.error = "unrecognized option: " + luax::Str(argument);
        } else if (!options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "only one schema file may be selected";
        }
    }
    return options;
}

[[nodiscard]] luax::Str markdownEscape(luax::StrView input) {
    luax::Str result;
    for (const char character : input) {
        if (character == '|' || character == '\\') {
            result += '\\';
        }
        result += character;
    }
    return result;
}

[[nodiscard]] luax::Str generate(const luax::core::ToolSupport::HostApiSchema& schema, Format format) {
    luax::Str result;
    if (format == Format::identity) {
        if (schema.semanticBytes.empty()) {
            result = "luax.host-api.legacy\n";
            for (const auto& entry : schema.entries)
                result += std::to_string(static_cast<unsigned>(entry.kind)) + '\t' + entry.name + '\t' +
                          entry.capability + '\t' + entry.modeOrType + '\t' + entry.signatureOrValue + '\n';
            return luax::core::ToolSupport::sha256Hex(std::as_bytes(luax::Span<char>(result.data(), result.size()))) + '\n';
        }
        return luax::core::ToolSupport::sha256Hex(schema.semanticBytes) + '\n';
    }
    if (format == Format::mock) {
        result =
            "// Generated handler scaffold. Supply behavior before registering.\n#include <luax/Host.hpp>\n#include "
            "<map>\n#include <string>\n\n"
            "inline auto makeMockHandlers() {\n    std::map<std::string, luax::HostFunction::Callback> handlers;\n";
        luax::Set<luax::Str> bindings;
        for (const auto& entry : schema.entries) {
            if (entry.kind == luax::core::ToolSupport::HostApiKind::function)
                bindings.insert(entry.name);
            bindings.insert(entry.memberBindings.begin(), entry.memberBindings.end());
        }
        for (const auto& name : bindings) {
            result +=
                "    handlers.emplace(\"" + luax::core::ToolSupport::jsonEscape(name) +
                "\", [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {\n"
                "        return std::unexpected(luax::Error(luax::ErrorCode::invalid_state, "
                "luax::ErrorPhase::execution, \"unimplemented mock: " +
                luax::core::ToolSupport::jsonEscape(name) + "\"));\n    });\n";
        }
        return result + "    return handlers;\n}\n";
    }
    if (format == Format::declarations) {
        result = "-- generated by luax-api-gen; do not edit\nluax-host-declarations " + std::to_string(schema.version) +
                 "\n";
        for (const auto& entry : schema.entries) {
            result += entry.kind == luax::core::ToolSupport::HostApiKind::function     ? "declare function "
                      : entry.kind == luax::core::ToolSupport::HostApiKind::class_type ? "declare class "
                                                                                : "declare constant ";
            result += entry.name;
            if (entry.kind == luax::core::ToolSupport::HostApiKind::function) {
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
        for (luax::usize index = 0; index < schema.entries.size(); ++index) {
            const auto& entry = schema.entries[index];
            const luax::Str kind = entry.kind == luax::core::ToolSupport::HostApiKind::function     ? "function"
                                     : entry.kind == luax::core::ToolSupport::HostApiKind::class_type ? "class"
                                                                                               : "constant";
            result += "    {\"label\":\"" + luax::core::ToolSupport::jsonEscape(entry.name) + "\",\"kind\":\"" + kind +
                      "\",\"capability\":\"" + luax::core::ToolSupport::jsonEscape(entry.capability) + "\",\"detail\":\"" +
                      luax::core::ToolSupport::jsonEscape(entry.modeOrType + " " + entry.signatureOrValue) +
                      "\",\"documentation\":\"" + luax::core::ToolSupport::jsonEscape(entry.summary) + "\"}";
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
                  (entry.kind == luax::core::ToolSupport::HostApiKind::function     ? "function"
                   : entry.kind == luax::core::ToolSupport::HostApiKind::class_type ? "class"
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
    luax::Vec<std::byte> input;
    luax::Str error;
    if (!luax::core::ToolSupport::readFile(*options.input, maxSchemaBytes, input, error)) {
        std::cerr << "luax-api-gen: " << error << '\n';
        return inputExitCode;
    }
    luax::core::ToolSupport::HostApiSchema schema;
    if (!luax::core::ToolSupport::parseHostApiSchema(input, schema, error)) {
        std::cerr << "luax-api-gen: " << error << '\n';
        return dataExitCode;
    }
    const luax::Str output = generate(schema, options.format);
    const auto bytes = std::as_bytes(luax::Span<const char>(output.data(), output.size()));
    if (!luax::core::ToolSupport::writeNewFile(*options.output, bytes, error)) {
        std::cerr << "luax-api-gen: " << error << '\n';
        return outputExitCode;
    }
    return 0;
}

} // 命名空间

int main(int argc, char** argv) {
    const luax::Span<char* const> arguments(argv, argc > 0 ? static_cast<luax::usize>(argc) : 0);
    const Options options = parse(arguments);
    const luax::StrView program =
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
