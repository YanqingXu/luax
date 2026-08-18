# ADR-0002: One-way product and adapter dependency direction

Status: Accepted
Date: 2026-08-18

## Context

Luax, YanGameServer and game-net-core need tight behavioral integration without becoming a cyclic monolith. VM code must not acquire game, actor, transport or business-domain knowledge.

## Decision

The dependency graph is fixed:

```text
Luax                         -> C++ standard/platform dependencies only
game-net-core                -> no Luax or YanGameServer dependency
YanGameServer runtime ports  -> no Luax or game-net implementation headers
YanGameServer adapters/luax  -> Luax + YanGameServer script contracts
YanGameServer adapters/game_net -> game-net-core + gateway contracts
```

Luax expresses generic runtime concepts: isolate, module, host call, transfer value, continuation, budget, cancellation and effect payload. YanGameServer owns Actor scheduling, capabilities, strong domain IDs, state migration, Effect interpretation and replay policy. game-net-core owns transport, framing, sessions, bounded delivery and backpressure; its network threads never invoke or resume scripts.

## Consequences

- Product repositories remain independently buildable and releasable.
- Integration-specific code and type conversions live in YanGameServer adapters.
- Cross-repository compatibility uses versioned descriptors, hashes and installed-package consumers, not internal headers.

## Verification

CI inspects link graphs and installed headers, builds standalone consumers, and runs the end-to-end route `TCP -> GameCommand -> Actor ingress -> ExecutionCell -> Luax -> Effect/reply` without a reverse dependency.
