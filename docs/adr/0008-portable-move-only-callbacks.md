# ADR-0008: Portable move-only public callbacks

Status: Accepted
Date: 2026-08-23

## Context

Luax requires C++23, but the supported Clang 18/libc++ 18 and AppleClang standard libraries do not provide
`std::move_only_function`. Public Byte I/O, execution-observer, Host and Bind callback aliases used that library
type directly, so an otherwise conforming compiler could not consume the installed SDK.

The callbacks must remain type-erased and move-only. Copyable `std::function`, raw callback ABIs and conditional
public type aliases would weaken the ownership contract or make the installed surface depend on the consumer's
standard-library feature set.

## Decision

Luax publishes `luax::MoveOnlyFunction<Return(Arguments...)>` and its `noexcept` signature specialization in
`<luax/MoveOnlyFunction.hpp>`. The wrapper is movable, non-copyable, nullable, supports move-only captures and
preserves the no-throw callable constraint for `noexcept` signatures. Public callback aliases use this one type on
all supported toolchains.

This is an explicit pre-1.0 source API adjustment. Ordinary callers that pass lambdas, function objects or
move-only captures require no migration. Code that named or asserted the previous exact
`std::move_only_function` alias type must use the corresponding Luax callback alias or
`luax::MoveOnlyFunction` instead. Luax continues to make no cross-toolchain C++ binary ABI promise.

The wrapper currently owns each non-empty target through one allocation. That allocation remains in the existing
Host/default-allocation inventory; the replacement does not change script-side charging or add script-triggered
callback construction. A future small-object optimization may change the implementation without changing this
source contract.

The replacement does not alter instruction or native-work charges. Cost-model source normalization treats the old
standard-library spelling and the portable Luax spelling of the frozen Bind resolver as the same pricing input, so
the existing `CostModelV1` and composed `RuntimeV1` hashes remain exact. A real pricing change still requires an
identity update.

## Consequences

- Clang 18/libc++ 18, AppleClang and MSVC consume the same public callback types.
- Public headers no longer require library support for `std::move_only_function`.
- Exact-type source checks against the former standard-library alias require the migration described above.
- The current implementation may allocate where a particular standard library previously used small-object
  storage; allocation inventory and performance evidence remain required gates.

## Verification

The dedicated contract covers move-only capture, move construction and assignment, swap, reset, invocation and
`noexcept` constraints. Existing Host, Bind, Byte I/O and execution contracts exercise the migrated aliases; the
installed-package contract requires the new header. GCC, Clang/libc++, AppleClang and MSVC CI compile the same
surface, while the cost-model verifier proves the canonical hashes did not rotate.
