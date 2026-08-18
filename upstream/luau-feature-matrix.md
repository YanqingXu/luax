# Luau feature adoption matrix

Status: Accepted for planning

Reference commit: `6dafc0dd9909efe534c825d1b1184644e1f7a4e4`

Rule: reference and selectively port; never link or embed the Luau VM as a product dependency.

`Adopt` preserves the core capability, `Adapt` preserves the idea but changes its contract for Luax, `Defer` requires profiling or a later milestone, and `Reject` is outside the product boundary.

| Capability | Decision | Luau source evidence | Luax destination | Planned verification |
|---|---|---|---|---|
| Compiler/VM target split | Adopt | `CMakeLists.txt`, `Sources.cmake` (`Luau.Compiler`, `Luau.Bytecode`, `Luau.VM`) | `Luax::Compiler`, `Luax::Bytecode`, `Luax::VM`, runtime-only consumer | production link-graph test excludes compiler/parser |
| True `int64_t` value and constants | Adapt | `VM/src/lobject.h`, `VM/src/lvmload.cpp`, `Compiler/src/Compiler.cpp`, integer conformance tests | value model, parser, bytecode, VM, stdlib | `2^53 +/- 1`, int64 limits, mixed comparison, table-key and bundle round trips |
| Safe environment and readonly table | Adapt | `VM/src/linit.cpp`, `VM/src/lapi.cpp`, `VM/src/lobject.h`, `tests/conformance/safeenv.luau` | isolate environment and readonly standard library | mutation-negative tests, module isolation and capability tests |
| Memory categories | Adapt | `VM/src/lmem.h`, `VM/src/lstate.h`, `VM/src/lapi.cpp` | hierarchical allocation ledger mapped to ExecutionCell | category totals, peaks, fail-on-N, close-to-zero and hard-limit tests |
| VM interrupt points | Adapt | `VM/src/lvmexecute.cpp`, `VM/src/lstrlib.cpp`, `tests/conformance/interrupt.luau` | unified safepoint for deadline, cancel, GC assist, debug and sampling | infinite-loop cancellation, deadline, owner resume and interrupt-storm tests |
| Tagged userdata | Adapt | `VM/src/lobject.h`, `VM/src/lapi.cpp`, `tests/Conformance.test.cpp` | typed C++ host objects and versioned tagged scalar registry | wrong-tag rejection, destructor/mark, stale handle and `uint64_t` ID tests |
| Buffer value and library | Adapt | `VM/src/lbuffer.cpp`, `VM/src/lbuflib.cpp`, buffer conformance tests | budgeted `Buffer`/`TransferValue` binary payload | bounds, endianness, allocation, network payload and serialization tests |
| Compile optimization/debug/coverage levels | Adopt | `Compiler/include/Luau/Compiler.h`, compiler CLI/tests | versioned offline compiler options in Bundle header | reproducibility and compatibility matrix per option set |
| Lint and strict module tooling | Adapt | `Analysis/`, `Config/`, CLI lint sources | declaration-driven Luax lint; no full type inference promise | golden diagnostics for globals, capabilities, await, IDs and effects |
| Fastcall, import cache and inline cache | Defer | `Compiler/src/Compiler.cpp`, `VM/src/lvmexecute.cpp` | isolated feature flags after M10 profiles | per-feature correctness corpus plus p50/p95/p99 benchmark gates |
| Full gradual type inference | Defer | `Analysis/` | possible post-v1 project | separate charter, staffing and compatibility plan |
| Native CodeGen/JIT/AOT machine code | Defer | `CodeGen/` | no pre-v1 destination | threat model and profile must justify a new milestone |
| Luau Lua-style C embedding API | Reject | `VM/include/lua.h`, `VM/include/lualib.h` | none | M3 public-header/source/export scan reaches zero Lua ABI symbols |
| Roblox data model and platform APIs | Reject | platform-specific integration outside core Luau VM | none | dependency and installed-SDK scan |
| Wholesale Luau VM source merge | Reject | entire `VM/` tree | none | manifest and dependency graph keep Luau reference-only |

Each future `Adopt` or `Adapt` implementation must add per-file provenance to [porting-ledger.md](porting-ledger.md), pin the same or a deliberately updated commit, and document any semantic divergence in its PR.
