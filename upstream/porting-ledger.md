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

No Luau source or test file has been copied or adapted into the Luax product tree. The feature decisions in [luau-feature-matrix.md](luau-feature-matrix.md) authorize investigation only; they do not authorize unledgered code import. The entries below marked `inspiration` record behavior and representation research without copied implementation.

| Luax path | Luau source path(s) | Luau commit | Mode | Intentional differences | Verification |
|---|---|---|---|---|---|
| `src/common/types.hpp` | `VM/include/lua.h` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax appends its internal integer tag after the preserved Lua 5.1 tag prefix; it does not expose the Luau C ABI tag contract. | `Value/Basic Types`; public façade compile contract |
| `src/core/value.hpp` | `VM/src/lobject.h`, `VM/src/lvmutils.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax uses a C++ variant and exact mixed integer/number equality per ADR-0003; referenced Luau uses a tagged union and same-tag equality. | `Value/Equality`; `luax_runtime_facade_contract` |
| `src/core/table.cpp` | `VM/src/ltable.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax canonicalizes losslessly integral numbers to the integer hash because mixed numeric keys compare exactly; referenced Luau hashes the distinct tags separately. | `Table/Exact Integer Numeric Keys` |
