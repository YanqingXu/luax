#pragma once

/** @file integer_library.hpp @brief 产品类型化整数标准库安装器。 */

namespace luax::core {

class LuaState;
class Table;

void installIntegerLibrary(LuaState& state, Table& environment);

} // 命名空间 luax::core
