# Luax exact integer value foundation

Status: Implemented value, source-literal, VM, and standard-library foundation (`LUX-200`–`LUX-203`)

Luax represents `integer` and `number` as separate runtime alternatives. An `integer` stores a signed 64-bit value directly; constructing one never passes through `double`. The original Lua 5.1-compatible value tags keep their numeric values, and `ValueType::Integer` is appended as the Luax-owned tag.

## Numeric identity

Mixed `integer`/`number` equality is exact:

- a finite, integral `number` in `[-2^63, 2^63)` compares equal to the matching `integer`;
- a fractional value, NaN, infinity, or out-of-range `number` never compares equal to an `integer`;
- `integer(0)`, `number(+0.0)`, and `number(-0.0)` share numeric identity;
- an integer above `2^53` does not compare equal to a rounded neighboring `number`.

Table hashing follows the same rule. Any `number` that converts losslessly to `int64_t` uses the integer hash, so equal mixed numeric keys always have equal hashes. Dense positive integer keys from either representation share the array part; all other keys retain exact hash-part identity. NaN remains an invalid table key.

## Public boundary

`luax::OwnedValue::integer(std::int64_t)` and `ValueView::integerIf()` carry the exact value through Host arguments and detached results. The CLI exposes the same path as `--integer`; parsing rejects overflow instead of rounding.

The legacy Lua C API is only a differential bridge until M3. It reports an internal integer as `LUA_TNUMBER` to preserve its Lua 5.1 type contract, while `lua_tointeger` reads the exact stored value. Explicit conversion through `lua_tonumber` may still narrow to `double` and is not a Luax product-boundary guarantee.

## Source literals

`YanGameStrictV1` now preserves integer-shaped decimal and hexadecimal literals through the AST, constants, Proto, bytecode verification, printing, and private dump/load format. The exact classification and compatibility behavior are specified in [integer-literal-pipeline.md](integer-literal-pipeline.md).

## Runtime operations

Checked arithmetic, exact mixed ordering, integer numeric-for loops, `//`/`__idiv`, and structured public numeric faults are implemented by `LUX-202`. Their frozen behavior is specified in [integer-runtime-semantics.md](integer-runtime-semantics.md).

Integer-aware standard-library conversion, exact formatting, and the strict `integer`/`bit32` libraries are implemented by `LUX-203`. Their frozen behavior is specified in [integer-standard-library-semantics.md](integer-standard-library-semantics.md).

## Deferred work

The completed value, literal, VM, standard-library, and [TaggedScalar domain-ID](tagged-scalar-domain-ids.md) foundations still leave these tasks:

- `LUX-205` onward: complete language-profile gates, the full boundary matrix, and later typed Host/replay transport.

The normative semantics remain [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md).
