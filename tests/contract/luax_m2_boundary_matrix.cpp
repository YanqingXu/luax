#include <luax/Runtime.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax M2 boundary matrix failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

constexpr std::array<std::string_view, 19> strongIdNames{
    "SessionId",
    "ConnectionId",
    "ConnectionGeneration",
    "SessionGeneration",
    "MessageSequence",
    "ActorId",
    "CellId",
    "RequestId",
    "MessageId",
    "RouteEpoch",
    "TraceId",
    "PlayerId",
    "ServiceId",
    "MethodId",
    "NodeId",
    "SchemaId",
    "SchemaVersion",
    "TimerId",
    "RuntimeMessageSequence",
};

constexpr std::array<std::uint8_t, 19> strongIdWidths{
    64, 64, 64, 64, 64, 64, 64, 64, 32, 64, 64, 64, 32, 32, 64, 32, 16, 64, 64,
};

constexpr luax::TypeTag strongIdTag(std::size_t index) {
    return {static_cast<std::uint32_t>(0x5947'1001U + index), 1};
}

luax::RuntimeConfig strictConfig() {
    luax::RuntimeConfig config;
    config.languageProfile = luax::LanguageProfile::yan_game_strict_v1;
    config.taggedScalarTypes.reserve(strongIdNames.size());
    for (std::size_t index = 0; index < strongIdNames.size(); ++index) {
        config.taggedScalarTypes.push_back(
            {strongIdTag(index), "YanGameServer." + std::string(strongIdNames[index]), strongIdWidths[index]});
    }
    return config;
}

template <std::size_t Size>
void requireIntegerResults(const luax::CallResult& result, const std::array<std::int64_t, Size>& expected,
                           std::string_view context) {
    require(result.values.size() == expected.size(), std::string(context) + " result count");
    for (std::size_t index = 0; index < expected.size(); ++index) {
        require(result.values[index].integerIf() != nullptr && *result.values[index].integerIf() == expected[index],
                std::string(context) + " integer result " + std::to_string(index));
    }
}

} // namespace

int main() {
    constexpr std::array<std::int64_t, 5> integerBoundaries{
        9'007'199'254'740'991LL,
        9'007'199'254'740'992LL,
        9'007'199'254'740'993LL,
        std::numeric_limits<std::int64_t>::min(),
        std::numeric_limits<std::int64_t>::max(),
    };
    constexpr std::array<std::uint64_t, 9> unsignedBoundaryPatterns{
        0,
        1,
        9'007'199'254'740'991ULL,
        9'007'199'254'740'992ULL,
        9'007'199'254'740'993ULL,
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()),
        std::uint64_t{1} << 63U,
        std::numeric_limits<std::uint64_t>::max() - 1,
        std::numeric_limits<std::uint64_t>::max(),
    };

    auto runtime = luax::Runtime::create(strictConfig());
    require(runtime.has_value(), "strict runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "strict isolate creation");

    auto module = isolate->compile(R"lua(
        function echo(value) return value end

        function exact_literals()
            return 9007199254740991, 9007199254740992, 9007199254740993,
                   -9223372036854775808, 9223372036854775807
        end

        function mixed_arithmetic() return 9007199254740992 + 0.0 end

        function mixed_comparisons()
            return 9007199254740991 == 9007199254740991.0,
                   9007199254740993 == 9007199254740992.0,
                   9007199254740993 > 9007199254740992.0,
                   -9223372036854775808 == -9223372036854775808.0,
                   9223372036854775807 < 9223372036854775808.0
        end

        function numeric_table_keys()
            local values = {}
            values[9007199254740991] = 'two53-minus-one'
            values[9007199254740992.0] = 'number-two53'
            values[9007199254740992] = 'integer-two53'
            values[9007199254740993] = 'two53-plus-one'
            return values[9007199254740991], values[9007199254740992.0],
                   values[9007199254740992], values[9007199254740993]
        end

        function signed_zero_matrix()
            local positive, negative = 0.0, -0.0
            local values = {}
            values[positive] = 'positive'
            values[negative] = 'negative'
            return positive, negative, 1.0 / positive, 1.0 / negative,
                   positive == negative, values[positive], values[negative]
        end

        function nan_comparisons()
            local nan = 0.0 / 0.0
            return nan == nan, nan < 0.0, nan <= 0.0, 0.0 < nan
        end

        function nan_table_key()
            local values = {}
            values[0.0 / 0.0] = true
        end

        function tagged_roundtrip(value)
            local values = {}
            values[value] = value
            return values[value]
        end

        function tagged_key_separation(first, second)
            local values = {}
            values[first], values[second] = 'first', 'second'
            return values[first], values[second]
        end

        function overflow_add_max() return 9223372036854775807 + 1 end
        function overflow_add_min() return -9223372036854775808 + -1 end
        function overflow_sub_max() return 9223372036854775807 - -1 end
        function overflow_sub_min() return -9223372036854775808 - 1 end
        function overflow_multiply() return 3037000500 * 3037000500 end
        function overflow_negate() return -(-9223372036854775808) end
        function overflow_divide() return -9223372036854775808 // -1 end
        function divide_by_zero() return 1 // 0 end
        function modulo_by_zero() return 1 % 0 end
        function lossy_mixed_arithmetic() return 9007199254740993 + 0.0 end
        return true
    )lua",
                                   "=(m2-boundary-matrix)");
    require(module.has_value(), "matrix source compilation");
    require(isolate->call(*module).has_value(), "matrix module initialization");

    const auto function = [&](std::string_view name) {
        auto found = isolate->findFunction(*module, name);
        require(found.has_value(), std::string(name) + " function lookup");
        return *found;
    };
    const auto call = [&](std::string_view name, std::span<const luax::ValueView> arguments = {}) {
        return isolate->call(function(name), arguments);
    };

    auto literals = call("exact_literals");
    require(literals.has_value(), "exact boundary literals execute");
    requireIntegerResults(*literals, integerBoundaries, "source literal");

    for (const std::int64_t boundary : integerBoundaries) {
        const auto input = luax::OwnedValue::integer(boundary);
        const std::array arguments{input.view()};
        auto echoed = call("echo", arguments);
        require(echoed.has_value() && echoed->values.size() == 1 && echoed->values[0].integerIf() != nullptr &&
                    *echoed->values[0].integerIf() == boundary,
                "Host integer boundary round-trip");
    }

    auto arithmetic = call("mixed_arithmetic");
    require(arithmetic.has_value() && arithmetic->values.size() == 1 && arithmetic->values[0].numberIf() != nullptr &&
                *arithmetic->values[0].numberIf() == 9'007'199'254'740'992.0,
            "lossless mixed arithmetic at 2^53");

    auto comparisons = call("mixed_comparisons");
    constexpr std::array expectedComparisons{true, false, true, true, true};
    require(comparisons.has_value() && comparisons->values.size() == expectedComparisons.size(),
            "mixed comparison result count");
    for (std::size_t index = 0; index < expectedComparisons.size(); ++index) {
        require(comparisons->values[index].booleanIf() != nullptr &&
                    *comparisons->values[index].booleanIf() == expectedComparisons[index],
                "exact mixed comparison result " + std::to_string(index));
    }

    auto keys = call("numeric_table_keys");
    constexpr std::array<std::string_view, 4> expectedKeys{"two53-minus-one", "integer-two53", "integer-two53",
                                                           "two53-plus-one"};
    require(keys.has_value() && keys->values.size() == expectedKeys.size(), "numeric table-key result count");
    for (std::size_t index = 0; index < expectedKeys.size(); ++index) {
        require(keys->values[index].stringIf() != nullptr && *keys->values[index].stringIf() == expectedKeys[index],
                "numeric table-key identity result " + std::to_string(index));
    }

    auto signedZeros = call("signed_zero_matrix");
    require(signedZeros.has_value() && signedZeros->values.size() == 7, "signed-zero matrix result count");
    require(signedZeros->values[0].numberIf() != nullptr && !std::signbit(*signedZeros->values[0].numberIf()) &&
                signedZeros->values[1].numberIf() != nullptr && std::signbit(*signedZeros->values[1].numberIf()),
            "positive and negative zero retain their sign bits through detached results");
    require(signedZeros->values[2].numberIf() != nullptr && std::isinf(*signedZeros->values[2].numberIf()) &&
                !std::signbit(*signedZeros->values[2].numberIf()) && signedZeros->values[3].numberIf() != nullptr &&
                std::isinf(*signedZeros->values[3].numberIf()) && std::signbit(*signedZeros->values[3].numberIf()),
            "signed-zero division follows IEEE-754 signs");
    require(signedZeros->values[4].booleanIf() != nullptr && *signedZeros->values[4].booleanIf() &&
                signedZeros->values[5].stringIf() != nullptr && *signedZeros->values[5].stringIf() == "negative" &&
                signedZeros->values[6].stringIf() != nullptr && *signedZeros->values[6].stringIf() == "negative",
            "signed zeros compare equal and alias as table keys");

    const std::array hostZeroInputs{luax::OwnedValue::number(0.0), luax::OwnedValue::number(-0.0)};
    for (const auto& input : hostZeroInputs) {
        const std::array arguments{input.view()};
        auto echoed = call("echo", arguments);
        require(echoed.has_value() && echoed->values.size() == 1 && echoed->values[0].numberIf() != nullptr &&
                    std::signbit(*echoed->values[0].numberIf()) == std::signbit(*input.numberIf()),
                "Host signed-zero round-trip");
    }

    auto nan = call("nan_comparisons");
    require(nan.has_value() && nan->values.size() == 4, "NaN comparison result count");
    for (const auto& value : nan->values) {
        require(value.booleanIf() != nullptr && !*value.booleanIf(), "NaN remains unequal and unordered");
    }
    auto nanKey = call("nan_table_key");
    require(!nanKey && nanKey.error().code() == luax::ErrorCode::runtime_error, "NaN is rejected as a table key");

    const auto taggedRoundtrip = function("tagged_roundtrip");
    for (std::size_t typeIndex = 0; typeIndex < strongIdNames.size(); ++typeIndex) {
        const std::uint8_t width = strongIdWidths[typeIndex];
        const std::uint64_t mask =
            width == 64 ? std::numeric_limits<std::uint64_t>::max() : (std::uint64_t{1} << width) - 1;
        for (const std::uint64_t pattern : unsignedBoundaryPatterns) {
            const luax::TaggedScalar expected{strongIdTag(typeIndex), pattern & mask};
            const auto input = luax::OwnedValue::taggedScalar(expected);
            const std::array arguments{input.view()};
            auto firstPass = isolate->call(taggedRoundtrip, arguments);
            const std::string context = std::string(strongIdNames[typeIndex]) + " uint64 boundary pattern";
            require(firstPass.has_value() && firstPass->values.size() == 1 &&
                        firstPass->values[0].taggedScalarIf() != nullptr &&
                        *firstPass->values[0].taggedScalarIf() == expected,
                    context + " Host -> script -> table key -> detached result");

            const std::array detachedArguments{firstPass->values[0].view()};
            auto secondPass = isolate->call(taggedRoundtrip, detachedArguments);
            require(secondPass.has_value() && secondPass->values.size() == 1 &&
                        secondPass->values[0].taggedScalarIf() != nullptr &&
                        *secondPass->values[0].taggedScalarIf() == expected,
                    context + " detached re-entry");
        }

        if (width < 64) {
            const auto invalid = luax::OwnedValue::taggedScalar(strongIdTag(typeIndex), std::uint64_t{1} << width);
            const std::array arguments{invalid.view()};
            auto rejected = isolate->call(taggedRoundtrip, arguments);
            require(!rejected && rejected.error().code() == luax::ErrorCode::invalid_argument,
                    std::string(strongIdNames[typeIndex]) + " rejects a payload outside its registered width");
        }
    }

    const auto player = luax::OwnedValue::taggedScalar(strongIdTag(11), std::numeric_limits<std::uint64_t>::max());
    const auto actor = luax::OwnedValue::taggedScalar(strongIdTag(5), std::numeric_limits<std::uint64_t>::max());
    const std::array distinctTagArguments{player.view(), actor.view()};
    auto distinctTags = call("tagged_key_separation", distinctTagArguments);
    require(distinctTags.has_value() && distinctTags->values.size() == 2 &&
                distinctTags->values[0].stringIf() != nullptr && *distinctTags->values[0].stringIf() == "first" &&
                distinctTags->values[1].stringIf() != nullptr && *distinctTags->values[1].stringIf() == "second",
            "equal uint64 payloads with distinct type tags remain separate table keys");

    constexpr std::array expectedFaults{
        std::pair{"overflow_add_max", luax::ErrorCode::integer_overflow},
        std::pair{"overflow_add_min", luax::ErrorCode::integer_overflow},
        std::pair{"overflow_sub_max", luax::ErrorCode::integer_overflow},
        std::pair{"overflow_sub_min", luax::ErrorCode::integer_overflow},
        std::pair{"overflow_multiply", luax::ErrorCode::integer_overflow},
        std::pair{"overflow_negate", luax::ErrorCode::integer_overflow},
        std::pair{"overflow_divide", luax::ErrorCode::integer_overflow},
        std::pair{"divide_by_zero", luax::ErrorCode::division_by_zero},
        std::pair{"modulo_by_zero", luax::ErrorCode::division_by_zero},
        std::pair{"lossy_mixed_arithmetic", luax::ErrorCode::precision_loss},
    };
    for (const auto& [name, code] : expectedFaults) {
        auto fault = call(name);
        require(!fault && fault.error().code() == code, std::string(name) + " stable public error classification");
    }

    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    return 0;
}
