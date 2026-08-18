#pragma once

/** @file string_library.hpp @brief Product typed strict string standard library installer. */

namespace Lua {

class LuaState;
class Table;

void installStringLibrary(LuaState& state, Table& environment);

} // namespace Lua
