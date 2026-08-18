---
status: current
verified_against: src/common/number_conversion.hpp; src/vm/numeric_semantics.hpp; src/stdlib/base_library.cpp; src/stdlib/integer_library.cpp; src/stdlib/bit32_library.cpp; src/stdlib/math_library.cpp; src/stdlib/string_library.cpp; src/stdlib/table_library.cpp; src/stdlib/native_call.hpp; src/lib/baselib.cpp; src/lib/intlib.cpp; src/lib/bitlib.cpp; src/lib/mathlib.cpp; src/lib/stringlib.cpp; src/lib/tablelib.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_typed_integer_stdlib_contract.cpp; tests/contract/luax_typed_bit32_stdlib_contract.cpp; tests/contract/luax_bit32_differential.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_math_differential.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_string_differential.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tests/contract/luax_table_differential.cpp; tests/unit/stdlib/test_integerlib.cpp; tools/verify_m3_typed_stdlib_contract.py
last_checked: 2026-08-18
applies_to: exact integer conversion and standard-library semantics
---

# Luax exact integer standard-library semantics

Status: Implemented semantics (`LUX-203`); product `integer`/`bit32`/base/math/string/table typed-frame slices implemented (`LUX-301`)

This document freezes the standard-library and diagnostic behavior built on the exact value, literal, and VM foundations from `LUX-200`–`LUX-202`. The normative numeric decision remains [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md).

## Shared conversion contract

The integer-aware libraries use one internal argument layer rather than calling `LuaState::toNumber()` and narrowing through binary64 independently.

| Requested value | `YanGameStrictV1` | `Lua51CompatV1` |
|---|---|---|
| discrete integer argument | accepts integer directly; a number must be finite, integral, and in range | accepts integer directly; preserves Lua 5.1 truncation and numeric-string coercion |
| inherently binary64 argument | accepts number; converts integer only when exactly representable | same exact integer-to-number guard; numeric strings remain compatible |
| integer-only bit/int argument | accepts only the integer alternative | the library is not opened automatically |
| discrete result or index | integer | number when exactly representable; otherwise integer to prevent data loss |

A lossy integer-to-number conversion raises the structured `precision_loss` runtime fault. NaN, infinity, fractional values, and range failures are rejected before any C++ integer cast. Strict mode never accepts an implicit numeric string as an argument; explicit parsing functions remain available.

## Base library

- `print` and `tostring` format all signed 64-bit integers directly as decimal text.
- `type(integer)` returns `"integer"` in strict mode and the Lua 5.1-compatible `"number"` in compatibility mode.
- `tonumber(integer)` preserves the original integer value. In strict mode, decimal and `0x`/`0X` integer text is parsed directly into `int64_t`, including `INT64_MIN/MAX`; fractional or exponent text remains number.
- `ipairs`, `select("#", ...)`, environment levels, GC controls, and other discrete counts use the shared conversion rule. Strict `ipairs` indexes never pass through binary64.

The legacy C API still presents an internal integer as `LUA_TNUMBER` during the M3 migration. That compatibility bridge is not the Luax product type contract.

## Math library

Integer-preserving paths include `abs`, `floor`, `ceil`, integer `fmod`/`mod`, integer `modf`, `min`, `max`, `random`, and `randomseed`. Checked arithmetic handles `INT64_MIN`, division by zero, and signed division overflow without undefined behavior. `min` and `max` compare mixed integer/number values exactly and return the winning original value.

Functions whose result is inherently binary64—such as trigonometric, logarithmic, exponential, square-root, power, degree, and radian functions—accept an integer only when binary64 can represent it exactly. This makes conversion explicit in the behavior: `integer.tonumber` succeeds for an exactly representable value and raises `precision_loss` otherwise.

`math.random` accepts the complete signed 64-bit interval, including the full `[-2^63, 2^63-1]` span, and returns exact integer results in strict mode.

## String, table, and diagnostics

- Integer format specifiers in `string.format` consume the full 64-bit value; `%d`/`%i` are signed and `%u`/`%o`/`%x`/`%X` use its unsigned bit pattern. Floating specifiers use the guarded binary64 conversion.
- String positions, lengths, bytes, capture positions, replacement counts, and iterator state are discrete integer results in strict mode.
- Table sequence operations construct exact integer keys. `table.concat` formats integer elements without narrowing, `table.maxn` compares mixed numeric keys exactly, and `table.pack.n` is integer in strict mode.
- REPL output, VM diagnostics, debug-library fields, stack formatting, and trace serialization print integer digits directly rather than routing through number formatting.

