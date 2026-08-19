#include <luax/Runtime.hpp>
#include <luax/bind/Bind.hpp>

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace {

constexpr luax::TypeTag playerTag{0x4250'0001U, 1};
constexpr luax::TypeTag actorTag{0x4250'0002U, 1};
constexpr luax::TypeTag smallTag{0x4250'0003U, 1};

struct PlayerId {
    std::uint64_t bits = 0;
};

[[nodiscard]] constexpr PlayerId playerIdFromBits(std::uint64_t bits) noexcept {
    return PlayerId{bits};
}

[[nodiscard]] constexpr std::uint64_t playerIdBits(const PlayerId& value) noexcept {
    return value.bits;
}

} // namespace

template <>
struct luax::bind::ValueCodec<PlayerId>
    : luax::bind::TaggedScalarCodec<PlayerId, playerTag, playerIdFromBits, playerIdBits> {};

namespace {

enum class SmallCode : std::uint8_t {
    first = 1,
};

enum LegacyCode : std::uint8_t {
    legacy_first = 1,
};

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

template <typename T> void requireCode(const luax::Result<T>& result, luax::ErrorCode code, std::string_view message) {
    require(!result && result.error().code() == code, message);
}

[[nodiscard]] luax::RuntimeConfig codecConfig() {
    luax::RuntimeConfig config;
    config.maxArguments = 8;
    config.maxArgumentStringBytes = 5;
    config.maxResults = 4;
    config.maxResultStringBytes = 5;
    config.maxDiagnosticBytes = 64;
    config.taggedScalarTypes = {
        {playerTag, "Contract.PlayerId", 64},
        {actorTag, "Contract.ActorId", 64},
        {smallTag, "Contract.SmallId", 8},
    };
    return config;
}

template <typename T>
void verifySignedInteger(luax::RuntimeConfig& config, std::int64_t minimum, std::int64_t maximum) {
    luax::bind::DecodeContext context = luax::bind::DecodeContext::fromRuntimeConfig(config);
    const luax::OwnedValue minimumValue = luax::OwnedValue::integer(minimum);
    const luax::OwnedValue maximumValue = luax::OwnedValue::integer(maximum);
    auto decodedMinimum = luax::bind::decodeValue<T>(minimumValue.view(), context);
    auto decodedMaximum = luax::bind::decodeValue<T>(maximumValue.view(), context);
    require(decodedMinimum && static_cast<std::int64_t>(*decodedMinimum) == minimum, "signed minimum decode");
    require(decodedMaximum && static_cast<std::int64_t>(*decodedMaximum) == maximum, "signed maximum decode");

    if (minimum > std::numeric_limits<std::int64_t>::min()) {
        const luax::OwnedValue below = luax::OwnedValue::integer(minimum - 1);
        requireCode(luax::bind::decodeValue<T>(below.view(), context), luax::ErrorCode::integer_overflow,
                    "signed below-range rejection");
    }
    if (maximum < std::numeric_limits<std::int64_t>::max()) {
        const luax::OwnedValue above = luax::OwnedValue::integer(maximum + 1);
        requireCode(luax::bind::decodeValue<T>(above.view(), context), luax::ErrorCode::integer_overflow,
                    "signed above-range rejection");
    }
}

template <typename T> void verifyUnsignedInteger(luax::RuntimeConfig& config, std::uint64_t maximum) {
    luax::bind::DecodeContext context = luax::bind::DecodeContext::fromRuntimeConfig(config);
    const luax::OwnedValue zero = luax::OwnedValue::integer(0);
    auto decodedZero = luax::bind::decodeValue<T>(zero.view(), context);
    require(decodedZero && *decodedZero == 0, "unsigned zero decode");

    if (maximum <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        const luax::OwnedValue maximumValue = luax::OwnedValue::integer(static_cast<std::int64_t>(maximum));
        auto decodedMaximum = luax::bind::decodeValue<T>(maximumValue.view(), context);
        require(decodedMaximum && static_cast<std::uint64_t>(*decodedMaximum) == maximum, "unsigned maximum decode");
    }

    const luax::OwnedValue negative = luax::OwnedValue::integer(-1);
    requireCode(luax::bind::decodeValue<T>(negative.view(), context), luax::ErrorCode::integer_overflow,
                "unsigned negative rejection");
    if (maximum < static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        const luax::OwnedValue above = luax::OwnedValue::integer(static_cast<std::int64_t>(maximum + 1));
        requireCode(luax::bind::decodeValue<T>(above.view(), context), luax::ErrorCode::integer_overflow,
                    "unsigned above-range rejection");
    }
}

void verifyNilBooleanAndDynamicValues(luax::RuntimeConfig& config) {
    luax::bind::DecodeContext context = luax::bind::DecodeContext::fromRuntimeConfig(config);
    const luax::OwnedValue nil = luax::OwnedValue::nil();
    const luax::OwnedValue boolean = luax::OwnedValue::boolean(true);

    require(luax::bind::matchValue<std::nullptr_t>(nil.view(), context) == luax::bind::MatchRank::exact,
            "nil exact match");
    require(luax::bind::decodeValue<std::nullptr_t>(nil.view(), context).has_value(), "nil decode");
    require(luax::bind::decodeValue<std::monostate>(nil.view(), context).has_value(), "monostate decode");
    auto decodedBoolean = luax::bind::decodeValue<bool>(boolean.view(), context);
    require(decodedBoolean && *decodedBoolean, "boolean decode");
    requireCode(luax::bind::decodeValue<bool>(nil.view(), context), luax::ErrorCode::unsupported_value,
                "boolean kind rejection");

    auto borrowed = luax::bind::decodeValue<luax::ValueView>(boolean.view(), context);
    auto detached = luax::bind::decodeValue<luax::OwnedValue>(boolean.view(), context);
    require(borrowed && borrowed->booleanIf() != nullptr && *borrowed->booleanIf(), "dynamic borrowed decode");
    require(detached && detached->booleanIf() != nullptr && *detached->booleanIf(), "dynamic detached decode");
}

void verifyIntegersAndNumbers(luax::RuntimeConfig& config) {
    verifySignedInteger<std::int8_t>(config, std::numeric_limits<std::int8_t>::min(),
                                     std::numeric_limits<std::int8_t>::max());
    verifySignedInteger<std::int16_t>(config, std::numeric_limits<std::int16_t>::min(),
                                      std::numeric_limits<std::int16_t>::max());
    verifySignedInteger<std::int32_t>(config, std::numeric_limits<std::int32_t>::min(),
                                      std::numeric_limits<std::int32_t>::max());
    verifySignedInteger<std::int64_t>(config, std::numeric_limits<std::int64_t>::min(),
                                      std::numeric_limits<std::int64_t>::max());
    verifyUnsignedInteger<std::uint8_t>(config, std::numeric_limits<std::uint8_t>::max());
    verifyUnsignedInteger<std::uint16_t>(config, std::numeric_limits<std::uint16_t>::max());
    verifyUnsignedInteger<std::uint32_t>(config, std::numeric_limits<std::uint32_t>::max());
    verifyUnsignedInteger<std::uint64_t>(config, std::numeric_limits<std::uint64_t>::max());

    luax::bind::DecodeContext context = luax::bind::DecodeContext::fromRuntimeConfig(config);
    const luax::OwnedValue exactInteger = luax::OwnedValue::integer(9'007'199'254'740'992LL);
    const luax::OwnedValue lossyInteger = luax::OwnedValue::integer(9'007'199'254'740'993LL);
    const luax::OwnedValue exactNumber = luax::OwnedValue::number(1.5);
    const luax::OwnedValue lossyFloat = luax::OwnedValue::number(0.1);
    const luax::OwnedValue integralNumber = luax::OwnedValue::number(42.0);

    require(luax::bind::matchValue<double>(exactInteger.view(), context) == luax::bind::MatchRank::lossless,
            "exact integer-to-number match");
    require(luax::bind::decodeValue<double>(exactInteger.view(), context).has_value(),
            "exact integer-to-number decode");
    require(luax::bind::matchValue<double>(lossyInteger.view(), context) == luax::bind::MatchRank::no_match,
            "lossy integer-to-number no-match");
    requireCode(luax::bind::decodeValue<double>(lossyInteger.view(), context), luax::ErrorCode::precision_loss,
                "lossy integer-to-number rejection");
    requireCode(luax::bind::decodeValue<std::int64_t>(integralNumber.view(), context),
                luax::ErrorCode::unsupported_value, "number-to-integer implicit conversion rejection");

    auto decodedFloat = luax::bind::decodeValue<float>(exactNumber.view(), context);
    require(decodedFloat && *decodedFloat == 1.5F, "lossless number-to-float decode");
    require(luax::bind::matchValue<float>(lossyFloat.view(), context) == luax::bind::MatchRank::no_match,
            "lossy number-to-float no-match");
    requireCode(luax::bind::decodeValue<float>(lossyFloat.view(), context), luax::ErrorCode::precision_loss,
                "lossy number-to-float rejection");

    luax::bind::EncodeContext encodeContext = luax::bind::EncodeContext::fromRuntimeConfig(config);
    luax::bind::ReturnSink sink;
    requireCode(luax::bind::encodeValue(sink, std::numeric_limits<std::uint64_t>::max(), encodeContext),
                luax::ErrorCode::precision_loss, "uint64 outside Luax integer rejection");
    require(sink.empty(), "failed uint64 encode publishes no value");
}

void verifyStringsAndLimits(luax::RuntimeConfig& config) {
    luax::OwnedValue source = luax::OwnedValue::string("hello");
    luax::bind::DecodeContext borrowedContext = luax::bind::DecodeContext::fromRuntimeConfig(config);
    auto borrowed = luax::bind::decodeValue<std::string_view>(source.view(), borrowedContext);
    require(borrowed && borrowed->data() == source.stringIf()->data() && *borrowed == "hello",
            "string_view borrows the call-frame value");
    const luax::OwnedValue extra = luax::OwnedValue::string("x");
    requireCode(luax::bind::decodeValue<std::string_view>(extra.view(), borrowedContext),
                luax::ErrorCode::resource_limit, "aggregate argument string limit");

    luax::bind::DecodeContext ownedContext = luax::bind::DecodeContext::fromRuntimeConfig(config);
    auto owned = luax::bind::decodeValue<std::string>(source.view(), ownedContext);
    require(owned && *owned == "hello" && owned->data() != source.stringIf()->data(), "std::string owns its copy");

    luax::bind::EncodeContext encodeContext = luax::bind::EncodeContext::fromRuntimeConfig(config);
    luax::bind::ReturnSink sink;
    std::string hostText = "hello";
    require(luax::bind::encodeValue(sink, std::string_view(hostText), encodeContext).has_value(),
            "string_view result encode");
    hostText.front() = 'j';
    require(sink.values().size() == 1 && sink.values()[0].stringIf() != nullptr &&
                *sink.values()[0].stringIf() == "hello",
            "result string is detached and owned");
    requireCode(luax::bind::encodeValue(sink, std::string_view("x"), encodeContext), luax::ErrorCode::resource_limit,
                "aggregate result string limit");
    require(sink.size() == 1 && sink.stringBytes() == 5, "failed string encode leaves sink unchanged");
}

void verifyTaggedScalars(luax::RuntimeConfig& config) {
    luax::bind::DecodeContext context = luax::bind::DecodeContext::fromRuntimeConfig(config);
    const luax::OwnedValue player =
        luax::OwnedValue::taggedScalar(playerTag, std::numeric_limits<std::uint64_t>::max());
    const luax::OwnedValue actor = luax::OwnedValue::taggedScalar(actorTag, 7);
    const luax::OwnedValue small = luax::OwnedValue::taggedScalar(smallTag, 255);
    const luax::OwnedValue tooWide = luax::OwnedValue::taggedScalar(smallTag, 256);
    const luax::OwnedValue unknown = luax::OwnedValue::taggedScalar({0xffff'fff0U, 1}, 1);

    auto raw = luax::bind::decodeValue<luax::TaggedScalar>(small.view(), context);
    require(raw && raw->type == smallTag && raw->bits == 255, "registered raw TaggedScalar decode");
    requireCode(luax::bind::decodeValue<luax::TaggedScalar>(tooWide.view(), context),
                luax::ErrorCode::unsupported_value, "out-of-width TaggedScalar rejection");
    requireCode(luax::bind::decodeValue<luax::TaggedScalar>(unknown.view(), context),
                luax::ErrorCode::unsupported_value, "unregistered TaggedScalar rejection");

    auto playerId = luax::bind::decodeValue<PlayerId>(player.view(), context);
    require(playerId && playerId->bits == std::numeric_limits<std::uint64_t>::max(),
            "strong TaggedScalar preserves all bits");
    require(luax::bind::matchValue<PlayerId>(actor.view(), context) == luax::bind::MatchRank::no_match,
            "different strong TaggedScalar type no-match");
    requireCode(luax::bind::decodeValue<PlayerId>(actor.view(), context), luax::ErrorCode::unsupported_value,
                "different strong TaggedScalar decode rejection");

    luax::bind::EncodeContext encodeContext = luax::bind::EncodeContext::fromRuntimeConfig(config);
    luax::bind::ReturnSink sink;
    require(
        luax::bind::encodeValue(sink, PlayerId{std::numeric_limits<std::uint64_t>::max()}, encodeContext).has_value(),
        "strong TaggedScalar encode");
    require(sink.values().size() == 1 && sink.values()[0].taggedScalarIf() != nullptr &&
                sink.values()[0].taggedScalarIf()->type == playerTag &&
                sink.values()[0].taggedScalarIf()->bits == std::numeric_limits<std::uint64_t>::max(),
            "strong TaggedScalar encoded identity");
}

void verifyOptionalAndEnum(luax::RuntimeConfig& config) {
    luax::bind::DecodeContext context = luax::bind::DecodeContext::fromRuntimeConfig(config);
    const luax::OwnedValue nil = luax::OwnedValue::nil();
    const luax::OwnedValue integer = luax::OwnedValue::integer(1);
    const luax::OwnedValue tooWide = luax::OwnedValue::integer(256);

    auto absent = luax::bind::decodeValue<std::optional<std::int32_t>>(nil.view(), context);
    auto present = luax::bind::decodeValue<std::optional<std::int32_t>>(integer.view(), context);
    require(absent && !*absent, "optional nil decode");
    require(present && **present == 1, "optional value decode");
    auto code = luax::bind::decodeValue<SmallCode>(integer.view(), context);
    require(code && *code == SmallCode::first, "scoped enum decode");
    requireCode(luax::bind::decodeValue<SmallCode>(tooWide.view(), context), luax::ErrorCode::integer_overflow,
                "scoped enum underlying range rejection");

    luax::bind::EncodeContext encodeContext = luax::bind::EncodeContext::fromRuntimeConfig(config);
    luax::bind::ReturnSink sink;
    std::optional<std::int32_t> empty;
    require(luax::bind::encodeValue(sink, empty, encodeContext).has_value(), "optional nil encode");
    require(luax::bind::encodeValue(sink, SmallCode::first, encodeContext).has_value(), "scoped enum encode");
    require(sink.values().size() == 2 && sink.values()[0].isNil() && sink.values()[1].integerIf() != nullptr &&
                *sink.values()[1].integerIf() == 1,
            "optional and scoped enum value shape");
}

void verifyReturnCodecs(luax::RuntimeConfig& config) {
    luax::bind::EncodeContext context = luax::bind::EncodeContext::fromRuntimeConfig(config);
    luax::bind::ReturnSink emptyTupleSink;
    require(luax::bind::encodeReturn(emptyTupleSink, std::tuple{}, context).has_value(), "empty tuple return encode");
    require(emptyTupleSink.empty(), "empty tuple returns zero values");

    luax::bind::ReturnSink tupleSink;
    auto tuple = std::tuple{std::int64_t{7}, true, std::string("ok")};
    require(luax::bind::encodeReturn(tupleSink, std::move(tuple), context).has_value(), "tuple return encode");
    require(tupleSink.values().size() == 3 && *tupleSink.values()[0].integerIf() == 7 &&
                *tupleSink.values()[1].booleanIf() && *tupleSink.values()[2].stringIf() == "ok",
            "tuple flattens left-to-right");

    luax::bind::ReturnSink countFailureSink;
    auto tooMany = std::tuple{1, 2, 3, 4, 5};
    requireCode(luax::bind::encodeReturn(countFailureSink, tooMany, context), luax::ErrorCode::resource_limit,
                "tuple result count limit");
    require(countFailureSink.empty(), "tuple count failure rolls back all values");

    luax::bind::ReturnSink stringFailureSink;
    auto tooMuchText = std::tuple{std::int64_t{1}, std::string("sixsix")};
    requireCode(luax::bind::encodeReturn(stringFailureSink, std::move(tooMuchText), context),
                luax::ErrorCode::resource_limit, "tuple result string limit");
    require(stringFailureSink.empty(), "tuple string failure rolls back earlier values");

    luax::bind::ReturnSink resultSink;
    luax::Result<std::tuple<std::int64_t, bool>> success(std::in_place, 9, true);
    require(luax::bind::encodeReturn(resultSink, std::move(success), context).has_value(), "Result<T> success encode");
    require(resultSink.size() == 2, "Result<T> success delegates to tuple codec");

    luax::bind::ReturnSink errorSink;
    luax::Result<std::int64_t> failure = std::unexpected(
        luax::Error(luax::ErrorCode::invalid_state, luax::ErrorPhase::execution, "preserved result error"));
    auto encodedFailure = luax::bind::encodeReturn(errorSink, std::move(failure), context);
    requireCode(encodedFailure, luax::ErrorCode::invalid_state, "Result<T> error propagation");
    require(errorSink.empty(), "Result<T> error publishes no values");

    luax::bind::ReturnSink statusSink;
    luax::Status successStatus;
    require(luax::bind::encodeReturn(statusSink, successStatus, context).has_value(), "Status success encode");
    require(statusSink.empty(), "Status success returns zero values");
    luax::Status failureStatus = std::unexpected(
        luax::Error(luax::ErrorCode::wrong_thread, luax::ErrorPhase::execution, "preserved status error"));
    auto encodedStatusFailure = luax::bind::encodeReturn(statusSink, std::move(failureStatus), context);
    requireCode(encodedStatusFailure, luax::ErrorCode::wrong_thread, "Status error propagation");

    luax::bind::ReturnSink voidSink;
    require(luax::bind::encodeReturn(voidSink, context).has_value(), "void return encode");
    require(voidSink.empty(), "void returns zero values");

    auto released = std::move(resultSink).release();
    require(released.size() == 2, "ReturnSink releases detached values");
}

void verifyContextLimitsAndDiagnostics(luax::RuntimeConfig config) {
    luax::bind::DecodeContext context = luax::bind::DecodeContext::fromRuntimeConfig(config);
    require(context.validateArgumentCount(config.maxArguments).has_value(), "argument count at limit");
    requireCode(context.validateArgumentCount(config.maxArguments + 1), luax::ErrorCode::resource_limit,
                "argument count above limit");

    config.maxDiagnosticBytes = 4;
    luax::bind::DecodeContext bounded = luax::bind::DecodeContext::fromRuntimeConfig(config);
    const luax::OwnedValue nil = luax::OwnedValue::nil();
    auto failure = luax::bind::decodeValue<bool>(nil.view(), bounded);
    require(!failure && failure.error().message().size() == 4, "codec diagnostics use RuntimeConfig byte limit");
}

} // namespace

static_assert(!std::is_copy_constructible_v<luax::bind::ReturnSink>);
static_assert(!std::is_move_constructible_v<luax::bind::ReturnSink>);
static_assert(luax::bind::ValueDecodable<std::int8_t>);
static_assert(luax::bind::ValueDecodable<std::int16_t>);
static_assert(luax::bind::ValueDecodable<std::int32_t>);
static_assert(luax::bind::ValueDecodable<std::int64_t>);
static_assert(luax::bind::ValueDecodable<std::uint8_t>);
static_assert(luax::bind::ValueDecodable<std::uint16_t>);
static_assert(luax::bind::ValueDecodable<std::uint32_t>);
static_assert(luax::bind::ValueDecodable<std::uint64_t>);
static_assert(luax::bind::ValueDecodable<float>);
static_assert(luax::bind::ValueDecodable<double>);
static_assert(luax::bind::ValueDecodable<PlayerId>);
static_assert(luax::bind::ValueDecodable<SmallCode>);
static_assert(!luax::bind::ValueDecodable<LegacyCode>);
static_assert(!luax::bind::ValueDecodable<std::tuple<std::int64_t, bool>>);
static_assert(luax::bind::ValueEncodable<std::tuple<std::int64_t, bool>>);
static_assert(luax::bind::ValueEncodable<luax::Result<std::int64_t>>);
static_assert(luax::bind::ValueEncodable<luax::Status>);
static_assert(!luax::bind::ValueDecodable<int*>);
static_assert(!luax::bind::ValueEncodable<int*>);
static_assert(!luax::bind::ValueDecodable<std::shared_ptr<int>>);
static_assert(!luax::bind::ValueEncodable<std::shared_ptr<int>>);

int main() {
    luax::RuntimeConfig config = codecConfig();
    verifyNilBooleanAndDynamicValues(config);
    verifyIntegersAndNumbers(config);
    verifyStringsAndLimits(config);
    verifyTaggedScalars(config);
    verifyOptionalAndEnum(config);
    verifyReturnCodecs(config);
    verifyContextLimitsAndDiagnostics(config);
}
