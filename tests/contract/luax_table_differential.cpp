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
    std::cerr << "Luax table differential failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

void requireSame(const luax::OwnedValue& modern, lua_State* legacy, int index) {
    const int legacyType = lua_type(legacy, index);
    if (modern.stringIf() != nullptr) {
        require(legacyType == LUA_TSTRING, "legacy string result " + std::to_string(index));
        std::size_t length = 0;
        const char* bytes = lua_tolstring(legacy, index, &length);
        require(bytes != nullptr && *modern.stringIf() == std::string_view(bytes, length),
                "string result " + std::to_string(index));
        return;
    }
    if (modern.integerIf() != nullptr || modern.numberIf() != nullptr) {
        require(legacyType == LUA_TNUMBER, "legacy numeric result " + std::to_string(index));
        const double actual =
            modern.integerIf() != nullptr ? static_cast<double>(*modern.integerIf()) : *modern.numberIf();
        require(std::abs(actual - lua_tonumber(legacy, index)) <= 1e-12, "numeric result " + std::to_string(index));
        return;
    }
    if (modern.booleanIf() != nullptr) {
        require(legacyType == LUA_TBOOLEAN && (*modern.booleanIf() == (lua_toboolean(legacy, index) != 0)),
                "boolean result " + std::to_string(index));
        return;
    }
    require(modern.kind() == luax::ValueKind::nil && legacyType == LUA_TNIL, "nil result " + std::to_string(index));
}

} // namespace

int main() {
    constexpr const char* source = R"lua(
        local values = {4, 1, 3, 2}
        table.insert(values, 2, 9)
        local removed = table.remove(values, 3)
        table.sort(values)
        local descending = {1, 3, 2}
        table.sort(descending, function(a, b) return a > b end)
        local packed = table.pack("a", nil, "c")
        local a, b, c = table.unpack(packed, 1, packed.n)
        local moved = {10, 20, 30, 40}
        table.move(moved, 1, 3, 2)
        local foreach = table.foreach({x=10, y=20}, function(_, value) if value == 20 then return value end end)
        local foreachi = table.foreachi({"a", "b", "c"}, function(i, value) if i == 2 then return value end end)
        return table.concat(values, ":"), removed, table.getn(values), table.maxn({[2]=true, [7]=true}),
            table.concat(descending, ""), packed.n, a, b, c,
            moved[1], moved[2], moved[3], moved[4], foreach, foreachi
    )lua";

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "product runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "product isolate creation");
    auto module = isolate->compile(source, "=(table-differential)");
    require(module.has_value(), "product compilation");
    auto modern = isolate->call(*module);
    require(modern && modern->values.size() == 15, "product result surface");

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
    std::cout << "Luax table typed/legacy differential passed\n";
    return 0;
}