## `integer` library

The strict profile exposes a Luax-owned, per-module `integer` table. The Luax product implementation now uses [typed standard-library frames](typed-standard-library-frames.md); the YanLua compatibility monolith temporarily retains the legacy stack implementation as a differential baseline. Arithmetic, comparison, and bit-pattern value operands accept only the integer alternative; explicit construction/conversion functions validate their documented source type, and the `fromstring` base is an exact discrete argument.

- construction: `create`, `fromstring`, `tonumber`; omitted-base `fromstring` recognizes decimal and `0x`/`0X`, while an explicit base is restricted to 2–36 and prefix-free;
- checked arithmetic: `neg`, `add`, `sub`, `mul`, `div`, `idiv`, `rem`, `mod`;
- unsigned interpretation: `udiv`, `urem`, `ult`, `ule`, `ugt`, `uge`;
- ordering and selection: `lt`, `le`, `gt`, `ge`, `min`, `max`, `clamp`;
- 64-bit operations: `band`, `bor`, `bxor`, `bnot`, `btest`, shifts, rotates, `extract`, `replace`, zero counts, and `byteswap`;
- constants: `minsigned`, `maxsigned`.

Signed arithmetic is checked and never wraps. Bitwise and unsigned operations interpret the stored integer as a 64-bit two's-complement bit pattern and return that pattern in the integer alternative.

## `bit32` library

The strict profile also exposes a Luax-owned, per-module `bit32` table with 32-bit `band`, `bor`, `bxor`, `bnot`, `btest`, logical/arithmetic shifts, rotations, field extraction/replacement, zero counts, and byte swap. Its product implementation uses the same [typed standard-library frames](typed-standard-library-frames.md), while the YanLua compatibility monolith retains `src/lib/bitlib.cpp` as the differential oracle. Inputs must be integer alternatives; outputs are non-negative integer values in `[0, 2^32-1]`. Shift and mask construction avoid signed shifts and width-sized shifts.

`StandardLibrary::openAll()` intentionally omits `integer` and `bit32` under `Lua51CompatV1`, preserving the default Lua 5.1 global surface. The catalog still permits an explicit host to open either library during migration. The game-server sandbox preset authorizes both, while profile selection controls automatic publication.

## Verification and provenance

`Integer Standard Libraries` covers exact decimal/hex parsing, `2^53+1`, `INT64_MIN/MAX`, checked overflow, floor division, precision-loss errors, signed and unsigned ordering, variadic bit folds, 64-bit formatting, exact table keys, strict numeric-string rejection, bit fields, shifts, rotations, zero counts, and byte swap. Existing base, math, string, table, debug, and catalog suites remain compatibility regressions.

The pinned Luau commit `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` was consulted for the capability surface in `VM/src/lintlib.cpp` and `VM/src/lbitlib.cpp`. `LUX-207` additionally reviewed and selectively adapted `tests/conformance/integers.luau`; the resulting adopt/adapt/reject/defer decisions are frozen in the [Luau integer case matrix](luau-integer-case-matrix.md). Luax does not copy the upstream implementation: it uses C++23 bit operations and its existing native registration layer; it rejects signed arithmetic overflow instead of wrapping; `integer.tonumber` rejects precision loss; and both libraries require true integer alternatives. Provenance is recorded in [the porting ledger](../../upstream/porting-ledger.md).

## Deferred work

- `LUX-204` has completed typed, script-unforgeable [TaggedScalar domain IDs](tagged-scalar-domain-ids.md);
- `LUX-205` has completed profile identity in Proto/private chunks; the Bundle compatibility gate remains in M5;
- `LUX-206` has completed the broader sanitizer and serialization evidence matrix;
- `LUX-207` has completed the differential review and adopted-Luau case matrix;
- `LUX-301`: the complete product `integer`, `bit32`, 17-function strict base, 29-function math, 13-function strict string, and 11-function table vertical slices now use typed C++ call frames; capability-owned base/string omissions and capability/continuation-owned libraries remain in the compatibility monolith only.
