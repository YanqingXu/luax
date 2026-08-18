#pragma once

/** @file table_library.hpp @brief Strict-profile typed table standard library. */

namespace Lua {

class LuaState;
class Table;

void installTableLibrary(LuaState& state, Table& environment);

} // namespace Lua
