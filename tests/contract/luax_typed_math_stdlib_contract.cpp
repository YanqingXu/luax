#include <luax/Runtime.hpp>

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax typed math stdlib contract failed: " << message << '\n';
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

void requireNumber(const luax::OwnedValue& value, double expected, const std::string& context,
                   double tolerance = 1e-12) {
    require(value.numberIf() != nullptr && std::abs(*value.numberIf() - expected) <= tolerance, context);
}

void requireBoolean(const luax::OwnedValue& value, bool expected, const std::string& context) {
    require(value.booleanIf() != nullptr && *value.booleanIf() == expected, context);
}

void requireCode(const luax::Result<luax::CallResult>& result, luax::ErrorCode code, const std::string& context) {
    require(!result && result.error().code() == code, context);
}

bool sameValue(const luax::OwnedValue& left, const luax::OwnedValue& right) {
    if (left.integerIf() != nullptr || right.integerIf() != nullptr) {
        return left.integerIf() != nullptr && right.integerIf() != nullptr && *left.integerIf() == *right.integerIf();
    }
    if (left.numberIf() != nullptr || right.numberIf() != nullptr) {
        return left.numberIf() != nullptr && right.numberIf() != nullptr && *left.numberIf() == *right.numberIf();
    }
    return false;
}

