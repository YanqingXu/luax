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

struct StandardLibraryDescriptor {
    StrView permissionKey;
    void (*install)(LuaState&, Table&);
    bool exportsTable = true;
};

// Named libraries use their permission key as the environment binding. Base
// installs directly into the environment, which must remain writable for exports.
constexpr StandardLibraryDescriptor StandardLibraries[]{
    {"base", installBaseLibrary, false}, {"integer", installIntegerLibrary}, {"bit32", installBit32Library},
    {"math", installMathLibrary},        {"string", installStringLibrary},   {"table", installTableLibrary},
    {"buffer", installBufferLibrary},    {"debug", installDebugLibrary},     {"time", installTimeLibrary},
    {"log", installLogLibrary},          {"utf8", installUtf8Library},       {"json", installJsonLibrary},
    {"codec", installCodecLibrary},      {"random", installRandomLibrary},
};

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
    if (state.getGlobalState().getLanguageProfile() != LanguageProfile::YanGameStrictV1) {
        return;
    }
    const SandboxPolicy& sandbox = state.getGlobalState().getSandboxPolicy();
    for (const auto& library : StandardLibraries) {
        if (sandbox.allowsStandardLibrary(library.permissionKey)) {
            library.install(state, environment);
        }
    }
    // Retain protection of preexisting named tables even when their installer is disabled.
    for (const auto& library : StandardLibraries) {
        if (library.exportsTable) {
            freezeLibrary(state, environment, library.permissionKey);
        }
    }
    environment.protectExistingKeys();
    environment.makeSafeEnvironment();
}

} // namespace Lua
