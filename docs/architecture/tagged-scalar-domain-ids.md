# Luax TaggedScalar domain-ID foundation

Status: Implemented (`LUX-204`)

This document freezes the first production-facing representation and operation boundary for exact Host domain IDs. The normative scalar-family decision remains [ADR-0003](../adr/0003-numeric-and-domain-id-semantics.md).

## Public representation

The C++ façade exposes a value-owned representation with no C ABI dependency:

```cpp
struct TypeTag {
    std::uint32_t id;
    std::uint32_t version;
};

struct TaggedScalar {
    TypeTag type;
    std::uint64_t bits;
};

struct TaggedScalarType {
    TypeTag type;
    std::string name;
    std::uint8_t bitWidth;
};
```

`OwnedValue::taggedScalar` and `ValueView::taggedScalarIf` preserve the pair and all 64 payload bits. The VM stores the same fields as a distinct, non-collectable `ValueType::TaggedScalar`; it never routes the payload through `double` or signed `int64_t`.

## Immutable Host registry

The Host supplies `RuntimeConfig::taggedScalarTypes` before `Runtime::create`. Construction rejects:

- zero tag IDs or versions;
- duplicate `(id, version)` pairs or duplicate schema names;
- non-ASCII schema names outside `[A-Za-z][A-Za-z0-9_.]*`;
- bit widths outside `[1, 64]`;
- per-name, total-name-byte, or entry-count limit violations.

The runtime owns and canonically orders the validated copy. A TaggedScalar argument whose tag is absent from that registry, or whose payload exceeds the registered bit width, is rejected before it enters an isolate; detachment applies the same fail-closed check. Script source, bytecode constants, standard libraries, the CLI, and the transitional C API expose no TaggedScalar constructor. Tag numbers, versions, and widths are generated and owned by the Host API schema; Luax only validates and transports them.

## Script semantics

The permitted operations are intentionally narrow:

- same-tag `==` and `~=` compare all 64 payload bits;
- table keys hash and compare the tag ID, tag version, and payload;
- `type` reports `tagged_scalar` when the base library is present;
- `tostring`, debug views, and traces use deterministic, lossless restricted formatting.

The stable text form is `tagged_scalar<ID@VERSION>:0xBBBBBBBBBBBBBBBB`. Trace JSON preserves structure and emits bits as a fixed-width hexadecimal string rather than an imprecise JSON number.

Different TaggedScalar tags cannot be compared. Ordering, arithmetic, unary negation, length, concatenation, number conversion, and per-type metatable injection are rejected. A TaggedScalar compared with an unrelated non-TaggedScalar retains ordinary unequal-value behavior; this does not erase or convert the ID.

## YanGameServer contract catalog

The `LUX-204` probe is pinned to YanGameServer commit `53f9051bd813b79bb93f93a47eaacde183039740`, file `include/yangame/foundation/StrongId.hpp`. It covers every scalar `StrongId` declared there:

| Backing width | Strong IDs |
|---|---|
| `u64` | `SessionId`, `ConnectionId`, `ConnectionGeneration`, `SessionGeneration`, `MessageSequence`, `ActorId`, `CellId`, `RequestId`, `RouteEpoch`, `TraceId`, `PlayerId`, `NodeId`, `TimerId`, `RuntimeMessageSequence` |
| `u32` | `MessageId`, `ServiceId`, `MethodId`, `SchemaId` |
| `u16` | `SchemaVersion` |

All 19 catalog entries use the same lossless uint64 payload carrier while the registry enforces their declared `u16`, `u32`, or `u64` domain width. The tag numbers in the Luax contract test are schema-fixture assignments, not Luax-owned production constants. Composite YanGameServer records such as `RuntimeMessageId`, `CausationId`, `CorrelationId`, and `ResumeToken` are not scalar `StrongId` aliases and are deliberately excluded; their future schema representation must retain their component structure.

Luax does not include, link, or generate against YanGameServer. The catalog is a read-only compatibility probe, preserving the dependency direction required by ADR-0001.

## Verification and remaining boundary

Direct tests cover registry rejection, Value identity, deterministic formatting, trace serialization, table hashing, metatable rejection, every forbidden VM operator, and Host → script → table key → detached-result transport for all 19 current scalar strong IDs. The dedicated [M2 boundary matrix](m2-boundary-matrix.md) crosses every catalog type with all nine unsigned edge patterns and performs detached re-entry.

`LUX-204` does not claim the complete M2 exit gate. `LUX-206` has closed the current cross-platform runtime boundary matrix, but matching typed `HostFunction` parameters arrive with M3 and Bundle/effect/replay serialization remains in later milestones. Those layers must transport the same `(TypeTag, bits)` identity and fail closed on registry-version mismatch.
