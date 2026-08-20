#include "tools/tool_support.hpp"

#include <luax/Runtime.hpp>

#include <cctype>
#include <filesystem>
#include <iostream>
#include <optional>
#include <regex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t maxInputBytes = 1024 * 1024;
constexpr int usageExitCode = 64;
constexpr int inputExitCode = 66;
constexpr int internalExitCode = 70;

struct Options {
    bool help = false;
    bool version = false;
    std::optional<std::filesystem::path> api;
    std::optional<std::filesystem::path> input;
    std::set<std::string, std::less<>> capabilities;
    std::string error;
};

struct Diagnostic {
    std::size_t line = 1;
    std::size_t column = 1;
    std::string code;
    std::string message;
};

void usage(std::string_view program) {
    std::cout << "Usage: " << program << " --api SCHEMA [--capability NAME ...] SOURCE\n"
              << "Strictly lint implicit globals, forbidden/nondeterministic APIs, unhandled async calls,\n"
              << "ID arithmetic, and declaration-driven capability authorization.\n";
}

[[nodiscard]] bool identifier(std::string_view value) {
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
            options.error = "unrecognized option: " + std::string(argument);
        } else if (!options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "only one source file may be selected";
        }
    }
    return options;
}

[[nodiscard]] std::string sanitize(std::string_view source) {
    enum class State {
        normal,
        quoted,
        lineComment,
        longString,
        longComment,
    };
    State state = State::normal;
    char quote = '\0';
    bool escaped = false;
    std::string result(source.size(), ' ');
    for (std::size_t index = 0; index < source.size(); ++index) {
        const char character = source[index];
        const char next = index + 1 < source.size() ? source[index + 1] : '\0';
        if (character == '\n') {
            result[index] = '\n';
            if (state == State::lineComment) {
                state = State::normal;
            }
            continue;
        }
        if (state == State::normal) {
            if (character == '-' && next == '-') {
                state = index + 3 < source.size() && source[index + 2] == '[' && source[index + 3] == '['
                            ? State::longComment
                            : State::lineComment;
            } else if (character == '[' && next == '[') {
                state = State::longString;
            } else if (character == '\'' || character == '"') {
                state = State::quoted;
                quote = character;
                escaped = false;
            } else {
                result[index] = character;
            }
        } else if (state == State::quoted) {
            if (!escaped && character == quote) {
                state = State::normal;
            }
            escaped = !escaped && character == '\\';
            if (character != '\\') {
                escaped = false;
            }
        } else if ((state == State::longString || state == State::longComment) && character == ']' && next == ']') {
            ++index;
            state = State::normal;
        }
    }
    return result;
}

void addRegexDiagnostics(std::string_view line, std::size_t lineNumber, const std::regex& pattern,
                         std::string_view code, std::string_view message, std::vector<Diagnostic>& output) {
    const std::string owned(line);
    for (std::sregex_iterator match(owned.begin(), owned.end(), pattern), end; match != end; ++match) {
        output.push_back(Diagnostic{lineNumber, static_cast<std::size_t>(match->position()) + 1,
                                    std::string(code), std::string(message)});
    }
}

[[nodiscard]] std::vector<Diagnostic> lint(std::string_view source,
                                           const Lua::ToolSupport::HostApiSchema& schema,
                                           const std::set<std::string, std::less<>>& capabilities) {
    static const std::regex implicitAssignment(R"((^|;)\s*([A-Za-z_][A-Za-z0-9_]*)\s*=(?!=))");
    static const std::regex globalFunction(R"(^\s*function\s+[A-Za-z_][A-Za-z0-9_]*\s*\()");
    static const std::regex forbiddenApi(R"(\b(io|os|package|debug)\s*[\.:])");
    static const std::regex nondeterministicApi(
        R"(\b(math\s*\.\s*random(seed)?|os\s*\.\s*(time|clock|date)|host\s*\.\s*(wallClock|random))\s*\()");
    static const std::regex idArithmeticLeft(R"(\b[A-Za-z_][A-Za-z0-9_]*(Id|_id)\b\s*[+\-*/%])");
    static const std::regex idArithmeticRight(R"([+\-*/%]\s*\b[A-Za-z_][A-Za-z0-9_]*(Id|_id)\b)");

    const std::string clean = sanitize(source);
    std::vector<Diagnostic> diagnostics;
    std::size_t position = 0;
    std::size_t lineNumber = 1;
    while (position <= clean.size()) {
        const std::size_t newline = clean.find('\n', position);
        const std::string_view line = std::string_view(clean).substr(
            position, newline == std::string_view::npos ? newline : newline - position);
        const std::string owned(line);
        if (std::regex_search(owned, implicitAssignment) && owned.find("local") == std::string::npos) {
            addRegexDiagnostics(line, lineNumber, implicitAssignment, "LX1001", "implicit global assignment",
                                diagnostics);
        }
        addRegexDiagnostics(line, lineNumber, globalFunction, "LX1001", "implicit global function declaration",
                            diagnostics);
        addRegexDiagnostics(line, lineNumber, forbiddenApi, "LX1002", "forbidden standard-library API",
                            diagnostics);
        addRegexDiagnostics(line, lineNumber, nondeterministicApi, "LX1003", "nondeterministic source",
                            diagnostics);
        addRegexDiagnostics(line, lineNumber, idArithmeticLeft, "LX1005", "opaque ID used in arithmetic",
                            diagnostics);
        addRegexDiagnostics(line, lineNumber, idArithmeticRight, "LX1005", "opaque ID used in arithmetic",
                            diagnostics);

        for (const auto& entry : schema.entries) {
            if (entry.kind != Lua::ToolSupport::HostApiKind::function) {
                continue;
            }
            std::size_t occurrence = line.find(entry.name);
            while (occurrence != std::string_view::npos) {
                std::size_t after = occurrence + entry.name.size();
                while (after < line.size() && std::isspace(static_cast<unsigned char>(line[after])) != 0) {
                    ++after;
                }
                if (after < line.size() && line[after] == '(') {
                    if (entry.capability != "none" && !capabilities.contains(entry.capability)) {
                        diagnostics.push_back(Diagnostic{lineNumber, occurrence + 1, "LX1006",
                                                         "Host API requires capability '" + entry.capability + "'"});
                    }
                    if (entry.modeOrType == "async") {
                        const std::string_view prefix = line.substr(0, occurrence);
                        if (prefix.find('=') == std::string_view::npos &&
                            prefix.find("return") == std::string_view::npos) {
                            diagnostics.push_back(Diagnostic{lineNumber, occurrence + 1, "LX1004",
                                                             "async Host result is not explicitly handled"});
                        }
                    }
                }
                occurrence = line.find(entry.name, occurrence + entry.name.size());
            }
        }
        if (newline == std::string_view::npos) {
            break;
        }
        position = newline + 1;
        ++lineNumber;
    }
    return diagnostics;
}

