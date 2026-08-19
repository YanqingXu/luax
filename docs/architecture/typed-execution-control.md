---
status: current
verified_against: include/luax/Execution.hpp; include/luax/Isolate.hpp; include/luax/Error.hpp; src/luax/runtime.cpp; src/runtime/execution_policy.hpp; src/vm/vm.cpp; src/vm/state/global_state.cpp; src/vm/state/lua_state.hpp; src/vm/state/execution_state.cpp; tests/contract/luax_execution_control_contract.cpp; tests/contract/luax_unified_safepoint_contract.cpp; tests/internal/luax_domain_owned_allocator_contract.cpp; tests/contract/compile_fail/unsafe_execution_observer.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m3_execution_control_contract.py; tools/verify_m4_unified_safepoint_contract.py; tools/verify_m3_no_c_abi_contract.py; CMakeLists.txt
last_checked: 2026-08-20
applies_to: LUX-303 typed execution control and its LUX-404 unified-safepoint extension
---

# Typed execution control 边界

## 结论

`LUX-303` 的产品路径已经完成，`LUX-404` 又把同一 typed observer 扩展到统一 safepoint。宿主以 `ExecutionOptions` 为一次同步 `Isolate::call` 建立独立执行窗口，以 `ExecutionLimits` 配置 instruction、native-work、单轮 finalizer callback 和 monotonic deadline；move-only `ExecutionObserver` 观察 instruction、native work、GC assist 与合并后的 debug interrupt，并通过弱生命周期句柄从非 owner 线程发出单向取消或 interrupt 信号。公开类型不包含 VM state、debug activation、栈索引、GC pointer、callback userdata 或 `void*`。统一决策点、GC absolute baseline 和 interrupt 语义见 [统一 execution safepoint](unified-execution-safepoints.md)。

产品 VM 不再编译 raw debug hook 或 panic callback。执行失败由 `Result<CallResult>`、`ErrorCode`、`StopReason` 和可选 `BudgetSnapshot` 返回，不存在未保护错误的 panic 旁路。legacy `lua_core` 与 C API 差分已由 `LUX-305` 删除，内部 raw callback 和 layout reserve 已由 `LUX-306` 删除。

## 每次调用的执行窗口

带 `ExecutionOptions` 的 module/function overload 在任何参数复制或 VM 指令执行前配置新窗口，同时清除上一窗口的 cancellation 和 stop reason。无 options overload 委托给默认无限窗口，因此每次顶层调用都重置窗口，不会把上一请求的预算或取消状态泄漏到下一请求。

`ExecutionLimits::unlimited` 分别表示 instruction/native work/finalizer drain 不设上限；deadline 的 `steady_clock::time_point::max()` 表示不设截止时间。VM 在执行每条指令前按 cancellation、deadline、instruction budget 的优先级检查。有限 instruction budget 为 `N` 时恰好允许 `N` 条指令；native operation 按请求单位原子计费，余额不足时消耗剩余配额并停止。`finalizerBudgetPerDrain=N` 允许一次完整 GC、增量 finalize 阶段或 Isolate 关闭最多进入 `N` 个用户 `__gc` 回调；关闭仍回收所有对象，超出预算的回调不再执行。无论预算是否有限，snapshot 都累计实际 instruction/native-work 消费量，计数溢出时饱和而不 wrap。

停止映射是稳定合同：instruction/native-work/deadline/cancellation 均返回 `ErrorCode::resource_limit`，并分别带 `StopReason::instruction_limit`、`native_work_limit`、`deadline`、`cancelled`；前两者附带 limit/consumed `BudgetSnapshot`。普通 VM fault、内存失败和 typed Host error 继续使用既有结构化映射。`executionSnapshot()` 仅允许 owner thread 在 callback 外调用，可读取上一窗口的初始值、余量、消费量、deadline/cancellation 状态和停止原因。

## Observer 与 safepoint

`ExecutionObserver` 的签名是 `Result<SafepointAction>(const Safepoint&)`。它只在 owner thread、Runtime mutex 内同步运行；`Safepoint` 及其 snapshot 只在 callback 期间借用。`observerInterval=N` 表示每消费 N 条 VM 指令、在该指令实际执行前通知一次；该间隔不抑制真实 native work、非零 GC assist 或一次被消费的 debug interrupt。事件携带 typed kind 与真实 `workUnits`，observer 可以继续、请求取消，或返回结构化错误。零间隔与非空 observer 的组合在进入 VM 前以 `invalid_argument/configuration` 拒绝。

