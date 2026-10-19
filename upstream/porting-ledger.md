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
| `src/common/lua_types.hpp` | `VM/include/lua.h` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax appends its internal integer tag after the preserved Lua 5.1 tag prefix; it does not expose the Luau C ABI tag contract. | `Value/Basic Types`; public façade compile contract |
| `include/luax/Memory.hpp` | `VM/include/lua.h`, `VM/src/lmem.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau's numeric running-thread memory category and `memcatbytes` array informed the need for category totals. Luax instead publishes a fixed C++ `MemoryCategory` enum orthogonal to six hierarchy levels, with live/peak/allocation/deallocation/failure fields and no C API or script-selected numeric category. | `luax_resource_metrics_contract`; `luax_m4_resource_metrics_contract`; [resource metrics design](../docs/architecture/resource-category-and-gc-metrics.md) |
| `src/runtime/lua_allocator.hpp` | `VM/include/lua.h`, `VM/src/lmem.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax preserves its existing Runtime/Compiler/Debugger/Host domain value in a C++ PMR extension captured by the allocator; it does not copy Luau's `lua_State`-selected category or allocator ABI. Ordinary third-party PMR resources remain supported. | `luax_hierarchical_memory_contract`; `luax_m4_resource_metrics_contract` |
| `src/luax/hierarchical_memory_resource.cpp` | `VM/src/lmem.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Both update total and category bytes around the same physical allocation. Luax additionally performs transactional six-level hard-limit charging, stores category/scope in an allocation header, counts peak and failures, and reserves Host accounting for LUX-406. No Luau implementation was copied. | `luax_hierarchical_memory_contract`; `luax_resource_metrics_contract`; sanitizer matrix |
| `src/core/value.hpp` | `VM/src/lobject.h`, `VM/src/lvmutils.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax uses a C++ variant and exact mixed integer/number equality per ADR-0003; referenced Luau uses a tagged union and same-tag equality. | `Value/Equality`; `luax_runtime_facade_contract` |
| `src/core/table.cpp` | `VM/src/ltable.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax canonicalizes losslessly integral numbers to the integer hash because mixed numeric keys compare exactly; referenced Luau hashes the distinct tags separately. | `Table/Exact Integer Numeric Keys` |
| `src/compiler/numeric_literal.hpp` | `Ast/include/Luau/Ast.h`, `Ast/src/Parser.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau requires an explicit `i` suffix for its integer AST node; strict Luax automatically classifies integer-shaped decimal/hex tokens and retains a compatibility profile. Luax also uses a private `2^63` magnitude sentinel to preserve `INT64_MIN`. | `Lexer/Number`; `Compiler/Exact Integer Literal Pipeline` |
| `src/compiler/codegen/expression_emitter.cpp` | `Compiler/src/Compiler.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Both pipelines preserve integer AST values into constant tables, but Luax uses its existing Proto/Value representation and profile-aware lowering; no Luau instruction encoding was imported. | `Compiler/Expression Emitter`; `Compiler/Exact Integer Literal Pipeline` |
| `src/bytecode/opcode.hpp`, `src/bytecode/opcode.cpp` | `Common/include/Luau/Bytecode.h`, `Compiler/include/Luau/BytecodeBuilder.h` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | LUX-501 only relocates Luax's inherited Lua 5.1-style opcode ABI into the independent Bytecode owner so Compiler and VM consume it one-way. No Luau opcode numbering, encoding, builder, versioning, or implementation was copied. | `luax_vm_compiler_separation_contract`; linker-map/static separation Gate; [LUX-501 design](../docs/architecture/vm-compiler-separation.md) |
| `src/runtime/binary_chunk_format.hpp`, `src/runtime/binary_chunk.cpp` | `Common/include/Luau/Bytecode.h`, `VM/src/lvmload.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax keeps its Lua 5.1-based instruction lineage and defines its own frozen `LUX3`: fixed little-endian 32-bit wire words/instructions, 64-bit integer tag `9`, 64-bit number bits, buffer tag `11`, required feature byte, and stable 32-bit language-profile ID. It does not copy Luau bytecode versions, varints, loader format, buffer tags, or profile scheme; LUX0/1/2 fail closed without silent migration. | `luax_bytecode_format_contract`; `luax_typed_byte_io_contract`; `fuzz_bytecode_verifier`; header/profile/limit/tamper/generic-userdata rejection |
| `src/runtime/bytecode_verifier.hpp`, `src/runtime/bytecode_verifier.cpp` | `Common/include/Luau/Bytecode.h`, `VM/src/lvmload.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau's versioned bytecode loader informed the fail-closed boundary only. LUX-502 verifies Luax's inherited Lua 5.1-style opcode/RK/pseudo-word model, profiled Proto tree, open-result adjacency and debug metadata with Luax-original checks plus an explicit overflow-safe total-work budget; it copies neither Luau opcode semantics, loader implementation nor validation layout. | `luax_bounded_bytecode_verifier_contract`; `luax_m5_bounded_bytecode_verifier_architecture_contract`; [LUX-502 design](../docs/architecture/bounded-bytecode-verifier.md); sanitizer/fuzz matrix |
| `src/vm/numeric_semantics.hpp` | `VM/src/lintlib.cpp`, `VM/src/lvmexecute.cpp`, `VM/src/lvmutils.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax uses UB-free checked `+ - * unary-`, exact mixed conversion/ordering, and a distinct integer numeric-for path. Referenced Luau wraps integer add/sub/mul through unsigned arithmetic and keeps its main numeric for-loop in binary64. Luax retains floor division/modulo boundary ideas but exposes structured C++ errors and no Luau C ABI. | `luax_runtime_facade_contract`; `VM Dispatch/Arithmetic Handlers Execute Directly`; sanitizer matrix |
| `src/lib/intlib.cpp` | `VM/src/lintlib.cpp`, `tests/conformance/integers.luau` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | Luax uses its C++ native registry, signed-only parsing, checked signed arithmetic, exact-only `tonumber`, strict integer alternatives, and `byteswap`. Referenced Luau uses its C ABI, accepts full-width hexadecimal bit patterns, wraps add/sub/mul, always casts int64 to double, and names byte swap `bswap`. Omitted-base decimal/hex detection and applicable behavior cases were adapted; no implementation was copied. | `Integer Standard Libraries/Luau adopted *`; MSVC and WSL GCC/UBSan; [case matrix](../docs/architecture/luau-integer-case-matrix.md) |
| `src/lib/bitlib.cpp` | `VM/src/lbitlib.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax requires the integer alternative and implements shifts, masks, rotations, counts, and byte swap with C++23 unsigned/bit primitives. Referenced Luau accepts number-coercible inputs through its C API. No implementation was copied. | `Integer Standard Libraries`; existing stdlib regressions |
| `tests/unit/stdlib/test_integerlib.cpp` | `tests/conformance/integers.luau` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | Cases are expressed through the Luax C++ test harness without Luau syntax or VM dependencies. Checked overflow, signed-only parsing, exact-only `tonumber`, explicit-base prefix rejection, and `byteswap` deliberately differ; buffer/native/JIT cases are deferred. | `Integer Standard Libraries/Luau adopted construction and parsing`; `Luau adopted arithmetic and ordering`; `Luau adopted bit-pattern operations` |
| `tests/unit/compiler/test_lexer_number.cpp` | `tests/conformance/integers.luau`, `Compiler/src/Compiler.cpp`, `tests/Compiler.test.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | This is a negative compatibility case: Luax rejects Luau's `i` suffix, `_` separators, and binary literals, while automatically classifying ordinary decimal/hex integer-shaped tokens under its strict profile. | `Lexer Number/Luau integer literal syntax is rejected`; [case matrix](../docs/architecture/luau-integer-case-matrix.md) |
| `src/runtime/execution_policy.hpp` | `VM/src/lvmexecute.cpp`, `VM/src/lstrlib.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau interrupt checks informed the need for one recurring VM/native decision point. Luax uses a C++ policy with stable cancellation/deadline/budget priority, typed owner-thread observer events, separate native accounting, and no C hook, `lua_State`, callback userdata, or preemption. | `luax_execution_control_contract`; `luax_unified_safepoint_contract`; `luax_m4_unified_safepoint_contract` |
| `src/vm/state/execution_state.cpp` | `VM/src/lvmexecute.cpp` (`VM_CHECK_GC`) | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau's repeated interrupt/GC checks informed placement only. Luax retains its own collector and routes automatic collection through a shared absolute GC-work baseline so registration/barrier work and coroutine execution are counted once; it does not copy Luau GC debt or interrupt ABI. | `luax_unified_safepoint_contract`; sanitizer matrix; [unified safepoint design](../docs/architecture/unified-execution-safepoints.md) |
| `tests/contract/luax_unified_safepoint_contract.cpp` | `tests/conformance/interrupt.luau` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | The infinite-loop interrupt and repeated-request behavior are expressed through the Luax C++ observer/weak-handle API. The Luax case additionally checks owner-thread acquisition, coalescing, close expiry, native events, and exact GC absolute deltas; no Luau syntax, C API, debugger state, or implementation is imported. | `luax_unified_safepoint_contract`; `luax_m4_unified_safepoint_contract` |
| `src/core/table.hpp`, `src/core/table.cpp` | `VM/src/linit.cpp`, `VM/src/lapi.cpp`, `VM/src/lobject.h` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luau safeenv/readonly flags informed the fail-closed boundary. Luax retains its allocator-owned hybrid Table, protects concrete module keys, separates trusted/verified export publication from ordinary mutation, and throws C++ RuntimeError; it does not copy Luau layout, C API, globals import cache, or implementation. | `luax_sandbox_buffer_contract`; `luax_m4_sandbox_buffer_contract`; [LUX-405 design](../docs/architecture/safe-module-environments-and-buffers.md) |
| `src/core/userdata.hpp`, `src/core/userdata.cpp` | `VM/src/lobject.h`, `VM/src/lapi.cpp`, `tests/Conformance.test.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax adds stable TypeTag, a 64-bit capability identity, and C++ destructor/mark callbacks to its existing allocator-owned full userdata. It exposes no lua_State, raw public pointer, arbitrary tag mutation, shared ownership, or Luau userdata layout. | `luax_tagged_userdata_contract`; sanitizer matrix |
| `src/core/buffer.hpp`, `src/stdlib/buffer_library.cpp` | `VM/src/lbuffer.cpp`, `VM/src/lbuflib.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | inspiration | Luax represents buffers as reserved-tag allocator-owned userdata and uses typed NativeCallFrame callbacks. It fixes 0-based/little-endian behavior, strict integer-vs-number inputs, native-work charging, and copy-owned Host transfer; it imports neither Luau GC layout, C API, vector intrinsics, nor bytecode constants. | `luax_sandbox_buffer_contract`; installed consumer; sanitizer matrix |
| `tests/contract/luax_sandbox_buffer_contract.cpp` | `tests/conformance/safeenv.luau`, `tests/conformance/buffers.luau` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | Readonly mutation and buffer bounds/endianness behaviors are translated to the public C++ Runtime contract. Luax additionally tests compiler/verifier policy, `_G` bypass rejection, per-module Host capabilities, protected binding collisions, public byte limits, and Host copy semantics; no Luau test text or harness is copied. | `luax_sandbox_buffer_contract`; `luax_m4_sandbox_buffer_contract` |
| `tests/internal/luax_tagged_userdata_contract.cpp` | `tests/Conformance.test.cpp` | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | adapted | The tagged-userdata lifecycle idea is expressed through Luax EngineContext/GC roots and verifies capability identity, child tracing, and exactly-once C++ destruction. It does not use Luau's C API, tag registry, light userdata, or layout. | `luax_tagged_userdata_contract`; `luax_m4_sandbox_buffer_contract` |

## Luax-original M5 tools

`src/common/sha256.*`, `src/tools/tool_support.*`, `src/tools/luaxc_main.cpp`,
`src/tools/luax_bytecode_main.cpp`, `tests/contract/verify_luax_bytecode_tools.py` and
`tools/verify_m5_deterministic_bytecode_tools.py` are Luax-original clean-room files. SHA-256 follows the published
algorithm constants and bit operations without third-party source; the CLI syntax, create-new publication, fixed chunk identity,
canonical summary and disassembly are Luax-owned designs over the existing LUX3 reader/writer/verifier. No Luau CLI,
compiler tool or bytecode printer implementation/test text was copied. Verification is
`luax_deterministic_bytecode_tools_contract`, the architecture Gate, installed package probe and cross-platform digest replay.

For LUX-504, `include/luax/Bundle.hpp`, `src/bundle/manifest.cpp`, `tests/contract/luax_bundle_manifest_contract.cpp`
and `tests/packaging/consumer/bundle_main.cpp` are also Luax-original clean-room files. LUXB v1's nine fixed
version/SHA-256 identities, 488-byte little-endian layout, 424-byte signing prefix, key-id rule and layered
decode/validation/compatibility API were designed from Luax/YanGameServer requirements; no Luau Bundle container,
manifest codec, signing implementation or test text was copied. Verification is `luax_bundle_manifest_contract`,
`luax_m5_bundle_manifest_architecture_contract`, installed `Luax::Bundle` consumption and cross-platform canonical-byte
comparison. LUX-505 adds the separately ledgered Ed25519 implementation and offline key handling below.

## Monocypher-derived Ed25519 implementation

LUX-505 pins Monocypher 4.0.3 commit `ab2b16dd619ad5f6979a4fbe69cfa324a6fcc35f`, which includes the
2026 timing-leak fix. The four files retain the upstream BSD-2-Clause OR CC0-1.0 notice. Adaptation is deliberately
mechanical: `.c/.h` become `.cpp/.hpp`, private includes use the new suffix, and conditional C linkage becomes the
private `luax::core::Crypto::Monocypher` namespace so Luax remains a C++23-only product with zero C ABI. Cryptographic
function bodies are unchanged; the Luax wrapper exposes only fixed-size Ed25519 seed/public-key/signature operations
internally, while the installed SDK exposes public-key Bundle verification and no private-key API.

| Luax path | Upstream path | Upstream SHA-256 | Mode | Verification |
|---|---|---|---|---|
| `src/third_party/monocypher/monocypher.hpp` | `src/monocypher.h` | `fcaf6ed771358bb4f40fba016f6518ae86ec02b1b877d2cc35ad92d3a26fd7b3` | adapted | local adapted SHA-256 `50a56208986e250c9e957ee91dd7936e82a06af5fe7a7361aa98e3a6d21b6640`; LUX-505 static provenance Gate |
| `src/third_party/monocypher/monocypher.cpp` | `src/monocypher.c` | `f1f838cdd483bdebe0df0ff5c5ed60535e496f769c6a2f933ac4c0b114207123` | adapted | local adapted SHA-256 `77e6fa83f8a680a5b928fd8d16ae8eabd3d7ab06a9fa18ef4a70932f760053af`; RFC 8032 + sanitizer |
| `src/third_party/monocypher/monocypher-ed25519.hpp` | `src/optional/monocypher-ed25519.h` | `3a3035181f991a158d0e1c7567258f0bae8ba0f1f23c5512b4a1db1b3c9730ce` | adapted | local adapted SHA-256 `1020082fd21bbedd0fe189b26482fd1e257b6f34468b6886c52a631393674209`; LUX-505 static provenance Gate |
| `src/third_party/monocypher/monocypher-ed25519.cpp` | `src/optional/monocypher-ed25519.c` | `ce0d2f8e32ca8f66398ba5b3456cc74327c3eff14e7b950ce7d57be9025cc453` | adapted | local adapted SHA-256 `0cf31d250fda7eee0e6f5939db5729a479329938a7bf8d7fc3d734ec14f3dc8a`; RFC 8032 + forgery rejection |

Luax-original files `src/bundle/artifact.cpp`, `src/bundle/ed25519.*`, `src/tools/luax_bundle_main.cpp`,
`tests/internal/luax_ed25519_bundle_contract.cpp` and `tests/contract/verify_luax_bundle_tool.py` define the typed wrapper,
container gate and offline CLI. No Monocypher CLI, file format, key-file handling or Bundle design was copied.

## sol2 binding-design reference

sol2 commit `c1f95a773c6f8f4fde8ca3efe872e7286afe4444` is a read-only API and abstraction reference for the optional
`Luax::Bind` workstream. No sol2 source file has been copied into Luax, and sol2 is not a target, package, submodule,
build dependency, or runtime dependency. BIND-101 establishes only a Luax-original component boundary.

`BIND-200` 的 `FunctionDescriptor`、顺序无关 compatibility identity 和共享 Host boundary meter 也是
Luax-original clean-room 实现。研究仍限于 pinned sol2 的 callable/signature 抽象和 protected conversion 体验；
Luax descriptor 使用公开 C++ value shapes，计费进入既有 `ExecutionPolicy` 与 Isolate metrics，不复制 sol2 的
stack traits、registry、Lua C API、usertype storage 或错误处理。验证由 `luax_host_boundary_meter_contract`、
`luax_m4_host_boundary_meter_contract` 和 installed consumer 完成。

`BIND-300` 的 `ClassBuilder`、value-only `ObjectHandle`、opaque Runtime userdata router 与
`RetainedValueHandle` 同样是 Luax-original clean-room 设计。sol2 usertype 仅用于核对 DSL 能力分类；Luax 不复制
其 pointer/reference storage、metatable/registry 实现、ownership policy 或 Lua C API。Luax class member 统一降低到
现有 `HostFunction`，每次访问验证 generation/owner/module epoch/capability，且 retention 只保存无指针身份。
验证由 `luax_bind_class_contract`、三项负向编译、installed consumer、ASan 与 Bind 静态 Gate 完成。

Any future sol2-inspired implementation must state whether it is clean-room inspiration, adapted code, or verbatim
code. Adapted or verbatim material requires a per-file row with upstream paths and blob/commit identity, intentional
semantic differences, preserved notices where applicable, and a Luax-owned verification method in the same change.

## External contract probes

These rows record read-only interface evidence, not imported implementation or a product dependency.

| Luax path | External contract | Commit | Mode | Dependency boundary | Verification |
|---|---|---|---|---|---|
| `tests/contract/luax_runtime_facade.cpp` | YanGameServer `include/yangame/foundation/StrongId.hpp` | `53f9051bd813b79bb93f93a47eaacde183039740` | interface observation | The test mirrors the names and widths of all 19 scalar `StrongId` aliases; Luax does not include or link YanGameServer, and fixture tag numbers are not production schema assignments. | `luax_runtime_facade_contract`; [TaggedScalar design](../docs/architecture/tagged-scalar-domain-ids.md) |
| `tests/contract/luax_m2_boundary_matrix.cpp` | YanGameServer `include/yangame/foundation/StrongId.hpp` | `53f9051bd813b79bb93f93a47eaacde183039740` | interface observation | The test crosses the same 19 observed scalar names and widths with Luax-owned numeric edge patterns; it neither imports implementation nor assigns production tags. | `luax_m2_boundary_matrix`; [M2 boundary matrix](../docs/architecture/m2-boundary-matrix.md) |
