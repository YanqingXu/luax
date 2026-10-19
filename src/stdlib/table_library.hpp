#pragma once

/** @file table_library.hpp @brief strict 配置的类型化表标准库。 */

namespace luax::core {

class LuaState;
class Table;

void installTableLibrary(LuaState& state, Table& environment);

} // 命名空间 luax::core
