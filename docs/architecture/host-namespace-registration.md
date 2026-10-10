# Readonly Host namespace registration

## Intent

YanGameServer's canonical Host operations include structural names such as `db.load_player`,
`rpc.await`, `ctx.reply`, and `Message.LoginRequest`. Publishing those names as flat module keys
would make them unreachable through normal Luax field syntax, while aliases would split descriptor
identity from the single Host API source of truth. `HostNamespace` therefore publishes one bounded,
readonly table whose function descriptors retain the complete `namespace.member` identity.

This is a generic Host SDK facility. It does not know about YanGame actors, messages, repositories,
Effects, or queues and does not alter production Bundle admission.
It is a transactionally published readonly namespace, not a nested aliasing convention.

## Contract

- `HostNamespace` and `HostNamespaceEntry` are move-only registration artifacts. An entry is either
  a `HostFunction` or an immutable non-nil scalar/string/registered `TaggedScalar` constant.
- Namespace and entry names are single bounded segments. A function descriptor is empty or exactly
  the joined canonical name; registration binds the callback to that complete name.
- Namespace count and entry count have explicit `RuntimeConfig` limits. Function descriptor and
  constant storage enter the existing Host descriptor-byte ledger before publication.
- Duplicate entries, malformed names, empty callbacks, invalid signatures, unregistered tagged
  scalars, capacity exhaustion, and descriptor exhaustion fail before the module environment is
  changed.
- Functions and constants are assembled in a private table, the table is made readonly, and one
  trusted environment write is the publication point. Allocation failure destroys every private
  function/table root and permits a clean retry.
- The module owns namespace tables and callbacks. `unload` releases their roots and descriptor
  charge; no namespace callback or constant outlives its module epoch.

Function, namespace and class registration share the private `ModuleHostBinder`
for limits, callback activity, tagged-scalar validation and VM environment
binding. Each registration retains its own validation and publication rules;
`RegistrationTransaction` owns rollback until the environment write succeeds.
The binder destroys a newly rooted function if environment binding fails before
that function can be handed to the transaction.

Module unload and Isolate shutdown use the same `releaseModuleResources` path
for retained values, function/namespace/class roots and Host descriptor accounting.
Their lifecycle entry points retain their own service callbacks, finalizer order
and generation changes.

`tests/contract/luax_host_namespace_contract.cpp` covers exact dotted identity, full-width tagged
scalar functions/constants, structured RPC suspension and owner resume, readonly mutation failure,
duplicate-entry atomic rejection/retry, and module cleanup. Existing top-level bindings remain on
`registerHostFunction`; a canonical name such as `await` is not rewritten into a synthetic table.
