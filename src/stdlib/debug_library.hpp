#pragma once

namespace luax::core {
class LuaState;
class Table;
void installDebugLibrary(LuaState& state, Table& environment);
} // 命名空间 luax::core
