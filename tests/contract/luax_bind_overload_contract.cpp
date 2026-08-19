#include <luax/Runtime.hpp>
#include <luax/bind/Bind.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

constexpr luax::TypeTag playerTag{0x4251'1001U, 1};
constexpr luax::TypeTag actorTag{0x4251'1002U, 1};

struct PlayerId {
    std::uint64_t bits = 0;
};

struct ActorId {
    std::uint64_t bits = 0;
};

struct ExplicitInteger {
    std::int64_t value = 0;
};

struct AmbiguousLeft {
    std::int64_t value = 0;
};

struct AmbiguousRight {
    std::int64_t value = 0;
};

int ambiguousLeftDecodes = 0;
int ambiguousRightDecodes = 0;

[[nodiscard]] constexpr PlayerId playerIdFromBits(std::uint64_t bits) noexcept {
    return PlayerId{bits};
}

[[nodiscard]] constexpr std::uint64_t playerIdBits(const PlayerId& value) noexcept {
    return value.bits;
}

[[nodiscard]] constexpr ActorId actorIdFromBits(std::uint64_t bits) noexcept {
    return ActorId{bits};
}

[[nodiscard]] constexpr std::uint64_t actorIdBits(const ActorId& value) noexcept {
    return value.bits;
}

[[nodiscard]] std::int64_t selectedFreeFunction(std::int64_t value) {
    return value + 40;
}

[[nodiscard]] std::string selectedFreeFunction(std::string value) {
    return value + "-free";
}

} // namespace

template <>
struct luax::bind::ValueCodec<PlayerId>
    : luax::bind::TaggedScalarCodec<PlayerId, playerTag, playerIdFromBits, playerIdBits> {};

template <>
struct luax::bind::ValueCodec<ActorId>
    : luax::bind::TaggedScalarCodec<ActorId, actorTag, actorIdFromBits, actorIdBits> {};

template <> struct luax::bind::ValueCodec<ExplicitInteger> {
    [[nodiscard]] static luax::bind::MatchRank match(luax::ValueView value, const luax::bind::DecodeContext&) noexcept {
        return value.integerIf() != nullptr ? luax::bind::MatchRank::explicit_conversion
                                            : luax::bind::MatchRank::no_match;
    }

    [[nodiscard]] static luax::Result<ExplicitInteger> decode(luax::ValueView value,
                                                              luax::bind::DecodeContext& context) noexcept {
        if (const std::int64_t* integer = value.integerIf()) {
            return ExplicitInteger{*integer};
        }
        return std::unexpected(context.error(luax::ErrorCode::unsupported_value, "expected explicit integer"));
    }
};

template <> struct luax::bind::ValueCodec<AmbiguousLeft> {
    [[nodiscard]] static luax::bind::MatchRank match(luax::ValueView value, const luax::bind::DecodeContext&) noexcept {
        return value.integerIf() != nullptr ? luax::bind::MatchRank::lossless : luax::bind::MatchRank::no_match;
    }

    [[nodiscard]] static luax::Result<AmbiguousLeft> decode(luax::ValueView value,
                                                            luax::bind::DecodeContext& context) noexcept {
        ++ambiguousLeftDecodes;
        if (const std::int64_t* integer = value.integerIf()) {
            return AmbiguousLeft{*integer};
        }
        return std::unexpected(context.error(luax::ErrorCode::unsupported_value, "expected left integer"));
    }
};

template <> struct luax::bind::ValueCodec<AmbiguousRight> {
    [[nodiscard]] static luax::bind::MatchRank match(luax::ValueView value, const luax::bind::DecodeContext&) noexcept {
        return value.integerIf() != nullptr ? luax::bind::MatchRank::lossless : luax::bind::MatchRank::no_match;
    }

    [[nodiscard]] static luax::Result<AmbiguousRight> decode(luax::ValueView value,
                                                             luax::bind::DecodeContext& context) noexcept {
        ++ambiguousRightDecodes;
        if (const std::int64_t* integer = value.integerIf()) {
            return AmbiguousRight{*integer};
        }
        return std::unexpected(context.error(luax::ErrorCode::unsupported_value, "expected right integer"));
    }
};

namespace {

void require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "Luax Bind overload contract failed: " << message << '\n';
        std::exit(1);
    }
}

