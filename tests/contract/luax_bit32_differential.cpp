#include <luax/Runtime.hpp>

#include "core/function.hpp"
#include "core/table.hpp"
#include "lib/bitlib.hpp"
#include "runtime/language_profile.hpp"
#include "vm/state/lua_state.hpp"

#include <array>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax bit32 differential failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

Lua::Value legacyCall(Lua::LuaState& state, Lua::StrView name, std::initializer_list<Lua::LuaInteger> arguments) {
    Lua::Value library = state.getGlobal("bit32");
    require(library.isTable(), "legacy bit32 table");
    Lua::Value function = library.asTable()->get(Lua::Value(state.getGlobalState().getStringPool().intern(name)));
    require(function.isFunction() && function.asFunction()->isCFunction(), "legacy function lookup");
    state.getStack().clear();
    state.setAbsoluteTop(0);
    for (const Lua::LuaInteger argument : arguments) {
        state.pushValue(Lua::Value(argument));
    }
    require(function.asFunction()->getCFunction()(&state) == 1, "legacy result count");
    return state.top();
}

void requireSame(const luax::OwnedValue& modern, const Lua::Value& legacy, const std::string& name) {
    if (legacy.isInteger()) {
        require(modern.integerIf() != nullptr && *modern.integerIf() == legacy.asInteger(), name);
    } else if (legacy.isBoolean()) {
        require(modern.booleanIf() != nullptr && *modern.booleanIf() == legacy.asBoolean(), name);
    } else {
        fail(name + " produced an unsupported oracle value");
    }
}

} // namespace

int main() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "product runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "product isolate creation");
    auto module = isolate->compile(R"lua(
        function exercise()
            return bit32.band(-1, 0x0f0f0f0f), bit32.bor(0x100, 2, 4), bit32.bxor(0xff, 0xf0),
                bit32.bnot(0), bit32.btest(7, 3), bit32.lshift(1, 31), bit32.rshift(-1, 31),
                bit32.arshift(0x80000000, 31), bit32.lrotate(0x80000001, 1), bit32.rrotate(3, 1),
                bit32.extract(0xabc, 4, 8), bit32.replace(0, 15, 8, 4), bit32.countlz(1),
                bit32.countrz(8), bit32.byteswap(0x11223344)
        end
        return true
    )lua",
                                   "=(bit32-differential)");
    require(module.has_value() && isolate->call(*module).has_value(), "product module initialization");
    auto function = isolate->findFunction(*module, "exercise");
    require(function.has_value(), "product function lookup");
    auto modern = isolate->call(*function);
    require(modern && modern->values.size() == 15, "product result surface");

    Lua::UPtr<Lua::LuaState> legacy(Lua::LuaState::newIsolatedState());
    legacy->getGlobalState().setLanguageProfile(Lua::LanguageProfile::YanGameStrictV1);
    Lua::openBit32Lib(legacy.get());
    const std::array oracle{
        legacyCall(*legacy, "band", {-1, 0x0f0f0f0f}),
        legacyCall(*legacy, "bor", {0x100, 2, 4}),
        legacyCall(*legacy, "bxor", {0xff, 0xf0}),
        legacyCall(*legacy, "bnot", {0}),
        legacyCall(*legacy, "btest", {7, 3}),
        legacyCall(*legacy, "lshift", {1, 31}),
        legacyCall(*legacy, "rshift", {-1, 31}),
        legacyCall(*legacy, "arshift", {0x80000000LL, 31}),
        legacyCall(*legacy, "lrotate", {0x80000001LL, 1}),
        legacyCall(*legacy, "rrotate", {3, 1}),
        legacyCall(*legacy, "extract", {0xabc, 4, 8}),
        legacyCall(*legacy, "replace", {0, 15, 8, 4}),
        legacyCall(*legacy, "countlz", {1}),
        legacyCall(*legacy, "countrz", {8}),
        legacyCall(*legacy, "byteswap", {0x11223344}),
    };
    constexpr std::array names{
        "band",    "bor",     "bxor",    "bnot",    "btest",   "lshift",  "rshift",   "arshift",
        "lrotate", "rrotate", "extract", "replace", "countlz", "countrz", "byteswap",
    };
    for (std::size_t index = 0; index < modern->values.size(); ++index) {
        requireSame(modern->values[index], oracle[index], names[index]);
    }

    require(isolate->close().has_value(), "product isolate close");
    require((*runtime)->shutdown().has_value(), "product runtime shutdown");
    std::cout << "Luax bit32 typed/legacy differential passed\n";
    return 0;
}
