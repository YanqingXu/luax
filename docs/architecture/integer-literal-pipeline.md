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

The public `luax::Runtime` defaults to `yan_game_strict_v1`; compatibility-facing internal `LuaState` and parser construction defaults remain `Lua51CompatV1`. The M1 CLI and the C-ABI differential harness explicitly select the compatibility profile until checked strict integer arithmetic is delivered by `LUX-202`. `RuntimeConfig::languageProfile` is validated at the public boundary. This is only the profile-selector foundation: bytecode profile identity and the complete versioned semantic gate remain `LUX-205`.

## Compiler preservation

`NumericLiteral` is a compiler-owned variant of `LuaNumber`, `LuaInteger`, and the private minimum-magnitude sentinel. The strict pipeline preserves the variant in `NumberExpr` and emits an integer immediate or integer constant without a `double` conversion. Direct unary negation folds exact positive integer literals and maps the sentinel to `INT64_MIN`; other arithmetic and overflow behavior remain the responsibility of `LUX-202`.

The bytecode verifier accepts integer constants, and the bytecode printer renders them as `integer <exact decimal value>`. Regression coverage includes values around `2^53`, `INT64_MIN`, `INT64_MAX`, hexadecimal literals, explicit floating-point syntax, AST/Proto preservation, and public Host-result round trips.

## Private binary chunk v1

New `string.dump` output uses the existing Lua signature and instruction-set version with a Luax-owned payload format:

| Header/constant field | Value | Meaning |
|---|---:|---|
| signature | `\x1bLua` | existing chunk discriminator |
| version | `0x51` | Lua 5.1 instruction-set baseline |
| format | `1` | Luax exact-integer payload v1 |
| marker | `LUX1` | project-local format discriminator |
| integer constant tag | `9` | signed 64-bit integer payload |
| integer payload | 8 bytes | two's-complement bits, little-endian |

The loader continues to accept format `0` Lua 5.1 chunks and the earlier project-local `LC++` marker. Those legacy formats cannot contain tag `9`; the loader rejects such a chunk instead of interpreting the payload under the wrong schema. Format `1` requires the `LUX1` marker. Unsupported constant kinds fail `string.dump` instead of being silently serialized as nil.

The writer always emits format `1`, including when the source was compiled with the compatibility profile. The format currently identifies exact-integer representation capability, not the language profile that produced the Proto. Profile identity and load-time matching are deferred to `LUX-205`.

## Luau research boundary

The pinned Luau reference uses an explicit `i` suffix to construct `AstExprConstantInteger`, then preserves it with an integer constant kind in compiler bytecode. Luax uses that separation only as design inspiration: strict Luax classifies ordinary integer-shaped Lua tokens automatically, retains a Lua 5.1 compatibility profile, and uses its own `LUX1` binary encoding. No Luau source or test was copied.

The normative numeric rules remain [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md). The runtime value identity and public boundary are documented in [exact-integer-values.md](exact-integer-values.md).