template <typename T> void requireCode(const luax::Result<T>& result, luax::ErrorCode code, std::string_view message) {
    require(!result && result.error().code() == code, message);
}

[[nodiscard]] luax::Result<luax::CallResult> callWith(const luax::Isolate& isolate, luax::FunctionHandle function,
                                                      std::vector<luax::OwnedValue> arguments = {}) {
    std::vector<luax::ValueView> views;
    views.reserve(arguments.size());
    for (const luax::OwnedValue& argument : arguments) {
        views.emplace_back(argument);
    }
    return isolate.call(function, views);
}

template <typename... Functions>
concept OverloadFactoryAvailable =
    requires(Functions&&... functions) { luax::bind::overload(std::forward<Functions>(functions)...); };

struct MemberOnly {
    [[nodiscard]] std::int64_t invoke(std::int64_t value) const {
        return value;
    }
};

struct MoveOnlyInteger {
    explicit MoveOnlyInteger(std::int64_t value) : offset(std::make_unique<std::int64_t>(value)) {}

    MoveOnlyInteger(const MoveOnlyInteger&) = delete;
    MoveOnlyInteger& operator=(const MoveOnlyInteger&) = delete;
    MoveOnlyInteger(MoveOnlyInteger&&) noexcept = default;
    MoveOnlyInteger& operator=(MoveOnlyInteger&&) noexcept = default;

    [[nodiscard]] std::int64_t operator()(std::int64_t value) {
        return value + *offset;
    }

    std::unique_ptr<std::int64_t> offset;
};

struct MoveOnlyString {
    MoveOnlyString() : suffix(std::make_unique<std::string>("-move")) {}

    MoveOnlyString(const MoveOnlyString&) = delete;
    MoveOnlyString& operator=(const MoveOnlyString&) = delete;
    MoveOnlyString(MoveOnlyString&&) noexcept = default;
    MoveOnlyString& operator=(MoveOnlyString&&) noexcept = default;

    [[nodiscard]] std::string operator()(std::string value) {
        return value + *suffix;
    }

    std::unique_ptr<std::string> suffix;
};

void verifyPermutationInvariance(const luax::Isolate& isolate, luax::ModuleHandle module) {
    const auto exact = [](std::int64_t value) { return value + 100; };
    const auto lossless = [](std::int32_t value) { return static_cast<std::int64_t>(value) + 200; };
    const auto explicitCandidate = [](ExplicitInteger value) { return value.value + 300; };

    std::vector<luax::FunctionHandle> permutations;
    const auto add = [&](std::string_view name, auto&& first, auto&& second, auto&& third) {
        auto registered = isolate.registerHostFunction(module, name,
                                                       luax::bind::overload(std::forward<decltype(first)>(first),
                                                                            std::forward<decltype(second)>(second),
                                                                            std::forward<decltype(third)>(third)));
        require(registered.has_value(), "permutation registration");
        permutations.push_back(*registered);
    };

    add("overload_order_1", exact, lossless, explicitCandidate);
    add("overload_order_2", exact, explicitCandidate, lossless);
    add("overload_order_3", lossless, exact, explicitCandidate);
    add("overload_order_4", lossless, explicitCandidate, exact);
    add("overload_order_5", explicitCandidate, exact, lossless);
    add("overload_order_6", explicitCandidate, lossless, exact);

    for (luax::FunctionHandle function : permutations) {
        auto selected = callWith(isolate, function, {luax::OwnedValue::integer(7)});
        require(selected && selected->values.size() == 1 && selected->values[0].integerIf() != nullptr &&
                    *selected->values[0].integerIf() == 107,
                "candidate permutation preserves unique best selection");
    }
}

