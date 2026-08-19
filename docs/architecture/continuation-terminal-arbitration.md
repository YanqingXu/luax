---
status: current
verified_against: include/luax/Error.hpp; include/luax/Isolate.hpp; include/luax/Metrics.hpp; src/luax/runtime.cpp; tests/contract/luax_continuation_terminal_contract.cpp; tools/verify_m6_continuation_terminal.py; CMakeLists.txt
last_checked: 2026-08-20
applies_to: LUX-603 owner-turn continuation terminal arbitration
---

# Continuation 单赢家终态仲裁

`LUX-603` 把每个 suspended turn 的 complete、cancel、timeout、shutdown 与 old-generation retirement 收进
同一个 owner-thread 状态机。foreign completion 和 cancellation thread 仍不能进入 VM 或取得 Runtime 锁；它们只生产
pointer-free 数据或设置原子 control signal，下一次 owner turn 才按固定顺序仲裁。

```text
foreign completion ──► TransferValue owner queue ──┐
foreign cancel ──────► atomic control signal ──────┼─► owner turn ─► one terminal winner
deadline ────────────► steady-clock control ───────┘                    │
                                                                    one frame release
```

## 线性化与胜负规则

`ContinuationTerminalState` 内联在唯一的 `ContinuationState` 中，不建立 heap registry。新挂起以 `none/pending`
开始；`tryWin` 只能把它推进到 `completed/cancelled/timed_out/shutdown/generation_retired/failed` 之一，不能再次改写。
再次挂起先记录前一 turn 的 completed winner，再以新 generation 开始新的 pending turn，但仍保留同一个 VM frame、module
epoch、control 与账本 owner。

owner `resume` 在 completion 校验和 VM 物化之前先采样 cancellation/deadline；因此已经到达的 cancel/timeout 会胜过无效或
迟到 completion。物化完成后、恢复 VM 前再次采样，覆盖物化期间到达的 foreign signal。两个采样都未停止时，completion
在 `resumePCall` 前线性化为 completed winner。其后的正常返回、脚本错误、Host 错误或结果 detach 失败都只释放同一个
frame owner，不能把赢家改写成第二种终态。completion 输入的结构、tag 或预算校验失败发生在线性化之前，保持 pending，
调用者仍可重试或取消。

公开 `cancel(handle)` 映射到 cancelled；`cancel(handle, Error terminal)` 允许 deadline、shutdown、
generation-retired 或其他 failure 原因显式进入同一仲裁。`completed/yielded` 不是 cancellation terminal，返回
`invalid_argument` 且保持 pending。Isolate close 和 Runtime shutdown 使用 shutdown winner。

## Epoch retirement 与迟到候选

被 pending continuation 引用的 module epoch 仍拒绝直接 `unload`，延续 `LUX-601` 的安全合同。版本管理者要淘汰旧
generation 时，先以 `StopReason::generation_retired` 调用 terminal cancel；它赢得仲裁并释放 frame/root/ledger/epoch
引用后，该 module 才能卸载。这里没有绕过引用检查，也没有让卸载线程直接销毁 VM 状态。

最新已完成 turn 的 handle 以 allocation-free tombstone 保留。duplicate resume、duplicate cancel、old-turn completion 和
retirement 后的 late reply 继续返回 `stale_handle`，同时计入 terminal loser；loser 不再接触 frame，也不增加 release
次数。跨 Runtime/Isolate 或伪造 handle 只按 stale input 拒绝，不伪装成同一竞态的 loser。

## 可观测性与证据边界

`Isolate::metricsSnapshot().continuation` 发布 allocation-free、饱和递增的 active/pending/retained、suspended turns、
winner/loser、各终态 winner、最后 winner/generation 和 continuation release 计数。pending 时 active/pending 为 1；终态
释放后归零。每个 continuation owner 的析构只增加一次 release，形成 exactly-once frame release；源码 Gate 同时要求只有一个 `continuation.reset()`
发布点。

`luax_continuation_terminal_contract` 覆盖 completion、无效 completion 保持 pending、duplicate/late loser、re-suspend
generation、显式 old-generation retirement、foreign cancellation、timeout、shutdown 和上游 allocation/deallocation
归零。`verify_m6_continuation_terminal.py` 锁定 public enum/metrics/cancel API、owner-turn 双采样、单 reset 发布点、动态
证据、CMake 标签和本页。`LUX-604` 已补齐 suspend/resume 的剩余预算继承，见
[Continuation 跨 turn 预算继承](continuation-budget-inheritance.md)；`LUX-605` 又以 generation/duplicate、cancel storm、
close race、stale/owner violation 和 TSan 矩阵关闭压力证据，见
[Continuation 压力与竞态证据](continuation-race-stress-evidence.md)。
