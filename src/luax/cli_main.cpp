#include <luax/Runtime.hpp>
#include <luax/DevelopmentServices.hpp>

#include <array>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t maxCliSourceBytes = std::size_t{1024} * 1024;
constexpr int runtimeFailureExitCode = 1;
constexpr int usageExitCode = 64;
constexpr int inputExitCode = 66;

struct CliOptions {
    bool help = false;
    bool version = false;
    luax::LanguageProfile profile = luax::LanguageProfile::yan_game_strict_v1;
    std::optional<std::string> inlineSource;
    std::optional<std::string> sourcePath;
    std::optional<std::string> entry;
    std::vector<luax::OwnedValue> arguments;
    std::string error;
};

[[nodiscard]] const char* errorCodeName(luax::ErrorCode code) noexcept {
    switch (code) {
    case luax::ErrorCode::invalid_argument:
        return "invalid_argument";
    case luax::ErrorCode::invalid_state:
        return "invalid_state";
    case luax::ErrorCode::wrong_thread:
        return "wrong_thread";
    case luax::ErrorCode::stale_handle:
        return "stale_handle";
    case luax::ErrorCode::symbol_not_found:
        return "symbol_not_found";
    case luax::ErrorCode::syntax_error:
        return "syntax_error";
    case luax::ErrorCode::code_generation_error:
        return "code_generation_error";
    case luax::ErrorCode::bundle_rejected:
        return "bundle_rejected";
    case luax::ErrorCode::bytecode_rejected:
        return "bytecode_rejected";
    case luax::ErrorCode::runtime_error:
        return "runtime_error";
    case luax::ErrorCode::resource_limit:
        return "resource_limit";
    case luax::ErrorCode::unsupported_value:
        return "unsupported_value";
    case luax::ErrorCode::internal_error:
        return "internal_error";
    case luax::ErrorCode::integer_overflow:
        return "integer_overflow";
    case luax::ErrorCode::precision_loss:
        return "precision_loss";
    case luax::ErrorCode::division_by_zero:
        return "division_by_zero";
    case luax::ErrorCode::ambiguous_overload:
        return "ambiguous_overload";
    }
    return "unknown";
}

[[nodiscard]] const char* errorPhaseName(luax::ErrorPhase phase) noexcept {
    switch (phase) {
    case luax::ErrorPhase::configuration:
        return "configuration";
    case luax::ErrorPhase::lifecycle:
        return "lifecycle";
    case luax::ErrorPhase::compilation:
        return "compilation";
    case luax::ErrorPhase::loading:
        return "loading";
    case luax::ErrorPhase::execution:
        return "execution";
    }
    return "unknown";
}

void printError(const luax::Error& error) {
    std::cerr << "luax: " << errorPhaseName(error.phase()) << '/' << errorCodeName(error.code()) << ": "
              << error.message();
    if (error.location()) {
        std::cerr << " (" << error.location()->source << ':' << error.location()->line << ':'
                  << error.location()->column << ')';
    }
    std::cerr << '\n';
    for (const auto& frame : error.stackFrames())
        std::cerr << "  " << frame.source << ':' << frame.line << " in " << frame.function << '\n';
    if (error.diagnosticsTruncated())
        std::cerr << "  ...\n";
}

void printUsage(std::string_view program) {
    std::cout << "Usage: " << program << " [options] (-e source | script) [string-args...]\n"
              << "Options:\n"
              << "  -h, --help          Show this help\n"
              << "  -v, --version       Show the Luax version\n"
              << "  -e <source>         Compile and execute inline source\n"
              << "  --entry <name>      Call a module-local function after initialization\n"
              << "  --profile <name>    strict (default) or compat\n"
              << "  --nil               Append a nil argument\n"
              << "  --bool <value>      Append a true or false argument\n"
              << "  --integer <value>   Append an exact signed 64-bit integer argument\n"
              << "  --number <value>    Append a double argument\n"
              << "  --string <value>    Append a string argument\n"
              << "  --                  Stop parsing options; remaining values are strings\n";
}

[[nodiscard]] bool parseNumber(std::string_view text, double& value) noexcept {
    try {
        std::istringstream input{std::string(text)};
        input.imbue(std::locale::classic());
        input >> std::noskipws >> value;
        return input && input.peek() == std::char_traits<char>::eof();
    } catch (...) {
        return false;
    }
}

