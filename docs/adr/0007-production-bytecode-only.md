# ADR-0007: Verified bytecode-only production loading

Status: Accepted
Date: 2026-08-18

## Context

Compiling source inside a production Actor thread increases attack surface, latency variance, memory peaks and nondeterminism. A game server also needs immutable compatibility metadata, signing and controlled generation rollout.

## Decision

Luax ships separate compiler/tooling and runtime packages. Development tools may compile source; a production YanGameServer consumer links `Luax::Runtime/VM/Host/Bundle` only and cannot call a source compiler.

Production accepts a signed Bundle containing versioned bytecode plus bytecode-format, runtime-contract, language-version, compiler, Host API, capability, state-schema and module-epoch identities and source/bytecode digests. Load order is signature verification, compatibility verification, structural bytecode verification, bounded allocation and generation preload.

The verifier checks opcode, register, constant, upvalue and jump bounds; prototype depth; instruction/stack/result limits; debug metadata; declared capabilities; and arithmetic overflow in size calculations. Unknown versions or unsupported features fail closed. Runtime loading never invokes a parser or compiler.

## Consequences

- Deployment requires an offline, reproducible compiler and signing pipeline.
- Compiler and runtime formats evolve through explicit compatibility gates.
- Source-based REPL and diagnostics remain development-only artifacts.

## Verification

Installed production consumers must fail to link compiler/parser APIs. Corrupt and adversarial bytecode corpora exercise every verifier boundary, Bundle signatures and compatibility hashes are tested, and CI inspects the final link graph for compiler sources.

`LUX-506` implements the product split as compiler-free `Luax::Runtime` and explicit
`Luax::DevelopmentRuntime`. The production loader verifies signature/key, all nine compatibility identities,
epoch and language version, then runs the bounded LUX3 reader/verifier before transactional publication. Source
and raw bytecode providers are rejected without being invoked. The remaining adversarial corpus and loader
fuzz/resource-hardening work is tracked by `LUX-507`.