[[nodiscard]] std::optional<Diagnostic> syntaxDiagnostic(std::string_view source) {
    luax::RuntimeConfig config;
    config.languageProfile = luax::LanguageProfile::yan_game_strict_v1;
    auto runtime = luax::Runtime::create(config);
    if (!runtime) {
        return Diagnostic{1, 1, "LX1099", "cannot create development Runtime: " + runtime.error().message()};
    }
    auto isolate = (*runtime)->createIsolate();
    if (!isolate) {
        (void)(*runtime)->shutdown();
        return Diagnostic{1, 1, "LX1099", "cannot create lint Isolate: " + isolate.error().message()};
    }
    auto module = isolate->compile(source, "=(luax-lint)");
    if (!module) {
        Diagnostic diagnostic{1, 1, "LX1000", module.error().message()};
        if (module.error().location()) {
            diagnostic.line = module.error().location()->line;
            diagnostic.column = module.error().location()->column;
        }
        (void)isolate->close();
        (void)(*runtime)->shutdown();
        return diagnostic;
    }
    if (auto closed = isolate->close(); !closed) {
        (void)(*runtime)->shutdown();
        return Diagnostic{1, 1, "LX1099", "cannot close lint Isolate: " + closed.error().message()};
    }
    if (auto stopped = (*runtime)->shutdown(); !stopped) {
        return Diagnostic{1, 1, "LX1099", "cannot stop lint Runtime: " + stopped.error().message()};
    }
    return std::nullopt;
}

[[nodiscard]] int run(const Options& options) {
    if (!options.api || !options.input) {
        std::cerr << "luax-lint: --api schema and one source file are required\n";
        return usageExitCode;
    }
    std::vector<std::byte> schemaBytes;
    std::vector<std::byte> sourceBytes;
    std::string error;
    if (!Lua::ToolSupport::readFile(*options.api, maxInputBytes, schemaBytes, error) ||
        !Lua::ToolSupport::readFile(*options.input, maxInputBytes, sourceBytes, error)) {
        std::cerr << "luax-lint: " << error << '\n';
        return inputExitCode;
    }
    Lua::ToolSupport::HostApiSchema schema;
    if (!Lua::ToolSupport::parseHostApiSchema(schemaBytes, schema, error)) {
        std::cerr << "luax-lint: " << error << '\n';
        return inputExitCode;
    }
    const std::string_view source(reinterpret_cast<const char*>(sourceBytes.data()), sourceBytes.size());
    std::vector<Diagnostic> diagnostics = lint(source, schema, options.capabilities);
    if (auto syntax = syntaxDiagnostic(source)) {
        diagnostics.insert(diagnostics.begin(), std::move(*syntax));
    }
    for (const auto& diagnostic : diagnostics) {
        std::cerr << options.input->generic_string() << ':' << diagnostic.line << ':' << diagnostic.column
                  << ": error " << diagnostic.code << ": " << diagnostic.message << '\n';
    }
    if (!diagnostics.empty()) {
        return diagnostics.front().code == "LX1099" ? internalExitCode : 1;
    }
    std::cout << options.input->generic_string() << ": strict lint passed\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> arguments(argv, argc > 0 ? static_cast<std::size_t>(argc) : 0);
    const Options options = parse(arguments);
    const std::string_view program = arguments.empty() || arguments.front() == nullptr ? "luax-lint" : arguments.front();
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
        std::cout << "luax-lint 0.1.0 (strict-rules 1)\n";
        return 0;
    }
    return run(options);
}
