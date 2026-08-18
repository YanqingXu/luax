#include <luax/Runtime.hpp>

#include "lauxlib.h"
#include "lua.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax differential failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

} // namespace

int main() {
    constexpr const char* source = "return true, 6 * 7, 'same'";

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "façade runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "façade isolate creation");
    auto module = isolate->compile(source, "=(differential)");
    require(module.has_value(), "façade compilation");
    auto modern = isolate->call(*module);
    require(modern.has_value() && modern->values.size() == 3, "façade execution");

    lua_State* legacy = luaL_newstate();
    require(legacy != nullptr, "legacy differential state creation");
    require(luaL_loadstring(legacy, source) == 0, "legacy compilation");
    require(lua_pcall(legacy, 0, LUA_MULTRET, 0) == 0, "legacy execution");
    require(lua_gettop(legacy) == 3, "legacy result count");

    require(modern->values[0].booleanIf() != nullptr &&
                (*modern->values[0].booleanIf() == (lua_toboolean(legacy, 1) != 0)),
            "boolean matches transitional C oracle");
    require(modern->values[1].numberIf() != nullptr &&
                std::abs(*modern->values[1].numberIf() - lua_tonumber(legacy, 2)) < 0.000001,
            "number matches transitional C oracle");
    require(modern->values[2].stringIf() != nullptr && *modern->values[2].stringIf() == lua_tostring(legacy, 3),
            "string matches transitional C oracle");

    lua_close(legacy);
    require((*runtime)->shutdown().has_value(), "façade shutdown");
    std::cout << "Luax façade differential passed\n";
    return 0;
}
