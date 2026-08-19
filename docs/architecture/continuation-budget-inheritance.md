---
status: current
verified_against: include/luax/Execution.hpp; include/luax/Host.hpp; include/luax/Memory.hpp; src/runtime/execution_policy.hpp; src/luax/runtime.cpp; tests/contract/luax_continuation_budget_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m6_continuation_budget.py; CMakeLists.txt
last_checked: 2026-08-20
applies_to: LUX-604 cross-turn continuation budget inheritance
---

# Continuation 跨 turn 预算继承

`LUX-604` 让一次 logical invocation 在 `dispatch → suspend → resume → suspend → ... → terminal` 全程只使用一组
instruction、native、heap、retained 与 Host 预算。恢复只是继续原执行，不是新调用；规范化规则是
**resume does not refill**。deadline 与 cancellation 继续沿用 `LUX-601` 的共享 control identity，terminal winner 与
exactly-once frame release 继续由 `LUX-603` 仲裁。

| 预算 | continuation 保存的状态 | resume 语义 | 公开证据 |
|---|---|---|---|
| instruction | 原始上限、精确 remaining、累计 consumed、safepoint 计数 | 从 remaining 继续扣减，耗尽错误仍报告原始上限 | `ExecutionSnapshot` / `BudgetSnapshot` |
| native work | 原始上限、精确 remaining、累计 consumed 与 native/GC work 计数 | Host base work、callback work 与 VM work 继续共用原窗口 | `ExecutionSnapshot` / `HostBoundarySnapshot` |
| heap | 原 module 与 invocation ledger shared identity | 已存活 allocation 占用原 hard-limit headroom，不创建新 ledger | `moduleMemorySnapshot` / `lastInvocationMemorySnapshot` |
| retained | 当前 await 的 frame/request retained 值；Host meter 内另存累计 charge | 新 await 重新发布 current await 值，但其 charge 追加到 invocation 累计值 | `ExecutionSuspended::retainedBytes` / `HostBoundarySnapshot::retainedBytes` |
| Host logical | argument/result/copy/conversion/retained/effect/diagnostic/native/rejection 全部字段 | 从同一 cumulative snapshot 继续计费，失败重试也不回滚已消费量或 rejection | `ExecutionSuspended::hostBoundary` / `CallResult::hostBoundary` |

## Execution checkpoint

内部 `ExecutionContinuationBudget` 在每次成功 suspension 发布前保存 initial/remaining/consumed instruction 与 native
work、累计 GC work、四类 safepoint 和 observer notification 计数，以及不可变的 `finalizerBudgetPerDrain` 配置。
`configureContinuation` 逐字段恢复该 checkpoint，不再从默认 `ExecutionLimits` 建立新窗口。每次 GC drain 的
finalizer 次数仍按既有 per-drain 语义重新开始，但其配置上限不会因 resume 改成 unlimited。

恢复 turn 完成 `resumePCall` 和 GC work window 结算后，若再次挂起，Runtime 先抓取新的精确 checkpoint，再发布下一
generation handle。这样第二次 resume 不可能回到第一次 suspension 的旧 remaining 值。deadline 是原
steady-clock 时间点，cancellation 仍是原 shared atomic state；这两项也不会在 checkpoint 时刷新。

## Heap 与 Host ledger identity

`ContinuationState` 始终持有初始 invocation 的 `moduleMemory` 与 `invocationMemory` shared ledger。resume attribution
继续安装这两个 owner，因此 suspension 前仍存活的 string/table/frame allocation 已经占用 hard limit；恢复后的新
allocation 只能使用剩余 headroom。内存拒绝、脚本错误、cancel、timeout、shutdown 或正常完成仍走唯一 terminal
release 路径，不另建“resume ledger”。

同一个 `ContinuationState` 还保存 cumulative `HostBoundarySnapshot`。resume 的 `HostBoundaryMeter` 从该值开始，
每次成功 charge 只把新增 units 加进全局 monotonic metrics，并把新 snapshot write-through 回 continuation。拒绝也会
立即 write-through `rejectedCharges`，所以 completion 在 result budget 上失败后重试不会得到干净 meter。Runtime
配置在 Runtime 生命周期内不可变；继承时仍以当前同一配置覆盖 snapshot 的 limits 字段，防止把计数与 policy 分离。

retained 有两个刻意不同的视图：`ExecutionSuspended::retainedBytes` 表示 current await 当前真正保留的
`HostSuspend::retainedBytes + AwaitRequest logical bytes`；`HostBoundarySnapshot::retainedBytes` 表示整个 logical
invocation 的 cumulative retained charge。前者在 re-suspend 时替换，后者只增不减。这避免指标把已完成 await
伪装成当前 root，同时也避免通过连续短 await 绕过 Host hard limit。

## 失败与可观测性

completion 的结构/tag/count 校验在 Host charge 前失败时保持 pending 且不消费预算。进入 Host charge 后，任何成功
charge 与 rejection 都保存在 continuation；输入可重试，但不能退款。进入 VM 后发生 instruction/native/heap/retained
失败属于 terminal failure，交给单赢家状态机释放 frame owner。

`luax_continuation_budget_contract` 动态覆盖：按首 turn/全 invocation 探测值构造 instruction 边界、跨两个 Host call
耗尽 native work、两次 await 的 cumulative result/retained 限制、失败重试 rejection 累加，以及 suspension 前后
allocation 共用 invocation heap headroom。`verify_m6_continuation_budget.py` 静态锁定逐字段 checkpoint、Host
write-through、原 ledger attribution、re-suspend 发布顺序、installed snapshot surface 与 CMake 标签。
`LUX-605` 随后以 close/late/duplicate/stale/owner-violation/cancel-storm 与 TSan 矩阵关闭 M6；见
[Continuation 压力与竞态证据](continuation-race-stress-evidence.md)。