void verifyScoreOrdering(const luax::Isolate& isolate, luax::ModuleHandle module) {
    auto losslessBeforeExplicit = isolate.registerHostFunction(
        module, "overload_lossless_before_explicit",
        luax::bind::overload([](std::int32_t value) { return static_cast<std::int64_t>(value) + 200; },
                             [](ExplicitInteger value) { return value.value + 300; }));
    auto fewerLossless =
        isolate.registerHostFunction(module, "overload_fewer_lossless",
                                     luax::bind::overload([](std::int32_t, std::int32_t) { return std::int64_t{1}; },
                                                          [](std::int32_t, std::int64_t) { return std::int64_t{2}; }));
    auto noExplicit =
        isolate.registerHostFunction(module, "overload_no_explicit",
                                     luax::bind::overload([](ExplicitInteger, std::int64_t) { return std::int64_t{1}; },
                                                          [](std::int32_t, std::int32_t) { return std::int64_t{2}; }));
    require(losslessBeforeExplicit && fewerLossless && noExplicit, "score-order overload registration");

    auto lossless = callWith(isolate, *losslessBeforeExplicit, {luax::OwnedValue::integer(7)});
    auto fewer = callWith(isolate, *fewerLossless, {luax::OwnedValue::integer(1), luax::OwnedValue::integer(2)});
    auto explicitPenalty = callWith(isolate, *noExplicit, {luax::OwnedValue::integer(1), luax::OwnedValue::integer(2)});
    require(lossless && lossless->values.size() == 1 && lossless->values[0].integerIf() != nullptr &&
                *lossless->values[0].integerIf() == 207,
            "lossless conversion beats explicit conversion");
    require(fewer && fewer->values.size() == 1 && fewer->values[0].integerIf() != nullptr &&
                *fewer->values[0].integerIf() == 2,
            "fewer lossless conversions wins");
    require(explicitPenalty && explicitPenalty->values.size() == 1 &&
                explicitPenalty->values[0].integerIf() != nullptr && *explicitPenalty->values[0].integerIf() == 2,
            "all-lossless candidate beats a candidate with an explicit conversion");
}

void verifyShapesArityAndTags(const luax::Isolate& isolate, luax::ModuleHandle module) {
    auto registered = isolate.registerHostFunction(
        module, "overload_shapes",
        luax::bind::overload([](std::string value) { return value + "-string"; },
                             [](double value) { return value + 0.5; },
                             [](std::int64_t left, std::int64_t right) { return left + right; },
                             [](PlayerId value) { return value; }, [](ActorId value) { return value; }));
    require(registered.has_value(), "shape overload registration");

    auto text = callWith(isolate, *registered, {luax::OwnedValue::string("typed")});
    require(text && text->values.size() == 1 && text->values[0].stringIf() != nullptr &&
                *text->values[0].stringIf() == "typed-string",
            "string shape selection");

    auto number = callWith(isolate, *registered, {luax::OwnedValue::number(2.0)});
    require(number && number->values.size() == 1 && number->values[0].numberIf() != nullptr &&
                *number->values[0].numberIf() == 2.5,
            "number shape selection");

    auto sum = callWith(isolate, *registered, {luax::OwnedValue::integer(20), luax::OwnedValue::integer(22)});
    require(sum && sum->values.size() == 1 && sum->values[0].integerIf() != nullptr &&
                *sum->values[0].integerIf() == 42,
            "arity index selection");

    constexpr std::uint64_t fullWidth = std::numeric_limits<std::uint64_t>::max();
    auto player = callWith(isolate, *registered, {luax::OwnedValue::taggedScalar(playerTag, fullWidth)});
    auto actor = callWith(isolate, *registered, {luax::OwnedValue::taggedScalar(actorTag, 17)});
    require(player && player->values.size() == 1 && player->values[0].taggedScalarIf() != nullptr &&
                player->values[0].taggedScalarIf()->type == playerTag &&
                player->values[0].taggedScalarIf()->bits == fullWidth,
            "full-width PlayerId selects exact TypeTag candidate");
    require(actor && actor->values.size() == 1 && actor->values[0].taggedScalarIf() != nullptr &&
                actor->values[0].taggedScalarIf()->type == actorTag && actor->values[0].taggedScalarIf()->bits == 17,
            "ActorId selects distinct TypeTag candidate");

    requireCode(callWith(isolate, *registered, {luax::OwnedValue::boolean(true)}), luax::ErrorCode::unsupported_value,
                "shape no-match error");
    requireCode(callWith(isolate, *registered,
                         {luax::OwnedValue::integer(1), luax::OwnedValue::integer(2), luax::OwnedValue::integer(3)}),
                luax::ErrorCode::invalid_argument, "arity no-match error");
}

