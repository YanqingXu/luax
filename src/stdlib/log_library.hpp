#pragma once
namespace Lua {
class LuaState;
class Table;
void installLogLibrary(LuaState&, Table&);
} // 命名空间 Lua
