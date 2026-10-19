#pragma once

/** @file string_library.hpp @brief 产品类型化 strict 字符串标准库安装器。 */

namespace luax::core {

class LuaState;
class Table;

void installStringLibrary(LuaState& state, Table& environment);

} // 命名空间 luax::core
