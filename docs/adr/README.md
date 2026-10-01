# Luax architecture decision records

The following decisions freeze the product boundary. Changes require a superseding ADR; editing an accepted decision in place is not sufficient.

| ADR | Decision | Status |
|---|---|---|
| [ADR-0001](0001-no-lua-c-abi.md) | No Lua/Luau C embedding ABI | Accepted |
| [ADR-0002](0002-dependency-direction.md) | One-way product and adapter dependency direction | Accepted |
| [ADR-0003](0003-numeric-and-domain-id-semantics.md) | Exact integer, number and domain-ID semantics | Accepted |
| [ADR-0004](0004-owner-thread-and-handle-lifetime.md) | Owner-thread execution and generational handles | Accepted |
| [ADR-0005](0005-result-and-error-model.md) | Stable `Result`/`Error` boundary | Accepted |
| [ADR-0006](0006-structured-async-continuations.md) | Structured suspend/resume/cancel model | Accepted |
| [ADR-0007](0007-production-bytecode-only.md) | Verified bytecode-only production loading | Accepted |
| [ADR-0008](0008-portable-move-only-callbacks.md) | Portable move-only public callbacks | Accepted |
| [ADR-0009](0009-private-free-release-governance.md) | Evidence-enforced promotion for private-free repositories | Accepted |
| [ADR-0010](0010-detached-codec-and-host-catalog.md) | Canonical detached codec and descriptor-derived Host tooling | Accepted; verification pending |
| [ADR-0011](0011-reference-host-concurrency.md) | Bounded local host concurrency, finite idempotency and owner event replay | Accepted; verification pending |
| [ADR-0012](0012-reference-host-multiawait.md) | Generic reference execution steps, per-Await identity and independent external admission | Accepted; verification pending; supersedes ADR-0011 completion/admission rules |

## M0 product identity

- Branch: `main` is the only integration branch; release tags point at immutable commits.
- Version: development uses project version `0.1.0`, but `v0.1.0-core-preview` is not cut until the M3 zero-C-ABI gate passes; the version number alone is not a release promise.
- C++ namespace: all new public types live under `luax`.
- CMake package: the future installed package is `Luax`, with `Luax::Common/Ast/Bytecode/Compiler/VM/Runtime/Host/Bundle` targets as they become real. A target name must not be published before its contract exists.
- Linkage: server-facing Luax product targets are static by default. Shared library support may be reconsidered only after v1 source-compatibility governance; a shared Lua C API is explicitly forbidden.
- Migration target: `Luax::YanLuaBaseline` and legacy `LuaCpp::*` targets are differential-test scaffolding only and must disappear at M3.
