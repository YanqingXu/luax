---
status: current
verified_against: CMakeLists.txt; cmake/LuaxConfig.cmake.in; include/luax/Host.hpp; include/luax/ByteIo.hpp; include/luax/Execution.hpp; src/luax/host.cpp; src/stdlib/; src/runtime/binary_chunk.cpp; src/runtime/execution_policy.hpp; src/luax/runtime.cpp; examples/luax_embedding.cpp; tools/verify_m1_facade_contract.py; tools/verify_m3_host_function_contract.py; tools/verify_m3_typed_stdlib_contract.py; tools/verify_m3_typed_byte_io_contract.py; tools/verify_m3_execution_control_contract.py; tools/verify_m3_no_c_abi_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py; tests/contract/luax_product_symbol_debt.json; tests/packaging/consumer/CMakeLists.txt
last_checked: 2026-08-19
applies_to: Luax M1-M3 product target ownership
---

# Luax 产品目标图

M1 把新产品路径从 YanLua 单体 `lua_core` 中剥离；`LUX-300` 又把 typed Host callback 纳入同一产品图，`LUX-301` 进一步加入产品专用 typed standard-library frame、完整 `integer`/`bit32`、strict base、math、string 和 table 批次，`LUX-302` 把私有 LUX2 codec 归入 VM 并把 typed source/binary orchestration 归入 Runtime，`LUX-303` 再把 typed execution observer/safepoint/cancellation façade 接到 VM execution policy，`LUX-304` 最后把 owned C++ memory resource 和 per-Isolate VM/compiler ledger 接到同一 EngineContext。组件仍选择性复用同源实现文件，但每个文件在产品图中只有一个 owner；产品目标统一以 `LUA_CPP_ENABLE_DEBUGGER=0`、`LUA_CPP_LEGACY_C_ABI=0` 构建，不包含旧 C API、raw hook/panic/allocator callback、`src/lib` 注册层或调试器实现。

```text
Luax::Runtime ──public──► Luax::Host ───────► Luax::Common
      │
      └─link-only───────► Luax::Compiler
                              ├─────────────► Luax::Ast ─────► Luax::Common
                              ├─────────────► Luax::Bytecode ► Luax::Common
                              └─────────────► Luax::VM ──────► Luax::Common/Bytecode
                                                   └────────► Luax::Host
```

`Luax::Common/Ast/Bytecode/VM/Compiler/Host/Runtime` 都是真实静态库；`Host` 拥有 typed `HostFunction` 的产品 translation unit 和公开 SDK 使用要求。全部目标随 `LuaxTargets.cmake` 安装。由于静态库的私有实现依赖仍需参与最终链接，导出文件使用 CMake 的 `LINK_ONLY` 边表达这些依赖，但不会把内部 include 目录暴露给宿主。

## 源码所有权

| 目标 | 当前 M1 owner 范围 | 明确排除 |
|---|---|---|
| `Common` | `src/io` 基础输入与缓冲实现 | API、VM、compiler |
| `Ast` | AST 节点实现 | parser、codegen |
| `Bytecode` | opcode 元数据实现 | verifier、loader、Bundle |
| `VM` | core value/object、GC、VM、trace、private profiled LUX2 codec、私有 runtime services，以及 `src/stdlib` 的 typed frame/base/`integer`/`bit32`/`math`/`string`/`table` 产品切片 | C API、`src/lib` 兼容标准库、debugger、签名 Bundle |
| `Compiler` | lexer、parser、codegen | VM 实现、宿主 API |
| `Host` | `include/luax/Host.hpp` 与 `src/luax/host.cpp` 的 typed callback 边界 | C callback、VM state、栈索引 |
| `Runtime` | `src/luax/runtime.cpp` C++ façade；按 profile 向 module 环境安装产品标准库；协调 typed source provider、verified bytecode load/binary sink 及 per-call execution observer/cancellation | 旧 C API、旧 reader/writer/hook/panic 与 `src/lib` 注册 |

当前 `Runtime` 仍通过 `Compiler` 支持开发期源码执行。M5 必须把 compiler 从生产服务器链接闭包移出；M1 的拆分只确保这个依赖已成为显式、可检查的边。

## C API 删除后的边界

`LUX-305` 已删除 `lua_core`、`LuaCpp::*`、C API 源码/头/consumer/differential、共享 export target
和 native C module loader。CMake 工程只启用 CXX，安装前缀只包含 `LuaxConfig`、7 个静态组件、
`include/luax` 与 CLI。构建树和 installed SDK 的
[精确 debt ledger](../../tests/contract/luax_product_symbol_debt.json) 现在为空。

这仍不是 M3 最终关闭声明：`LUX-306` 负责内部 `ApiCFunction`、`luaopen_*`、
`reinterpret_cast<lua_State*>` 和 trampoline/layout reserve；`LUX-307` 再把当前产品/安装扫描提升为
仓库级零 C ABI Gate 与纯 C consumer 负向编译。删除范围、语义测试替代和 release 边界见
[LUX-305 C API removal](c-api-removal.md)。
