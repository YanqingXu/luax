---
status: current
verified_against: include/luax/Execution.hpp; include/luax/Isolate.hpp; include/luax/Error.hpp; src/luax/runtime.cpp; src/runtime/execution_policy.hpp; src/vm/vm.cpp; src/vm/state/lua_state.hpp; src/vm/state/lua_state.cpp; src/vm/state/global_state.hpp; src/common/features.hpp; tests/contract/luax_execution_control_contract.cpp; tests/contract/luax_execution_control_differential.cpp; tests/contract/compile_fail/unsafe_execution_observer.cpp; tests/packaging/consumer/luax_main.cpp; tests/contract/luax_product_symbol_debt.json; tools/verify_m3_execution_control_contract.py; CMakeLists.txt
last_checked: 2026-08-19
applies_to: LUX-303 typed execution observer, instruction safepoint, limits, snapshot, and cancellation boundary
---

# Typed execution control 边界

## 结论

`LUX-303` 的产品路径已经完成。宿主以 `ExecutionOptions` 为一次同步 `Isolate::call` 建立独立执行窗口，以 `ExecutionLimits` 配置 instruction、native-work 和 monotonic deadline，以 move-only `ExecutionObserver` 观察有界间隔的 typed instruction safepoint，并通过弱生命周期、可复制的 `CancellationHandle` 从非 owner 线程发出单向取消请求。公开类型不包含 VM state、debug activation、栈索引、GC pointer、callback userdata 或 `void*`。

产品 VM 不再编译 `lua_Hook` 等价签名、`lua_State*`/`lua_Debug*` debug hook 或 panic callback。执行失败由 `Result<CallResult>`、`ErrorCode`、`StopReason` 和可选 `BudgetSnapshot` 返回，不存在未保护错误的 panic 旁路。legacy `lua_core` 仍为 C API/语言差分保留原 hook 与 `lua_atpanic` 行为，直至 `LUX-305/306` 删除兼容层。

## 每次调用的执行窗口

带 `ExecutionOptions` 的 module/function overload 在任何参数复制或 VM 指令执行前配置新窗口，同时清除上一窗口的 cancellation 和 stop reason。无 options overload 委托给默认无限窗口，因此每次顶层调用都重置窗口，不会把上一请求的预算或取消状态泄漏到下一请求。

`ExecutionLimits::unlimited` 分别表示 instruction/native work 不设上限；deadline 的 `steady_clock::time_point::max()` 表示不设截止时间。VM 在执行每条指令前按 cancellation、deadline、instruction budget 的优先级检查。有限 instruction budget 为 `N` 时恰好允许 `N` 条指令；native operation 按请求单位原子计费，余额不足时消耗剩余配额并停止。无论预算是否有限，snapshot 都累计实际 instruction/native-work 消费量，计数溢出时饱和而不 wrap。

停止映射是稳定合同：instruction/native-work/deadline/cancellation 均返回 `ErrorCode::resource_limit`，并分别带 `StopReason::instruction_limit`、`native_work_limit`、`deadline`、`cancelled`；前两者附带 limit/consumed `BudgetSnapshot`。普通 VM fault、内存失败和 typed Host error 继续使用既有结构化映射。`executionSnapshot()` 仅允许 owner thread 在 callback 外调用，可读取上一窗口的初始值、余量、消费量、deadline/cancellation 状态和停止原因。

## Observer 与 safepoint

`ExecutionObserver` 的签名是 `Result<SafepointAction>(const Safepoint&)`。它只在 owner thread、Runtime mutex 内同步运行；`Safepoint` 及其 snapshot 只在 callback 期间借用。`observerInterval=N` 表示每消费 N 条 VM 指令、在该指令实际执行前通知一次；observer 可以继续、请求取消，或返回结构化错误。零间隔与非空 observer 的组合在进入 VM 前以 `invalid_argument/configuration` 拒绝。

