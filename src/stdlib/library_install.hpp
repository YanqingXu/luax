#pragma once

#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/upvalue.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_function.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"
#include <span>
#include <utility>

namespace Lua {

/** Own a newly created installation root until its object has been attached or published. */
template <typename T> class LibraryInstallRoot final {
public:
    template <typename... Args>
    explicit LibraryInstallRoot(GarbageCollector& gc, Args&&... args)
        : gc_(gc), object_(gc.createRoot<T>(std::forward<Args>(args)...)) {}

    LibraryInstallRoot(const LibraryInstallRoot&) = delete;
    LibraryInstallRoot& operator=(const LibraryInstallRoot&) = delete;

    ~LibraryInstallRoot() {
        gc_.removeRoot(object_);
    }

    [[nodiscard]] T* get() const noexcept {
        return object_;
    }
    [[nodiscard]] T* operator->() const noexcept {
        return object_;
    }
    [[nodiscard]] T& operator*() const noexcept {
        return *object_;
    }

private:
    GarbageCollector& gc_;
    T* object_;
};

/** Populate a rooted table; captured values must remain reachable throughout installation. */
inline void installNativeFunctions(LuaState& state, Table* environment, Table& target,
                                   std::span<const std::pair<StrView, NativeFunction>> functions,
                                   std::span<const Value> upvalues = {}) {
    auto& global = state.getGlobalState();
    auto& gc = global.getGC();
    for (const auto& [name, callback] : functions) {
        LibraryInstallRoot<Function> function(gc, callback);
        function->setEnv(environment);
        for (const Value& value : upvalues) {
            LibraryInstallRoot<Upvalue> upvalue(gc, value);
            function->addUpvalue(upvalue.get());
        }
        target.set(Value(global.getStringPool().intern(name)), Value(function.get()));
    }
}

/** Build completely while rooted, then publish one readonly library binding. */
template <typename Initialize>
void buildNativeLibrary(LuaState& state, Table& environment, StrView name, Initialize&& initialize) {
    auto& global = state.getGlobalState();
    LibraryInstallRoot<Table> library(global.getGC());
    initialize(*library);
    library->makeReadOnly();
    environment.set(Value(global.getStringPool().intern(name)), Value(library.get()));
}

inline void installNativeLibrary(LuaState& state, Table& environment, StrView name,
                                 std::span<const std::pair<StrView, NativeFunction>> functions) {
    buildNativeLibrary(state, environment, name,
                       [&](Table& library) { installNativeFunctions(state, &environment, library, functions); });
}

} // namespace Lua
