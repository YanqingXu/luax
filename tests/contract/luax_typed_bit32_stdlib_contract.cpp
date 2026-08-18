#include <luax/Runtime.hpp>

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax typed bit32 stdlib contract failed: " << message << '\n';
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
            return bit32.band(-1, 0x0f0f0f0f), bit32.bor(0x100, 2, 4), bit32.bxor(0xff, 0xf0),
                bit32.bnot(0), bit32.btest(7, 3), bit32.lshift(1, 31), bit32.lshift(256, -7),
                bit32.rshift(-1, 31), bit32.rshift(512, -2), bit32.arshift(0x80000000, 31),
                bit32.arshift(1, 32), bit32.lrotate(0x80000001, 1), bit32.rrotate(3, 1),
                bit32.lrotate(1, integer.minsigned), bit32.extract(0xabc, 4, 8),
                bit32.extract(-1, 0, 32), bit32.replace(0, 15, 8, 4), bit32.countlz(0),
                bit32.countrz(0), bit32.byteswap(0x11223344), bit32.band(), bit32.bor(),
                bit32.bxor(), bit32.btest()
        end
        function bad_type() return bit32.band(1.0) end
        function missing_argument() return bit32.lshift(1) end
        function bad_first() return bit32.extract(1, -1) end
        function bad_width() return bit32.extract(1, 0, 0) end
        function too_wide() return bit32.replace(0, 0, 31, 2) end
        function remove_bnot() bit32.bnot = nil return bit32.bnot end
        return true
    )lua",
                                   "=(typed-bit32-stdlib)");
    require(module.has_value(), "strict module compilation");
    require(isolate->call(*module).has_value(), "strict module initialization");

    auto exercised = isolate->call(find(*isolate, *module, "exercise"));
    require(exercised && exercised->values.size() == 24, "complete bit32 function surface result count");
    const std::int64_t expectedIntegers[] = {
        252645135,
        262,
        15,
        4294967295LL,
    };
    for (std::size_t index = 0; index < std::size(expectedIntegers); ++index) {
        requireInteger(exercised->values[index], expectedIntegers[index], "logical result " + std::to_string(index));
    }
    require(exercised->values[4].booleanIf() != nullptr && *exercised->values[4].booleanIf(), "btest");
    const std::int64_t expectedTail[] = {
        2147483648LL, 2,  1,  2048,       4294967295LL, 0, 3, 2147483649LL, 1, 171, 4294967295LL,
        3840,         32, 32, 1144201745, 4294967295LL, 0, 0,
    };
    for (std::size_t index = 0; index < std::size(expectedTail); ++index) {
        requireInteger(exercised->values[index + 5], expectedTail[index],
                       "shift/field result " + std::to_string(index));
    }
    require(exercised->values[23].booleanIf() != nullptr && *exercised->values[23].booleanIf(), "empty btest identity");

    requireCode(isolate->call(find(*isolate, *module, "bad_type")), luax::ErrorCode::runtime_error,
                "number alternative rejection");
    requireCode(isolate->call(find(*isolate, *module, "missing_argument")), luax::ErrorCode::runtime_error,
                "missing argument rejection");
    requireCode(isolate->call(find(*isolate, *module, "bad_first")), luax::ErrorCode::runtime_error,
                "negative field rejection");
    requireCode(isolate->call(find(*isolate, *module, "bad_width")), luax::ErrorCode::runtime_error,
                "zero-width field rejection");
    requireCode(isolate->call(find(*isolate, *module, "too_wide")), luax::ErrorCode::runtime_error,
                "out-of-range field rejection");

    auto second = isolate->compile("function invert() return bit32.bnot(0) end return true", "=(bit32-isolation)");
    require(second.has_value() && isolate->call(*second).has_value(), "second strict module initialization");
    auto removed = isolate->call(find(*isolate, *module, "remove_bnot"));
    require(removed && removed->values.size() == 1 && removed->values[0].kind() == luax::ValueKind::nil,
            "first module bit32 mutation");
    auto isolated = isolate->call(find(*isolate, *second, "invert"));
    require(isolated && isolated->values.size() == 1, "second module bit32 table remains usable");
    requireInteger(isolated->values[0], 4294967295LL, "per-module bit32 table identity");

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
    auto module = isolate->compile("function exposed() return bit32 end return bit32", "=(compat-bit32)");
    require(module.has_value(), "compatibility module compilation");
    auto initialized = isolate->call(*module);
    require(initialized && initialized->values.size() == 1 && initialized->values[0].kind() == luax::ValueKind::nil,
            "compatibility initializer omits bit32 table");
    auto exposed = isolate->call(find(*isolate, *module, "exposed"));
    require(exposed && exposed->values.size() == 1 && exposed->values[0].kind() == luax::ValueKind::nil,
            "compatibility module omits bit32 table");
    require(isolate->close().has_value(), "compatibility isolate close");
    require((*runtime)->shutdown().has_value(), "compatibility runtime shutdown");
}

} // namespace

int main() {
    verifyStrictLibrary();
    verifyCompatibilityProfile();
    return 0;
}
