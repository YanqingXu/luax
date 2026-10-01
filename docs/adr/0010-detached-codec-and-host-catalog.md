# ADR-0010: Detached binary values and descriptor-derived Host catalog

- Status: Accepted for development; formal verification pending
- Date: 2026-10-01
- Scope: additive `Luax::Host` API and offline tools; existing RuntimeV2 execution contract

## Decision

Expose a versioned canonical binary encoding of existing `TransferValue` trees, preserving exact integer,
floating-point and TypeTag bits under existing limits. Expose bounded, callback-free `HostApiCatalog`
snapshots derived from the same function, namespace, constant and class descriptors used for registration.
Parameter names and descriptions are documentation only. Compatibility bytes omit documentation and source
paths; capability bytes come from the named mask registry. Tools accept structured schema v2 and legacy text v1.

Keep requests, repository work, completion queues, Effect transactions, generation roles and replay policy in
the reference host. Each generation owns its Runtime/Isolate; old continuations keep their original context.
Replay rebuilds each generation from initialization and recorded input order, without exposing VM heap snapshots.

## Consequences

These APIs are explicit host/offline work and do not silently debit VM budgets. Hosts must bound stored records,
queued completions and Effect staging. The codec carries data identity; Runtime remains authoritative for owner,
TypeTag registry, resource limits and production Bundle admission. Existing LUXB/LUX3 wire formats, RuntimeV2
identity and single-pending-continuation contract stay in force. Structured schema v2 gives tools exact signature
shapes while AST lint remains conservative for dynamic values.

The local business demo and development builds establish implementation progress. They do not close CI,
fuzz/sanitizer, endurance, production signing or release gates. See [reference host](../architecture/game-reference-host.md),
[codec](../architecture/transfer-value-codec.md), and [Host tooling](../architecture/host-api-tooling-and-strict-lint.md).
