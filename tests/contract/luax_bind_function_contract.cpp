#include <luax/Runtime.hpp>
#include <luax/bind/Bind.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

constexpr luax::TypeTag playerTag{0x4251'0001U, 1};
constexpr luax::TypeTag actorTag{0x4251'0002U, 1};
constexpr luax::TypeTag rogueTag{0x4251'0003U, 1};

struct PlayerId {
    std::uint64_t bits = 0;
};

struct RogueId {
    std::uint64_t bits = 0;
};

[[nodiscard]] constexpr PlayerId playerIdFromBits(std::uint64_t bits) noexcept {
    return PlayerId{bits};
}

[[nodiscard]] constexpr std::uint64_t playerIdBits(const PlayerId& value) noexcept {
    return value.bits;
}

[[nodiscard]] constexpr RogueId rogueIdFromBits(std::uint64_t bits) noexcept {
    return RogueId{bits};
}

[[nodiscard]] constexpr std::uint64_t rogueIdBits(const RogueId& value) noexcept {
    return value.bits;
}

} // namespace

template <>
struct luax::bind::ValueCodec<PlayerId>
    : luax::bind::TaggedScalarCodec<PlayerId, playerTag, playerIdFromBits, playerIdBits> {};

template <>
struct luax::bind::ValueCodec<RogueId>
    : luax::bind::TaggedScalarCodec<RogueId, rogueTag, rogueIdFromBits, rogueIdBits> {};

namespace {

void require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "Luax Bind function contract failed: " << message << '\n';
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

[[nodiscard]] std::int64_t overloaded(std::int64_t value) {
    return value + 3;
}

[[maybe_unused, nodiscard]] std::string overloaded(std::string value) {
    return value + "!";
}

struct MoveOnlyCallable {
    explicit MoveOnlyCallable(std::int64_t offsetValue) : offset(std::make_unique<std::int64_t>(offsetValue)) {}

    MoveOnlyCallable(const MoveOnlyCallable&) = delete;
    MoveOnlyCallable& operator=(const MoveOnlyCallable&) = delete;
    MoveOnlyCallable(MoveOnlyCallable&&) noexcept = default;
    MoveOnlyCallable& operator=(MoveOnlyCallable&&) noexcept = default;

    [[nodiscard]] std::int64_t operator()(std::int64_t value) {
        return value + *offset;
    }

    std::unique_ptr<std::int64_t> offset;
};

struct MemberOnly {
    [[nodiscard]] std::int64_t invoke(std::int64_t value) const {
        return value;
    }
};

template <typename Function>
concept FunctionFactoryAvailable =
    requires(Function&& functionValue) { luax::bind::function(std::forward<Function>(functionValue)); };

template <typename Result>
concept CallAsResultAvailable = requires(const luax::Isolate& isolate, luax::FunctionHandle function) {
    luax::bind::callAs<Result>(isolate, function);
};

void verifyCanonicalDescriptorOptions(
    const luax::Isolate& isolate,
    const luax::ModuleHandle module) {
    auto configured = luax::bind::function(
        luax::bind::FunctionOptions{
            .name = "canonical_increment",
            .capability = 0x40,
            .baseNativeWork = 7,
        },
        [](const std::int64_t value) { return value + 1; });
    require(
        configured.descriptor().name == "canonical_increment"
            && configured.descriptor().capability == 0x40
            && configured.descriptor().baseNativeWork == 7
            && configured.descriptor().compatibilityIdentity != 0
            && configured.descriptor().signatures.size() == 1
            && configured.descriptor().signatures.front().arguments.size() == 1
            && configured.descriptor().signatures.front().results.size() == 1,
        "canonical FunctionOptions preserve Bind-derived signature metadata");

    auto mismatched = isolate.registerHostFunction(
        module,
        "different_name",
        std::move(configured));
    requireCode(
        mismatched,
        luax::ErrorCode::invalid_argument,
        "canonical descriptor name mismatch is rejected before publication");
    require(
        !isolate.findFunction(module, "different_name"),
        "name mismatch published no Host function");

    auto registered = isolate.registerHostFunction(
        module,
        "canonical_increment",
        luax::bind::function(
            luax::bind::FunctionOptions{
                .name = "canonical_increment",
                .capability = 0x40,
                .baseNativeWork = 7,
            },
            [](const std::int64_t value) { return value + 1; }));
    require(registered.has_value(), "matching canonical descriptor registration");
    auto result = callWith(
        isolate,
        *registered,
        {luax::OwnedValue::integer(41)});
    require(
        result && result->values.size() == 1
            && result->values.front().integerIf() != nullptr
            && *result->values.front().integerIf() == 42,
        "canonical descriptor options preserve protected Bind execution");

    auto zeroWork = isolate.registerHostFunction(
        module,
        "zero_work",
        luax::bind::function(
            luax::bind::FunctionOptions{
                .name = "zero_work",
                .capability = 1,
                .baseNativeWork = 0,
            },
            [] {}));
    requireCode(
        zeroWork,
        luax::ErrorCode::invalid_argument,
        "zero base native work is rejected before publication");
}

void verifyLoweringAndEquivalence(const luax::Isolate& isolate, luax::ModuleHandle module,
                                  const luax::RuntimeConfig& config) {
    bool manualPolicyObserved = false;
    auto manualSum = isolate.registerHostFunction(
        module, "manual_sum",
        luax::HostFunction([&](luax::HostCallContext& context,
                               std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
            manualPolicyObserved = context.maxArguments() == config.maxArguments &&
                                   context.maxArgumentStringBytes() == config.maxArgumentStringBytes &&
                                   context.maxResults() == config.maxResults &&
                                   context.maxResultStringBytes() == config.maxResultStringBytes &&
                                   context.maxDiagnosticBytes() == config.maxDiagnosticBytes &&
                                   context.acceptsTaggedScalar(playerTag, std::numeric_limits<std::uint64_t>::max()) &&
                                   context.acceptsTaggedScalar(actorTag, 1) &&
                                   !context.acceptsTaggedScalar(rogueTag, 1);
            if (arguments.size() != 2) {
                return std::unexpected(
                    luax::Error(luax::ErrorCode::invalid_argument, luax::ErrorPhase::execution, "manual arity"));
            }
            if (arguments[0].integerIf() == nullptr || arguments[1].integerIf() == nullptr) {
                return std::unexpected(
                    luax::Error(luax::ErrorCode::unsupported_value, luax::ErrorPhase::execution, "manual integer"));
            }
            return luax::HostStep::completed(
                {luax::OwnedValue::integer(*arguments[0].integerIf() + *arguments[1].integerIf())});
        }));
    auto boundSum = isolate.registerHostFunction(
        module, "bound_sum", luax::bind::function([](std::int64_t left, std::int64_t right) { return left + right; }));
    require(manualSum && boundSum, "sum registration");

    auto manualSuccess = callWith(isolate, *manualSum, {luax::OwnedValue::integer(20), luax::OwnedValue::integer(22)});
    auto boundSuccess = callWith(isolate, *boundSum, {luax::OwnedValue::integer(20), luax::OwnedValue::integer(22)});
    require(manualSuccess && boundSuccess && manualPolicyObserved, "Host policy propagation");
    require(manualSuccess->values.size() == 1 && boundSuccess->values.size() == 1 &&
                manualSuccess->values[0].integerIf() != nullptr && boundSuccess->values[0].integerIf() != nullptr &&
                *manualSuccess->values[0].integerIf() == *boundSuccess->values[0].integerIf() &&
                *boundSuccess->values[0].integerIf() == 42,
            "manual and Bind integer result equivalence");

    auto manualArity = callWith(isolate, *manualSum, {luax::OwnedValue::integer(1)});
    auto boundArity = callWith(isolate, *boundSum, {luax::OwnedValue::integer(1)});
    requireCode(manualArity, luax::ErrorCode::invalid_argument, "manual arity error");
    requireCode(boundArity, luax::ErrorCode::invalid_argument, "Bind arity error");

    auto manualKind = callWith(isolate, *manualSum, {luax::OwnedValue::number(1.0), luax::OwnedValue::integer(2)});
    auto boundKind = callWith(isolate, *boundSum, {luax::OwnedValue::number(1.0), luax::OwnedValue::integer(2)});
    requireCode(manualKind, luax::ErrorCode::unsupported_value, "manual kind error");
    requireCode(boundKind, luax::ErrorCode::unsupported_value, "Bind kind error");

    auto boundId =
        isolate.registerHostFunction(module, "bound_id", luax::bind::function([](PlayerId value) { return value; }));
    require(boundId.has_value(), "strong ID registration");
    auto idResult = callWith(isolate, *boundId,
                             {luax::OwnedValue::taggedScalar(playerTag, std::numeric_limits<std::uint64_t>::max())});
    require(idResult && idResult->values.size() == 1 && idResult->values[0].taggedScalarIf() != nullptr &&
                idResult->values[0].taggedScalarIf()->type == playerTag &&
                idResult->values[0].taggedScalarIf()->bits == std::numeric_limits<std::uint64_t>::max(),
            "Bind full-width strong ID round trip");
    auto wrongId = callWith(isolate, *boundId, {luax::OwnedValue::taggedScalar(actorTag, 1)});
    requireCode(wrongId, luax::ErrorCode::unsupported_value, "Bind wrong strong ID rejection");
}

void verifyCallableAndReturnForms(const luax::Isolate& isolate, luax::ModuleHandle module) {
    std::int64_t voidTotal = 0;
    auto pair = isolate.registerHostFunction(module, "bound_pair", luax::bind::function([](std::int64_t value) {
                                                 return std::tuple{value + 1, std::string("owned")};
                                             }));
    auto generic = isolate.registerHostFunction(module, "bound_generic",
                                                luax::bind::function<std::int64_t(std::int64_t)>(
                                                    []<typename T>(T value) -> std::int64_t { return value + 2; }));
    auto selected = isolate.registerHostFunction(module, "bound_overloaded",
                                                 luax::bind::function<std::int64_t(std::int64_t)>(overloaded));
    auto moveOnly = isolate.registerHostFunction(module, "bound_move", luax::bind::function(MoveOnlyCallable{4}));
    auto empty = isolate.registerHostFunction(module, "bound_void",
                                              luax::bind::function([&](std::int64_t value) { voidTotal += value; }));
    auto statusSuccess = isolate.registerHostFunction(module, "bound_status_success",
                                                      luax::bind::function([]() -> luax::Status { return {}; }));
    auto statusFailure = isolate.registerHostFunction(
        module, "bound_status_failure", luax::bind::function([]() -> luax::Status {
            return std::unexpected(
                luax::Error(luax::ErrorCode::division_by_zero, luax::ErrorPhase::execution, "status failure"));
        }));
    auto resultFailure = isolate.registerHostFunction(
        module, "bound_result_failure", luax::bind::function([]() -> luax::Result<std::int64_t> {
            return std::unexpected(luax::Error(luax::ErrorCode::integer_overflow, luax::ErrorPhase::loading,
                                               "result failure", luax::StopReason::cancelled, "bound-module", {}, {},
                                               luax::BudgetSnapshot{99, 17}));
        }));
    auto throwing =
        isolate.registerHostFunction(module, "bound_throw", luax::bind::function([]() -> std::int64_t {
                                         throw std::runtime_error("typed callable exception with bounded diagnostic");
                                     }));
    require(pair && generic && selected && moveOnly && empty && statusSuccess && statusFailure && resultFailure &&
                throwing,
            "callable form registration");

    auto pairResult = callWith(isolate, *pair, {luax::OwnedValue::integer(8)});
    require(pairResult && pairResult->values.size() == 2 && pairResult->values[0].integerIf() != nullptr &&
                *pairResult->values[0].integerIf() == 9 && pairResult->values[1].stringIf() != nullptr &&
                *pairResult->values[1].stringIf() == "owned",
            "tuple return lowering");
    for (const auto& [handle, expected] : {std::pair{*generic, std::int64_t{7}}, std::pair{*selected, std::int64_t{8}},
                                           std::pair{*moveOnly, std::int64_t{9}}}) {
        auto result = callWith(isolate, handle, {luax::OwnedValue::integer(5)});
        require(result && result->values.size() == 1 && result->values[0].integerIf() != nullptr &&
                    *result->values[0].integerIf() == expected,
                "explicit or move-only callable lowering");
    }

    auto voidResult = callWith(isolate, *empty, {luax::OwnedValue::integer(6)});
    auto statusResult = callWith(isolate, *statusSuccess);
    require(voidResult && voidResult->values.empty() && voidTotal == 6 && statusResult && statusResult->values.empty(),
            "void and successful Status lower to zero results");
    requireCode(callWith(isolate, *statusFailure), luax::ErrorCode::division_by_zero, "Status error propagation");
    auto failedResult = callWith(isolate, *resultFailure);
    requireCode(failedResult, luax::ErrorCode::integer_overflow, "Result error propagation");
    require(failedResult.error().phase() == luax::ErrorPhase::loading &&
                failedResult.error().stopReason() == luax::StopReason::cancelled && failedResult.error().budget() &&
                failedResult.error().budget()->limit == 99 && failedResult.error().budget()->consumed == 17,
            "Result structured error preservation");
    auto thrown = callWith(isolate, *throwing);
    requireCode(thrown, luax::ErrorCode::internal_error, "callable exception translation");
    require(thrown.error().stopReason() == luax::StopReason::runtime_fault && thrown.error().message().size() <= 24,
            "callable exception diagnostic bound");
}

void verifyTypedCall(const luax::Isolate& isolate, luax::ModuleHandle module) {
    auto add = isolate.findFunction(module, "script_add");
    auto pair = isolate.findFunction(module, "script_pair");
    auto none = isolate.findFunction(module, "script_none");
    auto echoId = isolate.findFunction(module, "script_echo_id");
    auto one = isolate.findFunction(module, "script_one");
    auto wrongType = isolate.findFunction(module, "script_wrong_type");
    require(add && pair && none && echoId && one && wrongType, "script function lookup");

    auto sum = luax::bind::callAs<std::int64_t>(isolate, *add, std::int64_t{20}, std::int64_t{22});
    require(sum && *sum == 42, "single-result callAs");

    luax::ExecutionOptions options;
    options.limits.instructionBudget = 100;
    auto observed =
        luax::bind::callAs<std::int64_t>(isolate, *add, std::move(options), std::int64_t{1}, std::int64_t{2});
    require(observed && *observed == 3, "callAs execution options");

    auto multiple = luax::bind::callAs<std::int64_t, std::string>(isolate, *pair, std::int64_t{8});
    require(multiple && std::get<0>(*multiple) == 9 && std::get<1>(*multiple) == "owned",
            "multiple-result callAs owns strings");
    require(luax::bind::callAs<>(isolate, *none).has_value(), "zero-result callAs");

    constexpr std::uint64_t fullWidth = std::numeric_limits<std::uint64_t>::max();
    auto strongId = luax::bind::callAs<PlayerId>(isolate, *echoId, PlayerId{fullWidth});
    require(strongId && strongId->bits == fullWidth, "callAs strong ID round trip");
    requireCode(luax::bind::callAs<RogueId>(isolate, *echoId, RogueId{1}), luax::ErrorCode::invalid_argument,
                "callAs defers unregistered TaggedScalar to Runtime validation");

    requireCode(luax::bind::callAs<std::int64_t, std::int64_t>(isolate, *one), luax::ErrorCode::invalid_argument,
                "callAs result arity rejection");
    requireCode(luax::bind::callAs<std::int64_t>(isolate, *wrongType), luax::ErrorCode::unsupported_value,
                "callAs result type rejection");
    requireCode(luax::bind::callAs<std::int64_t>(isolate, *add, std::tuple{std::int64_t{1}, std::int64_t{2}}),
                luax::ErrorCode::invalid_argument, "callAs argument codec must produce one value");
}

} // namespace

int main() {
    static_assert(FunctionFactoryAvailable<MoveOnlyCallable>);
    static_assert(!FunctionFactoryAvailable<decltype(&MemberOnly::invoke)>);
    static_assert(!CallAsResultAvailable<std::string_view>);
    static_assert(!CallAsResultAvailable<luax::ValueView>);
    static_assert(!CallAsResultAvailable<std::optional<std::string_view>>);
    static_assert(luax::bind::valueDecodeBorrows<std::string_view>);
    static_assert(luax::bind::valueDecodeBorrows<std::optional<std::string_view>>);
    static_assert(!luax::bind::valueDecodeBorrows<std::string>);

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
    auto module = isolate->compile(R"lua(
        function script_add(left, right) return integer.add(left, right) end
        function script_pair(value) return integer.add(value, 1), 'owned' end
        function script_none() end
        function script_echo_id(value) return value end
        function script_one() return 1 end
        function script_wrong_type() return 1.25 end
        return true
    )lua",
                                   "=(bind-function-contract)");
    require(module.has_value(), "module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].booleanIf() != nullptr &&
                *initialized->values[0].booleanIf(),
            "module initialization");

    verifyLoweringAndEquivalence(*isolate, *module, config);
    verifyCanonicalDescriptorOptions(*isolate, *module);
    verifyCallableAndReturnForms(*isolate, *module);
    verifyTypedCall(*isolate, *module);

    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    return 0;
}