void verifyAmbiguityFailsClosed(const luax::Isolate& isolate, luax::ModuleHandle module) {
    int leftInvocations = 0;
    int rightInvocations = 0;
    ambiguousLeftDecodes = 0;
    ambiguousRightDecodes = 0;
    const auto left = [&](AmbiguousLeft value) {
        ++leftInvocations;
        return value.value;
    };
    const auto right = [&](AmbiguousRight value) {
        ++rightInvocations;
        return value.value;
    };
    auto ambiguous = isolate.registerHostFunction(module, "overload_ambiguous", luax::bind::overload(left, right));
    auto reversed =
        isolate.registerHostFunction(module, "overload_ambiguous_reversed", luax::bind::overload(right, left));
    require(ambiguous && reversed, "ambiguous overload permutation registration");
    auto failure = callWith(isolate, *ambiguous, {luax::OwnedValue::integer(7)});
    auto reversedFailure = callWith(isolate, *reversed, {luax::OwnedValue::integer(7)});
    requireCode(failure, luax::ErrorCode::ambiguous_overload, "equal score is a stable ambiguity");
    requireCode(reversedFailure, luax::ErrorCode::ambiguous_overload,
                "reversed equal score remains a stable ambiguity");
    require(failure.error().phase() == luax::ErrorPhase::execution && failure.error().message().size() <= 24,
            "ambiguity carries bounded structured error");
    require(ambiguousLeftDecodes == 0 && ambiguousRightDecodes == 0 && leftInvocations == 0 && rightInvocations == 0,
            "ambiguous candidates are neither decoded nor invoked");

    auto crosswise =
        isolate.registerHostFunction(module, "overload_crosswise",
                                     luax::bind::overload([](std::int64_t, double) { return std::int64_t{1}; },
                                                          [](double, std::int64_t) { return std::int64_t{2}; }));
    require(crosswise.has_value(), "crosswise overload registration");
    requireCode(callWith(isolate, *crosswise, {luax::OwnedValue::integer(1), luax::OwnedValue::integer(2)}),
                luax::ErrorCode::ambiguous_overload, "crosswise equal aggregate score is ambiguous");

    auto duplicate = isolate.registerHostFunction(module, "overload_duplicate",
                                                  luax::bind::overload([](std::int64_t) { return std::int64_t{1}; },
                                                                       [](std::int64_t) { return std::int64_t{2}; }));
    require(duplicate.has_value(), "duplicate overload registration");
    requireCode(callWith(isolate, *duplicate, {luax::OwnedValue::integer(1)}), luax::ErrorCode::ambiguous_overload,
                "duplicate exact candidates are ambiguous");
}

void verifyExplicitAndMoveOnlyCandidates(const luax::Isolate& isolate, luax::ModuleHandle module) {
    const auto generic = []<typename T>(T value) -> std::int64_t {
        if constexpr (std::same_as<T, std::int64_t>) {
            return value + 5;
        } else {
            return static_cast<std::int64_t>(value.size());
        }
    };
    auto explicitGeneric = isolate.registerHostFunction(
        module, "overload_generic",
        luax::bind::overload<std::int64_t(std::int64_t), std::int64_t(std::string)>(generic, generic));
    auto explicitFree =
        isolate.registerHostFunction(module, "overload_free",
                                     luax::bind::overload<std::int64_t(std::int64_t), std::string(std::string)>(
                                         selectedFreeFunction, selectedFreeFunction));
    auto moveOnly = isolate.registerHostFunction(module, "overload_move_only",
                                                 luax::bind::overload(MoveOnlyInteger{9}, MoveOnlyString{}));
    require(explicitGeneric && explicitFree && moveOnly, "explicit and move-only overload registration");

    auto genericInteger = callWith(isolate, *explicitGeneric, {luax::OwnedValue::integer(7)});
    auto genericString = callWith(isolate, *explicitGeneric, {luax::OwnedValue::string("four")});
    require(genericInteger && genericInteger->values.size() == 1 && genericInteger->values[0].integerIf() != nullptr &&
                *genericInteger->values[0].integerIf() == 12 && genericString && genericString->values.size() == 1 &&
                genericString->values[0].integerIf() != nullptr && *genericString->values[0].integerIf() == 4,
            "explicit generic signatures select independently");

    auto freeInteger = callWith(isolate, *explicitFree, {luax::OwnedValue::integer(2)});
    auto freeString = callWith(isolate, *explicitFree, {luax::OwnedValue::string("typed")});
    require(freeInteger && freeInteger->values.size() == 1 && freeInteger->values[0].integerIf() != nullptr &&
                *freeInteger->values[0].integerIf() == 42 && freeString && freeString->values.size() == 1 &&
                freeString->values[0].stringIf() != nullptr && *freeString->values[0].stringIf() == "typed-free",
            "exact signatures contextually select overloaded free functions");

    auto movedInteger = callWith(isolate, *moveOnly, {luax::OwnedValue::integer(1)});
    auto movedString = callWith(isolate, *moveOnly, {luax::OwnedValue::string("typed")});
    require(movedInteger && movedInteger->values.size() == 1 && movedInteger->values[0].integerIf() != nullptr &&
                *movedInteger->values[0].integerIf() == 10 && movedString && movedString->values.size() == 1 &&
                movedString->values[0].stringIf() != nullptr && *movedString->values[0].stringIf() == "typed-move",
            "move-only overload candidates remain callable");
}

