# ADR-0005: Stable Result/Error boundary

Status: Accepted
Date: 2026-08-18

## Context

Stack status integers, panic callbacks and uncaught C++ exceptions cannot provide a stable, observable service contract across the YanGameServer adapter.

## Decision

Expected public failures return `luax::Result<T>` with a stable `ErrorCode` and structured `Error`. The minimum error payload is code, phase, message, optional module/source location, causal error, deterministic stop reason and budget snapshot when relevant. Messages aid humans but are not protocol keys.

Public Luax functions and Host callback boundaries do not leak C++ exceptions. Internal exceptions are caught once at the nearest boundary and translated to a documented error; allocation failure maps to the resource model without allocating an unbounded diagnostic. Programmer-contract violations are distinct from script/runtime failures.

Stop reasons such as completed, yielded, cancelled, deadline, instruction limit, native-work limit, memory limit, verifier rejection and runtime fault are stable enums. YanGameServer adapters map them explicitly and preserve unknown future codes.

## Consequences

- Callers cannot rely on exception type names or error strings.
- Error evolution requires compatibility tests and serialization versioning.
- Diagnostics must obey memory, size and redaction budgets.

## Verification

API tests force every error class, Host callbacks throw representative exceptions, OOM paths use emergency storage, and adapter/replay tests round-trip stable codes without parsing messages.
