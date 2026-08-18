#include <luax/Runtime.hpp>

#include "lauxlib.h"
#include "lua.h"

#include <array>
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
    constexpr const char* source = R"(
        function typed(left, right, label, flag)
            return left * right, label, flag
        end
        return true, 6 * 7, 'same'
    )";

    luax::RuntimeConfig compatibilityConfig;
    compatibilityConfig.languageProfile = luax::LanguageProfile::lua51_compat_v1;
    auto runtime = luax::Runtime::create(compatibilityConfig);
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

    auto function = isolate->findFunction(*module, "typed");
    require(function.has_value(), "façade function lookup");
    std::array argumentValues{luax::OwnedValue::number(6), luax::OwnedValue::number(7),
                              luax::OwnedValue::string("argument"), luax::OwnedValue::boolean(true)};
    std::array arguments{argumentValues[0].view(), argumentValues[1].view(), argumentValues[2].view(),
                         argumentValues[3].view()};
    auto modernCall = isolate->call(*function, arguments);
    require(modernCall.has_value() && modernCall->values.size() == 3, "façade typed function call");

    lua_settop(legacy, 0);
    lua_getglobal(legacy, "typed");
    lua_pushnumber(legacy, 6);
    lua_pushnumber(legacy, 7);
    lua_pushstring(legacy, "argument");
    lua_pushboolean(legacy, 1);
    require(lua_pcall(legacy, 4, LUA_MULTRET, 0) == 0, "legacy typed function call");
    require(lua_gettop(legacy) == 3, "legacy typed result count");

    require(modernCall->values[0].numberIf() != nullptr &&
                std::abs(*modernCall->values[0].numberIf() - lua_tonumber(legacy, 1)) < 0.000001,
            "typed numeric call matches transitional C oracle");
    require(modernCall->values[1].stringIf() != nullptr && *modernCall->values[1].stringIf() == lua_tostring(legacy, 2),
            "typed string call matches transitional C oracle");
    require(modernCall->values[2].booleanIf() != nullptr &&
                (*modernCall->values[2].booleanIf() == (lua_toboolean(legacy, 3) != 0)),
            "typed boolean call matches transitional C oracle");

    lua_close(legacy);
    require((*runtime)->shutdown().has_value(), "façade shutdown");
    std::cout << "Luax façade differential passed\n";
    return 0;
}
