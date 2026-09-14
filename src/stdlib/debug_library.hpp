#pragma once

namespace Lua {
class LuaState;
class Table;
void installDebugLibrary(LuaState& state, Table& environment);
} // namespace Lua
