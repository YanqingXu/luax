#pragma once

/** @file buffer_library.hpp @brief Typed deterministic binary-buffer standard library. */

namespace Lua {

class LuaState;
class Table;

void installBufferLibrary(LuaState& state, Table& environment);

} // namespace Lua
