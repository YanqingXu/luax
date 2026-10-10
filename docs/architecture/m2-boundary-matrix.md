# Luax M2 exact-value boundary matrix

Status: Implemented (`LUX-206`)

This document is the evidence index for the exact-value boundaries frozen by [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md). It does not replace the value, VM, standard-library, TaggedScalar, or language-version specifications; it binds their previously distributed cases into one repeatable matrix and records what remains outside M2's current product surface.

## Canonical executable matrix

`luax_m2_boundary_matrix` links only `Luax::Runtime` and exercises the public C++ façade under Luax. CTest labels it `luax;m2;numeric;sanitizer-contract`, so the same target is selected by ordinary Windows/Linux runs and sanitizer builds.

| Boundary family | Direct matrix evidence |
|---|---|
| Signed integer representation | Source literals and Host arguments cover `2^53-1`, `2^53`, `2^53+1`, `INT64_MIN`, and `INT64_MAX`; every result must remain the `integer` alternative. |
| Checked integer faults | Add/subtract at both signed ends, multiply, unary negation, and `INT64_MIN // -1` must return `integer_overflow`; integer division and modulo by zero must return `division_by_zero`. |
| Mixed numeric behavior | `2^53` mixed arithmetic succeeds as `number`; `2^53+1` mixed arithmetic returns `precision_loss`; equality and ordering cover both `2^53` neighbors and both signed 64-bit ends. |
| NaN | Equality and every ordering relation remain false; insertion as a table key is rejected with an ordinary runtime error. |
| Signed zero | Source and Host `+0.0`/`-0.0` retain their IEEE-754 sign bits through detached results; division produces signed infinities; equality and table-key identity deliberately alias both zeros. |
| Numeric table keys | Exactly equal integer/number keys alias, while `2^53+1` remains distinct from the rounded binary64 `2^53`. |
| TaggedScalar carrier | Each of the 19 current YanGameServer scalar StrongId types crosses all nine unsigned edge patterns: `0`, `1`, `2^53-1`, `2^53`, `2^53+1`, `INT64_MAX`, `2^63`, `UINT64_MAX-1`, and `UINT64_MAX`. Narrow types apply their declared mask, reject the first out-of-width bit, and equal payloads with different tags remain distinct keys. |
| Detached re-entry | Every TaggedScalar case performs Host → script → table key → detached result and then re-enters the VM from that detached value without changing `(TypeTag, bits)`. |

The unsigned rows are boundary-class coverage, not an impossible enumeration of all `2^64` values. The carrier and equality/hash operations transport the complete 64-bit payload; the selected patterns exercise every transition where a binary64 or signed-integer implementation commonly loses information.

## Serialization evidence

Serialization currently has three distinct meanings and must not be collapsed into one claim:

| Surface | Direct test | Current guarantee |
|---|---|---|
| Proto/private chunk | typed writer/loader and retained compatibility unit cases | `2^53+1`, `INT64_MIN`, and `INT64_MAX` survive Proto → LUX3 → Proto; the frozen header carries the Luax language version and unsupported-version, legacy, or missing-version chunks fail closed. |
| Diagnostic/trace JSON | `Integer Standard Libraries` in `lua_test` | Integer decimal digits and TaggedScalar `(tag, version, fixed-width hexadecimal bits)` are emitted without a JSON binary64 conversion. |
| C++ façade ownership transfer | `luax_m2_boundary_matrix` | Exact integers, signed zeros, and TaggedScalars survive Host input, VM storage, detached output, and detached re-entry. This is value transport, not a persistent wire format. |

Bundle, Effect, replay, and network-response serialization have their own contracts and evidence. They must preserve exact value identities and validate the same language version; passing this numeric matrix alone does not establish every transport guarantee.

## Signed-zero defect closed by the matrix

The first matrix run found that Proto constant deduplication compared binary64 constants by numeric equality. If one function contained both zeros, `+0.0` and `-0.0` shared the first constant slot, making the surviving sign source-order dependent. `ConstantKey` now hashes and compares number constants by their IEEE-754 bit pattern. Runtime equality and table hashing continue to treat the two zeros as the same numeric key; constant representation and runtime value identity intentionally serve different rules.

`Function/Proto Constants` is the direct regression at the constant-pool boundary, while `luax_m2_boundary_matrix` verifies the compiler-to-public-result behavior.

## Platform and sanitizer gate

The required LUX-206 evidence is:

1. Windows Debug: the complete CTest suite, including the canonical matrix and unit serialization cases.
2. WSL GCC Release: the complete CTest suite, proving the same profile and value behavior on a second ABI/toolchain.
3. WSL GCC UBSan: `lua_test` and `luax_m2_boundary_matrix`, proving checked boundary execution has no reported undefined behavior.

At the LUX-206 close on 2026-08-18, Windows Debug passed 53/53 tests, WSL GCC Release passed 46/46, and WSL GCC UBSan passed both selected targets with `halt_on_error=1`.

LUX-207 has completed comparison with the pinned Luau integer corpus and published the [intentional-difference ledger](luau-integer-case-matrix.md). Until the later Bundle/typed-Host/replay links close, this document remains a completed implementation-task evidence index, not a declaration that all M2 exit gates are satisfied.
