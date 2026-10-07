#pragma once

namespace Lua {
class LuaState;
class Table;
void installJsonLibrary(LuaState& state, Table& environment);
} // 命名空间 Lua
