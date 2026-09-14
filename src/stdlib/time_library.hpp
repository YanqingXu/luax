#pragma once
namespace Lua {
class LuaState;
class Table;
void installTimeLibrary(LuaState&, Table&);
} // namespace Lua
