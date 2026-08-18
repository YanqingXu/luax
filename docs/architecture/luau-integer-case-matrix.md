# Pinned Luau integer case matrix

Status: Implemented (`LUX-207`)

This document records the differential review and selective test adoption from the pinned Luau integer work. It is an evidence ledger, not a declaration that Luax implements the Luau language. The normative Luax rules remain [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md), the [literal pipeline](integer-literal-pipeline.md), the [runtime semantics](integer-runtime-semantics.md), and the [standard-library contract](integer-standard-library-semantics.md).

## Reference boundary

All decisions below refer to Luau commit `6dafc0dd9909efe534c825d1b1184644e1f7a4e4`, as pinned by `upstream/manifest.json`. The reviewed evidence is:

- `tests/conformance/integers.luau`: language, integer-library, table, buffer, formatting, and interpreter/native behavior cases;
- `tests/conformance/integers_regspill.luau`: native-code register allocation and spill stress;
- `VM/src/lintlib.cpp`: integer construction, conversion, arithmetic, ordering, and bit-operation implementation;
- `Compiler/src/Compiler.cpp` and `tests/Compiler.test.cpp`: integer literal and compiler lowering behavior.

Luau remains a source and test reference only. Luax neither links to it nor executes its VM during its product build or tests. Adapted test provenance and the MIT notice are recorded in the [porting ledger](../../upstream/porting-ledger.md) and `THIRD_PARTY_NOTICES.md`.

## Decision vocabulary

| Decision | Meaning |
|---|---|
| Adopt | The observable case is part of the Luax contract with only harness/syntax translation. |
| Adapt | The capability is useful, but the expected result is changed to preserve a normative Luax rule. |
| Existing | Direct Luax evidence already covered the case before `LUX-207`; no duplicate was added. |
| Reject | The behavior conflicts with an accepted Luax language or safety decision. |
| Defer | The behavior belongs to a later planned subsystem that does not exist yet. |

## Case decisions

| Luau case family | Decision | Luax rule and direct evidence |
|---|---|---|
| `i` suffix, `_` separators, binary literals, integer AST annotations | Reject | Strict Luax automatically classifies ordinary decimal/hex integer-shaped tokens and keeps Lua 5.1-compatible source syntax. `Lexer Number/Luau integer literal syntax is rejected` freezes rejection of `123i`, `1_000`, and `0b1010`. |
| Decimal/hex exact literal preservation and signed `INT64_MIN/MAX` | Existing / Adapt | `Compiler/Exact Integer Literal Pipeline` already carries signed int64 through AST, constants, Proto, chunks, and Host results. Positive source magnitudes beyond `INT64_MAX` remain numbers rather than wrapping into signed bit patterns. |
| Integer/number `type`, equality, `rawequal`, and table-key identity | Adapt | Luau keeps integer and number tags unequal. Luax distinguishes their types but aliases mathematically equal mixed numeric values and table keys when conversion is exact; this is required by ADR-0003 and covered by `Value/Equality`, `Table/Exact Integer Numeric Keys`, and the M2 boundary matrix. |
| `integer.create` exact finite conversion and rejection cases | Adopt | Integral, in-range numbers convert; fractional, non-finite, and out-of-range numbers return nil. Covered by `Integer Standard Libraries/Luau adopted construction and parsing`. |
| `integer.fromstring` whitespace, sign, bases 2–36, decimal/hex, and signed boundaries | Adopt / Adapt | Omitted base recognizes decimal and `0x/0X`; an explicit base accepts only digits from that base and rejects prefixes. The domain is signed int64, so positive `0x8000000000000000` through `0xFFFFFFFFFFFFFFFF` return nil instead of becoming negative bit patterns. Invalid explicit bases raise an argument error. |
| `integer.tonumber` | Adapt | Luau casts every int64 to binary64. Luax returns a number only when exact and raises `precision_loss` otherwise; `2^53+1` is a locked rejection case. |
| `neg`, `add`, `sub`, and `mul` ordinary values | Adopt | Exact in-range results are adopted directly. |
| `neg`, `add`, `sub`, and `mul` overflow | Reject / Adapt | Referenced Luau wraps modulo `2^64`. Luax raises structured `integer_overflow` without undefined behavior; adopted boundary inputs assert the opposite expected outcome. |
| Truncated `div`/`rem`, floored `idiv`/`mod`, zero divisors, and `INT64_MIN / -1` | Adopt | Sign rules, division-by-zero errors, overflow errors, and the defined zero remainder/modulo special case are directly covered. |
| `udiv`, `urem`, signed/unsigned comparisons | Adopt | Operands are signed values interpreted as 64-bit patterns for unsigned operations. Both ordering domains have direct cases. |
| Variadic `min`, `max`, and `clamp` | Adopt | Variadic folds, low/high clamp, and reversed-bound rejection are directly covered. |
| Variadic bit folds and identities | Adopt | Empty and multi-operand `band`, `bor`, `bxor`, plus `bnot` and `btest`, have direct cases. |
| Logical/arithmetic shifts and rotations | Adopt | Negative counts reverse shift direction, width-sized shifts are defined, arithmetic right shift is sign-extending, and rotations normalize counts including `INT64_MIN`; all operations use unsigned bit primitives. |
| `extract`, `replace`, field validation, zero counts, and byte swap | Adopt / Adapt | Values and boundary failures are adopted. Luax exposes `byteswap`, following C++23 terminology, rather than Luau's `bswap`; the different name is intentional. |
| `string.format` and `tostring` integer behavior | Existing | Full-width signed/unsigned formatting and exact decimal conversion were already covered by `Integer Standard Libraries/string and table integer paths` and `base and debug formatting`. Luau's `%*` extension is not part of the Luax format contract. |
| Integer table hashing | Existing / Adapt | Exact int64 table-key round trips already have direct evidence. Mixed integer/number keys intentionally alias when equal, unlike Luau's distinct tag identity. |
| Buffer integer read/write and boundary checks | Defer | Luax buffer work is owned by M4 (`LUX-403`). These cases must be reconsidered against the typed, budgeted Luax buffer contract rather than copied early. |
| Native/JIT exits, compiler-native lowering, and integer register spills | Defer | Luax has no JIT in the initial stable scope. `integers_regspill.luau` is catalogued for M10 only if native code generation is later authorized. |

## Implementation result

The comparison exposed one missing applicable behavior: `integer.fromstring` used decimal base 10 when the base argument was omitted, so default `0x/0X` input returned nil even though Luax's shared exact parser already supported safe prefix detection. `LUX-207` now selects auto-detection only for an omitted base. Passing explicit base `0` remains an error, and explicit bases remain prefix-free.

Three focused standard-library tests carry the adopted construction/parsing, arithmetic/ordering, and bit-pattern cases. The lexer test carries the intentional syntax rejection. Existing compiler, VM, table, formatting, M2 boundary, GCC, and UBSan suites remain the surrounding regression evidence.

At the `LUX-207` close on 2026-08-18, Windows Debug passed 53/53 CTest targets, WSL GCC Release passed 46/46, and WSL GCC UBSan passed `lua_test` plus `luax_m2_boundary_matrix` with `halt_on_error=1`.

## Re-review triggers

Re-run this matrix when the pinned Luau commit changes, Luax adds a buffer or native-code subsystem, or ADR-0003 changes integer/number identity, overflow, or signed-domain rules. A pin update must not silently turn a `Reject` or `Defer` row into an implementation requirement.
