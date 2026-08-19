---
status: current
verified_against: docs/adr/0004-owner-thread-and-handle-lifetime.md; docs/adr/0006-structured-async-continuations.md; include/luax/Execution.hpp; include/luax/Isolate.hpp; include/luax/Metrics.hpp; src/luax/runtime.cpp; tests/contract/luax_continuation_race_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m6_continuation_race.py; .github/workflows/ci.yml; CMakeLists.txt
last_checked: 2026-08-20
applies_to: LUX-605 and the M6 exit gate
---

# Continuation 压力与竞态证据

`LUX-605` 不增加第二套 scheduler 或跨线程 VM 入口；它把 `LUX-600`–`LUX-604` 的结构化 suspension、原子 owner、
pointer-free completion、单赢家 terminal state 和预算继承放入可重复压力矩阵。complete/cancel/timeout/shutdown
候选仍只由 owner turn 串行化；foreign thread 只能生产 detached completion 或设置 `CancellationHandle` 信号。

```text
foreign producers ── TransferValue / cancellation signal ──► owner turn
                                                               │
                           complete / cancel / timeout / close ─┤
                                                               ▼
                                                    one terminal winner
                                                    one frame release
```

## 三组有界矩阵

`luax_continuation_race_contract` 使用计数和 barrier，不使用 wall-clock sleep：

1. **generation/duplicate pressure**：同一个 Isolate 连续执行 512 次两段 suspension。每轮第一代成功 re-suspend 后，
   对旧 handle 发出 stale resume/cancel；第二代完成后再发 duplicate resume 与 late cancel。最终精确得到 1024 个
   completed winner、2048 个 loser、512 次 frame release，active/pending/retained 全部归零。这是 stale generation、
   duplicate resume 与 late completion 的重复证据。
2. **cancel storm/owner violation**：8 个长期 worker 与 owner 通过 barrier 运行 64 轮；每个 worker 每轮对同一
   continuation 发出 512 次 cancellation request，同时尝试 foreign `resume/cancel/close`。owner 在所有 worker 已
   发出首个 signal 后恢复，只能得到 cancelled。每轮恰有一个 winner、一个 frame release、两个 owner-side late loser；
   foreign Runtime entry 始终返回 `wrong_thread`，形成 owner violation 的 fail-closed 证据；随后 Isolate 仍可执行普通调用。
3. **close-with-pending**：4 个 worker 与 owner 运行 64 个新 Isolate generation。worker 的 cancellation request 与
   owner close 真正重叠，并在 close 后继续发出 256 次 late request；owner 再验证旧 Isolate late completion/cancel、
   duplicate close 及新 generation 对旧 continuation 全部 stale。线程安全 upstream resource 要求每轮 close 后回到
   Runtime baseline，最终 allocation/deallocation 精确相等且无 underflow。

这些轮数是每次提交可运行的 bounded stress，不冒充 M10 的 24/72 小时 endurance。它们的价值是把 generation、
tombstone、weak cancellation lifetime、owner rejection 和唯一 cleanup publication 在同一可诊断合同中重复触发。

## Race 检测与 installed SDK

CMake 将动态合同标记为 `race`、`sanitizer-contract` 和 `lux-605`。Linux sanitizer CI 对完整测试集分别运行
ASan、UBSan 与 TSan，TSan 设置 `halt_on_error=1`；因此 CancellationHandle/close 的真实交叠若访问未同步状态会直接
阻断。Windows MSVC Debug/Release、Linux GCC/Clang 与 portability matrix 继续覆盖普通行为和 owner 错误分类。

installed consumer 不再只编译 continuation 类型：它从安装后的 `Luax::DevelopmentRuntime` 注册真实 suspending Host，
执行 `dispatch → ExecutionSuspended → resume → ExecutionCompleted`，随后再次 dispatch/cancel，并要求 public
continuation metrics 精确报告一个 completed winner、一个 cancelled winner 和两次 release。

## M6 exit gate

- 潜在 I/O Host 边界由显式 `HostSuspend/AwaitRequest` 表达；测试 Host 不阻塞 owner。
- completion 数据为 pointer-free `TransferValue`；foreign 调用 Runtime 在触碰 mutex/VM 前稳定拒绝。
- completion、cancel、timeout、shutdown 与 generation retirement 共用单一 terminal owner；源码仍只有一个
  `continuation.reset()` 发布点。
- instruction/native/heap/retained/Host budget 继承已由 `LUX-604` 锁定；压力拒绝不建立退款或 refill 旁路。
- 所有测试终态 active/pending/retained 指标归零；close 矩阵进一步证明上游 storage exactly-once 归还。

因此 `LUX-600`–`LUX-605` 的 M6 exit gate 可以关闭，并允许 `BIND-400` 只把批准的 C++ async return 降低到这一套
既有模型。应用 owner queue、YanGameServer ExecutionCell 集成属于 M7；长时 leak slope、queue saturation 与
release-candidate endurance 仍属于 M10。
