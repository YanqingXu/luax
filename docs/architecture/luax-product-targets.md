---
status: current
verified_against: CMakeLists.txt; cmake/LuaxConfig.cmake.in; include/luax/Host.hpp; include/luax/ByteIo.hpp; src/luax/host.cpp; src/stdlib/; src/runtime/binary_chunk.cpp; src/luax/runtime.cpp; examples/luax_embedding.cpp; tools/verify_m1_facade_contract.py; tools/verify_m3_host_function_contract.py; tools/verify_m3_typed_stdlib_contract.py; tools/verify_m3_typed_byte_io_contract.py; tools/verify_m3_no_c_abi_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py; tests/contract/luax_product_symbol_debt.json; tests/packaging/consumer/CMakeLists.txt
last_checked: 2026-08-19
applies_to: Luax M1 product and transitional build target ownership
---

# Luax 产品目标图

M1 把新产品路径从 YanLua 单体 `lua_core` 中剥离；`LUX-300` 又把 typed Host callback 纳入同一产品图，`LUX-301` 进一步加入产品专用 typed standard-library frame、完整 `integer`/`bit32`、strict base、math、string 和 table 批次，`LUX-302` 则把私有 LUX2 codec 归入 VM 并把 typed source/binary orchestration 归入 Runtime。组件仍选择性复用同源实现文件，但每个文件在产品图中只有一个 owner；产品目标统一以 `LUA_CPP_ENABLE_DEBUGGER=0` 构建，不包含旧 C API、`src/lib` 注册层或调试器实现。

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
| `Runtime` | `src/luax/runtime.cpp` C++ façade；按 profile 向 module 环境安装产品标准库；协调 typed source provider、verified bytecode load 与 binary sink | 旧 C API、旧 reader/writer 与 `src/lib` 注册 |

当前 `Runtime` 仍通过 `Compiler` 支持开发期源码执行。M5 必须把 compiler 从生产服务器链接闭包移出；M1 的拆分只确保这个依赖已成为显式、可检查的边。

## 过渡单体

`lua_core`/`LuaCpp::Lua` 继续从全部 YanLua 基线源码构建，服务于官方 Lua 套件、C API 差分、旧工具和剩余 M3 迁移。兼容目标显式启用 `LUA_CPP_LEGACY_C_ABI=1`；产品 `luax_vm` 显式使用 `0`。过渡单体不在任何 `luax_common/ast/bytecode/vm/compiler/host/runtime` 的链接属性中，`LuaxConfig.cmake` 也不会加载 `LuaCppConfig.cmake`。

关闭 M3 前，仓库安装前缀仍可能同时包含两个 package；这不代表 C ABI 已从仓库清零。可验证的产品承诺是：只消费 `find_package(Luax)` 和 `Luax::Runtime` 不会解析或链接过渡单体；public/install headers 与 CMake metadata 不暴露 C ABI；七个组件、CLI 和 typed embedding 都受构建树扫描，安装后的组件和 CLI 会被再次扫描。

扫描采用 [精确 debt ledger](../../tests/contract/luax_product_symbol_debt.json)，不是通配豁免。当前 Windows `dumpbin` 仅在 `VM` 归档看到旧 hook/native-module token，最终 CLI/示例零命中；GCC `nm -C` 还会在最终产物的反混淆 C++ 签名中看到旧 `lua_State`/`lua_Debug` 类型。owner 与清零条件见 [M3 核心边界复审](m3-core-boundary-review.md)。这些债务由 `LUX-303/305/306` 关闭，清单为空后才可进入 `LUX-307` 的最终仓库级 Gate。
