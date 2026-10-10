# Runtime V2 compatibility identity

Runtime compatibility version 2 adds the strict product libraries `utf8`, `json`,
`codec`, `random`, `time`, `log` and bounded `debug`. It retains the current language
profile IDs and LUX3/LUXB wire encodings. `Lua51CompatV1` still omits product standard
libraries. Its omission is not evidence for the strict library contracts.

`runtime-v2.json` composes the canonical SHA-256 hashes of `cost-model-v2.json` and
`standard-library-v2.json`. Hash the canonical runtime JSON for the existing
`BundleCompatibility.runtime.hash` field, with `.version = 2`. The wire still has
nine compatibility identities. A Runtime requiring version 2 rejects version 1
policies and signed Bundles before executing their payloads.

The cost descriptor freezes all sources containing native-work charge authority.
The standard-library descriptor additionally freezes the implementation headers,
UTF-8 and JSON helpers, random algorithm, service contracts, resource limits and
bounded diagnostic sources. This catches semantic helper changes even when a
helper delegates its budget charge to its caller.

The private interactive debugger header is also frozen. Moving breakpoint and
stepping state out of `runtime.cpp` must retain source identity coverage for the
safepoint behavior. Structural changes preserve the charge formulas, language
profiles and public API; their reviewed source snapshots still change the composed
Runtime hash. Regenerate local Bundle assets with that hash.

Private Runtime implementation is grouped explicitly by `tools/runtime_facade_sources.py`:
`runtime.cpp` holds the façade and owner access, `runtime_config.cpp` validates configuration,
`runtime_errors.cpp` translates diagnostics and execution failures, and `runtime_continuation.cpp`
owns suspended-frame cleanup and terminal arbitration. Their private headers expose declarations
and state layout only. Both Runtime variants compile all four translation units; configuration,
error and continuation sources remain covered by the V2 identity after extraction.

Native temporary and protected-call results now share independent `GcRoot` ownership.
The root token and collector registration/marking sources remain in the V2 source
inventory so moving ownership logic out of the native-call implementation does not
remove it from the Runtime compatibility identity.

The shared VM operand-error classification, numeric parser and coercion boundary,
and arithmetic/unary/table/numeric-for handlers are also frozen. A delegated
native-work charge does not remove parsing or diagnostic semantics from the
Runtime identity.

Allocation gates inspect this owned source group and the configured target/CTest graph.
Entry-point ownership is exercised by allocation-failure, ledger-attribution and continuation-budget
contracts instead of requiring a fixed number or spelling of local allocator scopes.

The `luax_structured_continuation_contract` compares synchronous and resumed result
types, failure diagnostics and boundary charges. `luax_host_namespace_contract`
injects every upstream registration allocation failure for functions, namespaces
and classes, checking private callback release, descriptor accounting, publication
and same-name retry. `luax_refactor_units` covers compiler scope/assignment rules and
both dispatch backends, including call, tailcall, yield, hook and trace behavior.

Before the first V2 release, after all implementation edits and review are complete:

```text
python tools/verify_cost_model_identity.py --root . --refresh-v2 --print-json
python tools/verify_cost_model_identity.py --root . --print-json
python tools/test_verify_cost_model_identity.py
```

The explicit refresh recomputes the V2 snapshots and both composed hashes. Ordinary
verification is read-only. It rejects an untracked native-work source, changed
standard-library source, stale composition, or a Runtime header selecting the wrong
version. After V2 is published, incompatible behavior or cost changes require a new
version; refresh is not permission to change a published identity in place.

`cost-model-v1.json` and `runtime-v1.json` remain unchanged historical evidence.
Their canonical hashes are checked independently of the current source tree:

```text
python tools/verify_cost_model_identity.py --root . --archive-only
```

Bundle tests retain the old V1 wire fingerprint and signed fixture hash while
checking the new V2 fingerprint, current tool output and rejection by a V2 Runtime.
The tool fixture uses a deterministic illustrative runtime hash; production callers
must supply the canonical hash printed by the identity verifier.
