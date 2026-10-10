---
status: current
verified_against: include/luax/Async.hpp; include/luax/Host.hpp; include/luax/Execution.hpp; include/luax/Isolate.hpp; include/luax/Metrics.hpp; src/runtime/execution_policy.hpp; src/vm/vm_call.cpp; src/vm/vm_entry.cpp; src/vm/state/execution_state.cpp; src/luax/runtime.cpp; tests/contract/luax_structured_continuation_contract.cpp; tests/contract/luax_continuation_terminal_contract.cpp; tests/contract/luax_continuation_budget_contract.cpp; tests/contract/luax_continuation_race_contract.cpp; tools/verify_m6_structured_continuation.py; tools/verify_m6_continuation_epoch.py; tools/verify_m6_async_transfer.py; tools/verify_m6_continuation_terminal.py; tools/verify_m6_continuation_budget.py; tools/verify_m6_continuation_race.py
last_checked: 2026-08-20
applies_to: LUX-600 structured suspension through LUX-605 M6 race closure, including LUX-601 atomic continuation ownership
---

# 结构化 suspension 与 continuation 主链

`LUX-600` 把 Host 异步控制流从“尚未支持”推进为显式的 public/VM 状态机。Host callback 只能返回
`HostStep::completed(HostReturn)` 或 `HostStep::suspended(HostSuspend)`；公开调用者通过
`Isolate::dispatch` 接收 `ExecutionCompleted` 或 `ExecutionSuspended`，并用后者携带的
`ContinuationHandle` 在 Isolate owner thread 调用 `resume` 或 `cancel`。特殊整数、异常、隐式 C 栈形状和
Lua coroutine wrapper 都不是挂起协议。

```text
dispatch
  ├─ HostReturn  ───────────────► ExecutionCompleted
  └─ HostSuspend ─► saved VM frame + ContinuationHandle
                                  │
                         owner resume / cancel
                                  │
                ┌─────────────────┴─────────────────┐
                ▼                                   ▼
       ExecutionCompleted                 new ExecutionSuspended
                                           (new handle generation)
```

## Public 合同

- `HostReturn` 拥有 detached `OwnedValue` 结果；`HostSuspend` 拥有中立 `AwaitRequest` 与显式 `retainedBytes`。
- `ExecutionStep` 是 `ExecutionCompleted/ExecutionSuspended` 的 variant。挂起结果公开 handle、本次 Host
  turn 的 request、retained bytes 和 Host-boundary snapshot。
- `ContinuationHandle` 由 Runtime 创建，包含 runtime identity、Isolate slot/generation、module slot/generation 和
  continuation generation。Isolate slot/generation 是 Luax 层的 owner/actor-generation identity；module generation
  是精确 epoch。默认、跨 Runtime/Isolate/module、已恢复、已取消或已关闭的 handle 返回 `stale_handle`。
- 每次成功进入 `resume` 都消费旧 handle；若脚本再次挂起，Runtime 发布新 generation 的 handle。因此旧 turn
  不能重复完成，也不能误完成后继挂起。
- 当前一个 Isolate 最多有一个 pending continuation。pending 期间新 `dispatch` 返回 `invalid_state`；只有被该
  continuation 引用的精确 module epoch 不能卸载，其他 module 可独立卸载。`cancel`、Isolate close 和 Runtime
  shutdown 会撤销保存的 VM 帧。
- 既有 `call` 保留 completed-only 兼容语义。若 Host 挂起，它立即安全撤销该 continuation 并返回
  `invalid_state`，调用者必须改用 `dispatch/resume`，不会留下不可达 pending 状态。

## VM 恢复语义

Host 返回 `HostSuspend` 后，VM 把线程状态设为 `Yield`，保留 Host call frame、Lua caller frames、saved PC 和
`nexeccalls`。`pcall` 将该状态作为正常的 `LUA_YIELD` 控制流返回，而不是清除帧或构造 runtime error。
当前只有 main Isolate 的直接 VM 调用链可挂起；若 `HostSuspend` 试图跨越 Lua coroutine 或尚未结构化保存的
nested native/C++ protected-call frame，VM 以 `invalid_state` fail closed，避免在 C++ 栈已经展开后伪恢复。

owner 恢复时，pointer-free `TransferValue` 完成值先经过深度/节点/字节/tag 注册与 Host meter 校验，再替换暂停 Host 调用的结果槽。固定结果数会补 nil
或截断，多返回保持开放结果语义；随后 VM 从保存的 Lua PC 继续。顶层直接 Host 挂起没有 Lua caller，完成值直接
成为 `ExecutionCompleted`。恢复后的脚本错误重新经过 protected boundary 转为稳定 `Error`，并撤销全部活动帧，
Isolate 可继续复用。

`HostSuspend::retainedBytes` 与经有界校验的 `AwaitRequest` 逻辑字节在接受挂起前计入
`HostResourceKind::retained_bytes`，超过 hard limit 时挂起不发布且原调用按 `resource_limit` 回滚。恢复输入接受
owner queue 上的 nil、bool、integer、number、string、buffer、已注册 tagged scalar 及规范化 array/object
`TransferValue`，并继续受暂停 Host 的 result count/string/buffer 上限约束；`ObjectHandle`、VM 指针与 callback 无法进入
该类型。详细边界见 [中立 AwaitRequest 与跨线程 TransferValue](async-await-transfer-boundary.md)。

