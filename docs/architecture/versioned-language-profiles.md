---
status: current
verified_against: include/luax/Language.hpp; include/luax/Runtime.hpp; include/luax/Isolate.hpp; src/runtime/language_profile.hpp; src/runtime/binary_chunk.cpp; src/runtime/bytecode_verifier.cpp; src/luax/runtime.cpp; tests/contract/luax_runtime_facade.cpp; tests/contract/luax_typed_byte_io_contract.cpp
last_checked: 2026-08-19
applies_to: stable language-profile identities, Proto propagation, and private LUX2 compatibility gates
---

# Luax versioned language profiles

Status: Implemented (`LUX-205` identity and execution gate)

This document freezes the stable identity, propagation, and fail-closed rules for Luax language semantics. The numeric rules remain normative in [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md); production Bundle packaging remains governed by [ADR-0007](../adr/0007-production-bytecode-only.md).

## Stable identities

`LanguageProfile` is a 32-bit wire identity. The high 16 bits identify a semantic family and the low 16 bits identify that family's version. Published values are permanent and cannot be reused or assigned new meaning.

| Public name | Wire ID | Family | Version |
|---|---:|---:|---:|
| `Lua51CompatV1` / `lua51_compat_v1` | `0x00010001` | `1` | `1` |
| `YanGameStrictV1` / `yan_game_strict_v1` | `0x00020001` | `2` | `1` |

The public C++ façade exposes `languageProfileId` and `languageProfileName`. `RuntimeConfig` defaults to `YanGameStrictV1`; compatibility-facing transitional YanLua construction defaults to `Lua51CompatV1`. Unknown values are rejected when a public runtime is created.

A semantic change that can alter parsing, generated instructions, value kinds, operators, standard-library behavior, capabilities, determinism, or observable errors requires either a new profile version or an explicitly compatible specification amendment. Changing the implementation without changing the identity is not allowed to change existing behavior.

## Implemented V1 switches

The current executable distinction covers the M2 numeric language surface:

| Behavior | `Lua51CompatV1` | `YanGameStrictV1` |
|---|---|---|
| integer-shaped source literal | lowered to `number` | preserved as exact `integer` |
| exact signed integer arithmetic | available for Host values | required for integer operands, checked on overflow |
| number/string arithmetic coercion | Lua 5.1-compatible coercion | rejected |
| `//` and `__idiv` | source syntax rejected | enabled with checked floor semantics |
| `integer` and `bit32` libraries | not opened by `openAll` | available when allowed by the sandbox |
| mixed integer/number boundary | compatibility behavior for source numbers | exact comparison and lossless conversion rules |

The broader profile table in `plan.md` remains the target contract for later subsystem milestones. `LUX-405` now implements readonly standard libraries, safe per-module environments, and implicit-global rejection for `YanGameStrictV1`; [the sandbox design](safe-module-environments-and-buffers.md) freezes that profile-specific behavior. Permanently metered Host capabilities, injected time/RNG, Effect-only side effects, Bundle metadata, and replay remain owned by their respective later milestones. Those features must branch on these same identities or introduce a new version. `LUX-205` itself did not claim those later subsystems.

## Compiler and Proto propagation

Code generation stamps the runtime's exact profile on the root `Proto` and every nested `Proto`. The public source-compilation façade then requires a known matching identity and runs the bytecode verifier before publishing a module handle.

The verifier rejects unknown identities and a profile change anywhere within one `Proto` tree. Manually constructed transitional internal test `Proto` objects may remain `Unspecified`; this sentinel is not serializable, is not emitted by the compiler, and is not accepted by a production-facing loader.

The VM checks every specified `Proto` against its owning `GlobalState` immediately before dispatch. This is a defense-in-depth gate for functions that bypass the public façade. A mismatch is a runtime error, never a profile conversion.

## Private chunk v2

The Luax-owned typed Host writer, and the transitional legacy `string.dump` oracle, use the following header extension:

| Field | Value | Meaning |
|---|---:|---|
| Lua signature | `\x1bLua` | existing discriminator |
| instruction baseline | `0x51` | Lua 5.1 instruction layout lineage |
| private format | `2` | profiled exact-integer payload v2 |
| marker | `LUX2` | Luax private format identity |
| profile ID | 4 bytes, little-endian | exact 32-bit `LanguageProfile` wire ID |

The typed writer rejects an unspecified, unknown, cross-runtime, or internally mixed profile tree. The typed loader validates the marker, known profile ID, exact runtime match, resource limits and trailing bytes while constructing a temporarily rooted tree, then runs structural verification before publishing a module. Its public ownership and callback rules are frozen in [typed-byte-io.md](typed-byte-io.md).

Format `0`, the former `LC++` marker, and format `1`/`LUX1` have no profile field. They now fail closed with a missing-profile diagnostic. They remain recognizable only so the loader can reject them deterministically instead of misparsing them as v2. There is no automatic migration because the producing semantics cannot be proven from those bytes; trusted tooling must recompile the original source under an explicit profile.

## Bundle handoff

The future Bundle manifest must carry the same 32-bit profile identity in signed compatibility metadata. Bundle validation must compare it with both the embedded bytecode identity and the selected runtime before structural loading. A different, absent, unknown, or tampered identity is a compatibility failure before execution. Bundle implementation is intentionally deferred to M5 and cannot weaken the v2 chunk rule.

## Verification

Direct tests cover both public profile IDs and names, both profile behaviors, compiler propagation, matching typed write/load, cross-profile loading, cross-profile writing, missing `LUX1` identity, unknown-ID tampering, mixed nested `Proto` trees, the VM mismatch gate, and installation through the real `Luax::Runtime` component graph. The migration-window legacy-writer differential was retired with the YanLua compatibility graph by `LUX-305`/`LUX-306`.
