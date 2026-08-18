#include <luax/Runtime.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax façade contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

constexpr std::array<std::string_view, 19> yanGameStrongIdNames{
    "YanGameServer.SessionId",
    "YanGameServer.ConnectionId",
    "YanGameServer.ConnectionGeneration",
    "YanGameServer.SessionGeneration",
    "YanGameServer.MessageSequence",
    "YanGameServer.ActorId",
    "YanGameServer.CellId",
    "YanGameServer.RequestId",
    "YanGameServer.MessageId",
    "YanGameServer.RouteEpoch",
    "YanGameServer.TraceId",
    "YanGameServer.PlayerId",
    "YanGameServer.ServiceId",
    "YanGameServer.MethodId",
    "YanGameServer.NodeId",
    "YanGameServer.SchemaId",
    "YanGameServer.SchemaVersion",
    "YanGameServer.TimerId",
    "YanGameServer.RuntimeMessageSequence",
};

constexpr std::array<std::uint8_t, 19> yanGameStrongIdWidths{
    64, 64, 64, 64, 64, 64, 64, 64, 32, 64, 64, 64, 32, 32, 64, 32, 16, 64, 64,
};

constexpr luax::TypeTag yanGameStrongIdTag(std::size_t index) {
    return {static_cast<std::uint32_t>(0x59470001U + index), 1};
}

luax::RuntimeConfig taggedRuntimeConfig() {
    luax::RuntimeConfig config;
    config.taggedScalarTypes.reserve(yanGameStrongIdNames.size());
    for (std::size_t index = 0; index < yanGameStrongIdNames.size(); ++index) {
        config.taggedScalarTypes.push_back(
            {yanGameStrongIdTag(index), std::string(yanGameStrongIdNames[index]), yanGameStrongIdWidths[index]});
    }
    return config;
}

} // namespace

