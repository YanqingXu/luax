#pragma once

#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/upvalue.hpp"
#include "gc/garbage_collector.hpp"
#include "gc/root.hpp"
#include "stdlib/native_function.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"
#include <span>
#include <utility>

namespace luax::core {

/** 持有新建的安装根，直到其对象已挂接或发布。 */
template <typename T> class LibraryInstallRoot final {
public:
    template <typename... Args>
    explicit LibraryInstallRoot(GarbageCollector& gc, Args&&... args)
        : object_(gc.createRoot<T>(std::forward<Args>(args)...)), root_(GcRoot::adopt(gc, object_)) {}

    LibraryInstallRoot(const LibraryInstallRoot&) = delete;
    LibraryInstallRoot& operator=(const LibraryInstallRoot&) = delete;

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
    T* object_;
    GcRoot root_;
};

/** 填充由根保护的表；捕获的值在整个安装过程中必须保持可达。 */
inline void installNativeFunctions(LuaState& state, Table* environment, Table& target,
                                   luax::Span<const std::pair<StrView, NativeFunction>> functions,
                                   luax::Span<const Value> upvalues = {}) {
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

/** 在根保护下完成构造，然后发布单个只读库绑定。 */
template <typename Initialize>
void buildNativeLibrary(LuaState& state, Table& environment, StrView name, Initialize&& initialize) {
    auto& global = state.getGlobalState();
    LibraryInstallRoot<Table> library(global.getGC());
    initialize(*library);
    library->makeReadOnly();
    environment.set(Value(global.getStringPool().intern(name)), Value(library.get()));
}

inline void installNativeLibrary(LuaState& state, Table& environment, StrView name,
                                 luax::Span<const std::pair<StrView, NativeFunction>> functions) {
    buildNativeLibrary(state, environment, name,
                       [&](Table& library) { installNativeFunctions(state, &environment, library, functions); });
}

} // 命名空间 luax::core
