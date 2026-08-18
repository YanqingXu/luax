#pragma once

/**
 * @file base_library.hpp
 * @brief Deterministic strict-profile base library built on typed native frames.
 */

namespace Lua {

class LuaState;
class Table;

void installBaseLibrary(LuaState& state, Table& environment);

} // namespace Lua