首次执行与恢复轮次通过同一个 `prepareSuspension` 验证 AwaitRequest、计入 retained-byte
预算并准备挂起结果。首次执行的作用域守卫在准备失败或抛异常时撤销 VM 挂起帧；恢复入口
保留自己的终态和轮次守卫。恢复输入校验失败时尚未消费的 continuation 仍可重试；已经
恢复执行后再次挂起失败则终止本轮。Host 账本在每次 charge 后写回，不在析构时延迟结算。

## LUX-601 原子生命周期

`ContinuationState` 是唯一 pending owner，替代 `pending + generation + retainedBytes` 三组可独立变化的字段。它
内联拥有 `ContinuationFrameRoot`、module slot/generation、原 module/invocation ledger、原 deadline、同一
cancellation shared state 和 retained-byte charge。frame root 覆盖 saved Host/Lua call info、saved PC、upvalue 及
所有仍可达 VM value slot；销毁它会关闭 upvalue、撤销 frame 并清空 value roots。因此脚本局部值跨 yield 保活，
不需要公开 GC 指针或 registry reference；公开 `OwnedValue` 仍只是在 VM 外拥有的 detached 值。

resume 在接触 VM 前同时校验 Isolate generation、module epoch 和 continuation turn generation，并继续向原 module 与
invocation ledger 归因。原 cancellation handle 的 foreign-thread 请求在挂起期间保持同一 control identity；原
steady-clock deadline 不因 resume 刷新。若恢复前已经取消或超时，owner resume 直接产生稳定的
`StopReason::cancelled/deadline`，同一清理路径撤销 frame/root/epoch/control/ledger reference。正常完成、resume
错误、再次挂起、显式 cancel 和 close 也都经过该 owner；再次挂起只更新 turn generation、frame root slot 数和
retained bytes，不替换 epoch/deadline/cancellation。

这里的 frame 是 public dispatch 保存的 VM execution-coroutine frame；Lua `coroutine.resume` 内部的嵌套 Host
suspension 仍 fail closed，因为它会跨越尚未结构化的 native resume frame。`LUX-601` 没有用 `Thread::resume`
包装 public continuation，也没有提前开放嵌套 Lua coroutine ABI。

## M6 关闭与后继边界

`LUX-600/601/602/603/604/605` 已建立结构化控制流、原子 owner、中立异步数据边界、单赢家终态、预算继承和压力证据：

- `LUX-602` 已增加中立 `AwaitRequest` 与 pointer-free `TransferValue`，并约束 foreign completion 只投递 owner queue；
- `LUX-603` 已冻结 complete/cancel/timeout/shutdown/old-generation 的 owner-turn 单赢家 terminal race，见
  [Continuation 单赢家终态仲裁](continuation-terminal-arbitration.md)；
- `LUX-604` 已让 instruction/native/heap/retained/Host budget 跨 suspend/resume 继承且不自动补充，见
  [Continuation 跨 turn 预算继承](continuation-budget-inheritance.md)；
- `LUX-605` 已补齐 late/duplicate/stale/cancel storm/close-with-pending 的压力与 TSan 证据，见
  [Continuation 压力与竞态证据](continuation-race-stress-evidence.md)，M6 退出门禁关闭。

因此当前 `resume` 是 owner-thread API，不是 completion-thread API；deadline/cancellation 与全部预算均继承。
Luax 只定义中立的 Rpc/Repository/Timer/ActorMessage request 数据，不含 YanGameServer 业务类型或执行 adapter。

## 可执行证据

`luax_structured_continuation_contract` 覆盖脚本内与顶层 Host 挂起、固定/开放结果恢复、重复挂起、新旧 handle、
错误线程/跨 Isolate/默认 handle、pending dispatch/unload、resume 后错误、同步兼容撤销、cancel、close-with-pending、
native protected-call fail-closed、恢复值类型和 retained-byte hard limit；LUX-601 又覆盖 frame value root、精确
module epoch unload、原 module ledger 归因、foreign cancellation identity、挂起 deadline 和所有终态后的 root/epoch
释放。`verify_m6_structured_continuation.py` 静态锁定 LUX-600 public/VM 主链；
`verify_m6_continuation_epoch.py` 锁定单一 owner、module-bearing handle、control identity、ledger attribution 与清理，
并拒绝回退到并行 pending 标量或 `Thread::resume` wrapper；`verify_m6_async_transfer.py` 锁定 neutral request、
pointer-free completion、owner-only materialization 与有界校验/计费。
`verify_m6_continuation_terminal.py` 进一步锁定 owner-turn 双采样、单一 terminal winner、duplicate/late loser、显式
generation retirement、shutdown 和 exactly-once frame release 指标。
`luax_continuation_budget_contract` 与 `verify_m6_continuation_budget.py` 再锁定 instruction/native 精确 checkpoint、
原 heap ledger、Host cumulative meter、current-await retained 视图和失败重试不退款。
`luax_continuation_race_contract` 与 `verify_m6_continuation_race.py` 最后锁定 512 轮 generation tombstone、8 线程
cancel storm/owner violation、64 轮 close-with-pending、新旧 Isolate generation、upstream baseline 与 sanitizer CI。
