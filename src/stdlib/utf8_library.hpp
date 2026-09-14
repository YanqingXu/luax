#pragma once

/**
 * @file utf8_library.hpp
 * @brief Strict scalar UTF-8 operations, independent of locale and Unicode normalization.
 *
 * All positions are 1-based byte positions; negative positions count from the end.
 * Indices and codepoints must be integer values (no string or number coercion).
 * validate(s) returns true, or false,bad_byte. len(s,i=1,j=-1) returns the scalar
 * count, or nil,bad_byte. Invalid positions/types throw. The bad byte is the start
 * of the invalid sequence, not necessarily its first malformed continuation.
 * len/codepoint select scalar starts in the inclusive byte range [i,j]; a scalar
 * can end after j. i must be in [1,#s+1], j in [0,#s]; an empty range has no values.
 * codepoint(s,i=1,j=i) returns every selected scalar and throws for invalid UTF-8.
 * char(...) constructs scalars; codes(s) returns iterator,s,0 and validates as it
 * advances. offset(s,n,i=(n<0 and #s+1 or 1)) validates the whole string, then
 * returns the nth scalar start from i; n=0 finds the scalar containing byte i.
 * Nonzero n requires i to be a boundary; #s+1 is a valid sentinel boundary.
 * Offsets outside the string return nil. No operation accepts surrogate scalars.
 */

namespace Lua {
class LuaState;
class Table;
void installUtf8Library(LuaState& state, Table& environment);
} // namespace Lua