observer 返回 `cancel_execution` 时，当前窗口设置 atomic cancellation 并以 `StopReason::cancelled` 停止。observer 返回的 `Error` 原样跨 façade 传播；标准异常、非标准异常和 allocation failure 在 callback 外安全物化为公开错误，避免在 VM 的 `noexcept` safepoint 路径二次分配。observer callback 中重入任何 Runtime/Isolate API 会在再次加锁前返回 `invalid_state`；预先取得的 `CancellationHandle::requestCancellation()` 不进入 Runtime，因此仍可调用。

此 observer 是服务器执行控制/采样边界，不是 Lua `debug` 库替身：它不暴露 source line、stack frame、local/upvalue、Proto 或可修改 activation。调试协议、coverage 和更丰富的只读事件必须建立在后续专用 typed 服务上，不能重新引入 C hook activation。

## Cancellation 生命周期与线程规则

`Isolate::cancellationHandle()` 必须由 owner thread 在 callback 外取得。handle 内部只持有对独立 atomic cancellation state 的弱引用；它可复制、可跨线程调用 `requestCancellation()`，但不能配置预算、读取 VM 或执行/恢复脚本。Isolate/context teardown 后 `operator bool` 变为 false，迟到请求安全成为 no-op。

所有其他 Runtime/Isolate API 继续 owner-thread only。取消是协作式的：Lua 指令在下一 dispatch safepoint 观察请求；typed 标准库通过 native-work policy 观察停止。永久阻塞且不轮询的外部操作不能被该句柄抢占，必须由 Host capability 自身提供 timeout/中断，并在 M6 continuation 模型中避免阻塞 owner。

## Legacy 隔离与布局兼容

`common/features.hpp` 集中定义并验证 `LUA_CPP_LEGACY_C_ABI`。`lua_core`/shared compatibility target 使用 `1`，所有 Luax 产品组件与 façade 使用 `0`。产品分支不声明或包含 raw API hook/panic 类型；legacy 分支继续编译对应方法供现有 C API/debug 测试使用。

过渡期差分 executable 会在同一进程链接产品组件与 legacy 单体，因此 `LuaState` 的旧 hook pointer slot 和 `GlobalState` 的旧 panic pointer slot 在产品布局中暂以中立 `uintptr_t` reserve 保留，并用 size/alignment assertion 锁定。reserve 不携带 callback 类型、不可调用、不会进入产品符号签名；当 `LUX-305/306` 结束双路径同进程兼容后再删除。

## 可执行证据与非目标

- 配置期负向编译拒绝带 `void*` userdata 的 raw observer signature；静态合同禁止公开 execution header 出现 C ABI、内部命名空间或无类型指针。
- 产品运行合同覆盖成功快照、instruction/native-work/deadline 分类、预算快照、精确 observer interval、主动取消、结构化错误、异常、零间隔、非重入、foreign-thread cancellation、错误线程读和 teardown 后迟到请求。
- 同进程 differential 对同一 chunk 比较 legacy `LUA_MASKCOUNT` hook 与 typed observer 的触发次数和执行结果，同时验证临时 layout reserve 保持双路径兼容。
- installed SDK consumer 仅链接 `Luax::Runtime`，真实构造 observer/options、读取 snapshot、取得 cancellation handle 并验证关闭失效。
- Windows/Linux 产品符号债务扫描证明 `lua_State`/`lua_Debug` hook 命中已从产品闭包消失；native-module 和后续 trampoline 债务仍按精确 ledger 管理。
- legacy unit、C API 与同进程 differential 继续验证兼容 hook/panic 行为和布局不回归。

本切片不关闭 M4 的全路径 allocator-backed hard heap limit、GC assist/debug interrupt 统一 safepoint、observer 速率治理或完整可观测性，也不实现 M6 continuation 的跨 suspend 预算继承与 terminal race。`LUX-304` 已在其上增加 typed C++ memory resource 与 per-Isolate VM/compiler ledger，但完整分层资源治理仍属于 M4。M3 下一任务是 `LUX-305`。
