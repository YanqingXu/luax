#pragma once

/** @file integer_library.hpp @brief Product typed integer standard library installer. */

namespace Lua {

class LuaState;
class Table;

void installIntegerLibrary(LuaState& state, Table& environment);

} // namespace Lua
