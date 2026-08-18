#pragma once

/**
 * @file runtime_diagnostics.hpp
 * @brief VM-owned formatting for Lua source locations and runtime diagnostics.
 */

#include "common/types.hpp"

namespace Lua {

class LuaState;

/** Format a Lua chunk name for a human-readable diagnostic. */
[[nodiscard]] Str luaChunkId(StrView source);

/** Prefix a runtime message with the nearest active Lua source location. */
[[nodiscard]] Str runtimeErrorWithLocation(LuaState* state, StrView message);

/** Return `chunk:line: ` for the Lua caller at a relative error level. */
[[nodiscard]] Str errorSourcePrefix(LuaState* state, LuaInteger level);

} // namespace Lua