[[nodiscard]] bool parseInteger(std::string_view text, std::int64_t& value) noexcept {
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto parsed = std::from_chars(begin, end, value, 10);
    return parsed.ec == std::errc() && parsed.ptr == end;
}

[[nodiscard]] CliOptions parseOptions(std::span<char* const> arguments) {
    CliOptions options;
    bool positionalOnly = false;

    auto requireValue = [&](std::size_t& index, std::string_view option) -> std::optional<std::string_view> {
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
        } else if (!positionalOnly && argument == "-e") {
            auto value = requireValue(index, argument);
            if (value) {
                if (options.inlineSource || options.sourcePath) {
                    options.error = "only one inline source or script may be selected";
                } else {
                    options.inlineSource = std::string(*value);
                }
            }
        } else if (!positionalOnly && argument == "--entry") {
            auto value = requireValue(index, argument);
            if (value) {
                options.entry = std::string(*value);
            }
        } else if (!positionalOnly && argument == "--nil") {
            options.arguments.push_back(luax::OwnedValue::nil());
        } else if (!positionalOnly && argument == "--profile") {
            auto value = requireValue(index, argument);
            if (value) {
                if (*value == "strict")
                    options.profile = luax::LanguageProfile::yan_game_strict_v1;
                else if (*value == "compat")
                    options.profile = luax::LanguageProfile::lua51_compat_v1;
                else
                    options.error = "--profile accepts only strict or compat";
            }
        } else if (!positionalOnly && argument == "--bool") {
            auto value = requireValue(index, argument);
            if (value && *value == "true") {
                options.arguments.push_back(luax::OwnedValue::boolean(true));
            } else if (value && *value == "false") {
                options.arguments.push_back(luax::OwnedValue::boolean(false));
            } else if (value) {
                options.error = "--bool accepts only true or false";
            }
        } else if (!positionalOnly && argument == "--number") {
            auto value = requireValue(index, argument);
            if (value) {
                double number = 0.0;
                if (!parseNumber(*value, number)) {
                    options.error = "--number requires a complete floating-point value";
                } else {
                    options.arguments.push_back(luax::OwnedValue::number(number));
                }
            }
        } else if (!positionalOnly && argument == "--integer") {
            auto value = requireValue(index, argument);
            if (value) {
                std::int64_t integer = 0;
                if (!parseInteger(*value, integer)) {
                    options.error = "--integer requires a complete signed 64-bit integer";
                } else {
                    options.arguments.push_back(luax::OwnedValue::integer(integer));
                }
            }
        } else if (!positionalOnly && argument == "--string") {
            auto value = requireValue(index, argument);
            if (value) {
                options.arguments.push_back(luax::OwnedValue::string(std::string(*value)));
            }
        } else if (!positionalOnly && argument.starts_with('-') && argument != "-") {
            options.error = "unrecognized option: " + std::string(argument);
        } else if (!options.inlineSource && !options.sourcePath) {
            options.sourcePath = std::string(argument);
        } else {
            options.arguments.push_back(luax::OwnedValue::string(std::string(argument)));
        }
    }
    return options;
}

[[nodiscard]] std::optional<std::string> readBounded(std::istream& input, std::string& error) {
    std::string source;
    std::array<char, 4096> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            const std::size_t bytes = static_cast<std::size_t>(count);
            if (bytes > maxCliSourceBytes - source.size()) {
                error = "source exceeds the 1 MiB CLI input limit";
                return std::nullopt;
            }
            source.append(buffer.data(), bytes);
        }
    }
    if (input.bad()) {
        error = "source read failed";
        return std::nullopt;
    }
    return source;
}

[[nodiscard]] std::optional<std::string> loadSource(const CliOptions& options, std::string& chunkName,
                                                    std::string& error) {
    if (options.inlineSource) {
        chunkName = "=(command-line)";
        return options.inlineSource;
    }
    if (!options.sourcePath) {
        error = "a script path or -e source is required";
        return std::nullopt;
    }
    if (*options.sourcePath == "-") {
        chunkName = "=(stdin)";
        return readBounded(std::cin, error);
    }

    std::ifstream input(*options.sourcePath, std::ios::binary);
    if (!input) {
        error = "cannot open script: " + *options.sourcePath;
        return std::nullopt;
    }
    chunkName = *options.sourcePath;
    return readBounded(input, error);
}

