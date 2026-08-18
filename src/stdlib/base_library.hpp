#pragma once

/**
 * @file base_library.hpp
 * @brief Deterministic product base-library core built on typed native frames.
 */

namespace Lua {

class LuaState;
class Table;

void installBaseCoreLibrary(LuaState& state, Table& environment);

} // namespace Lua
