#pragma once

namespace Lua {
class LuaState;
class Table;
void installJsonLibrary(LuaState& state, Table& environment);
} // namespace Lua
