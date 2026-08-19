---
status: current
verified_against: src/compiler/lexer/lexer.cpp; src/compiler/parser/parser.cpp; src/compiler/codegen/; src/core/function.hpp; src/runtime/binary_chunk.cpp; src/runtime/bytecode_verifier.cpp; src/luax/runtime.cpp; tests/contract/luax_m2_boundary_matrix.cpp; tests/contract/luax_typed_byte_io_contract.cpp
last_checked: 2026-08-19
applies_to: exact signed-integer literals from source through Proto and private LUX3
---

# Luax exact integer literal pipeline

Status: Implemented (`LUX-201`)

This document freezes how an integer-shaped source token remains an exact signed 64-bit value from the lexer through the AST, constant table, Proto, verifier, printer, and Luax private binary chunk. Runtime arithmetic is deliberately outside this task and remains `LUX-202`.

## Language-profile classification

`YanGameStrictV1` classifies a decimal or hexadecimal token as `integer` when all of these conditions hold:

- the token has no decimal point or exponent;
- its non-negative magnitude is at most `2^63`;
- the token otherwise satisfies the existing Lua numeric-token grammar.

Magnitudes from zero through `INT64_MAX` become an exact `LuaInteger`. The magnitude `2^63` is represented in the compiler by a private sentinel so that the source expression `-9223372036854775808` can become `INT64_MIN` without passing through `double`. A positive `2^63` literal is a `number`, because it is outside the signed integer domain. Larger integer-shaped tokens also fall back to the existing number parser. A decimal point or exponent always selects `number`, including `1.0` and `1e0`.

`Lua51CompatV1` retains the Lua 5.1-compatible source behavior: the parser converts all three lexer results—number, exact integer, and the `2^63` sentinel—to `number`. This conversion is intentional and occurs before code generation.

The public `luax::Runtime` defaults to `yan_game_strict_v1`; compatibility-facing internal `LuaState` and parser construction defaults remain `Lua51CompatV1`. The M1 CLI and the C-ABI differential harness explicitly select the compatibility profile. Checked strict integer arithmetic is now delivered by `LUX-202`; bytecode profile identity and the complete versioned semantic gate remain `LUX-205`.

## Compiler preservation

`NumericLiteral` is a compiler-owned variant of `LuaNumber`, `LuaInteger`, and the private minimum-magnitude sentinel. The strict pipeline preserves the variant in `NumberExpr` and emits an integer immediate or integer constant without a `double` conversion. Direct unary negation folds exact positive integer literals and maps the sentinel to `INT64_MIN`; all other checked arithmetic and overflow behavior is specified in [integer-runtime-semantics.md](integer-runtime-semantics.md).

The bytecode verifier accepts integer constants, and the bytecode printer renders them as `integer <exact decimal value>`. Regression coverage includes values around `2^53`, `INT64_MIN`, `INT64_MAX`, hexadecimal literals, explicit floating-point syntax, AST/Proto preservation, and public Host-result round trips.

## Private binary chunk evolution

`LUX-201` introduced the following exact-integer representation in private format v1:

| Header/constant field | Value | Meaning |
|---|---:|---|
| signature | `\x1bLua` | existing chunk discriminator |
| version | `0x51` | Lua 5.1 instruction-set baseline |
| format | `1` | Luax exact-integer payload v1 |
| marker | `LUX1` | project-local format discriminator |
| integer constant tag | `9` | signed 64-bit integer payload |
| integer payload | 8 bytes | two's-complement bits, little-endian |

Those integer tag and fixed-width payload rules remain unchanged. `LUX-205` first added private version `2`, marker `LUX2`, followed by the stable four-byte little-endian language-profile ID. `LUX-302` moved the product read/write path behind typed Host provider/sink APIs. `LUX-500` now supersedes it with frozen version `3` / `LUX3`: fixed little-endian 32-bit wire words, 64-bit integer/number payloads, required feature byte `0x03`, and built-in buffer tag `11`.

Format `0`, `LC++`, format `1`/`LUX1`, and unfrozen format `2`/`LUX2` now fail closed; trusted tooling must recompile source under an explicit profile. Format `3` preserves integer tag `9`, requires `LUX3`, and rejects unknown or runtime-mismatched profile IDs before publishing a module. The complete wire contract is [frozen-bytecode-format.md](frozen-bytecode-format.md), the identity contract is [versioned-language-profiles.md](versioned-language-profiles.md), and the public ownership/verification contract is [typed-byte-io.md](typed-byte-io.md).

## Luau research boundary

The pinned Luau reference uses an explicit `i` suffix to construct `AstExprConstantInteger`, then preserves it with an integer constant kind in compiler bytecode. Luax uses that separation only as design inspiration: strict Luax classifies ordinary integer-shaped Lua tokens automatically, retains a Lua 5.1 compatibility profile, and uses its own `LUX3` binary encoding. `LUX-207` directly freezes `i` suffix, numeric-separator, and binary-literal rejection so a later upstream sync cannot introduce those forms accidentally. The complete comparison is the [Luau integer case matrix](luau-integer-case-matrix.md).

The normative numeric rules remain [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md). The runtime value identity and public boundary are documented in [exact-integer-values.md](exact-integer-values.md).
