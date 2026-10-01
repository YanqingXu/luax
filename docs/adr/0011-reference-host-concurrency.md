# ADR-0011: Bounded concurrency in the local reference host

- Status: Accepted for development; formal verification pending
- Date: 2026-10-01
- Scope: P6 reference host only; refines ADR-0010's host execution model

## Decision

Keep scheduling outside the language core. A generation owns a bounded pool of independent Runtime/Isolate
instances; each instance retains the existing single-pending-continuation contract. One owner performs all VM,
state, Effect and generation operations. Serialize requests for the same PlayerId across generation pools.
Use fixed repository workers and count/byte bounded request, job and completion queues with worker backpressure.

Complete with the full epoch/instance/invocation/request identity. Allocate new instance and invocation IDs
within each session, including repeated preparation and cancelled-request retries. Cancellation releases the VM
frame immediately; detached repository reservations remain bounded until delivery or shutdown.

Coalesce matching in-flight RequestIds and retain successful responses in a bounded FIFO cache. Conflicting
business payloads are rejected. Failures may retry; eviction ends the idempotency window. This is in-memory
idempotency, without durable transaction guarantees.

Use owner logical deadlines from admission, including queued time, and inject that time during replay.
Keep finite instruction/native-work limits for VM turns. Record owner input/output ordering and generation
actions in a separate versioned concurrent schema. Replay uses fresh instances and recorded completions,
without workers or authoritative external Effects. Ordinary serve does not accumulate an event journal;
recorded sessions have finite limits, with automatic rotation deferred.

## Consequences

The public RuntimeV2 API, identity and signed Bundle admission are unchanged. Each slot has private module state;
the reference scripts use explicit host state. Shadow uses private fresh runtimes; rebuilding persistent module
business state from a generation log remains a later local task. Host queue budgets and VM memory ledgers have
separate accounting. Long-running and cross-platform evidence remains open.

The implemented algorithms and limits are described in [reference host scheduling](../architecture/reference-host-scheduling.md).
