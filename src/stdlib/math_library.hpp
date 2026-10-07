#pragma once

/** @file math_library.hpp @brief 产品类型化 strict 数学标准库安装器。 */

namespace Lua {

class LuaState;
class Table;

void installMathLibrary(LuaState& state, Table& environment);

} // 命名空间 Lua
