#include <luax/Runtime.hpp>

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax typed integer stdlib contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

luax::FunctionHandle find(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), std::string(name) + " lookup");
    return *function;
}

void requireInteger(const luax::OwnedValue& value, std::int64_t expected, const std::string& context) {
    require(value.integerIf() != nullptr && *value.integerIf() == expected, context);
}

void requireBoolean(const luax::OwnedValue& value, bool expected, const std::string& context) {
    require(value.booleanIf() != nullptr && *value.booleanIf() == expected, context);
}

void requireCode(const luax::Result<luax::CallResult>& result, luax::ErrorCode code, const std::string& context) {
    require(!result && result.error().code() == code, context);
}

void verifyStrictLibrary() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "strict runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "strict isolate creation");
    auto module = isolate->compile(R"lua(
        function exercise()
            return integer.create(42.0), integer.fromstring('7fffffffffffffff', 16), integer.tonumber(42),
                integer.neg(2), integer.add(40, 2), integer.sub(44, 2), integer.mul(6, 7),
                integer.div(-7, 3), integer.idiv(-7, 3), integer.rem(-7, 3), integer.mod(-7, 3),
                integer.udiv(-1, 2), integer.urem(-1, 2), integer.min(4, -2, 7),
                integer.max(4, -2, 7), integer.clamp(10, 1, 7), integer.band(7, 3),
                integer.bor(4, 2), integer.bxor(7, 3), integer.bnot(0), integer.btest(7, 3),
                integer.lt(1, 2), integer.le(2, 2), integer.gt(3, 2), integer.ge(2, 2),
                integer.ult(-1, 0), integer.ule(0, 0), integer.ugt(-1, 0), integer.uge(0, 0),
                integer.lshift(1, 4), integer.rshift(16, 3), integer.arshift(-8, 2),
                integer.lrotate(1, 1), integer.rrotate(2, 1), integer.extract(60, 2, 3),
                integer.replace(0, 3, 4, 2), integer.countlz(1), integer.countrz(8),
                integer.byteswap(1), integer.maxsigned, integer.minsigned
        end
        function overflow() return integer.add(integer.maxsigned, 1) end
        function precision_loss() return integer.tonumber(9007199254740993) end
        function divide_by_zero() return integer.div(1, 0) end
        function bad_type() return integer.add(1, 1.0) end
        function missing_argument() return integer.add(1) end
        function bad_clamp() return integer.clamp(1, 3, 2) end
        function bad_field() return integer.extract(1, 64) end
        function remove_add() integer.add = nil return integer.add end
        return true
    )lua",
                                   "=(typed-integer-stdlib)");
    require(module.has_value(), "strict module compilation");
    require(isolate->call(*module).has_value(), "strict module initialization");

    auto exercised = isolate->call(find(*isolate, *module, "exercise"));
    require(exercised && exercised->values.size() == 41, "complete integer function surface result count");
    const auto& values = exercised->values;
    requireInteger(values[0], 42, "create");
    requireInteger(values[1], 9223372036854775807LL, "fromstring");
    require(values[2].numberIf() != nullptr && *values[2].numberIf() == 42.0, "tonumber");
    const std::int64_t expectedIntegers[] = {
        -2, 42, 42, 42, -2, -3, -1, 2, 9223372036854775807LL, 1, -2, 7, 7, 3, 6, 4, -1,
    };
    for (std::size_t index = 0; index < std::size(expectedIntegers); ++index) {
        requireInteger(values[index + 3], expectedIntegers[index],
                       "arithmetic/selection result " + std::to_string(index));
    }
    const bool expectedBooleans[] = {true, true, true, true, true, false, true, true, true};
    for (std::size_t index = 0; index < std::size(expectedBooleans); ++index) {
        requireBoolean(values[index + 20], expectedBooleans[index], "comparison result " + std::to_string(index));
    }
    const std::int64_t expectedBits[] = {
        16, 2, -2, 2, 1, 7, 48, 63, 3, 72057594037927936LL, 9223372036854775807LL, (-9223372036854775807LL - 1)};
    for (std::size_t index = 0; index < std::size(expectedBits); ++index) {
        requireInteger(values[index + 29], expectedBits[index], "bit/constant result " + std::to_string(index));
    }

    requireCode(isolate->call(find(*isolate, *module, "overflow")), luax::ErrorCode::integer_overflow,
                "checked overflow classification");
    requireCode(isolate->call(find(*isolate, *module, "precision_loss")), luax::ErrorCode::precision_loss,
                "precision loss classification");
    requireCode(isolate->call(find(*isolate, *module, "divide_by_zero")), luax::ErrorCode::division_by_zero,
                "division-by-zero classification");
    requireCode(isolate->call(find(*isolate, *module, "bad_type")), luax::ErrorCode::runtime_error,
                "typed argument rejection");
    requireCode(isolate->call(find(*isolate, *module, "missing_argument")), luax::ErrorCode::runtime_error,
                "missing argument rejection");
    requireCode(isolate->call(find(*isolate, *module, "bad_clamp")), luax::ErrorCode::runtime_error,
                "clamp range rejection");
    requireCode(isolate->call(find(*isolate, *module, "bad_field")), luax::ErrorCode::runtime_error,
                "bit-field range rejection");

    auto second = isolate->compile("function add() return integer.add(20, 22) end return true", "=(integer-isolation)");
    require(second.has_value() && isolate->call(*second).has_value(), "second strict module initialization");
    auto removed = isolate->call(find(*isolate, *module, "remove_add"));
    require(removed && removed->values.size() == 1 && removed->values[0].kind() == luax::ValueKind::nil,
            "first module integer mutation");
    auto isolated = isolate->call(find(*isolate, *second, "add"));
    require(isolated && isolated->values.size() == 1, "second module integer table remains usable");
    requireInteger(isolated->values[0], 42, "per-module integer table identity");

    require(isolate->close().has_value(), "strict isolate close");
    require((*runtime)->shutdown().has_value(), "strict runtime shutdown");
}

void verifyCompatibilityProfile() {
    luax::RuntimeConfig config;
    config.languageProfile = luax::LanguageProfile::lua51_compat_v1;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "compatibility runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "compatibility isolate creation");
    auto module = isolate->compile("function exposed() return integer end return integer", "=(compat-integer)");
    require(module.has_value(), "compatibility module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].kind() == luax::ValueKind::nil,
            "compatibility initializer omits integer table");
    auto exposed = isolate->call(find(*isolate, *module, "exposed"));
    require(exposed && exposed->values.size() == 1 && exposed->values[0].kind() == luax::ValueKind::nil,
            "compatibility module omits integer table");
    require(isolate->close().has_value(), "compatibility isolate close");
    require((*runtime)->shutdown().has_value(), "compatibility runtime shutdown");
}

} // namespace

int main() {
    verifyStrictLibrary();
    verifyCompatibilityProfile();
    return 0;
}
