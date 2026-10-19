#pragma once

/** @file standard_library.hpp @brief 产品标准库配置安装器。 */

namespace luax::core {

class LuaState;
class Table;

void installProductStandardLibraries(LuaState& state, Table& environment);

} // 命名空间 luax::core