void verifyStrictLibrary() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "strict runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "strict isolate creation");
    auto module = isolate->compile(R"lua(
        function surface()
            return math.abs and math.floor and math.ceil and math.sqrt and math.pow and math.fmod and math.mod and
                math.modf and math.sin and math.cos and math.tan and math.sinh and math.cosh and math.tanh and
                math.asin and math.acos and math.atan and math.atan2 and math.exp and math.log and math.log10 and
                math.ldexp and math.frexp and math.min and math.max and math.random and math.randomseed and
                math.deg and math.rad and type(math.pi) == 'number' and type(math.huge) == 'number'
        end
        function basics()
            local integer_part, integer_fraction = math.modf(-7)
            local number_part, number_fraction = math.modf(-3.25)
            return math.abs(-9), math.abs(-1.5), math.floor(4), math.floor(4.75),
                math.ceil(-3), math.ceil(-3.25), math.sqrt(9), math.pow(2, 5),
                math.fmod(-7, 3), math.mod(-7, 3), integer_part, integer_fraction,
                number_part, number_fraction
        end
        function transcendental()
            return math.sin(0), math.cos(0), math.tan(0), math.sinh(0), math.cosh(0), math.tanh(0),
                math.asin(0), math.acos(1), math.atan(0), math.atan2(1, 0), math.exp(0),
                math.log(1), math.log10(100), math.deg(math.pi), math.rad(180)
        end
        function decomposition()
            local mantissa, exponent = math.frexp(8)
            return math.ldexp(0.5, 4), mantissa, exponent,
                math.min(9007199254740993, 9007199254740992.0),
                math.max(9007199254740993, 9007199254740992.0),
                math.huge > 1e300, math.pi
        end
        function random_sequence()
            math.randomseed(123456789)
            return math.random(), math.random(5), math.random(-10, 0),
                math.random(integer.minsigned, integer.maxsigned)
        end
        function seed_shared_random(value) math.randomseed(value) return true end
        function next_shared_random() return math.random(integer.minsigned, integer.maxsigned) end
        function bad_abs_min() return math.abs(integer.minsigned) end
        function bad_lossy_sqrt() return math.sqrt(9007199254740993) end
        function bad_string() return math.sin('1') end
        function missing_pow() return math.pow(1) end
        function zero_fmod() return math.fmod(1, 0) end
        function bad_random_zero() return math.random(0) end
        function bad_random_order() return math.random(2, 1) end
        function bad_random_nan() return math.random(0 / 0) end
        function bad_ldexp_range() return math.ldexp(1, 2147483648) end
        function remove_abs() math.abs = nil return math.abs end
        return true
    )lua",
                                   "=(typed-math-stdlib)");
    require(module.has_value(), "strict module compilation");
    require(isolate->call(*module).has_value(), "strict module initialization");

    auto surface = isolate->call(find(*isolate, *module, "surface"));
    require(surface && surface->values.size() == 1, "complete math surface result count");
    requireBoolean(surface->values[0], true, "all 29 functions and two constants are present");

    auto basics = isolate->call(find(*isolate, *module, "basics"));
    require(basics && basics->values.size() == 14, "basic result count");
    requireInteger(basics->values[0], 9, "integer abs");
    requireNumber(basics->values[1], 1.5, "number abs");
    requireInteger(basics->values[2], 4, "integer floor preserves type");
    requireNumber(basics->values[3], 4.0, "number floor");
    requireInteger(basics->values[4], -3, "integer ceil preserves type");
    requireNumber(basics->values[5], -3.0, "number ceil");
    requireNumber(basics->values[6], 3.0, "sqrt");
    requireNumber(basics->values[7], 32.0, "pow");
    requireInteger(basics->values[8], -1, "integer fmod");
    requireInteger(basics->values[9], 2, "integer floor mod");
    requireInteger(basics->values[10], -7, "integer modf part");
    requireNumber(basics->values[11], 0.0, "integer modf fraction");
    requireNumber(basics->values[12], -3.0, "number modf part");
    requireNumber(basics->values[13], -0.25, "number modf fraction");

    auto transcendental = isolate->call(find(*isolate, *module, "transcendental"));
    require(transcendental && transcendental->values.size() == 15, "transcendental result count");
    constexpr double expectedTranscendental[]{
        0.0, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.5707963267948966, 1.0, 0.0, 2.0, 180.0, 3.14159265358979323846};
    for (std::size_t index = 0; index < std::size(expectedTranscendental); ++index) {
        requireNumber(transcendental->values[index], expectedTranscendental[index],
                      "transcendental result " + std::to_string(index));
    }

    auto decomposition = isolate->call(find(*isolate, *module, "decomposition"));
    require(decomposition && decomposition->values.size() == 7, "decomposition result count");
    requireNumber(decomposition->values[0], 8.0, "ldexp");
    requireNumber(decomposition->values[1], 0.5, "frexp mantissa");
    requireInteger(decomposition->values[2], 4, "frexp exponent is strict integer");
    requireNumber(decomposition->values[3], 9007199254740992.0, "mixed min exact comparison");
    requireInteger(decomposition->values[4], 9007199254740993LL, "mixed max preserves integer");
    requireBoolean(decomposition->values[5], true, "huge constant");
    requireNumber(decomposition->values[6], 3.14159265358979323846, "pi constant");

    auto firstRandom = isolate->call(find(*isolate, *module, "random_sequence"));
    auto secondRandom = isolate->call(find(*isolate, *module, "random_sequence"));
    require(firstRandom && secondRandom && firstRandom->values.size() == 4 && secondRandom->values.size() == 4,
            "random sequence result count");
    for (std::size_t index = 0; index < 4; ++index) {
        require(sameValue(firstRandom->values[index], secondRandom->values[index]),
                "same seed reproduces random result " + std::to_string(index));
    }
    require(firstRandom->values[0].numberIf() != nullptr && *firstRandom->values[0].numberIf() >= 0.0 &&
                *firstRandom->values[0].numberIf() < 1.0,
            "unit random range");
    require(firstRandom->values[1].integerIf() != nullptr && *firstRandom->values[1].integerIf() >= 1 &&
                *firstRandom->values[1].integerIf() <= 5,
            "one-bound random range");
    require(firstRandom->values[2].integerIf() != nullptr && *firstRandom->values[2].integerIf() >= -10 &&
                *firstRandom->values[2].integerIf() <= 0,
            "two-bound random range");
    require(firstRandom->values[3].integerIf() != nullptr, "full int64 random range preserves integer");

    requireCode(isolate->call(find(*isolate, *module, "bad_abs_min")), luax::ErrorCode::integer_overflow,
                "abs overflow classification");
    requireCode(isolate->call(find(*isolate, *module, "bad_lossy_sqrt")), luax::ErrorCode::precision_loss,
                "lossy integer conversion classification");
    requireCode(isolate->call(find(*isolate, *module, "zero_fmod")), luax::ErrorCode::division_by_zero,
                "integer fmod zero classification");
    for (std::string_view name :
         {"bad_string", "missing_pow", "bad_random_zero", "bad_random_order", "bad_random_nan", "bad_ldexp_range"}) {
        requireCode(isolate->call(find(*isolate, *module, name)), luax::ErrorCode::runtime_error,
                    std::string(name) + " rejection");
    }

    auto second = isolate->compile(
        "function probe() return math.abs(-12), math.pi end "
        "function next_shared_random() return math.random(integer.minsigned, integer.maxsigned) end return true",
        "=(math-isolation)");
    require(second.has_value() && isolate->call(*second).has_value(), "second strict module initialization");
    auto removed = isolate->call(find(*isolate, *module, "remove_abs"));
    require(removed && removed->values.size() == 1 && removed->values[0].kind() == luax::ValueKind::nil,
            "first module mutates its math table");
    auto isolated = isolate->call(find(*isolate, *second, "probe"));
    require(isolated && isolated->values.size() == 2, "second module math remains callable");
    requireInteger(isolated->values[0], 12, "per-module math function identity");
    requireNumber(isolated->values[1], 3.14159265358979323846, "per-module math constant");

    const auto sharedSeed = luax::OwnedValue::integer(13579);
    const std::array sharedSeedArguments{sharedSeed.view()};
    require(isolate->call(find(*isolate, *module, "seed_shared_random"), sharedSeedArguments).has_value(),
            "seed first module random stream");
    auto firstModuleRandom = isolate->call(find(*isolate, *module, "next_shared_random"));
    require(isolate->call(find(*isolate, *module, "seed_shared_random"), sharedSeedArguments).has_value(),
            "reseed first module random stream");
    auto secondModuleRandom = isolate->call(find(*isolate, *second, "next_shared_random"));
    require(firstModuleRandom && secondModuleRandom && firstModuleRandom->values.size() == 1 &&
                secondModuleRandom->values.size() == 1 &&
                sameValue(firstModuleRandom->values[0], secondModuleRandom->values[0]),
            "modules in one isolate intentionally share the random stream");

    auto independent = (*runtime)->createIsolate();
    require(independent.has_value(), "independent isolate creation");
    auto independentModule = independent->compile(
        "function seed_random(value) math.randomseed(value) return true end "
        "function next_random() return math.random(integer.minsigned, integer.maxsigned) end return true",
        "=(math-random-isolate)");
    require(independentModule.has_value() && independent->call(*independentModule).has_value(),
            "independent isolate module initialization");
    const auto isolateSeed = luax::OwnedValue::integer(24680);
    const std::array isolateSeedArguments{isolateSeed.view()};
    require(isolate->call(find(*isolate, *module, "seed_shared_random"), isolateSeedArguments).has_value(),
            "seed primary isolate");
    require(independent->call(find(*independent, *independentModule, "seed_random"), isolateSeedArguments).has_value(),
            "seed independent isolate");
    auto primaryRandom = isolate->call(find(*isolate, *module, "next_shared_random"));
    auto independentRandom = independent->call(find(*independent, *independentModule, "next_random"));
    require(primaryRandom && independentRandom && primaryRandom->values.size() == 1 &&
                independentRandom->values.size() == 1 &&
                sameValue(primaryRandom->values[0], independentRandom->values[0]),
            "isolate-owned random streams advance independently");
    require(independent->close().has_value(), "independent isolate close");

    require(isolate->close().has_value(), "strict isolate close");
    require((*runtime)->shutdown().has_value(), "strict runtime shutdown");
}

void verifyCompatibilityOmission() {
    luax::RuntimeConfig config;
    config.languageProfile = luax::LanguageProfile::lua51_compat_v1;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "compatibility runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "compatibility isolate creation");
    auto module = isolate->compile("function exposed() return math end return math", "=(compat-math)");
    require(module.has_value(), "compatibility module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].kind() == luax::ValueKind::nil,
            "compatibility initializer omits product math");
    auto exposed = isolate->call(find(*isolate, *module, "exposed"));
    require(exposed && exposed->values.size() == 1 && exposed->values[0].kind() == luax::ValueKind::nil,
            "compatibility module omits math table");
    require(isolate->close().has_value(), "compatibility isolate close");
    require((*runtime)->shutdown().has_value(), "compatibility runtime shutdown");
}

} // namespace

int main() {
    verifyStrictLibrary();
    verifyCompatibilityOmission();
    return 0;
}
