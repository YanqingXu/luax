# ADR-0006: Structured asynchronous continuations

Status: Accepted
Date: 2026-08-18

## Context

Game scripts must await RPC, repository, timer and actor-message work without blocking an Actor shard. Existing language-versioned resume paths do not form a general lifetime or cancellation model.

## Decision

The only script execution transitions are dispatch, complete, suspend, resume and cancel. A Host function returns either completed values or an explicit `HostSuspend` containing a neutral `AwaitRequest`; it never encodes yield using a magic result count or exception.

A `ContinuationHandle` atomically retains owner identity, actor generation, module epoch, rooted values, deadline, cancellation state and all charged resources. Completion threads submit a pointer-free `TransferValue` to the Actor continuation queue. Only the owner resumes the isolate.

Complete, cancel, timeout, shutdown and old-generation retirement race through a single terminal state machine with exactly one winner. Budgets are inherited across suspension; resume does not silently refill them. Abandoned or losing completions release all retained resources exactly once.

## Consequences

- Potentially blocking Host APIs must suspend or execute outside the owner thread.
- Await kinds remain generic in Luax; YanGameServer maps them to concrete services.
- Hot reload must keep referenced generations resident until continuations resolve or are cancelled.

## Verification

Tests cover synchronous/asynchronous completion, double completion, cancel/timeout/shutdown races, late reply, module retirement, owner-thread resume, retained-byte accounting and repeated cancellation storms.
