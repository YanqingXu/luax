# ADR-0012: Generic execution steps and per-Await identity in the reference host

- Status: Accepted for development; formal verification pending
- Date: 2026-10-01
- Scope: P7 local reference host; supersedes ADR-0011's completion identity and external admission rules

## Decision

Keep the RuntimeV2 public API, signed Bundle admission, inherited budgets and one pending continuation per
Isolate. An internal owner-only driver consumes dispatch and every resume, returning suspension or detached
terminal values/errors. The reward adapter owns response validation and invocation Effects. Release the slot
and PlayerId lock, and commit or discard staged Effects, only at terminal completion.

Extend completion identity to `(epoch, InstanceId, InvocationId, AwaitSeq, RequestId)`. Execution starts with
AwaitSeq zero; every actual suspension increments it from one. Index reservations by invocation and round,
then check the full identity. Old completions cannot resume or release a newer round. Request retries allocate
new invocations. Limit actual suspensions to a configurable 1–1024 rounds, default 64; exceeding the limit
cancels the frame with `await_round_limit` and discards Effects.

Acquire a slot and execute before reserving external work. A free slot can therefore run a synchronous request
while external capacity is full. Suspended invocations enter a bounded AwaitQueued queue and retain their slot,
generation and player lock. Older waits receive capacity first. Charge complete Await identity, validated payload
and detached snapshot; reject an individually oversized or unsupported request, and wait on aggregate pressure.
TTL covers admission, both queues and every round. Resume never replenishes VM budgets.

Route Repository work by repository/operation handlers. Workers receive detached requests, snapshots and
identities only. Route bounded Timer work on the owner, with `timer.wait_ms` exposed through
`AsyncReturn<void>` and a separate capability. Cancelled Repository work retains its reservation until actual
delivery or shutdown; owner Timer cancellation removes both timer and reservation immediately. RPC,
ActorMessage and unknown Repository operations fail explicitly in this local host.

Use `luax.reference.concurrent` v2 only, recording every wait identity, operation, admission state, completion
and logical time. Reject v1 explicitly. Replay creates no workers or autonomous Timer completions and compares
outputs immediately after each recorded input. Diagnostics include event, RequestId, InvocationId, AwaitSeq
and field path. Preserve the independent sequential-record mode. Entrypoint is part of the request fingerprint.

## Consequences

Driver and scheduler code are shared by the reference executable and dynamic CTest through an internal target;
they are not an installed scheduler API. The example Timer descriptor changes the example Host API hash, so
catalog and signed assets must be rebuilt together. RuntimeV2 identity and public ABI are unchanged.

Authoritative state remains explicit in the host. Shadow uses private fresh instances and local provider values;
rebuilding persistent module state remains later work. P8 businesses, installed consumption, real network/database
integration and formal stability evidence remain outside P7. Local Linux and Windows contracts support the
development status “implemented; verification pending”.

Implementation and limits: [reference host scheduling](../architecture/reference-host-scheduling.md).
Build, demonstration, and contract-test commands: [reference example](../../examples/game_reference/README.md#开发合同测试).
