#pragma once
#include "core/function.hpp"
#include "core/table.hpp"
#include "core/gc_string.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_function.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"
#include <span>
#include <utility>

namespace Lua {
/** Build completely while rooted, then publish one library binding. */
inline void installNativeLibrary(LuaState& state, Table& environment, StrView name,
                                 std::span<const std::pair<StrView, NativeFunction>> functions) {
    auto& global = state.getGlobalState();
    auto& gc = global.getGC();
    Table* library = gc.createRoot<Table>();
    try {
        for (const auto& [key, callback] : functions) {
            Function* function = gc.createRoot<Function>(callback);
            try {
                function->setEnv(&environment);
                library->set(Value(global.getStringPool().intern(key)), Value(function));
            } catch (...) {
                gc.removeRoot(function);
                throw;
            }
            gc.removeRoot(function);
        }
        library->makeReadOnly();
        environment.set(Value(global.getStringPool().intern(name)), Value(library));
    } catch (...) {
        gc.removeRoot(library);
        throw;
    }
    gc.removeRoot(library);
}
} // namespace Lua