int main() {
    static_assert(!std::is_copy_constructible_v<luax::Runtime>);
    static_assert(!std::is_move_constructible_v<luax::Runtime>);
    static_assert(std::is_copy_constructible_v<luax::Isolate>);
    static_assert(std::is_copy_constructible_v<luax::ModuleHandle>);
    static_assert(std::is_copy_constructible_v<luax::FunctionHandle>);
    static_assert(!std::is_constructible_v<luax::ModuleHandle, std::uint64_t, std::uint32_t, std::uint32_t,
                                           std::uint32_t, std::uint32_t>);
    static_assert(!std::is_constructible_v<luax::FunctionHandle, std::uint64_t, std::uint32_t, std::uint32_t,
                                           std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>);
    static_assert(luax::languageProfileId(luax::LanguageProfile::lua51_compat_v1) == 0x0001'0001U);
    static_assert(luax::languageProfileId(luax::LanguageProfile::yan_game_strict_v1) == 0x0002'0001U);
    static_assert(luax::languageProfileName(luax::LanguageProfile::lua51_compat_v1) == "Lua51CompatV1");
    static_assert(luax::languageProfileName(luax::LanguageProfile::yan_game_strict_v1) == "YanGameStrictV1");

    require(luax::RuntimeConfig{}.languageProfile == luax::LanguageProfile::yan_game_strict_v1,
            "runtime config defaults to the YanGame strict language profile");

    luax::RuntimeConfig invalidConfig;
    invalidConfig.maxIsolates = 0;
    auto invalidRuntime = luax::Runtime::create(invalidConfig);
    require(!invalidRuntime && invalidRuntime.error().code() == luax::ErrorCode::invalid_argument,
            "zero capacity must be rejected deterministically");

    luax::RuntimeConfig invalidLanguageConfig;
    invalidLanguageConfig.languageProfile = static_cast<luax::LanguageProfile>(999);
    auto invalidLanguageRuntime = luax::Runtime::create(invalidLanguageConfig);
    require(!invalidLanguageRuntime && invalidLanguageRuntime.error().code() == luax::ErrorCode::invalid_argument,
            "unknown language profile must be rejected deterministically");

    auto invalidTagConfig = taggedRuntimeConfig();
    invalidTagConfig.taggedScalarTypes.front().type.id = 0;
    auto invalidTagRuntime = luax::Runtime::create(std::move(invalidTagConfig));
    require(!invalidTagRuntime && invalidTagRuntime.error().code() == luax::ErrorCode::invalid_argument,
            "zero TaggedScalar type tags are rejected");

    auto duplicateTagConfig = taggedRuntimeConfig();
    duplicateTagConfig.taggedScalarTypes[1].type = duplicateTagConfig.taggedScalarTypes[0].type;
    auto duplicateTagRuntime = luax::Runtime::create(std::move(duplicateTagConfig));
    require(!duplicateTagRuntime && duplicateTagRuntime.error().code() == luax::ErrorCode::invalid_argument,
            "duplicate TaggedScalar type tags are rejected");

    auto duplicateNameConfig = taggedRuntimeConfig();
    duplicateNameConfig.taggedScalarTypes[1].name = duplicateNameConfig.taggedScalarTypes[0].name;
    auto duplicateNameRuntime = luax::Runtime::create(std::move(duplicateNameConfig));
    require(!duplicateNameRuntime && duplicateNameRuntime.error().code() == luax::ErrorCode::invalid_argument,
            "duplicate TaggedScalar type names are rejected");

    auto invalidWidthConfig = taggedRuntimeConfig();
    invalidWidthConfig.taggedScalarTypes.front().bitWidth = 0;
    auto invalidWidthRuntime = luax::Runtime::create(std::move(invalidWidthConfig));
    require(!invalidWidthRuntime && invalidWidthRuntime.error().code() == luax::ErrorCode::invalid_argument,
            "invalid TaggedScalar bit widths are rejected");

    auto boundedTagConfig = taggedRuntimeConfig();
    boundedTagConfig.maxTaggedScalarTypes = yanGameStrongIdNames.size() - 1;
    auto boundedTagRuntime = luax::Runtime::create(std::move(boundedTagConfig));
    require(!boundedTagRuntime && boundedTagRuntime.error().code() == luax::ErrorCode::resource_limit,
            "TaggedScalar registry entry bounds are enforced");

    luax::RuntimeConfig compatibilityConfig;
    compatibilityConfig.languageProfile = luax::LanguageProfile::lua51_compat_v1;
    auto compatibilityRuntime = luax::Runtime::create(compatibilityConfig);
    require(compatibilityRuntime.has_value(), "Lua51CompatV1 runtime creation");
    auto compatibilityIsolate = (*compatibilityRuntime)->createIsolate();
    require(compatibilityIsolate.has_value(), "Lua51CompatV1 isolate creation");
    auto compatibilityModule =
        compatibilityIsolate->compile("return 9007199254740993, 40 + 2", "=(lua51-compat-profile)");
    require(compatibilityModule.has_value(), "Lua51CompatV1 source compilation");
    auto compatibilityResult = compatibilityIsolate->call(*compatibilityModule);
    require(compatibilityResult.has_value() && compatibilityResult->values.size() == 2 &&
                compatibilityResult->values[0].numberIf() != nullptr &&
                *compatibilityResult->values[0].numberIf() == static_cast<double>(9007199254740993LL) &&
                compatibilityResult->values[1].numberIf() != nullptr &&
                *compatibilityResult->values[1].numberIf() == 42.0,
            "Lua51CompatV1 retains number literals and legacy arithmetic");
    auto compatibilityFloorDivision = compatibilityIsolate->compile("return 7 // 3", "=(lua51-no-floor-div)");
    require(!compatibilityFloorDivision && compatibilityFloorDivision.error().code() == luax::ErrorCode::syntax_error,
            "Lua51CompatV1 rejects the YanGameStrictV1 floor-division extension");
    require(compatibilityIsolate->close().has_value() && (*compatibilityRuntime)->shutdown().has_value(),
            "Lua51CompatV1 runtime shutdown");

    luax::RuntimeConfig boundedConfig;
    boundedConfig.maxFunctionsPerModule = 1;
    boundedConfig.maxExportNameBytes = 4;
    boundedConfig.maxArguments = 1;
    boundedConfig.maxArgumentStringBytes = 3;
    auto boundedRuntime = luax::Runtime::create(boundedConfig);
    require(boundedRuntime.has_value(), "bounded runtime creation");
    auto boundedIsolate = (*boundedRuntime)->createIsolate();
    require(boundedIsolate.has_value(), "bounded isolate creation");
    auto boundedModule = boundedIsolate->compile(
        "function a(value) return value end; function b() return true end; return true", "=(bounded)");
    require(boundedModule.has_value() && boundedIsolate->call(*boundedModule).has_value(),
            "bounded module initialization");
    auto boundedFunction = boundedIsolate->findFunction(*boundedModule, "a");
    require(boundedFunction.has_value(), "first bounded function handle fits");
    auto overlongExport = boundedIsolate->findFunction(*boundedModule, "longer");
    require(!overlongExport && overlongExport.error().code() == luax::ErrorCode::invalid_argument,
            "export name byte limit is enforced");
    auto excessFunction = boundedIsolate->findFunction(*boundedModule, "b");
    require(!excessFunction && excessFunction.error().code() == luax::ErrorCode::resource_limit,
            "function handle capacity is enforced");
    std::array tooManyValues{luax::OwnedValue::number(1), luax::OwnedValue::number(2)};
    std::array tooManyArguments{tooManyValues[0].view(), tooManyValues[1].view()};
    auto tooMany = boundedIsolate->call(*boundedFunction, tooManyArguments);
    require(!tooMany && tooMany.error().code() == luax::ErrorCode::resource_limit, "argument count limit is enforced");
    const auto oversizedStringValue = luax::OwnedValue::string("four");
    const std::array oversizedStringArgument{oversizedStringValue.view()};
    auto oversizedString = boundedIsolate->call(*boundedFunction, oversizedStringArgument);
    require(!oversizedString && oversizedString.error().code() == luax::ErrorCode::resource_limit,
            "argument string byte limit is enforced");
    require(boundedIsolate->close().has_value() && (*boundedRuntime)->shutdown().has_value(),
            "bounded runtime shutdown");

    auto runtime = luax::Runtime::create(taggedRuntimeConfig());
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");

    auto module = isolate->compile(R"(
        function add(left, right)
            return left + right, 'called'
        end
        function echo(first, second, third, fourth)
            return first, second, third, fourth
        end
        function tagged_roundtrip(value)
            local values = {}
            values[value] = value
            return values[value], value == value
        end
        function tagged_compare(left, right)
            return left == right, left ~= right
        end
        function tagged_order(left, right) return left < right end
        function tagged_arithmetic(value) return value + 1 end
        function tagged_unary(value) return -value end
        function tagged_length(value) return #value end
        function tagged_concat(value) return value .. '' end
        function exact_literals()
            return 9007199254740993, 9223372036854775807, -9223372036854775808
        end
        function integer_arithmetic()
            return 40 + 2, 7 - 10, 6 * 7, 7 / 2, 7 // 3, -7 // 3, 7 // -3, -7 % 3, 7 % -3
        end
        function integer_arithmetic_boundaries()
            return 9223372036854775807 + 0, -9223372036854775808 - 0,
                   -9223372036854775808 * 1, 9223372036854775807 * 1,
                   -9223372036854775808 % -1
        end
        function exact_mixed_arithmetic()
            return 9007199254740992 + 0.0
        end
        function exact_mixed_comparisons()
            local nan = 0.0 / 0.0
            return 9007199254740993 == 9007199254740992.0,
                   9007199254740993 > 9007199254740992.0,
                   9007199254740992 == 9007199254740992.0,
                   9223372036854775807 < 9223372036854775808.0,
                   -9223372036854775808 == -9223372036854775808.0,
                   nan == nan, nan < 0, nan <= 0
        end
        function integer_loop_boundaries()
            local high, high_count = 0, 0
            for i = 9223372036854775806, 9223372036854775807 do
                high, high_count = i, high_count + 1
            end
            local low, low_count = 0, 0
            for i = -9223372036854775807, -9223372036854775808, -1 do
                low, low_count = i, low_count + 1
            end
            return high, high_count, low, low_count
        end
        function exact_mixed_loop()
            local last = 0.0
            for i = 9007199254740992, 9007199254740992.0, 2.0 do last = i end
            return last
        end
        function exact_table_keys()
            local values = {}
            values[9007199254740993] = 'exact-integer'
            values[9007199254740992.0] = 'shared-numeric-key'
            values[9007199254740992] = 'integer-overwrites-number'
            return values[9007199254740993], values[9007199254740992.0], values[9007199254740992]
        end
        function overflow_add() return 9223372036854775807 + 1 end
        function underflow_add() return -9223372036854775808 + -1 end
        function overflow_sub() return -9223372036854775808 - 1 end
        function overflow_sub_max() return 9223372036854775807 - -1 end
        function overflow_mul() return 3037000500 * 3037000500 end
        function overflow_mul_min() return -9223372036854775808 * -1 end
        function overflow_negate() return -(-9223372036854775808) end
        function overflow_floor_divide() return -9223372036854775808 // -1 end
        function zero_floor_divide() return 1 // 0 end
        function zero_integer_modulo() return 1 % 0 end
        function lossy_mixed_arithmetic() return 9007199254740993 + 0.0 end
        function lossy_mixed_loop()
            for i = 9007199254740993, 9007199254740994.0, 1.0 do return i end
        end
        function strict_string_arithmetic() return '2' + 3 end
        return true, 40.0 + 2.0, 'luax'
    )",
                                   "=(facade-contract)");
    require(module.has_value() && module->valid(), "compile-and-load returns a valid module handle");

    auto beforeInitialization = isolate->findFunction(*module, "add");
    require(!beforeInitialization && beforeInitialization.error().code() == luax::ErrorCode::symbol_not_found,
            "exports do not exist until the module initializer runs");

    auto result = isolate->call(*module);
    require(result.has_value(), "module call succeeds");
    require(result->values.size() == 3, "module returns three detached values");
    require(result->values[0].booleanIf() != nullptr && *result->values[0].booleanIf(), "boolean result is preserved");
    require(result->values[1].numberIf() != nullptr && std::abs(*result->values[1].numberIf() - 42.0) < 0.000001,
            "number result is preserved");
    require(result->values[2].stringIf() != nullptr && *result->values[2].stringIf() == "luax",
            "string result is detached from the VM");

    auto add = isolate->findFunction(*module, "add");
    require(add.has_value() && add->valid(), "module function lookup returns a typed handle");
    auto addAgain = isolate->findFunction(*module, "add");
    require(addAgain.has_value(), "repeated function lookup reuses a live handle slot");

    std::array addValues{luax::OwnedValue::number(20), luax::OwnedValue::number(22)};
    std::array addArguments{addValues[0].view(), addValues[1].view()};
    auto added = isolate->call(*add, addArguments);
    require(added.has_value() && added->values.size() == 2 && added->values[0].numberIf() != nullptr &&
                std::abs(*added->values[0].numberIf() - 42.0) < 0.000001 && added->values[1].stringIf() != nullptr &&
                *added->values[1].stringIf() == "called",
            "typed numeric arguments reach a looked-up function");

    auto echo = isolate->findFunction(*module, "echo");
    require(echo.has_value(), "second module function lookup succeeds");
    std::array echoValues{luax::OwnedValue::nil(), luax::OwnedValue::boolean(true), luax::OwnedValue::number(7.5),
                          luax::OwnedValue::string("owned")};
    std::array echoArguments{echoValues[0].view(), echoValues[1].view(), echoValues[2].view(), echoValues[3].view()};
    auto echoed = isolate->call(*echo, echoArguments);
    require(echoed.has_value() && echoed->values.size() == 4 && echoed->values[0].isNil() &&
                echoed->values[1].booleanIf() != nullptr && *echoed->values[1].booleanIf() &&
                echoed->values[2].numberIf() != nullptr && std::abs(*echoed->values[2].numberIf() - 7.5) < 0.000001 &&
                echoed->values[3].stringIf() != nullptr && *echoed->values[3].stringIf() == "owned",
            "nil, boolean, number, and string arguments round-trip without a stack API");

    constexpr std::int64_t aboveTwoTo53 = 9'007'199'254'740'993LL;
    std::array integerValues{luax::OwnedValue::integer(std::numeric_limits<std::int64_t>::min()),
                             luax::OwnedValue::integer(std::numeric_limits<std::int64_t>::max()),
                             luax::OwnedValue::integer(aboveTwoTo53), luax::OwnedValue::integer(-aboveTwoTo53)};
    std::array integerArguments{integerValues[0].view(), integerValues[1].view(), integerValues[2].view(),
                                integerValues[3].view()};
    auto echoedIntegers = isolate->call(*echo, integerArguments);
    require(echoedIntegers.has_value() && echoedIntegers->values.size() == integerValues.size(),
            "integer echo returns every value");
    for (std::size_t index = 0; index < integerValues.size(); ++index) {
        require(echoedIntegers->values[index].kind() == luax::ValueKind::integer &&
                    echoedIntegers->values[index].integerIf() != nullptr &&
                    *echoedIntegers->values[index].integerIf() == *integerValues[index].integerIf(),
                "signed 64-bit integer arguments round-trip bit-exact through the VM");
    }

    auto taggedRoundtrip = isolate->findFunction(*module, "tagged_roundtrip");
    auto taggedCompare = isolate->findFunction(*module, "tagged_compare");
    require(taggedRoundtrip.has_value() && taggedCompare.has_value(), "TaggedScalar contract functions resolve");
    constexpr std::array<std::uint64_t, 8> taggedBoundaryBits{
        0,
        1,
        9'007'199'254'740'991ULL,
        9'007'199'254'740'993ULL,
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()),
        std::uint64_t{1} << 63U,
        std::numeric_limits<std::uint64_t>::max() - 1,
        std::numeric_limits<std::uint64_t>::max(),
    };
    for (std::size_t index = 0; index < yanGameStrongIdNames.size(); ++index) {
        const std::uint8_t width = yanGameStrongIdWidths[index];
        const std::uint64_t widthMask =
            width == 64 ? std::numeric_limits<std::uint64_t>::max() : (std::uint64_t{1} << width) - 1;
        const std::uint64_t bits = taggedBoundaryBits[index % taggedBoundaryBits.size()] & widthMask;
        const auto value = luax::OwnedValue::taggedScalar(yanGameStrongIdTag(index), bits);
        const std::array argument{value.view()};
        auto roundtrip = isolate->call(*taggedRoundtrip, argument);
        const std::string context(yanGameStrongIdNames[index]);
        require(roundtrip.has_value(),
                context + " TaggedScalar call succeeds" +
                    (roundtrip.has_value() ? std::string{} : std::string(": ") + roundtrip.error().message()));
        require(roundtrip->values.size() == 2, context + " TaggedScalar call returns every result");
        require(roundtrip->values[0].taggedScalarIf() != nullptr &&
                    *roundtrip->values[0].taggedScalarIf() == *value.taggedScalarIf(),
                context + " preserves its type tag and uint64 bits through Host, table key, and detachment");
        require(roundtrip->values[1].booleanIf() != nullptr && *roundtrip->values[1].booleanIf(),
                context + " supports same-type equality");
    }

    const auto playerMaximum =
        luax::OwnedValue::taggedScalar(yanGameStrongIdTag(11), std::numeric_limits<std::uint64_t>::max());
    const auto samePlayerMaximum =
        luax::OwnedValue::taggedScalar(yanGameStrongIdTag(11), std::numeric_limits<std::uint64_t>::max());
    const auto otherPlayer =
        luax::OwnedValue::taggedScalar(yanGameStrongIdTag(11), std::numeric_limits<std::uint64_t>::max() - 1);
    const std::array equalArguments{playerMaximum.view(), samePlayerMaximum.view()};
    const std::array unequalArguments{playerMaximum.view(), otherPlayer.view()};
    auto taggedEqual = isolate->call(*taggedCompare, equalArguments);
    auto taggedUnequal = isolate->call(*taggedCompare, unequalArguments);
    require(taggedEqual.has_value() && *taggedEqual->values[0].booleanIf() && !*taggedEqual->values[1].booleanIf() &&
                taggedUnequal.has_value() && !*taggedUnequal->values[0].booleanIf() &&
                *taggedUnequal->values[1].booleanIf(),
            "same-type TaggedScalar equality and inequality compare all uint64 bits");

    const auto actorMaximum =
        luax::OwnedValue::taggedScalar(yanGameStrongIdTag(5), std::numeric_limits<std::uint64_t>::max());
    const std::array crossTypeArguments{playerMaximum.view(), actorMaximum.view()};
    auto crossTypeComparison = isolate->call(*taggedCompare, crossTypeArguments);
    require(!crossTypeComparison && crossTypeComparison.error().code() == luax::ErrorCode::runtime_error,
            "different TaggedScalar types cannot be compared");

    const auto unregistered = luax::OwnedValue::taggedScalar(luax::TypeTag{0xfffffff0U, 1}, 42);
    const std::array unregisteredArgument{unregistered.view()};
    auto rejectedUnregistered = isolate->call(*taggedRoundtrip, unregisteredArgument);
    require(!rejectedUnregistered && rejectedUnregistered.error().code() == luax::ErrorCode::invalid_argument,
            "unregistered Host TaggedScalar values cannot enter an isolate");

    const auto outOfWidthSchemaVersion =
        luax::OwnedValue::taggedScalar(yanGameStrongIdTag(16), std::uint64_t{1} << 16U);
    const std::array outOfWidthArgument{outOfWidthSchemaVersion.view()};
    auto rejectedOutOfWidth = isolate->call(*taggedRoundtrip, outOfWidthArgument);
    require(!rejectedOutOfWidth && rejectedOutOfWidth.error().code() == luax::ErrorCode::invalid_argument,
            "Host TaggedScalar payloads must fit their registered StrongId width");

    const auto requireTaggedFault = [&](const char* name, std::span<const luax::ValueView> arguments) {
        auto function = isolate->findFunction(*module, name);
        require(function.has_value(), std::string(name) + " resolves");
        auto call = isolate->call(*function, arguments);
        require(!call && call.error().code() == luax::ErrorCode::runtime_error,
                std::string(name) + " rejects a forbidden TaggedScalar operation");
    };
    requireTaggedFault("tagged_order", equalArguments);
    const std::array singleTaggedArgument{playerMaximum.view()};
    requireTaggedFault("tagged_arithmetic", singleTaggedArgument);
    requireTaggedFault("tagged_unary", singleTaggedArgument);
    requireTaggedFault("tagged_length", singleTaggedArgument);
    requireTaggedFault("tagged_concat", singleTaggedArgument);

    auto exactLiterals = isolate->findFunction(*module, "exact_literals");
    require(exactLiterals.has_value(), "strict-profile exact literal function resolves");
    auto literalResults = isolate->call(*exactLiterals);
    require(literalResults.has_value() && literalResults->values.size() == 3, "strict-profile exact literals execute");
    const std::array expectedLiterals{aboveTwoTo53, std::numeric_limits<std::int64_t>::max(),
                                      std::numeric_limits<std::int64_t>::min()};
    for (std::size_t index = 0; index < expectedLiterals.size(); ++index) {
        require(literalResults->values[index].integerIf() != nullptr &&
                    *literalResults->values[index].integerIf() == expectedLiterals[index],
                "strict-profile source integer reaches the public result without double narrowing");
    }

    auto callExport = [&](const char* name) {
        auto function = isolate->findFunction(*module, name);
        require(function.has_value(), std::string("strict numeric export resolves: ") + name);
        return isolate->call(*function);
    };

    auto arithmetic = callExport("integer_arithmetic");
    require(arithmetic.has_value() && arithmetic->values.size() == 9, "strict integer arithmetic returns every result");
    const std::array<std::int64_t, 8> expectedIntegerArithmetic{42, -3, 42, 2, -3, -3, 2, -2};
    for (std::size_t index = 0; index < 3; ++index) {
        require(arithmetic->values[index].integerIf() != nullptr &&
                    *arithmetic->values[index].integerIf() == expectedIntegerArithmetic[index],
                "integer +, -, and * preserve integer results");
    }
    require(arithmetic->values[3].numberIf() != nullptr && *arithmetic->values[3].numberIf() == 3.5,
            "integer / integer always returns number");
    for (std::size_t index = 4; index < arithmetic->values.size(); ++index) {
        require(arithmetic->values[index].integerIf() != nullptr &&
                    *arithmetic->values[index].integerIf() == expectedIntegerArithmetic[index - 1],
                "integer floor division and modulo use floor semantics");
    }

    auto arithmeticBoundaries = callExport("integer_arithmetic_boundaries");
    const std::array boundaryArithmeticValues{
        std::numeric_limits<std::int64_t>::max(), std::numeric_limits<std::int64_t>::min(),
        std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max(), std::int64_t{0}};
    require(arithmeticBoundaries.has_value() && arithmeticBoundaries->values.size() == boundaryArithmeticValues.size(),
            "non-overflowing int64 arithmetic boundaries execute exactly");
    for (std::size_t index = 0; index < boundaryArithmeticValues.size(); ++index) {
        require(arithmeticBoundaries->values[index].integerIf() != nullptr &&
                    *arithmeticBoundaries->values[index].integerIf() == boundaryArithmeticValues[index],
                "valid int64 boundary arithmetic preserves exact values");
    }

    auto mixed = callExport("exact_mixed_arithmetic");
    require(mixed.has_value() && mixed->values.size() == 1 && mixed->values[0].numberIf() != nullptr &&
                *mixed->values[0].numberIf() == 9007199254740992.0,
            "losslessly representable mixed integer/number arithmetic returns number");

    auto comparisons = callExport("exact_mixed_comparisons");
    const std::array expectedComparisons{false, true, true, true, true, false, false, false};
    require(comparisons.has_value() && comparisons->values.size() == expectedComparisons.size(),
            "mixed comparison boundary fixture returns all results");
    for (std::size_t index = 0; index < expectedComparisons.size(); ++index) {
        require(comparisons->values[index].booleanIf() != nullptr &&
                    *comparisons->values[index].booleanIf() == expectedComparisons[index],
                "mixed integer/number ordering is exact and NaN remains unordered");
    }

    auto loops = callExport("integer_loop_boundaries");
    const std::array expectedLoopValues{std::numeric_limits<std::int64_t>::max(), std::int64_t{2},
                                        std::numeric_limits<std::int64_t>::min(), std::int64_t{2}};
    require(loops.has_value() && loops->values.size() == expectedLoopValues.size(),
            "integer numeric for loops terminate at int64 boundaries");
    for (std::size_t index = 0; index < expectedLoopValues.size(); ++index) {
        require(loops->values[index].integerIf() != nullptr &&
                    *loops->values[index].integerIf() == expectedLoopValues[index],
                "integer numeric for loops preserve exact control values without wrapping");
    }

    auto mixedLoop = callExport("exact_mixed_loop");
    require(mixedLoop.has_value() && mixedLoop->values.size() == 1 && mixedLoop->values[0].numberIf() != nullptr &&
                *mixedLoop->values[0].numberIf() == 9007199254740992.0,
            "mixed numeric for loops allow only lossless integer-to-number conversion");

    auto tableKeys = callExport("exact_table_keys");
    require(tableKeys.has_value() && tableKeys->values.size() == 3 && tableKeys->values[0].stringIf() != nullptr &&
                *tableKeys->values[0].stringIf() == "exact-integer" && tableKeys->values[1].stringIf() != nullptr &&
                *tableKeys->values[1].stringIf() == "integer-overwrites-number" &&
                tableKeys->values[2].stringIf() != nullptr &&
                *tableKeys->values[2].stringIf() == "integer-overwrites-number",
            "table keys distinguish inexact mixed numerics and merge exactly equal numerics");

    auto requireRuntimeFault = [&](const char* name, luax::ErrorCode expected) {
        auto failure = callExport(name);
        require(!failure && failure.error().code() == expected,
                std::string("strict numeric fault maps to its stable public ErrorCode: ") + name);
    };
    requireRuntimeFault("overflow_add", luax::ErrorCode::integer_overflow);
    requireRuntimeFault("underflow_add", luax::ErrorCode::integer_overflow);
    requireRuntimeFault("overflow_sub", luax::ErrorCode::integer_overflow);
    requireRuntimeFault("overflow_sub_max", luax::ErrorCode::integer_overflow);
    requireRuntimeFault("overflow_mul", luax::ErrorCode::integer_overflow);
    requireRuntimeFault("overflow_mul_min", luax::ErrorCode::integer_overflow);
    requireRuntimeFault("overflow_negate", luax::ErrorCode::integer_overflow);
    requireRuntimeFault("overflow_floor_divide", luax::ErrorCode::integer_overflow);
    requireRuntimeFault("zero_floor_divide", luax::ErrorCode::division_by_zero);
    requireRuntimeFault("zero_integer_modulo", luax::ErrorCode::division_by_zero);
    requireRuntimeFault("lossy_mixed_arithmetic", luax::ErrorCode::precision_loss);
    requireRuntimeFault("lossy_mixed_loop", luax::ErrorCode::precision_loss);
    requireRuntimeFault("strict_string_arithmetic", luax::ErrorCode::runtime_error);

    auto missing = isolate->findFunction(*module, "missing");
    require(!missing && missing.error().code() == luax::ErrorCode::symbol_not_found,
            "missing exports return symbol_not_found");

    auto isolatedModule = isolate->compile("return add", "=(module-local-environment)");
    require(isolatedModule.has_value(), "module-local environment fixture compiles");
    auto isolatedResult = isolate->call(*isolatedModule);
    require(isolatedResult.has_value() && isolatedResult->values.size() == 1 && isolatedResult->values[0].isNil(),
            "module exports do not leak into another module environment");

    std::array<std::optional<luax::ErrorCode>, 8> foreignThreadCodes;
    luax::Runtime* runtimePointer = runtime->get();
    std::thread foreignThread([&] {
        auto foreignResult = isolate->call(*module);
        require(!foreignResult, "foreign-thread call must fail");
        foreignThreadCodes[0] = foreignResult.error().code();

        auto foreignCompile = isolate->compile("return 1", "=(foreign-thread)");
        require(!foreignCompile, "foreign-thread compile must fail");
        foreignThreadCodes[1] = foreignCompile.error().code();

        auto foreignLookup = isolate->findFunction(*module, "add");
        require(!foreignLookup, "foreign-thread function lookup must fail");
        foreignThreadCodes[2] = foreignLookup.error().code();

        auto foreignFunctionCall = isolate->call(*add, addArguments);
        require(!foreignFunctionCall, "foreign-thread function call must fail");
        foreignThreadCodes[3] = foreignFunctionCall.error().code();

        auto foreignUnload = isolate->unload(*module);
        require(!foreignUnload, "foreign-thread unload must fail");
        foreignThreadCodes[4] = foreignUnload.error().code();

        auto foreignClose = isolate->close();
        require(!foreignClose, "foreign-thread close must fail");
        foreignThreadCodes[5] = foreignClose.error().code();

        auto foreignIsolate = runtimePointer->createIsolate();
        require(!foreignIsolate, "foreign-thread isolate creation must fail");
        foreignThreadCodes[6] = foreignIsolate.error().code();

        auto foreignShutdown = runtimePointer->shutdown();
        require(!foreignShutdown, "foreign-thread runtime shutdown must fail");
        foreignThreadCodes[7] = foreignShutdown.error().code();
    });
    foreignThread.join();
    for (const auto code : foreignThreadCodes) {
        require(code == luax::ErrorCode::wrong_thread, "every foreign-thread runtime entry returns wrong_thread");
    }
    require(isolate->call(*module).has_value(), "wrong-thread attempt does not poison the isolate");

    auto peerIsolate = (*runtime)->createIsolate();
    require(peerIsolate.has_value(), "same-runtime peer isolate creation");
    auto crossIsolate = peerIsolate->call(*module);
    require(!crossIsolate && crossIsolate.error().code() == luax::ErrorCode::stale_handle,
            "cross-isolate module handles are rejected");
    auto crossIsolateFunction = peerIsolate->call(*add, addArguments);
    require(!crossIsolateFunction && crossIsolateFunction.error().code() == luax::ErrorCode::stale_handle,
            "cross-isolate function handles are rejected");

    auto secondRuntime = luax::Runtime::create();
    require(secondRuntime.has_value(), "second runtime creation");
    auto secondIsolate = (*secondRuntime)->createIsolate();
    require(secondIsolate.has_value(), "second isolate creation");
    auto crossRuntime = secondIsolate->call(*module);
    require(!crossRuntime && crossRuntime.error().code() == luax::ErrorCode::stale_handle,
            "cross-runtime module handles are rejected");
    auto crossRuntimeFunction = secondIsolate->call(*add, addArguments);
    require(!crossRuntimeFunction && crossRuntimeFunction.error().code() == luax::ErrorCode::stale_handle,
            "cross-runtime function handles are rejected");

    auto syntaxError = isolate->compile("return )", "=(syntax-error)");
    require(!syntaxError && syntaxError.error().code() == luax::ErrorCode::syntax_error &&
                syntaxError.error().location().has_value(),
            "parser failures retain stable code and source location");

    auto runtimeErrorModule = isolate->compile("return 1 + nil", "=(runtime-error)");
    require(runtimeErrorModule.has_value(), "runtime-error fixture compiles");
    auto runtimeError = isolate->call(*runtimeErrorModule);
    require(!runtimeError && runtimeError.error().code() == luax::ErrorCode::runtime_error,
            "VM faults map to runtime_error");

    require(isolate->unload(*module).has_value(), "module unload succeeds");
    auto staleModule = isolate->call(*module);
    require(!staleModule && staleModule.error().code() == luax::ErrorCode::stale_handle,
            "unloaded module generation is stale");
    auto staleFunction = isolate->call(*add, addArguments);
    require(!staleFunction && staleFunction.error().code() == luax::ErrorCode::stale_handle,
            "unloading a module invalidates its function handles");

    require(isolate->close().has_value(), "isolate close succeeds");
    auto staleIsolate = isolate->call(*runtimeErrorModule);
    require(!staleIsolate && staleIsolate.error().code() == luax::ErrorCode::stale_handle,
            "closed isolate generation is stale");

    auto secondModule =
        secondIsolate->compile("function probe() return 'probe' end; return 'before-shutdown'", "=(shutdown)");
    require(secondModule.has_value(), "shutdown fixture compiles");
    require(secondIsolate->call(*secondModule).has_value(), "shutdown fixture initializes");
    auto secondFunction = secondIsolate->findFunction(*secondModule, "probe");
    require(secondFunction.has_value(), "shutdown function fixture resolves");
    require((*secondRuntime)->shutdown().has_value(), "runtime shutdown succeeds");
    auto afterShutdown = secondIsolate->call(*secondModule);
    require(!afterShutdown && afterShutdown.error().code() == luax::ErrorCode::stale_handle,
            "shutdown invalidates isolate and module handles");
    auto functionAfterShutdown = secondIsolate->call(*secondFunction);
    require(!functionAfterShutdown && functionAfterShutdown.error().code() == luax::ErrorCode::stale_handle,
            "shutdown invalidates function handles");

    luax::Isolate orphanedIsolate;
    luax::ModuleHandle orphanedModule;
    luax::FunctionHandle orphanedFunction;
    {
        auto ephemeralRuntime = luax::Runtime::create();
        require(ephemeralRuntime.has_value(), "ephemeral runtime creation");
        auto ephemeralIsolate = (*ephemeralRuntime)->createIsolate();
        require(ephemeralIsolate.has_value(), "ephemeral isolate creation");
        auto ephemeralModule =
            ephemeralIsolate->compile("function probe() return 1 end; return 1", "=(runtime-destruction)");
        require(ephemeralModule.has_value(), "ephemeral module compilation");
        require(ephemeralIsolate->call(*ephemeralModule).has_value(), "ephemeral module initialization");
        auto ephemeralFunction = ephemeralIsolate->findFunction(*ephemeralModule, "probe");
        require(ephemeralFunction.has_value(), "ephemeral function lookup");
        orphanedIsolate = *ephemeralIsolate;
        orphanedModule = *ephemeralModule;
        orphanedFunction = *ephemeralFunction;
    }
    auto destroyedRuntimeUse = orphanedIsolate.call(orphanedModule);
    require(!destroyedRuntimeUse && destroyedRuntimeUse.error().code() == luax::ErrorCode::stale_handle,
            "runtime destruction leaves outliving handles safely stale");
    auto destroyedRuntimeFunctionUse = orphanedIsolate.call(orphanedFunction);
    require(!destroyedRuntimeFunctionUse && destroyedRuntimeFunctionUse.error().code() == luax::ErrorCode::stale_handle,
            "runtime destruction leaves outliving function handles safely stale");

    require(peerIsolate->close().has_value(), "peer isolate close succeeds");
    require((*runtime)->shutdown().has_value(), "primary runtime shutdown succeeds");
    std::cout << "Luax façade contract passed\n";
    return 0;
}
