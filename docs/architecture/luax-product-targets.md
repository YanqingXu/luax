---
status: current
verified_against: CMakeLists.txt; cmake/LuaxConfig.cmake.in; include/luax/Host.hpp; include/luax/bind/Bind.hpp; include/luax/bind/Function.hpp; include/luax/bind/FunctionTraits.hpp; include/luax/bind/Overload.hpp; include/luax/bind/ValueCodec.hpp; include/luax/bind/ReturnCodec.hpp; include/luax/ByteIo.hpp; include/luax/Execution.hpp; include/luax/Memory.hpp; include/luax/Metrics.hpp; src/bytecode/opcode.hpp; src/bytecode/opcode.cpp; src/luax/host.cpp; src/luax/hierarchical_memory_resource.cpp; src/luax/memory_budget_group.cpp; src/stdlib/; src/runtime/binary_chunk.cpp; src/runtime/execution_policy.hpp; src/luax/runtime.cpp; examples/luax_embedding.cpp; tests/contract/luax_bind_surface_contract.cpp; tests/contract/luax_bind_function_traits_contract.cpp; tests/contract/luax_bind_value_codec_contract.cpp; tests/contract/luax_bind_function_contract.cpp; tests/contract/luax_bind_overload_contract.cpp; tests/contract/luax_memory_resource_contract.cpp; tests/contract/luax_resource_metrics_contract.cpp; tests/internal/luax_vm_compiler_separation_contract.cpp; tools/verify_bind_component_contract.py; tools/verify_m1_facade_contract.py; tools/verify_m3_host_function_contract.py; tools/verify_m3_typed_stdlib_contract.py; tools/verify_m3_typed_byte_io_contract.py; tools/verify_m3_execution_control_contract.py; tools/verify_m4_hierarchical_memory_contract.py; tools/verify_m4_resource_metrics_contract.py; tools/verify_m5_vm_compiler_separation.py; tools/verify_m3_no_c_abi_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py; tests/packaging/consumer/CMakeLists.txt; tests/packaging/pure_c_consumer/CMakeLists.txt
last_checked: 2026-08-19
applies_to: Luax M1-M5 and BIND-101 product target ownership
---

# Luax 产品目标图

M1 把新产品路径从 YanLua 单体 `lua_core` 中剥离；`LUX-300` 又把 typed Host callback 纳入同一产品图，`LUX-301` 进一步加入产品专用 typed standard-library frame、完整 `integer`/`bit32`、strict base、math、string 和 table 批次，`LUX-302` 把私有 bytecode codec 归入 VM 并把 typed source/binary orchestration 归入 Runtime，`LUX-500` 冻结该 codec 为 LUX3，`LUX-501` 再把共享 opcode ABI 从 Compiler 物理目录迁入独立 Bytecode owner，并证明 `Luax::VM` 的源码、include 与链接闭包不依赖 Compiler/AST。`LUX-303` 把 typed execution observer/safepoint/cancellation façade 接到 VM execution policy，`LUX-304` 把 owned C++ memory resource 和 per-Isolate VM/compiler ledger 接到同一 EngineContext，`LUX-401` 又把它扩展为可跨 Runtime 共享的六层账本。LUX-306 已删除 legacy ABI feature switch、raw callback alternative 和 `src/lib` 注册层；LUX-402 又退役从未进入本图的旧 debugger 工作区及其条件 feature switch，产品只保留 typed trace/serializer。`BIND-101` 现增加可选、header-only 的 `Luax::Bind`，它只建立在 typed Host 边界上。

```text
Luax::Bind ──INTERFACE──► Luax::Host ─────────► Luax::Common
Luax::Runtime ──public──► Luax::Host ───────► Luax::Common
      │
      └─link-only───────► Luax::Compiler
                              ├─────────────► Luax::Ast ─────► Luax::Common
                              ├─────────────► Luax::Bytecode ► Luax::Common
                              └─────────────► Luax::VM ──────► Luax::Common/Bytecode
                                                   └────────► Luax::Host
```

`Luax::Common/Ast/Bytecode/VM/Compiler/Host/Runtime` 都是真实静态库；`Luax::Bind` 是独立 `INTERFACE` target。`Host` 拥有 typed `HostFunction` 的产品 translation unit 和公开 SDK 使用要求，Bind 只增加 public templates/header 使用要求。全部目标随 `LuaxTargets.cmake` 安装。由于静态库的私有实现依赖仍需参与最终链接，导出文件使用 CMake 的 `LINK_ONLY` 边表达这些依赖，但不会把内部 include 目录暴露给宿主。

## 源码所有权

| 目标 | 当前 M1 owner 范围 | 明确排除 |
|---|---|---|
| `Common` | `src/io` 基础输入与缓冲实现 | API、VM、compiler |
| `Ast` | AST 节点实现 | parser、codegen |
| `Bytecode` | `src/bytecode/opcode.hpp/.cpp` 的共享指令 ABI 与元数据实现 | lexer、parser、AST、codegen、verifier、loader、Bundle |
| `VM` | core value/object、GC、VM、trace、frozen private profiled LUX3 codec、私有 runtime services，以及 `src/stdlib` 的 typed frame/base/`integer`/`bit32`/`math`/`string`/`table`/`buffer` 产品切片 | C API、`src/lib` 兼容标准库、交互式 debugger、签名 Bundle |
| `Compiler` | lexer、parser、codegen | VM 实现、宿主 API |
| `Host` | `include/luax/Host.hpp` 与 `src/luax/host.cpp` 的 typed callback 边界 | C callback、VM state、栈索引 |
| `Bind` | `include/luax/bind/` 的可选 C++23 template 工作流；BIND-101 建立 target，BIND-102 增加 strict inferred/explicit callable traits，BIND-103 增加 RuntimeConfig 有界的精确 ValueCodec/return codec，BIND-104 增加现有 HostFunction lowering 与 protected `callAs`，BIND-105 增加顺序无关且歧义 fail-closed 的 deterministic `overload` | sol2、Lua C API、VM/GC/compiler 私有头、第二套 runtime boundary |
| `Runtime` | `src/luax/runtime.cpp` C++ façade；按 profile 向 module 环境安装产品标准库；协调 typed source provider、verified bytecode load/binary sink 及 per-call execution observer/cancellation | 旧 C API、旧 reader/writer/hook/panic 与 `src/lib` 注册 |

`LUX-501` 的 [VM 与 Compiler 分离合同](vm-compiler-separation.md) 已证明 VM-only consumer 不拉入 Compiler、Ast 或 Runtime archive。当前 `Runtime` 仍通过 `Compiler` 支持开发期源码执行；生产配置与源码拒绝由 `LUX-506` 负责，不能由 VM-only 证据提前宣称完成。

## C API 删除后的边界

`LUX-305` 已删除 `lua_core`、`LuaCpp::*`、C API 源码/头/consumer/differential、共享 export target
和 native C module loader。`LUX-306` 又删除内部 callback/trampoline/layout reserve 和退役栈式
实现；`LUX-307` 最终删除 symbol debt allowlist，并把仓库/public/install/符号、CXX-only 图、C++
正向与纯 C 负向消费收敛为一个 Gate。删除范围见 [LUX-305 C API removal](c-api-removal.md)、
[LUX-306 internal trampoline removal](internal-trampoline-removal.md) 与
[LUX-307 zero C ABI gate](zero-c-abi-gate.md)。
