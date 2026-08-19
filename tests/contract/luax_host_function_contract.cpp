#include <luax/Runtime.hpp>

#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax HostFunction contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

luax::OwnedValue cloneValue(luax::ValueView value) {
    switch (value.kind()) {
    case luax::ValueKind::nil:
        return luax::OwnedValue::nil();
    case luax::ValueKind::boolean:
        return luax::OwnedValue::boolean(*value.booleanIf());
    case luax::ValueKind::number:
        return luax::OwnedValue::number(*value.numberIf());
    case luax::ValueKind::string:
        return luax::OwnedValue::string(*value.stringIf());
    case luax::ValueKind::integer:
        return luax::OwnedValue::integer(*value.integerIf());
    case luax::ValueKind::tagged_scalar:
        return luax::OwnedValue::taggedScalar(*value.taggedScalarIf());
    case luax::ValueKind::buffer:
        return luax::OwnedValue::buffer(*value.bufferIf());
    case luax::ValueKind::object_handle:
        return luax::OwnedValue::objectHandle(*value.objectHandleIf());
    }
    fail("unknown ValueKind");
}

luax::FunctionHandle find(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), std::string(name) + " lookup");
    return *function;
}

void requireCode(const luax::Result<luax::CallResult>& result, luax::ErrorCode code, const std::string& context) {
    require(!result && result.error().code() == code, context);
}

struct ReentrantCaptureDestructor {
    ReentrantCaptureDestructor(luax::Isolate isolateValue,
                               std::shared_ptr<std::optional<luax::ErrorCode>> observedValue)
        : isolate(std::move(isolateValue)), observed(std::move(observedValue)) {}

    ReentrantCaptureDestructor(const ReentrantCaptureDestructor&) = delete;
    ReentrantCaptureDestructor& operator=(const ReentrantCaptureDestructor&) = delete;

    ~ReentrantCaptureDestructor() {
        auto nested = isolate.close();
        if (!nested) {
            *observed = nested.error().code();
        }
    }

    luax::Isolate isolate;
    std::shared_ptr<std::optional<luax::ErrorCode>> observed;
};

void verifyBoundaryBudgets() {
    luax::RuntimeConfig config;
    config.maxArguments = 1;
    config.maxArgumentStringBytes = 3;
    config.maxResults = 1;
    config.maxResultStringBytes = 3;

    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "bounded runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "bounded isolate creation");
    auto module = isolate->compile(R"lua(
        function too_many() return host_limit(1, 2) end
        function oversized_argument() return host_limit('four') end
        function too_many_results() return host_pair() end
        function oversized_result() return host_string() end
        return true
    )lua",
                                   "=(host-budgets)");
    require(module.has_value(), "bounded module compilation");

    auto limit = isolate->registerHostFunction(
        *module, "host_limit",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
                std::vector<luax::OwnedValue> values;
                values.reserve(arguments.size());
                for (const luax::ValueView argument : arguments) {
                    values.push_back(cloneValue(argument));
                }
                return luax::HostStep::completed(std::move(values));
            }));
    auto pair = isolate->registerHostFunction(
        *module, "host_pair",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::completed({luax::OwnedValue::integer(1), luax::OwnedValue::integer(2)});
            }));
    auto string = isolate->registerHostFunction(
        *module, "host_string",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::completed({luax::OwnedValue::string("four")});
            }));
    require(limit && pair && string, "bounded Host registration");
    require(isolate->call(*module).has_value(), "bounded module initialization");

    requireCode(isolate->call(find(*isolate, *module, "too_many")), luax::ErrorCode::resource_limit,
                "script-to-Host argument count budget");
    requireCode(isolate->call(find(*isolate, *module, "oversized_argument")), luax::ErrorCode::resource_limit,
                "script-to-Host string budget");
    requireCode(isolate->call(find(*isolate, *module, "too_many_results")), luax::ErrorCode::resource_limit,
                "Host-to-script result count budget");
    requireCode(isolate->call(find(*isolate, *module, "oversized_result")), luax::ErrorCode::resource_limit,
                "Host-to-script result string budget");

    require(isolate->close().has_value(), "bounded isolate close");
    require((*runtime)->shutdown().has_value(), "bounded runtime shutdown");
}

} // namespace

