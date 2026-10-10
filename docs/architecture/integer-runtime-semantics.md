# Luax checked integer runtime semantics

Status: Implemented (`LUX-202`)

This document freezes the VM behavior built on the exact value and literal foundations from `LUX-200` and `LUX-201`. The normative decision remains [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md).

## Arithmetic

Under `YanGameStrictV1`, two integer operands use these rules:

| Operator | Result | Exceptional case |
|---|---|---|
| `+`, `-`, `*` | integer | signed 64-bit overflow → `integer_overflow` |
| unary `-` | integer | negating `INT64_MIN` → `integer_overflow` |
| `//` | floor-divided integer | zero divisor → `division_by_zero`; `INT64_MIN // -1` → `integer_overflow` |
| `%` | floor remainder with the divisor's sign | zero divisor → `division_by_zero`; `INT64_MIN % -1` is exactly zero |
| `/` | number | IEEE-754 division, including its non-finite results |
| `^` | number | existing IEEE-754 power behavior |

The checked helpers avoid signed-overflow undefined behavior; no integer operation wraps or silently promotes after overflow. `//` is a `YanGameStrictV1` source extension. It lowers to the appended `IDIV` opcode and uses the conventional `__idiv` metamethod when direct numeric evaluation is unavailable. Appending the opcode after the 38 Lua 5.1 opcodes preserves every existing opcode number.

If one arithmetic operand is integer and the other is number, the integer must be exactly representable as binary64. A successful operation returns number; otherwise the VM raises `precision_loss`. This check is performed only after both operands are known to be numerically convertible, so a nonnumeric operand can still select its metamethod instead of being masked by a premature conversion error.

Strict execution does not coerce strings to numbers. `Lua51CompatV1` retains numeric-string coercion and number-shaped source literals. Exact Host integers in the compatibility VM still use the integer path rather than silently narrowing an ID.

Arithmetic and numeric-for string coercion share the same parser and charge native
work by the input string length. Range errors reported by that parser, including
overflow and underflow, reject the conversion in both paths. Operand diagnostics
use the original conversion result rather than parsing the string a second time.

## Equality, ordering, and table identity

Integer/number equality and table-key identity use the exact conversion rule established by `LUX-200`. Ordering compares the integer against the binary64 value without first converting the integer to binary64. This keeps adjacent values above `2^53` distinct, handles the signed 64-bit boundaries, treats infinities by their mathematical order, and leaves NaN unordered. Positive and negative floating zero retain their IEEE-754 sign bits in constants and values, while remaining equal to each other and to integer zero. They therefore alias as table keys. Constant-table deduplication uses number bit patterns so the representation does not depend on which zero appears first in source.

## Numeric for loops

When initial value, limit, and step are all integers, the loop control value remains integer. The first iteration does not compute an artificial `initial - step`, and later advancement is checked before addition. If the next index would leave the signed 64-bit domain, the loop terminates without wrapping or publishing an out-of-range control value.

If any control operand is number, every integer control operand must convert losslessly and the loop then uses number semantics. Numeric strings are accepted only by `Lua51CompatV1`. A zero step retains the legacy numeric-for behavior and is bounded in production by the execution budget.

## Stable public errors

Internal runtime faults retain a structured `RuntimeFaultKind` through the protected VM boundary. The C++ façade maps them directly to these appended public codes:

- `ErrorCode::integer_overflow`
- `ErrorCode::precision_loss`
- `ErrorCode::division_by_zero`

The mapping never parses diagnostic text. Ordinary type and metamethod failures remain `runtime_error`, and allocation failures remain `resource_limit`.

VM operand-type failures carry an internal typed classification and the failing
operand position. Opcode handlers enrich only that classification with source
variable information. Errors raised by user metamethods retain their original
error object and diagnostic even when their text matches a VM type error.

## Bytecode and profile boundary

`IDIV` is covered by opcode metadata, both dispatch backends, the verifier, debug register-write analysis, and the executable opcode coverage contract. `Lua51CompatV1` rejects `//` in source. Private chunk format `1` can represent the appended opcode, but it still records exact-integer representation capability rather than the producing language profile. Profile identity and load-time mismatch rejection remain `LUX-205`.

## Verification

The public façade contract covers checked operators, floor signs, `/` result type, `2^53` mixed success/failure, exact mixed comparison, NaN, integer and mixed numeric loops, table keys, strict string rejection, compatibility syntax rejection, and stable error codes. The dedicated [M2 boundary matrix](m2-boundary-matrix.md) adds signed-zero representation and the complete integer/ID edge grid. VM unit coverage directly exercises `IDIV`, `__idiv`, opcode registration, verifier acceptance, and fixed metamethod-name initialization.

The pinned Luau commit `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` was consulted for its `IDIV` dispatch, integer library division/modulo boundaries, and numeric-loop organization. Luax does not copy that implementation: Luau's referenced integer add/sub/mul helpers wrap through unsigned arithmetic, while Luax rejects overflow; Luau's main numeric loop remains binary64, while Luax adds an exact integer loop path. Provenance is recorded in [the porting ledger](../../upstream/porting-ledger.md).

## Standard-library continuation

`LUX-203` now carries these VM rules through base/math/string/table/debug, exact diagnostic formatting, and the strict `integer`/`bit32` libraries. See [integer-standard-library-semantics.md](integer-standard-library-semantics.md).

## Deferred work

- `LUX-204` has completed the [TaggedScalar domain-ID foundation](tagged-scalar-domain-ids.md);
- `LUX-205`: complete versioned language-profile and bytecode compatibility gates;
- `LUX-206` has completed the cross-layer boundary and sanitizer matrix;
- `LUX-207` has completed comparison with the pinned Luau integer cases and the [intentional-difference ledger](luau-integer-case-matrix.md).
