#include <luax/Runtime.hpp>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax base core differential failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

void requireSame(const luax::OwnedValue& modern, lua_State* legacy, int index) {
    const int legacyType = lua_type(legacy, index);
    switch (legacyType) {
    case LUA_TNIL:
        require(modern.kind() == luax::ValueKind::nil, "nil result " + std::to_string(index));
        break;
    case LUA_TBOOLEAN:
        require(modern.booleanIf() != nullptr && *modern.booleanIf() == (lua_toboolean(legacy, index) != 0),
                "boolean result " + std::to_string(index));
        break;
    case LUA_TNUMBER: {
        const double expected = lua_tonumber(legacy, index);
        const double actual = modern.integerIf() != nullptr ? static_cast<double>(*modern.integerIf())
                                                            : (modern.numberIf() != nullptr ? *modern.numberIf() : NAN);
        require(std::isfinite(actual) && std::abs(actual - expected) < 0.000001,
                "numeric result " + std::to_string(index));
        break;
    }
    case LUA_TSTRING:
        require(modern.stringIf() != nullptr && *modern.stringIf() == lua_tostring(legacy, index),
                "string result " + std::to_string(index));
        break;
    default:
        fail("unsupported oracle result " + std::to_string(index));
    }
}

} // namespace

int main() {
    constexpr const char* source = R"lua(
        local t = { 10, 20, key = 5 }
        rawset(t, 'extra', 7)
        local _, next_value = next({ answer = 42 })
        local pair_sum = 0
        for _, value in pairs({ a = 2, b = 3 }) do pair_sum = pair_sum + value end
        local ipairs_sum = 0
        for index, value in ipairs({ 4, 5 }) do ipairs_sum = ipairs_sum + index + value end
        local meta = { __metatable = 'locked' }
        setmetatable(t, meta)
        local first, second = unpack(t, 1, 2)
        local call_ok, call_value, call_nil = pcall(function(value) return value + 1, nil end, 4)
        local fail_ok, fail_message = pcall(function() error('raw differential', 0) end)
        local handled_ok, handled_message = xpcall(
            function() error('handled differential', 0) end,
            function(value) return 'handled:' .. value end)
        return type(nil), type(1.5), tonumber('1.5'), assert(true), rawget(t, 'extra'),
            rawequal(1.5, 1.5), select('#', 1, nil, 3), first, second, next_value,
            pair_sum, ipairs_sum, getmetatable(t), tostring(nil), tostring(true), tostring(12.5),
            tostring('identity'), call_ok, call_value, call_nil, fail_ok, fail_message,
            handled_ok, handled_message
    )lua";

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "product runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "product isolate creation");
    auto module = isolate->compile(source, "=(base-core-differential)");
    require(module.has_value(), "product compilation");
    auto modern = isolate->call(*module);
    require(modern && modern->values.size() == 24, "product result surface");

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
    std::cout << "Luax base core typed/legacy differential passed\n";
    return 0;
}
