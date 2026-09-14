#pragma once

namespace Lua {
class LuaState;
class Table;
void installRandomLibrary(LuaState& state, Table& environment);
} // namespace Lua
