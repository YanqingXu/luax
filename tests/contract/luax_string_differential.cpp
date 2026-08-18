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
    std::cerr << "Luax string differential failed: " << message << '\n';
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
        local first, last, key, number = string.find("xx key=42 yy", "(%a+)=(%d+)")
        local match_key, match_number = string.match("id=77", "(%a+)=(%d+)")
        local replaced, replacement_count = string.gsub("a b c", "(%a)", {a="A", b=false, c=3})
        local called, called_count = string.gsub("x=1 y=2", "(%a)=(%d)",
            function(a, b) return a .. ":" .. b end)
        local byte_a, byte_nul, byte_z = string.byte("A\000z", 1, 3)
        local iterated = ""
        for a, b in string.gmatch("a1 b22", "(%a)(%d+)") do iterated = iterated .. a .. b end
        return string.len("a\000b"), string.sub("abcdef", -3), string.upper("Az-9"),
            string.lower("aZ-9"), string.reverse("a\000b"), string.rep("xy", 2),
            byte_a, byte_nul, byte_z, string.char(65, 0, 122),
            string.find("abcdef", "cd", 1, true), first, last, key, number, match_key, match_number,
            string.match("x(a(b)c)y", "%b()"), replaced, replacement_count, called, called_count, iterated,
            string.format("%s:%04d:%#x:%.2f", "v", 7, 255, 1.25), ("method"):upper(),
            string.gfind == string.gmatch
    )lua";

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "product runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "product isolate creation");
    auto module = isolate->compile(source, "=(string-differential)");
    require(module.has_value(), "product compilation");
    auto modern = isolate->call(*module);
    require(modern && modern->values.size() == 26, "product result surface");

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
    std::cout << "Luax string typed/legacy differential passed\n";
    return 0;
}
