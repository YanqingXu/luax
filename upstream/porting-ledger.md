# Luax upstream porting ledger

Status: Active

Baseline: 2026-08-18

Manifest: [manifest.json](manifest.json)

This ledger is the source-of-origin gate for Luax. YanLua history was merged, so every inherited file is traceable through Git to `4ff251ccf45370cd7ddd8b3fe4dfcfeac6cf1a63`. Luau is a pinned reference, not a subtree, submodule, link dependency, or wholesale VM import.

## Origin rules

1. Files already present in the YanLua baseline use Git history as their file-level ledger. Verify one with `git log --follow -- <path>` and `git merge-base --is-ancestor 4ff251ccf45370cd7ddd8b3fe4dfcfeac6cf1a63 HEAD`.
2. Every later Luau-derived product or test file must get one row below in the same change that introduces it. A directory wildcard is not sufficient.
3. `inspiration` means no copyrightable implementation was copied. `adapted` means code or tests were translated and the source paths and commit must be recorded. `verbatim` requires a blob hash and preserved notice.
4. A port must state intentional semantic differences and a Luax-owned verification method. Passing Luau tests alone is insufficient.
5. Files authored specifically for Luax use `luax-original`; files changed from YanLua retain their Git history and add a row only when a second upstream materially contributes.

## Imported baseline

| Luax path | Upstream path | Commit | Mode | Verification |
|---|---|---|---|---|
| Repository tree at merge commit `ccf6dba` | YanLua repository tree | `4ff251ccf45370cd7ddd8b3fe4dfcfeac6cf1a63` | history merge | Git ancestry plus [baseline report](../docs/baselines/yanlua-4ff251c-windows-msvc-release.md) |

The single baseline row is exhaustive because the original commit is a parent of the import merge; it does not rely on a copied snapshot. Per-file provenance remains queryable without maintaining a duplicate generated list.

## Luau-derived file entries

No Luau source file has been copied into the Luax product tree. The feature decisions in [luau-feature-matrix.md](luau-feature-matrix.md) authorize investigation only; they do not authorize unledgered code or test import. Entries marked `inspiration` record behavior and representation research without copied implementation; entries marked `adapted` record Luax-owned implementations or test harnesses derived from a pinned upstream behavior case with intentional differences stated explicitly.

