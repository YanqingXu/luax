---
status: current
verified_against: include/luax/Execution.hpp; include/luax/Isolate.hpp; src/runtime/execution_policy.hpp; src/luax/runtime.cpp; src/vm/state/lua_state.hpp; src/vm/state/execution_state.cpp; src/vm/vm_ops.cpp; src/vm/vm_handlers/vm_handlers_table.cpp; src/vm/vm_handlers/vm_handlers_global_upvalue.cpp; tests/contract/luax_unified_safepoint_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m4_unified_safepoint_contract.py; CMakeLists.txt
last_checked: 2026-08-19
applies_to: LUX-404 unified execution safepoints, GC-assist accounting, and debug interrupt signaling
---

# 统一 execution safepoint

## 结论

`LUX-404` 已把 instruction dispatch、native work、自动 GC assist、普通停止轮询和 debug interrupt 汇入
`ExecutionPolicy` 的单一内部 safepoint authority。所有入口保持同一终止优先级：
`cancellation → deadline → budget`。公开 observer 只看到四种有意义事件：`instruction`、`native_work`、
`gc_assist`、`debug_interrupt`；内部零工作 poll 不伪造成公开事件。

这项能力扩展 `LUX-303`，不改变其兼容语义。`observerInterval=N` 仍只控制每 N 条 VM instruction 的定期通知；
真实 native work、非零 GC work 和一次被消费的 debug interrupt 会立即通知。`workUnits` 对 native/GC 事件发布
真实工作量，instruction 为 1，debug interrupt 为 0。所有 observer callback 仍在 Isolate owner thread、Runtime
互斥区和非重入门禁内执行。

## 唯一决策点与快照

VM instruction、typed stdlib/Host native work 和自动 GC helper 都只调用统一 policy。policy 先检查 cancellation 与
monotonic deadline，再消费对应预算，最后按事件规则通知 observer。取消始终压过 deadline，二者始终压过
instruction/native-work budget；GC work 当前只观测、不虚构独立 hard budget。

`ExecutionSnapshot` 在原预算字段外发布：GC work 消费量、总 safepoint 数、native/GC/debug 分类次数、observer
通知次数和 debug signal pending 状态。计数单调饱和。最终 GC flush 或 debug callback 若在 VM 正常返回后形成停止，
façade 仍把它映射为结构化 execution error，不会发布成功结果。

## GC assist 与 absolute baseline

`LUX-403` 的 `GcWorkSnapshot::totalWorkUnits` 是 GC 的权威 object-level 绝对计数。每次产品 call 在 collector 当前
总量上建立共享 absolute baseline；自动 GC 入口和调用结束时只发布 baseline 之后的差值。这既包含
`maybeCollectAutomatic` 内的 mark/sweep/finalizer，也包含此前对象注册或写屏障在增量周期中实际推进的标记工作。

baseline 属于 Isolate 共享 execution policy，而不是某个 coroutine `LuaState`，因此同一调用在父/子线程间切换不会
重复计量。非零差值才形成 `gc_assist` 事件；事件单位之和、`ExecutionSnapshot::consumedGcWork` 与 ExecutionCell
在 call 前后读取的绝对 GC delta 必须完全相等。计数器回退只会产生零差值，不做 unsigned wrap。

## Debug interrupt 信号

`Isolate::debugInterruptHandle()` 在 owner thread、callback 外取得一个可复制句柄。句柄内部只有对 Isolate execution
state 的弱引用；foreign thread 可调用 `requestInterrupt()`，多个未消费请求通过 atomic flag coalescing 为一个事件。
下一安全点由 owner thread 清除信号并调用 observer；只有 observer 可以继续、取消或返回结构化错误。

该句柄不是 debugger API：它不能读 VM、栈帧、local、upvalue、source line 或 Proto，也不能抢占阻塞的外部调用。
没有 observer 时信号保持 pending，不被静默消费；Isolate 销毁后句柄失效，迟到请求为安全 no-op。未来 debugger、
sampler 或 coverage 服务可以复用此入口，但必须另行定义有界 typed snapshot 和 Debugger-domain 存储。

## ExecutionCell 映射与证据

ExecutionCell 继续以 owner turn 为边界：call 前后取绝对 metrics snapshot，以 execution snapshot 读取本次事件和停止
状态。Luax 不保存 Actor/ExecutionCell 指针，也不允许投递线程进入 VM。直接合同证明 native 事件、GC absolute
delta、一轮 4096 次跨线程 interrupt storm 的单次消费、错误线程取得句柄、关闭失效和迟到 no-op；installed
consumer 证明 public SDK 可以只通过 `Luax::Runtime` 使用同一合同。静态 Gate 进一步拒绝 VM 自动 GC 绕开 helper，
并把源码、文档、来源台账、计划、CTest 与符号扫描绑定在一起。
