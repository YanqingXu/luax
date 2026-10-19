#pragma once

/** @file bit32_library.hpp @brief 产品类型化 bit32 标准库安装器。 */

namespace luax::core {

class LuaState;
class Table;

void installBit32Library(LuaState& state, Table& environment);

} // 命名空间 luax::core
