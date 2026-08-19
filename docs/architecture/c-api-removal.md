---
status: current
verified_against: CMakeLists.txt; include/luax/; src/luax/; tests/contract/luax_language_semantics_contract.cpp; tests/packaging/consumer/; tests/packaging/pure_c_consumer/; tools/verify_m3_no_c_abi_contract.py; tools/verify_luax_installed_sdk.py; tools/verify_luax_product_symbols.py
last_checked: 2026-08-19
owner: LUX-305
---

# LUX-305：删除 Lua C API 产品面

## 结论

Luax 的构建、安装、测试消费和发布归档现在只有 C++23 产品面。`project(luax)` 只启用 CXX；
安装包只导出 `Luax::*` 静态组件、`include/luax` 头和 `luax` CLI。构建树和 installed SDK 的
产品符号债务清单均为空。

这项结论最初只覆盖 LUX-305 的可消费边界。LUX-306 随后已删除内部 callback alternative、
状态转换、raw hook/panic/allocator callback、`src/lib` 注册图和 `luaopen_*` 遗留测试；证据见
[internal trampoline removal](internal-trampoline-removal.md)。LUX-307 随后已建立最终仓库级扫描和
纯 C consumer 必须编译失败的 [零 C ABI Gate](zero-c-abi-gate.md)。

## 已删除的兼容图

- 实现：`src/api/lapi.cpp`、`src/api/lauxlib.cpp`；
- 公开 C 头：`lua.h`、`lauxlib.h`、`lualib.h`、`lua_runtime.h`；
- 构建/安装：`lua_core`、`LuaCpp::Lua`、`LuaCpp::Shared`、`lua_public_api_shared`、
  `LuaCppConfig.cmake`、`.def`/version-script export 清单；
- 消费与差分：纯 C/C++ C-API consumer、Lua 5.1 C differential probe、各 typed 能力的 C API
  differential executable；
- 扩展加载：native-module registry、公开 native-module host/fixture 和 `luaopen_*` 动态加载
  测试；
- 旧宿主工具：依赖栈式 C API 的 embedding example、production worker 和兼容解释器目标。

删除按依赖闭包完成：没有保留不可构建的 C API target，也没有通过空壳实现继续暴露旧名字。

## 保留并迁移的行为证据

删除 C API 测试不等于放弃脚本语义。`luax_language_semantics_contract` 直接通过
`luax::Runtime/Isolate` 覆盖 closure/upvalue、vararg/multiret、循环、metatable、method call、
`pairs`、table sort/concat、pattern replacement、短路与数学函数。已有 integer、bit32、base、
math、string、table、byte-I/O、execution-control 和 memory-resource typed contracts 继续运行。

安全 fuzz 保留四个与产品仍相关的边界：

1. parser；
2. bytecode verifier；
3. typed `Isolate::loadBytecode`；
4. typed standard-library numeric arguments。

旧 debugger expression/remote protocol 工作区已由 `LUX-402` 退役；legacy benchmark、native-module soak 和
C-API production worker 也没有被冒充为已迁移证据。相应能力退出当前 gate，分别由未来基于统一 safepoint 的
typed debugger，以及 M4/M10 endurance/performance 工作重新建立。

## 机器门禁

- public header verifier 要求精确的 `include/luax` C++ 头集合，并拒绝 `lua_State`、
  `lua_CFunction`、`LUA_API`、Lua 风格符号和 `extern "C"`；
- product symbol verifier 对 Common/Ast/Bytecode/VM/Compiler/Host/Runtime/Bind-consumer/CLI/example 执行
  `dumpbin` 或优先 `llvm-nm` 扫描，任何命中直接失败且不存在 debt manifest；
- installed SDK verifier 重复检查 top-level/Bind 头、7 个静态组件、8 个 target、CLI、CMake link graph 和符号；
- release artifact validator 要求 Luax C++ SDK 文件并主动拒绝四个 C 头、`LuaCpp` package 和
  `lua_public_api`；
- package consumer 在仓库外、关闭默认 package lookup 后，只能通过精确 `Luax_DIR` 构建和
  运行；同一前缀的纯 C consumer 必须能配置并发现 package，但编译真实 public header 必须失败。

## 非声明范围

本任务不宣称完成稳定 C++ 二进制 ABI、生产 Bundle、完整 capability sandbox、coroutine
异步模型、全进程 heap hard limit、typed benchmark 或长期 soak。它也不改变 Lua 5.1
脚本主体兼容目标；改变的是宿主和扩展边界，不是把语言语义测试一起删除。