void verifyReturnAndExceptionPropagation(const luax::Isolate& isolate, luax::ModuleHandle module) {
    auto structured = isolate.registerHostFunction(
        module, "overload_structured",
        luax::bind::overload(
            [](std::int64_t value) { return std::tuple{value, std::string("tuple")}; },
            [](std::string) -> luax::Result<std::int64_t> {
                return std::unexpected(luax::Error(luax::ErrorCode::integer_overflow, luax::ErrorPhase::loading,
                                                   "preserved overload error", luax::StopReason::cancelled));
            },
            [](bool) -> std::int64_t { throw std::runtime_error("bounded overload exception diagnostic"); }));
    require(structured.has_value(), "structured overload registration");

    auto tuple = callWith(isolate, *structured, {luax::OwnedValue::integer(9)});
    require(tuple && tuple->values.size() == 2 && tuple->values[0].integerIf() != nullptr &&
                *tuple->values[0].integerIf() == 9 && tuple->values[1].stringIf() != nullptr &&
                *tuple->values[1].stringIf() == "tuple",
            "selected tuple return remains transactional");
    auto propagated = callWith(isolate, *structured, {luax::OwnedValue::string("fail")});
    requireCode(propagated, luax::ErrorCode::integer_overflow, "selected Result error propagation");
    require(propagated.error().phase() == luax::ErrorPhase::loading &&
                propagated.error().stopReason() == luax::StopReason::cancelled,
            "selected Result preserves structured fields");
    auto thrown = callWith(isolate, *structured, {luax::OwnedValue::boolean(true)});
    requireCode(thrown, luax::ErrorCode::internal_error, "selected exception normalization");
    require(thrown.error().stopReason() == luax::StopReason::runtime_fault && thrown.error().message().size() <= 24,
            "selected exception diagnostic is bounded");
}

} // namespace

int main() {
    static_assert(OverloadFactoryAvailable<MoveOnlyInteger, MoveOnlyString>);
    static_assert(!OverloadFactoryAvailable<decltype(&MemberOnly::invoke)>);
    const auto generic = []<typename T>(T value) { return value; };
    static_assert(!OverloadFactoryAvailable<decltype(generic)>);

    luax::RuntimeConfig config;
    config.maxArguments = 4;
    config.maxArgumentStringBytes = 32;
    config.maxResults = 4;
    config.maxResultStringBytes = 32;
    config.maxDiagnosticBytes = 24;
    config.taggedScalarTypes = {
        {playerTag, "Contract.PlayerId", 64},
        {actorTag, "Contract.ActorId", 64},
    };

    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile("return true", "=(bind-overload-contract)");
    require(module.has_value(), "module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].booleanIf() != nullptr &&
                *initialized->values[0].booleanIf(),
            "module initialization");

    verifyPermutationInvariance(*isolate, *module);
    verifyScoreOrdering(*isolate, *module);
    verifyShapesArityAndTags(*isolate, *module);
    verifyAmbiguityFailsClosed(*isolate, *module);
    verifyExplicitAndMoveOnlyCandidates(*isolate, *module);
    verifyReturnAndExceptionPropagation(*isolate, *module);

    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    return 0;
}
