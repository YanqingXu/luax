# ADR-0003: Exact integer, number and domain-ID semantics

Status: Accepted
Date: 2026-08-18

## Context

YanLua currently stores numeric values as `double`, which cannot round-trip all game IDs above `2^53`. Luau demonstrates a distinct 64-bit integer representation, but Luax needs stricter overflow and domain-type rules suited to deterministic server execution.

## Decision

Luax has three distinct scalar families:

- `integer`: signed `int64_t`, preserved through lexer, AST, constants, bytecode, VM, tables and serialization.
- `number`: IEEE-754 binary64.
- `TaggedScalar`: a stable type tag plus raw `uint64_t` bits for `PlayerId`, `ActorId`, `RequestId`, `SessionId` and other strong IDs. It is not implicitly arithmetic.

`YanGameStrictV1` classifies integral literals as integer and decimal/exponent literals as number. Integer `+`, `-`, `*`, floor division, remainder and negation use checked arithmetic; overflow is `integer_overflow`, never wrap or silent promotion. `/` returns number. Mixed arithmetic requires a lossless conversion or returns `precision_loss`. Equality, ordering and table-key hashing compare mixed numeric values exactly, including values around `2^53`; NaN and signed-zero rules are frozen in the language profile.

`Lua51CompatV1` remains available for compatibility corpora, but profile identity is stored in bytecode and Bundle compatibility metadata. A runtime never silently executes a different profile.

## Consequences

- Language behavior intentionally differs from both stock Lua 5.1 and some Luau integer operations.
- Tagged IDs retain type identity and all 64 bits across Host, script, table, effect and replay boundaries.
- Numeric changes require format-version and compatibility review.

## Verification

The mandatory matrix covers `2^53 +/- 1`, `INT64_MIN/MAX`, all `uint64_t` edge patterns, checked overflow, mixed comparison/arithmetic, NaN, positive/negative zero, table keys and Host/Bundle/replay round trips. The implemented runtime portion and the explicitly deferred persistent-wire surfaces are indexed in [m2-boundary-matrix.md](../architecture/m2-boundary-matrix.md).

The implemented TaggedScalar representation, registry rules, operation boundary, and current YanGameServer scalar-ID catalog are specified in [tagged-scalar-domain-ids.md](../architecture/tagged-scalar-domain-ids.md).
