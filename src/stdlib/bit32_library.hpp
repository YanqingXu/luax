#pragma once

/** @file bit32_library.hpp @brief Product typed bit32 standard-library installer. */

namespace Lua {

class LuaState;
class Table;

void installBit32Library(LuaState& state, Table& environment);

} // namespace Lua
