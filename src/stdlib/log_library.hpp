#pragma once
namespace Lua {
class LuaState;
class Table;
void installLogLibrary(LuaState&, Table&);
} // namespace Lua
