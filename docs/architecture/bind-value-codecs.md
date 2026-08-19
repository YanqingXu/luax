---
status: current
verified_against: include/luax/bind/ValueCodec.hpp; include/luax/bind/ReturnCodec.hpp; tests/contract/luax_bind_value_codec_contract.cpp; tests/contract/compile_fail/bind_raw_pointer_codec.cpp; tests/contract/compile_fail/bind_shared_pointer_codec.cpp; tests/packaging/consumer/bind_main.cpp; tools/verify_bind_component_contract.py
last_checked: 2026-08-19
owner: BIND-103
---

# BIND-103: strict value and return codecs

## Result

`<luax/bind/ValueCodec.hpp>` defines the only public Bind conversion extension point, `ValueCodec<T>`, together with
`MatchRank`, `DecodeContext`, `EncodeContext`, and the transactional `ReturnSink`. `<luax/bind/ReturnCodec.hpp>` adds
return-only flattening for tuples, `Result<T>`, `Status`, and `void`. Both headers are exposed by
`<luax/bind/Bind.hpp>` and remain header-only over public Luax value and Host contracts.

The primary `ValueCodec<T>` is intentionally incomplete. A type is accepted only when its specialization satisfies
`ValueDecodable` and/or `ValueEncodable`; raw pointers, `shared_ptr`, unscoped enums, and other unsupported ownership
forms fail at compile time. Both concepts require the specialization's match/decode/encode operations to be
`noexcept`; extensions must translate expected failures into `Result`/`Status` rather than throw across the Host
boundary. This is a clean-room Luax implementation. No sol2 source was copied or adapted.

## Context and limits

`DecodeContext::fromRuntimeConfig(config)` and `EncodeContext::fromRuntimeConfig(config)` are constrained templates
that read the existing public `RuntimeConfig` fields without adding a Runtime link dependency to `Luax::Bind`.
Contexts borrow `RuntimeConfig::taggedScalarTypes`, so the configuration and its registry storage must outlive the
context. BIND-104 additionally constructs a fresh context from each `HostCallContext`, borrowing the already-bound
Runtime limits and TaggedScalar validator instead of retaining a second configuration snapshot.

The contexts and sink apply the same limits as the typed Host boundary:

- `maxArguments` is checked by `DecodeContext::validateArgumentCount`;
- decoded string bytes are accumulated against `maxArgumentStringBytes`;
- result count and aggregate string bytes are checked against `maxResults` and `maxResultStringBytes`;
- codec messages are truncated to `maxDiagnosticBytes`;
- raw and strong `TaggedScalar` values must exist in `taggedScalarTypes` and fit the registered bit width.

The VM Host bridge applies these limits again at its boundary. That duplication is deliberate: direct codec tests,
future BIND-104 lowering, and hand-written `HostFunction` all fail closed under the same configuration.

## Frozen conversion matrix

| Luax value | C++ codec | Decode and match rule |
|---|---|---|
| `nil` | `nullptr_t`, `monostate` | exact only |
| `boolean` | `bool` | exact only; no numeric truthiness |
| `integer` | signed/unsigned integral up to 64 bits | `int64_t` exact; other widths lossless only after range checking |
| `number` | `double` | exact; an `integer` is accepted only when binary64 represents it exactly |
| `number`/`integer` | `float` | lossless only when binary32 represents the complete value exactly; NaN is not narrowed |
| `string` | `string_view` | borrowed exact view, valid only for the Host callback |
| `string` | `string` | owned copy; allocation failure is structured |
| `tagged_scalar` | `TaggedScalar` | exact registered `(TypeTag,bits)` only |
| any current scalar | `ValueView`, `OwnedValue` | borrowed dynamic view or detached copy with the same limit/registry checks |

`number` never implicitly decodes as an integer, even when its current bit pattern is integral. An integer outside the
target C++ range returns `integer_overflow`; an integer-to-floating or double-to-float narrowing that would change the
value returns `precision_loss`. Unsigned C++ values above `INT64_MAX` cannot encode as Luax `integer`; full-width domain
IDs must use `TaggedScalar`.

`std::optional<T>` maps `nil` to an empty optional and otherwise delegates to `T`. Scoped enums delegate to their
integral underlying type and inherit its range checks; unscoped enums are unsupported. A Host strong ID keeps
`ValueCodec<T>` as its extension point by deriving its explicit specialization from
`TaggedScalarCodec<T, Tag, FromBits, ToBits>`. The helper requires noexcept bit adapters, verifies the exact tag, and
never degrades the ID to an integer.

## Return semantics and transactionality

`ReturnSink` is a non-copyable, non-movable transactional owner of detached `OwnedValue` objects. It validates count,
aggregate string bytes, and TaggedScalar registry membership before publication. Result strings are copied or moved
into owned storage, so returning `string_view` does not retain a Host address.

- `tuple<T...>` flattens left-to-right into multiple results;
- successful `Result<T>` delegates to `T`, while failure preserves the original `Error`;
- successful `Status` and `void` return zero values; failed `Status` preserves its `Error`;
- optional, tuple, and Result delegation use sink checkpoints, so any later conversion failure rolls back earlier
  values and string-byte accounting.

Matching performs no allocation. String detachment and result storage can allocate; allocation failures become
`resource_limit` with `StopReason::memory_limit`. Charging those allocations and conversion work to the invocation
ledger remains BIND-200/LUX-406 work and is not claimed here.

## Deferred boundary

BIND-103 itself does not invoke a callable, manufacture `HostFunction`, implement `callAs`, rank overload candidates,
expose objects, or add asynchronous return protocols. BIND-104 owns typed lowering and equivalence with hand-written
`HostFunction`; BIND-105 now applies `MatchRank` deterministically and fails closed on ties. Object handles and
conversion metering remain gated by BIND-300 and BIND-200 respectively.
