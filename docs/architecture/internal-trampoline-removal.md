---
status: current
verified_against: src/core/function.hpp; src/core/function.cpp; src/vm/vm_call.cpp; src/vm/state/lua_state.hpp; src/vm/state/execution_state.cpp; src/vm/state/global_state.hpp; src/runtime/lua_allocator.hpp; tools/verify_m3_internal_trampoline_contract.py; CMakeLists.txt
last_checked: 2026-08-19
owner: LUX-306
---

# LUX-306：删除内部 Lua C callback trampoline

## 结论

Luax 源码不再包含 raw Lua C callback 表示。`Function` 只有 `Script`、`Host`、`Native` 三种
可构造状态：脚本函数持有 `Proto`，Host 函数持有 move-only `luax::HostFunction`，VM-owned
native 函数持有 `void(NativeCallFrame&)`。VM dispatch 不存在第四种 legacy fallback，也不再把
内部状态转换成外部状态指针。

执行控制只保留 VM 私有的 `Function*` 脚本 debug hook；raw API debug hook、panic callback、
allocator callback 及其布局 reserve 已删除。内部 allocator 只接受共享拥有的 C++
`std::pmr::memory_resource`。

## 删除的依赖闭包

- `Function` 的旧 callback typedef、构造函数、getter、call trampoline 和双指针布局 reserve；
- LuaState/GlobalState 的 raw API hook、panic callback、状态转换与布局 reserve；
- legacy ABI feature switch 及 CMake 的条件编译选择；
- `src/lib` 的栈式标准库/目录/注册器/TestC 实现；
- 依赖该注册层的旧解释器、REPL、bytecode 工具和已经失效的手写 Visual Studio 工程；
- 仍直接定义或调用 `luaopen_*` 的旧 C API/package/runtime-services 单元测试。

这些删除不表示 coroutine、package、debug、io 或 os 已迁移。它们仍分别等待 continuation、
typed module/capability、observer/debug service 或 I/O capability 设计，不能重新以同步栈 callback
恢复。

## 可执行证据

`luax_m3_internal_trampoline_contract` 扫描全部 `src` C/C++ 文件，拒绝 raw state/debug 类型、
C callback typedef、C opener、legacy feature switch、callback getter/caller 和布局 reserve；同时
锁定 `Function` 的三个精确 kind、typed VM dispatch 以及退役图确已退出仓库。

原 LUX-300/LUX-303/LUX-304 静态合同已同步升级：它们现在要求 legacy alternative 不存在，
而不是只要求产品宏选择关闭分支。Windows/Linux 的行为、安装和符号验证继续证明删除没有改变
typed façade 的可消费合同。

## 后续门禁

LUX-306 当时只关闭内部实现债务；`LUX-307` 已把源码、公有头、installed SDK、最终二进制
符号和纯 C consumer 负向编译收敛为 [仓库级零 C ABI Gate](zero-c-abi-gate.md)，M3 已关闭。
