#pragma once

/** @file standard_library.hpp @brief Product standard-library profile installer. */

namespace Lua {

class LuaState;
class Table;

void installProductStandardLibraries(LuaState& state, Table& environment);

} // namespace Lua
