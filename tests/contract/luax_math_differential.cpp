#include <luax/Runtime.hpp>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax math differential failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

void requireSame(const luax::OwnedValue& modern, lua_State* legacy, int index) {
    require(lua_type(legacy, index) == LUA_TNUMBER, "legacy numeric result " + std::to_string(index));
    const double expected = lua_tonumber(legacy, index);
    const double actual = modern.integerIf() != nullptr ? static_cast<double>(*modern.integerIf())
                                                        : (modern.numberIf() != nullptr ? *modern.numberIf() : NAN);
    const double scale = std::max(1.0, std::abs(expected));
    require(std::isfinite(actual) && std::isfinite(expected) && std::abs(actual - expected) <= scale * 1e-12,
            "numeric result " + std::to_string(index));
}

} // namespace

int main() {
    constexpr const char* source = R"lua(
        math.randomseed(2468)
        local modf_integer, modf_fraction = math.modf(3.25)
        local mantissa, exponent = math.frexp(8)
        return math.abs(-3.5), math.floor(3.5), math.ceil(3.5), math.sqrt(9), math.pow(2, 5),
            math.fmod(-7.5, 3), math.mod(-7.5, 3), modf_integer, modf_fraction,
            math.sin(0.25), math.cos(0.25), math.tan(0.25), math.sinh(0.25), math.cosh(0.25),
            math.tanh(0.25), math.asin(0.25), math.acos(0.25), math.atan(0.25), math.atan2(1, 2),
            math.exp(0.25), math.log(2), math.log10(100), math.ldexp(0.5, 4), mantissa, exponent,
            math.min(3.5, 2.5, 4.5), math.max(3.5, 2.5, 4.5), math.random(), math.random(5),
            math.random(-10, 0), math.deg(math.pi), math.rad(180), math.pi
    )lua";

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "product runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "product isolate creation");
    auto module = isolate->compile(source, "=(math-differential)");
    require(module.has_value(), "product compilation");
    auto modern = isolate->call(*module);
    require(modern && modern->values.size() == 33, "product result surface");

    lua_State* legacy = luaL_newstate();
    require(legacy != nullptr, "legacy state creation");
    luaL_openlibs(legacy);
    require(luaL_loadstring(legacy, source) == 0, "legacy compilation");
    require(lua_pcall(legacy, 0, LUA_MULTRET, 0) == 0, "legacy execution");
    require(lua_gettop(legacy) == static_cast<int>(modern->values.size()), "legacy result surface");
    for (std::size_t index = 0; index < modern->values.size(); ++index) {
        requireSame(modern->values[index], legacy, static_cast<int>(index + 1));
    }

    lua_close(legacy);
    require(isolate->close().has_value(), "product isolate close");
    require((*runtime)->shutdown().has_value(), "product runtime shutdown");
    std::cout << "Luax math typed/legacy differential passed\n";
    return 0;
}
