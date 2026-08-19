---
status: current
verified_against: include/luax/Error.hpp; include/luax/bind/Overload.hpp; include/luax/bind/Bind.hpp; tests/contract/luax_bind_overload_contract.cpp; tests/contract/compile_fail/bind_empty_overload.cpp; tests/contract/compile_fail/bind_overload_generic_requires_signatures.cpp; tests/contract/compile_fail/bind_overload_member_requires_handle.cpp; tests/packaging/consumer/; tools/verify_bind_component_contract.py
last_checked: 2026-08-19
owner: BIND-105
---

# BIND-105: deterministic overload selection

## Result

`<luax/bind/Overload.hpp>` lowers a non-empty candidate set to the existing move-only `HostFunction`:

```cpp
auto host = luax::bind::overload(
    [](std::int64_t value) { return handleInteger(value); },
    [](std::string value) { return handleString(std::move(value)); },
    [](PlayerId value) { return handlePlayer(value); });
```

Every uniquely describable candidate uses inferred `FunctionTraits`. Generic function objects use one exact signature
per candidate:

```cpp
auto host = luax::bind::overload<
    std::int64_t(std::int64_t),
    std::int64_t(std::string)>(generic, generic);
```

The same signature-list form contextually selects overloaded free-function names. Empty sets, inferred generic
callables, and direct member-function pointers fail at compile time. Member calls remain gated on BIND-300 handles.

## Immutable arity + shape index

Each candidate contributes an immutable registration-time entry containing its arity and a type-specific shape
matcher. The matcher is a compile-time-instantiated function over public `ValueView`, `DecodeContext`, and
`ValueCodec<T>::match`; it owns no VM state, performs no decode, and allocates no per-call candidate container.

Invocation first validates the Host argument limit and call-frame count, then consults only entries with the matching
arity. A candidate is viable only when every argument returns a known `MatchRank`. The score is aggregated without
using registration order:

1. fewer explicit conversions is better;
2. if equal, fewer lossless conversions is better;
3. exact conversions add no penalty;
4. `no_match` rejects the candidate.

This ordering prefers an all-lossless candidate to any candidate requiring an explicit conversion. Candidates such
as `(exact, lossless)` and `(lossless, exact)` have the same score and are deliberately ambiguous; return type is
never used as a tie breaker. Custom codecs must keep their `noexcept match` result consistent with `decode`.

## Fail-closed selection

Selection has four stable outcomes:

| Condition | Result |
|---|---|
| no candidate has the call arity | `invalid_argument` |
| arity exists but every shape rejects | `unsupported_value` |
| exactly one candidate has the best score | decode and invoke that candidate once |
| multiple candidates share the best score | `ambiguous_overload` |

`ambiguous_overload` is an appended public `ErrorCode`; callers never need to parse diagnostic text. Its diagnostic
is bounded by the active `HostCallContext`. No candidate is decoded or invoked until uniqueness is proven, so a tie
cannot publish effects, consume argument-string decode budget, or depend on candidate order.

The selected candidate then reuses BIND-104's left-to-right strict decode, `Result`/`Status` propagation, exception
normalization, and transactional `ReturnSink`. Integer/number conversion, full-width TaggedScalar identity, Host
limits, and tag registration therefore remain identical to the single-function path.

## Evidence and deferred boundary

The direct contract checks all six permutations of exact/lossless/explicit candidates, arity and value shapes,
full-width distinct PlayerId/ActorId tags, cross-argument and duplicate ambiguities, zero decode/invocation on a tie,
generic and overloaded explicit signatures, move-only candidates, tuple/Result returns, and bounded exceptions.
Installed consumers instantiate `overload` using only public Luax targets. Configure-time fixtures freeze the empty,
generic-inference, and member-pointer rejections.

The shape index is immutable and candidate matching itself is allocation-free, but descriptor/callable storage and
native-work/byte charging remain part of BIND-200/LUX-406. BIND-105 does not create a second budget or runtime
boundary. Class handles remain BIND-300; mixed sync/async candidates added by `BIND-401/402` keep the same
order-independent argument ranking, with a distinct descriptor result mode. BIND-403 encodes the selected async
candidate's declared completion type without changing overload selection.
The implementation is Luax-original
and contains no sol2, Lua C API, stack index, registry, GC pointer, or VM-private type.
