#pragma once

/** @file intlib.hpp @brief Luax 精确有符号 64 位整数库。 */

namespace Lua {

class LuaState;

void openIntegerLib(LuaState* state);

} // namespace Lua
