/** @file standard_library.cpp @brief Product standard-library profile installer. */

#include "stdlib/standard_library.hpp"

#include "runtime/language_profile.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "stdlib/base_library.hpp"
#include "stdlib/bit32_library.hpp"
#include "stdlib/buffer_library.hpp"
#include "stdlib/integer_library.hpp"
#include "stdlib/math_library.hpp"
#include "stdlib/string_library.hpp"
#include "stdlib/table_library.hpp"
#include "stdlib/debug_library.hpp"
#include "stdlib/time_library.hpp"
#include "stdlib/log_library.hpp"
#include "stdlib/utf8_library.hpp"
#include "stdlib/json_library.hpp"
#include "stdlib/codec_library.hpp"
#include "stdlib/random_library.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

namespace Lua {

namespace {

void freezeLibrary(LuaState& state, Table& environment, StrView name) {
    GCString* key = state.getGlobalState().getStringPool().find(name);
    if (key == nullptr) {
        return;
    }
    Value value = environment.get(Value(key));
    if (value.isTable() && value.asTable() != nullptr) {
        value.asTable()->makeReadOnly();
    }
}

} // namespace

void installProductStandardLibraries(LuaState& state, Table& environment) {
    if (state.getGlobalState().getLanguageProfile() == LanguageProfile::YanGameStrictV1) {
        const SandboxPolicy& sandbox = state.getGlobalState().getSandboxPolicy();
        if (sandbox.allowsStandardLibrary("base"))
            installBaseLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("integer"))
            installIntegerLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("bit32"))
            installBit32Library(state, environment);
        if (sandbox.allowsStandardLibrary("math"))
            installMathLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("string"))
            installStringLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("table"))
            installTableLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("buffer"))
            installBufferLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("debug"))
            installDebugLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("time"))
            installTimeLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("log"))
            installLogLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("utf8"))
            installUtf8Library(state, environment);
        if (sandbox.allowsStandardLibrary("json"))
            installJsonLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("codec"))
            installCodecLibrary(state, environment);
        if (sandbox.allowsStandardLibrary("random"))
            installRandomLibrary(state, environment);
        for (StrView name : {StrView("integer"), StrView("bit32"), StrView("math"), StrView("string"), StrView("table"),
                             StrView("buffer"), StrView("debug"), StrView("time"), StrView("log"), StrView("utf8"),
                             StrView("json"), StrView("codec"), StrView("random")}) {
            freezeLibrary(state, environment, name);
        }
        environment.protectExistingKeys();
        environment.makeSafeEnvironment();
    }
}

} // namespace Lua
