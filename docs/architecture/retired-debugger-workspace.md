---
status: current
verified_against: CMakeLists.txt; include/luax/Debugger.hpp; src/debug/; src/runtime/runtime_services.hpp; src/vm/vm.cpp; src/vm/vm_trace.cpp; src/vm/state/global_state.hpp; src/vm/state/global_state.cpp; tools/verify_m4_allocation_domains.py; ../LuaxDebugger/CMakeLists.txt
last_checked: 2026-10-06
applies_to: LUX-402 retired debugger workspace boundary
---

# 退役未进入产品图的 debugger 工作区

## 结论

旧 `src/debugger/`、`tests/unit/debugger/` 和 `tests/lua/debugger/` 已退役。它们从未进入当前 CMake 产品或测试图，
但保留了 breakpoint、pause handle、remote transport、CLI 和 VM exception/instruction hook 的另一套状态机。所有产品
目标此前只能把 `LUA_CPP_ENABLE_DEBUGGER` 固定为 0；目录 README 所描述的可选构建开关并不存在。因此这套代码不能
提供可执行证据，却持续制造条件布局、死分支和 38 个默认分配债务。

退役同时移除了 `DebugController` 在 `GlobalState`、`RuntimeServices`、Lua state 生命周期、协程和 VM dispatch 中的
条件接线，以及失效的 `common/features.hpp` feature switch。清单中的 Debugger 默认/未绑定构造由 38 降为 0，
Runtime 也因删除 controller 工厂由 60 降为 59。

## 保留的产品能力

`src/debug/` 不是本次退役对象。它继续提供产品实际构建和测试的 instruction trace、diff capture、JSONL sink 与只读
Value serializer；这些路径在调用边界进入 `AllocationDomain::Debugger`，并由 allocator/OOM 动态合同覆盖。

退役时的 SDK 不发布交互式 debugger、远程协议或编辑器 ABI。生产 Runtime 仍不发布远程调试协议
或编辑器 ABI。`LUX-404` 增加了弱生命周期、可合并的
`DebugInterruptHandle`：foreign thread 能请求下一统一 safepoint 通知 owner-thread observer，但不能读取或修改 VM。
新的可信本地开发交互调试器由相邻的 [LuaxDebugger](../../../LuaxDebugger/README.md) 提供 DAP
和 VS Code 集成，并由 Luax active `src/debug/` 的 typed 组件支持。它覆盖源码断点、单步、
调用栈和只读变量检查，不恢复退役目录，也不增加生产宿主远程 attach。新组件仍遵守以下边界：

- 复用 `LUX-404` 统一 safepoint 与 interrupt signal，而不是恢复 VM 内的宏条件分支；
- 使用稳定 C++ 消息/快照，不暴露 LuaState、栈索引、GC 指针或旧 remote protocol；
- 所有队列和字符串显式进入 Debugger domain，并具有数量、字节、backpressure 与 fail-on-N 合同；
- 进入 CMake 产品图和 sanitizer/installed-package gate 后才可声明受支持。

## 机器门禁

`tools/verify_m4_allocation_domains.py` 要求三个退役目录与 `common/features.hpp` 均不存在，并拒绝在 CMake 或 `src/`
中重新出现 `LUA_CPP_ENABLE_DEBUGGER`、`DebugController` 或 `debugger/` include。该门禁不限制 active `src/debug/`
诊断链路和 `AllocationDomain::Debugger` 身份。
