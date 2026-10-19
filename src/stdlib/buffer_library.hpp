#pragma once

/** @file buffer_library.hpp @brief 类型化的确定性二进制缓冲区标准库。 */

namespace luax::core {

class LuaState;
class Table;

void installBufferLibrary(LuaState& state, Table& environment);

} // 命名空间 luax::core
