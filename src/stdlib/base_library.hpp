#pragma once

/**
 * @file base_library.hpp
 * @brief 基于类型化原生栈帧构建的确定性 strict 基础库。
 */

namespace luax::core {

class LuaState;
class Table;

void installBaseLibrary(LuaState& state, Table& environment);

} // 命名空间 luax::core