[[nodiscard]] std::vector<luax::ValueView> makeViews(const std::vector<luax::OwnedValue>& values) {
    std::vector<luax::ValueView> views;
    views.reserve(values.size());
    for (const luax::OwnedValue& value : values) {
        views.emplace_back(value);
    }
    return views;
}

void printValues(const luax::CallResult& result) {
    for (const luax::OwnedValue& value : result.values) {
        const luax::ValueView view(value);
        switch (view.kind()) {
        case luax::ValueKind::nil:
            std::cout << "nil\n";
            break;
        case luax::ValueKind::boolean:
            std::cout << (*view.booleanIf() ? "true" : "false") << '\n';
            break;
        case luax::ValueKind::number:
            std::cout << std::setprecision(std::numeric_limits<double>::max_digits10) << *view.numberIf() << '\n';
            break;
        case luax::ValueKind::string:
            std::cout << *view.stringIf() << '\n';
            break;
        case luax::ValueKind::integer:
            std::cout << *view.integerIf() << '\n';
            break;
        case luax::ValueKind::tagged_scalar: {
            const luax::TaggedScalar& scalar = *view.taggedScalarIf();
            std::cout << "tagged_scalar<" << scalar.type.id << '@' << scalar.type.version << ">:0x" << std::hex
                      << std::setw(16) << std::setfill('0') << scalar.bits << std::dec << std::setfill(' ') << '\n';
            break;
        }
        case luax::ValueKind::buffer:
            std::cout << "buffer[" << view.bufferIf()->size() << "]\n";
            break;
        case luax::ValueKind::object_handle: {
            const luax::ObjectHandle& handle = *view.objectHandleIf();
            std::cout << "object_handle<" << handle.type.id << '@' << handle.type.version << ">[" << handle.slot << ':'
                      << handle.generation << "]\n";
            break;
        }
        }
    }
}

int run(const CliOptions& options) {
    std::string chunkName;
    std::string inputError;
    auto source = loadSource(options, chunkName, inputError);
    if (!source) {
        std::cerr << "luax: " << inputError << '\n';
        return inputExitCode;
    }

    luax::RuntimeConfig runtimeConfig;
    runtimeConfig.languageProfile = options.profile;
    auto runtime = luax::Runtime::create(runtimeConfig);
    if (!runtime) {
        printError(runtime.error());
        return runtimeFailureExitCode;
    }
    auto isolate = (*runtime)->createIsolate();
    if (!isolate) {
        printError(isolate.error());
        return runtimeFailureExitCode;
    }
    auto module = isolate->compile(*source, chunkName);
    if (!module) {
        printError(module.error());
        return runtimeFailureExitCode;
    }

    if (options.profile == luax::LanguageProfile::yan_game_strict_v1) {
        auto configured = isolate->configureStandardServices(*module, luax::makeDevelopmentStandardServices());
        if (!configured) {
            printError(configured.error());
            return runtimeFailureExitCode;
        }
    }
    const std::vector<luax::ValueView> arguments = makeViews(options.arguments);
    if (!options.entry) {
        auto result = isolate->call(*module, arguments);
        if (!result) {
            printError(result.error());
            return runtimeFailureExitCode;
        }
        printValues(*result);
    } else {
        auto initialized = isolate->call(*module);
        if (!initialized) {
            printError(initialized.error());
            return runtimeFailureExitCode;
        }
        auto entry = isolate->findFunction(*module, *options.entry);
        if (!entry) {
            printError(entry.error());
            return runtimeFailureExitCode;
        }
        auto result = isolate->call(*entry, arguments);
        if (!result) {
            printError(result.error());
            return runtimeFailureExitCode;
        }
        printValues(*result);
    }

    if (auto closed = isolate->close(); !closed) {
        printError(closed.error());
        return runtimeFailureExitCode;
    }
    if (auto stopped = (*runtime)->shutdown(); !stopped) {
        printError(stopped.error());
        return runtimeFailureExitCode;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> arguments(argv, argc > 0 ? static_cast<std::size_t>(argc) : 0);
    const CliOptions options = parseOptions(arguments);
    const std::string_view program = arguments.empty() || arguments.front() == nullptr ? "luax" : arguments.front();

    if (!options.error.empty()) {
        std::cerr << "luax: " << options.error << '\n';
        printUsage(program);
        return usageExitCode;
    }
    if (options.help) {
        printUsage(program);
        return 0;
    }
    if (options.version) {
        std::cout << "Luax 0.1.0 (M2 preview)\n";
        return 0;
    }
    return run(options);
}
