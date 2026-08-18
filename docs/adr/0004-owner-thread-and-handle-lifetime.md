# ADR-0004: Owner-thread execution and generational handles

Status: Accepted
Date: 2026-08-18

## Context

YanGameServer's `ExecutionCell` is the natural single owner of script state. Allowing arbitrary threads or raw GC pointers to reach an isolate would create races with collection, hot reload, cancellation and generation retirement.

## Decision

Each `Isolate` is created, called, resumed, collected and destroyed only by its fixed owner thread/ExecutionCell. It never executes concurrently. Network, RPC, database and timer completions enqueue a transfer message to the owner; they do not touch VM state.

Every public retained handle contains runtime identity, isolate identity, slot generation and module epoch. Validation occurs on every use. Closing a runtime, recycling a slot or retiring a module generation makes old handles fail deterministically. Public handles never contain or reveal raw GC object pointers.

`ValueView` is call-scoped. Values crossing a call or suspension boundary must become an explicitly rooted and budgeted `OwnedValue` or pointer-free `TransferValue`. The only generally cross-thread Luax object is a weak-lifetime `CancellationHandle`, which may request cancellation but may not execute VM work.

## Consequences

- Cross-thread usage is a returned `wrong_thread` error in supported boundaries and an assertion in internal debug-only invariants.
- Adapter queues and transfer values are required for all asynchronous integration.
- Handle tables and module epochs add validation cost accepted in exchange for lifetime safety.

## Verification

Tests cover wrong-thread access, stale generation, cross-runtime/cross-isolate handles, runtime close, old-module retirement, cancellation-after-close and race instrumentation under TSan where supported.
