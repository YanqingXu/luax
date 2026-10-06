#pragma once

#include "runtime/runtime_services.hpp"
#include "vm/state/lua_state.hpp"

#include <memory>
#include <memory_resource>

namespace LuaTest {

inline std::shared_ptr<std::pmr::memory_resource> testMemoryResource() {
    return {std::pmr::new_delete_resource(), [](std::pmr::memory_resource*) {}};
}

// Bytecode helpers return collector-owned Protos, so keep their context alive
// for the complete test run rather than returning pointers into a local context.
inline Lua::RuntimeServices compilerTestServices() {
    static Lua::EngineContext context(testMemoryResource());
    return context.services();
}

inline void destroyTestState(Lua::LuaState* state) noexcept {
    Lua::LuaOwnedObjectDeleter<Lua::LuaState>{}(state);
}

} // namespace LuaTest