observer 返回 `cancel_execution` 时，当前窗口设置 atomic cancellation 并以 `StopReason::cancelled` 停止。observer 返回的 `Error` 原样跨 façade 传播；标准异常、非标准异常和 allocation failure 在 callback 外安全物化为公开错误，避免在 VM 的 `noexcept` safepoint 路径二次分配。observer callback 中重入任何 Runtime/Isolate API 会在再次加锁前返回 `invalid_state`；预先取得的 `CancellationHandle::requestCancellation()` 不进入 Runtime，因此仍可调用。

此 observer 是服务器执行控制/采样边界，不是 Lua `debug` 库替身：它不暴露 source line、stack frame、local/upvalue、Proto 或可修改 activation。`DebugInterruptHandle` 只把 foreign-thread 请求合并为下一 owner-thread safepoint 事件；调试协议、coverage 和更丰富的只读事件仍必须建立在后续专用 typed 服务上，不能重新引入 C hook activation。

## Cancellation 生命周期与线程规则

`Isolate::cancellationHandle()` 必须由 owner thread 在 callback 外取得。handle 内部只持有对独立 atomic cancellation state 的弱引用；它可复制、可跨线程调用 `requestCancellation()`，但不能配置预算、读取 VM 或执行/恢复脚本。Isolate/context teardown 后 `operator bool` 变为 false，迟到请求安全成为 no-op。

atomic state/control block 与公开 handle 背后的 Runtime-owned request/control block 都保存创建时 Isolate allocator
快照。句柄取得失败以 memory limit 返回且不发布部分句柄；解除故障后可重试。Isolate 关闭时 state 对象销毁，但
Host weak handle 需要的 control block 可延迟存在；最后一个句柄即使在 foreign thread 释放，也只向原 generation
resource 归还，不能因 allocator 改绑或 context 析构落入默认 heap/错误 owner。

所有其他 Runtime/Isolate API 继续 owner-thread only。取消是协作式的：Lua 指令在下一 dispatch safepoint 观察请求；typed 标准库通过 native-work policy 观察停止。永久阻塞且不轮询的外部操作不能被该句柄抢占，必须由 Host capability 自身提供 timeout/中断，并在 M6 continuation 模型中避免阻塞 owner。

## LUX-306 后的内部边界

legacy ABI feature switch 已删除。`LuaState` 只保留 VM 私有的脚本 `Function*` debug hook；它不暴露给宿主，也不是 execution observer 的替代品。raw API hook、GlobalState panic callback 和对应布局 reserve 均不存在。详见 [internal trampoline removal](internal-trampoline-removal.md)。

## 可执行证据与非目标

- 配置期负向编译拒绝带 `void*` userdata 的 raw observer signature；静态合同禁止公开 execution header 出现 C ABI、内部命名空间或无类型指针。
- 产品运行合同覆盖成功快照、instruction/native-work/deadline 分类、预算快照、精确 observer interval、主动取消、结构化错误、异常、零间隔、非重入、foreign-thread cancellation、错误线程读和 teardown 后迟到请求。
- installed SDK consumer 仅链接 `Luax::Runtime`，真实构造 observer/options、读取 snapshot、取得 cancellation handle 并验证关闭失效。
- Windows/Linux 产品符号债务扫描证明 raw hook 命中已从产品闭包消失；LUX-306 静态合同进一步锁定源码内部不存在 callback trampoline 或布局 reserve。

`LUX-404` 已关闭 GC assist/debug interrupt 的统一 safepoint，并保持 `LUX-303` 的 instruction interval 与终止优先级。它没有虚构 GC hard budget，也不实现交互式 debugger 或 observer 速率治理。typed memory resource 起点由 `LUX-304` 建立，`LUX-305/306` 删除兼容与 trampoline 图；M4 的 allocator-backed hard heap limit 已由 `LUX-401/402` 关闭，category/GC 绝对指标由 `LUX-403` 发布，完整 Host/Bind conversion 计费由 `LUX-406/BIND-200` 关闭；M6 continuation terminal race 与跨 suspend 预算继承随后由 `LUX-603/604` 关闭。
