---
status: current
verified_against: CMakeLists.txt; cmake/LuaxConfig.cmake.in; include/luax/Host.hpp; src/luax/host.cpp; src/stdlib/; src/luax/runtime.cpp; tools/verify_m1_facade_contract.py; tools/verify_m3_host_function_contract.py; tools/verify_m3_typed_stdlib_contract.py; tools/verify_luax_product_symbols.py; tests/packaging/consumer/CMakeLists.txt
last_checked: 2026-08-18
applies_to: Luax M1 product and transitional build target ownership
---

# Luax 产品目标图

M1 把新产品路径从 YanLua 单体 `lua_core` 中剥离；`LUX-300` 又把 typed Host callback 纳入同一产品图，`LUX-301` 的首个垂直切片进一步加入产品专用 typed standard-library frame 和完整 `integer` 库。组件仍选择性复用同源实现文件，但每个文件在产品图中只有一个 owner；产品目标统一以 `LUA_CPP_ENABLE_DEBUGGER=0` 构建，不包含旧 C API、`src/lib` 注册层或调试器实现。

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
| `VM` | core value/object、GC、VM、trace、私有 runtime services，以及 `src/stdlib` 的 typed frame/`integer` 产品切片 | C API、`src/lib` 兼容标准库、debugger |
| `Compiler` | lexer、parser、codegen | VM 实现、宿主 API |
| `Host` | `include/luax/Host.hpp` 与 `src/luax/host.cpp` 的 typed callback 边界 | C callback、VM state、栈索引 |
| `Runtime` | `src/luax/runtime.cpp` C++ façade；按 profile 向 module 环境安装产品标准库 | 旧 C API 与 `src/lib` 注册 |

当前 `Runtime` 仍通过 `Compiler` 支持开发期源码执行。M5 必须把 compiler 从生产服务器链接闭包移出；M1 的拆分只确保这个依赖已成为显式、可检查的边。

## 过渡单体

`lua_core`/`LuaCpp::Lua` 继续从全部 YanLua 基线源码构建，服务于官方 Lua 套件、C API 差分、旧工具和剩余 M3 迁移。兼容目标显式启用 `LUA_CPP_LEGACY_C_ABI=1`；产品 `luax_vm` 显式使用 `0`。过渡单体不在任何 `luax_common/ast/bytecode/vm/compiler/host/runtime` 的链接属性中，`LuaxConfig.cmake` 也不会加载 `LuaCppConfig.cmake`。

关闭 M3 前，仓库安装前缀仍可能同时包含两个 package；这不代表 C ABI 已从仓库清零。可验证的 M1 承诺仅是：只消费 `find_package(Luax)` 和 `Luax::Runtime` 的产品不会解析或链接过渡单体，最终 `luax` 工具不含 Lua/Luau 风格 C ABI 符号。