int main() {
    static_assert(!std::is_copy_constructible_v<luax::HostFunction>);
    static_assert(!std::is_copy_assignable_v<luax::HostFunction>);
    static_assert(std::is_nothrow_move_constructible_v<luax::HostFunction>);
    static_assert(!std::is_default_constructible_v<luax::HostCallContext>);
    static_assert(!std::is_copy_constructible_v<luax::HostCallContext>);
    static_assert(!std::is_move_constructible_v<luax::HostCallContext>);

    constexpr luax::TypeTag registeredTag{7, 1};
    luax::RuntimeConfig config;
    config.taggedScalarTypes.push_back({registeredTag, "Contract.SmallId", 8});
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile(R"lua(
        function call_echo(value, label, id) return host_echo(value, label, id) end
        function call_error() return host_error() end
        function call_throw() return host_throw() end
        function call_table() return host_echo({}) end
        function call_bad_tag() return host_bad_tag() end
        function call_wide_tag() return host_wide_tag() end
        function call_reenter() return host_reenter() end
        return host_init(41)
    )lua",
                                   "=(typed-host)");
    require(module.has_value(), "module compilation");
    auto destructorReentrancy = std::make_shared<std::optional<luax::ErrorCode>>();

    auto empty = isolate->registerHostFunction(*module, "empty", luax::HostFunction{});
    require(!empty && empty.error().code() == luax::ErrorCode::invalid_argument, "empty callback rejection");

    std::optional<luax::ErrorCode> wrongThreadCode;
    std::thread wrongThread([&] {
        auto result = isolate->registerHostFunction(
            *module, "wrong_thread",
            luax::HostFunction([](luax::HostCallContext&, std::span<const luax::ValueView>)
                                   -> luax::Result<luax::HostStep> { return luax::HostStep::completed(); }));
        if (!result) {
            wrongThreadCode = result.error().code();
        }
    });
    wrongThread.join();
    require(wrongThreadCode == luax::ErrorCode::wrong_thread, "wrong-thread Host registration rejection");

    bool initContextObserved = false;
    auto init = isolate->registerHostFunction(
        *module, "host_init",
        luax::HostFunction(
            [seed = std::make_unique<int>(1),
             destructorProbe = std::make_unique<ReentrantCaptureDestructor>(*isolate, destructorReentrancy),
             &initContextObserved](luax::HostCallContext& context,
                                   std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
                static_cast<void>(destructorProbe);
                initContextObserved = context.functionName() == "host_init" && context.argumentCount() == 1 &&
                                      arguments[0].integerIf() != nullptr;
                return luax::HostStep::completed(
                    {luax::OwnedValue::integer(*arguments[0].integerIf() + static_cast<std::int64_t>(*seed))});
            }));

    bool echoContextObserved = false;
    auto echo = isolate->registerHostFunction(
        *module, "host_echo",
        luax::HostFunction([&echoContextObserved](
                               luax::HostCallContext& context,
                               std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
            echoContextObserved = context.functionName() == "host_echo" && context.argumentCount() == arguments.size();
            std::vector<luax::OwnedValue> values;
            values.reserve(arguments.size());
            for (const luax::ValueView argument : arguments) {
                values.push_back(cloneValue(argument));
            }
            return luax::HostStep::completed(std::move(values));
        }));

    auto typedError = isolate->registerHostFunction(
        *module, "host_error",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                auto cause = std::make_shared<const luax::Error>(luax::ErrorCode::runtime_error,
                                                                 luax::ErrorPhase::execution, "typed-host-cause");
                return std::unexpected(luax::Error(luax::ErrorCode::integer_overflow, luax::ErrorPhase::loading,
                                                   "typed-host-failure", luax::StopReason::cancelled,
                                                   "typed-host-module", luax::SourceLocation{"host.cpp", 12, 3},
                                                   std::move(cause), luax::BudgetSnapshot{99, 17}));
            }));

    auto throwing = isolate->registerHostFunction(
        *module, "host_throw",
        luax::HostFunction([](luax::HostCallContext&, std::span<const luax::ValueView>)
                               -> luax::Result<luax::HostStep> { throw std::runtime_error("contract throw"); }));
    auto badTag = isolate->registerHostFunction(
        *module, "host_bad_tag",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::completed({luax::OwnedValue::taggedScalar({999, 1}, 1)});
            }));
    auto wideTag = isolate->registerHostFunction(
        *module, "host_wide_tag",
        luax::HostFunction(
            [registeredTag](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::completed({luax::OwnedValue::taggedScalar(registeredTag, 256)});
            }));
    auto reenter = isolate->registerHostFunction(
        *module, "host_reenter",
        luax::HostFunction([nestedIsolate = *isolate,
                            nestedModule = *module](luax::HostCallContext&,
                                                    std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
            auto nested = nestedIsolate.call(nestedModule);
            if (nested) {
                return std::unexpected(luax::Error(luax::ErrorCode::internal_error, luax::ErrorPhase::execution,
                                                   "reentrant call unexpectedly succeeded"));
            }
            return std::unexpected(nested.error());
        }));
    require(init && echo && typedError && throwing && badTag && wideTag && reenter, "typed Host registration");

    auto duplicate = isolate->registerHostFunction(
        *module, "host_echo",
        luax::HostFunction([](luax::HostCallContext&, std::span<const luax::ValueView>)
                               -> luax::Result<luax::HostStep> { return luax::HostStep::completed(); }));
    require(!duplicate && duplicate.error().code() == luax::ErrorCode::invalid_state,
            "duplicate module binding rejection");

    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].integerIf() != nullptr &&
                *initialized->values[0].integerIf() == 42 && initContextObserved,
            "Host callback during module initialization");

    const std::array argumentValues{luax::OwnedValue::integer(9), luax::OwnedValue::string("echo"),
                                    luax::OwnedValue::taggedScalar(registeredTag, 255)};
    const std::array arguments{argumentValues[0].view(), argumentValues[1].view(), argumentValues[2].view()};
    auto direct = isolate->call(*echo, arguments);
    require(direct && direct->values.size() == 3 && direct->values[0].integerIf() != nullptr &&
                *direct->values[0].integerIf() == 9 && direct->values[1].stringIf() != nullptr &&
                *direct->values[1].stringIf() == "echo" && direct->values[2].taggedScalarIf() != nullptr &&
                *direct->values[2].taggedScalarIf() == luax::TaggedScalar{registeredTag, 255} && echoContextObserved,
            "direct Host handle typed round-trip");

    auto scripted = isolate->call(find(*isolate, *module, "call_echo"), arguments);
    require(scripted && scripted->values.size() == 3 && scripted->values[2].taggedScalarIf() != nullptr &&
                *scripted->values[2].taggedScalarIf() == luax::TaggedScalar{registeredTag, 255},
            "script-to-Host typed round-trip");

    auto returnedError = isolate->call(find(*isolate, *module, "call_error"));
    require(!returnedError && returnedError.error().code() == luax::ErrorCode::integer_overflow &&
                returnedError.error().phase() == luax::ErrorPhase::loading &&
                returnedError.error().stopReason() == luax::StopReason::cancelled &&
                returnedError.error().message() == "typed-host-failure" &&
                returnedError.error().module() == "typed-host-module" && returnedError.error().location() &&
                returnedError.error().location()->source == "host.cpp" && returnedError.error().cause() &&
                returnedError.error().cause()->message() == "typed-host-cause" && returnedError.error().budget() &&
                returnedError.error().budget()->limit == 99 && returnedError.error().budget()->consumed == 17,
            "structured Host error preservation");

    auto thrown = isolate->call(find(*isolate, *module, "call_throw"));
    require(!thrown && thrown.error().code() == luax::ErrorCode::internal_error &&
                thrown.error().phase() == luax::ErrorPhase::execution &&
                thrown.error().stopReason() == luax::StopReason::runtime_fault &&
                thrown.error().message().find("contract throw") != std::string::npos,
            "Host exception normalization");
    requireCode(isolate->call(find(*isolate, *module, "call_table")), luax::ErrorCode::unsupported_value,
                "unsupported script aggregate rejection");
    requireCode(isolate->call(find(*isolate, *module, "call_bad_tag")), luax::ErrorCode::unsupported_value,
                "unregistered Host result tag rejection");
    requireCode(isolate->call(find(*isolate, *module, "call_wide_tag")), luax::ErrorCode::unsupported_value,
                "out-of-width Host result tag rejection");
    requireCode(isolate->call(find(*isolate, *module, "call_reenter")), luax::ErrorCode::invalid_state,
                "same-runtime Host reentrancy rejection");

    const luax::FunctionHandle staleHost = *echo;
    require(isolate->unload(*module).has_value(), "module unload");
    requireCode(isolate->call(staleHost), luax::ErrorCode::stale_handle, "unloaded Host handle invalidation");
    require(isolate->close().has_value(), "isolate close");
    require(*destructorReentrancy == luax::ErrorCode::invalid_state,
            "Host callback capture destructor reentrancy rejection");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");

    verifyBoundaryBudgets();
    return 0;
}
