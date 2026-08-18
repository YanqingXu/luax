#pragma once

/** @file math_library.hpp @brief Product typed strict math standard library installer. */

namespace Lua {

class LuaState;
class Table;

void installMathLibrary(LuaState& state, Table& environment);

} // namespace Lua
