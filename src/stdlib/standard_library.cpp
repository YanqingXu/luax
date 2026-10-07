/** @file standard_library.cpp @brief 产品标准库配置安装器。 */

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

// 命名库使用权限键作为环境绑定名。基础库直接安装到
// 环境中，环境必须保持可写以便导出。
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

} // 命名空间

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
    // 即使命名表的安装器被禁用，也要保留对现有命名表的保护。
    for (const auto& library : StandardLibraries) {
        if (library.exportsTable) {
            freezeLibrary(state, environment, library.permissionKey);
        }
    }
    environment.protectExistingKeys();
    environment.makeSafeEnvironment();
}

} // 命名空间 Lua