| Luax path | Luau source path(s) | Luau commit | Mode | Intentional differences | Verification |
|---|---|---|---|---|---|
| `src/common/types.hpp` | `VM/include/lua.h` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax appends its internal integer tag after the preserved Lua 5.1 tag prefix; it does not expose the Luau C ABI tag contract. | `Value/Basic Types`; public façade compile contract |
| `include/luax/Memory.hpp` | `VM/include/lua.h`, `VM/src/lmem.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau's numeric running-thread memory category and `memcatbytes` array informed the need for category totals. Luax instead publishes a fixed C++ `MemoryCategory` enum orthogonal to six hierarchy levels, with live/peak/allocation/deallocation/failure fields and no C API or script-selected numeric category. | `luax_resource_metrics_contract`; `luax_m4_resource_metrics_contract`; [resource metrics design](../docs/architecture/resource-category-and-gc-metrics.md) |
| `src/runtime/lua_allocator.hpp` | `VM/include/lua.h`, `VM/src/lmem.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax preserves its existing Runtime/Compiler/Debugger/Host domain value in a C++ PMR extension captured by the allocator; it does not copy Luau's `lua_State`-selected category or allocator ABI. Ordinary third-party PMR resources remain supported. | `luax_hierarchical_memory_contract`; `luax_m4_resource_metrics_contract` |
| `src/luax/hierarchical_memory_resource.cpp` | `VM/src/lmem.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Both update total and category bytes around the same physical allocation. Luax additionally performs transactional six-level hard-limit charging, stores category/scope in an allocation header, counts peak and failures, and reserves Host accounting for LUX-406. No Luau implementation was copied. | `luax_hierarchical_memory_contract`; `luax_resource_metrics_contract`; sanitizer matrix |
| `src/core/value.hpp` | `VM/src/lobject.h`, `VM/src/lvmutils.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax uses a C++ variant and exact mixed integer/number equality per ADR-0003; referenced Luau uses a tagged union and same-tag equality. | `Value/Equality`; `luax_runtime_facade_contract` |
| `src/core/table.cpp` | `VM/src/ltable.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax canonicalizes losslessly integral numbers to the integer hash because mixed numeric keys compare exactly; referenced Luau hashes the distinct tags separately. | `Table/Exact Integer Numeric Keys` |
| `src/compiler/numeric_literal.hpp` | `Ast/include/Luau/Ast.h`, `Ast/src/Parser.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau requires an explicit `i` suffix for its integer AST node; strict Luax automatically classifies integer-shaped decimal/hex tokens and retains a compatibility profile. Luax also uses a private `2^63` magnitude sentinel to preserve `INT64_MIN`. | `Lexer/Number`; `Compiler/Exact Integer Literal Pipeline` |
| `src/compiler/codegen/expression_emitter.cpp` | `Compiler/src/Compiler.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Both pipelines preserve integer AST values into constant tables, but Luax uses its existing Proto/Value representation and profile-aware lowering; no Luau instruction encoding was imported. | `Compiler/Expression Emitter`; `Compiler/Exact Integer Literal Pipeline` |
| `src/runtime/binary_chunk_format.hpp` | `Common/include/Luau/Bytecode.h`, `VM/src/lvmload.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax keeps its Lua 5.1-based private chunk, fixed-width integer tag `9`, and its own `LUX2` format carrying a stable 32-bit language-profile ID. It does not use Luau bytecode versions, varints, loader format, or profile scheme; missing `LUX1` identity now fails closed. | `StringLib/string.dump`; `VM Internal Boundaries/Bytecode Verifier Language Profile Identity`; profile mismatch/tamper rejection |
| `src/vm/numeric_semantics.hpp` | `VM/src/lintlib.cpp`, `VM/src/lvmexecute.cpp`, `VM/src/lvmutils.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax uses UB-free checked `+ - * unary-`, exact mixed conversion/ordering, and a distinct integer numeric-for path. Referenced Luau wraps integer add/sub/mul through unsigned arithmetic and keeps its main numeric for-loop in binary64. Luax retains floor division/modulo boundary ideas but exposes structured C++ errors and no Luau C ABI. | `luax_runtime_facade_contract`; `VM Dispatch/Arithmetic Handlers Execute Directly`; sanitizer matrix |
| `src/lib/intlib.cpp` | `VM/src/lintlib.cpp`, `tests/conformance/integers.luau` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | Luax uses its C++ native registry, signed-only parsing, checked signed arithmetic, exact-only `tonumber`, strict integer alternatives, and `byteswap`. Referenced Luau uses its C ABI, accepts full-width hexadecimal bit patterns, wraps add/sub/mul, always casts int64 to double, and names byte swap `bswap`. Omitted-base decimal/hex detection and applicable behavior cases were adapted; no implementation was copied. | `Integer Standard Libraries/Luau adopted *`; MSVC and WSL GCC/UBSan; [case matrix](../docs/architecture/luau-integer-case-matrix.md) |
| `src/lib/bitlib.cpp` | `VM/src/lbitlib.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax requires the integer alternative and implements shifts, masks, rotations, counts, and byte swap with C++23 unsigned/bit primitives. Referenced Luau accepts number-coercible inputs through its C API. No implementation was copied. | `Integer Standard Libraries`; existing stdlib regressions |
| `tests/unit/stdlib/test_integerlib.cpp` | `tests/conformance/integers.luau` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | Cases are expressed through the Luax C++ test harness without Luau syntax or VM dependencies. Checked overflow, signed-only parsing, exact-only `tonumber`, explicit-base prefix rejection, and `byteswap` deliberately differ; buffer/native/JIT cases are deferred. | `Integer Standard Libraries/Luau adopted construction and parsing`; `Luau adopted arithmetic and ordering`; `Luau adopted bit-pattern operations` |
| `tests/unit/compiler/test_lexer_number.cpp` | `tests/conformance/integers.luau`, `Compiler/src/Compiler.cpp`, `tests/Compiler.test.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | This is a negative compatibility case: Luax rejects Luau's `i` suffix, `_` separators, and binary literals, while automatically classifying ordinary decimal/hex integer-shaped tokens under its strict profile. | `Lexer Number/Luau integer literal syntax is rejected`; [case matrix](../docs/architecture/luau-integer-case-matrix.md) |
| `src/runtime/execution_policy.hpp` | `VM/src/lvmexecute.cpp`, `VM/src/lstrlib.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau interrupt checks informed the need for one recurring VM/native decision point. Luax uses a C++ policy with stable cancellation/deadline/budget priority, typed owner-thread observer events, separate native accounting, and no C hook, `lua_State`, callback userdata, or preemption. | `luax_execution_control_contract`; `luax_unified_safepoint_contract`; `luax_m4_unified_safepoint_contract` |
| `src/vm/state/execution_state.cpp` | `VM/src/lvmexecute.cpp` (`VM_CHECK_GC`) | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau's repeated interrupt/GC checks informed placement only. Luax retains its own collector and routes automatic collection through a shared absolute GC-work baseline so registration/barrier work and coroutine execution are counted once; it does not copy Luau GC debt or interrupt ABI. | `luax_unified_safepoint_contract`; sanitizer matrix; [unified safepoint design](../docs/architecture/unified-execution-safepoints.md) |
| `tests/contract/luax_unified_safepoint_contract.cpp` | `tests/conformance/interrupt.luau` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | The infinite-loop interrupt and repeated-request behavior are expressed through the Luax C++ observer/weak-handle API. The Luax case additionally checks owner-thread acquisition, coalescing, close expiry, native events, and exact GC absolute deltas; no Luau syntax, C API, debugger state, or implementation is imported. | `luax_unified_safepoint_contract`; `luax_m4_unified_safepoint_contract` |

