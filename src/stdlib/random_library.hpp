#pragma once

namespace luax::core {
class LuaState;
class Table;
void installRandomLibrary(LuaState& state, Table& environment);
} // 命名空间 luax::core
