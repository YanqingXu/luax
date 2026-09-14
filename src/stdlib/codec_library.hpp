#pragma once

/**
 * @file codec_library.hpp @brief Strict deterministic hexadecimal and Base64 codecs.
 * encode functions accept a string or buffer and return a string; decode accepts
 * a string and returns a buffer. Hex output is lowercase; decoding accepts either
 * case and requires even length. Standard Base64 uses +/ and mandatory canonical
 * padding. Base64url uses -_ and forbids padding. Decoders reject whitespace,
 * mixed alphabets, misplaced padding and nonzero unused tail bits. Empty inputs
 * roundtrip. All inputs are binary bytes, with no UTF-8 interpretation or I/O.
 */

namespace Lua {
class LuaState;
class Table;
void installCodecLibrary(LuaState& state, Table& environment);
} // namespace Lua