## sol2 binding-design reference

sol2 commit `c1f95a773c6f8f4fde8ca3efe872e7286afe4444` is a read-only API and abstraction reference for the optional
`Luax::Bind` workstream. No sol2 source file has been copied into Luax, and sol2 is not a target, package, submodule,
build dependency, or runtime dependency. BIND-101 establishes only a Luax-original component boundary.

Any future sol2-inspired implementation must state whether it is clean-room inspiration, adapted code, or verbatim
code. Adapted or verbatim material requires a per-file row with upstream paths and blob/commit identity, intentional
semantic differences, preserved notices where applicable, and a Luax-owned verification method in the same change.

## External contract probes

These rows record read-only interface evidence, not imported implementation or a product dependency.

| Luax path | External contract | Commit | Mode | Dependency boundary | Verification |
|---|---|---|---|---|---|
| `tests/contract/luax_runtime_facade.cpp` | YanGameServer `include/yangame/foundation/StrongId.hpp` | `53f9051bd813b79bb93f93a47eaacde183039740` | interface observation | The test mirrors the names and widths of all 19 scalar `StrongId` aliases; Luax does not include or link YanGameServer, and fixture tag numbers are not production schema assignments. | `luax_runtime_facade_contract`; [TaggedScalar design](../docs/architecture/tagged-scalar-domain-ids.md) |
| `tests/contract/luax_m2_boundary_matrix.cpp` | YanGameServer `include/yangame/foundation/StrongId.hpp` | `53f9051bd813b79bb93f93a47eaacde183039740` | interface observation | The test crosses the same 19 observed scalar names and widths with Luax-owned numeric edge patterns; it neither imports implementation nor assigns production tags. | `luax_m2_boundary_matrix`; [M2 boundary matrix](../docs/architecture/m2-boundary-matrix.md) |
