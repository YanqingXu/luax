#pragma once

#include "runtime/runtime_services.hpp"
#include "vm/state/lua_state.hpp"

#include <memory>
#include <memory_resource>

namespace LuaTest {

inline std::shared_ptr<std::pmr::memory_resource> testMemoryResource() {
    return {std::pmr::new_delete_resource(), [](std::pmr::memory_resource*) {}};
}

// 字节码辅助函数返回由收集器拥有的 Proto，因此在整个测试运行期间
// 保持其上下文存活，避免返回指向局部上下文的指针。
inline luax::core::RuntimeServices compilerTestServices() {
    static luax::core::EngineContext context(testMemoryResource());
    return context.services();
}

inline void destroyTestState(luax::core::LuaState* state) noexcept {
    luax::core::LuaOwnedObjectDeleter<luax::core::LuaState>{}(state);
}

} // 命名空间 LuaTest
