---
status: current
verified_against: include/luax/Host.hpp; include/luax/Execution.hpp; include/luax/Isolate.hpp; src/vm/vm_call.cpp; src/vm/vm_entry.cpp; src/vm/state/execution_state.cpp; src/luax/runtime.cpp; tests/contract/luax_structured_continuation_contract.cpp; tools/verify_m6_structured_continuation.py
last_checked: 2026-08-20
applies_to: LUX-600 structured suspension and owner-thread continuation turns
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

- `HostReturn` 拥有 detached `OwnedValue` 结果；`HostSuspend` 当前声明 `retainedBytes`。
- `ExecutionStep` 是 `ExecutionCompleted/ExecutionSuspended` 的 variant。挂起结果公开 handle、本次 Host
  turn 的 retained bytes 和 Host-boundary snapshot。
- `ContinuationHandle` 由 Runtime 创建，包含 runtime identity、Isolate slot/generation 和 continuation
  generation。默认、跨 Runtime/Isolate、已恢复、已取消或已关闭的 handle 返回 `stale_handle`。
- 每次成功进入 `resume` 都消费旧 handle；若脚本再次挂起，Runtime 发布新 generation 的 handle。因此旧 turn
  不能重复完成，也不能误完成后继挂起。
- 当前一个 Isolate 最多有一个 pending continuation。pending 期间新 `dispatch` 和 module unload 返回
  `invalid_state`；`cancel`、Isolate close 和 Runtime shutdown 会撤销保存的 VM 帧。
- 既有 `call` 保留 completed-only 兼容语义。若 Host 挂起，它立即安全撤销该 continuation 并返回
  `invalid_state`，调用者必须改用 `dispatch/resume`，不会留下不可达 pending 状态。

## VM 恢复语义

Host 返回 `HostSuspend` 后，VM 把线程状态设为 `Yield`，保留 Host call frame、Lua caller frames、saved PC 和
`nexeccalls`。`pcall` 将该状态作为正常的 `LUA_YIELD` 控制流返回，而不是清除帧或构造 runtime error。
当前只有 main Isolate 的直接 VM 调用链可挂起；若 `HostSuspend` 试图跨越 Lua coroutine 或尚未结构化保存的
nested native/C++ protected-call frame，VM 以 `invalid_state` fail closed，避免在 C++ 栈已经展开后伪恢复。

owner 恢复时，完成值先经过 public value/Host meter 校验，再替换暂停 Host 调用的结果槽。固定结果数会补 nil
或截断，多返回保持开放结果语义；随后 VM 从保存的 Lua PC 继续。顶层直接 Host 挂起没有 Lua caller，完成值直接
成为 `ExecutionCompleted`。恢复后的脚本错误重新经过 protected boundary 转为稳定 `Error`，并撤销全部活动帧，
Isolate 可继续复用。

`HostSuspend::retainedBytes` 在接受挂起前计入 `HostResourceKind::retained_bytes`，超过 hard limit 时挂起不发布且
原调用按 `resource_limit` 回滚。恢复输入当前只接受 owner-thread `ValueView` 中的 nil、bool、integer、number、
string、buffer 和已注册 tagged scalar，并继续受暂停 Host 的 result count/string/buffer 上限约束；`ObjectHandle`
被拒绝，避免把 VM/Host 对象身份伪装成跨线程完成值。

## 本切片刻意不声明的能力

`LUX-600` 只建立结构化控制流主链，不提前关闭 M6：

- `LUX-601` 才把 frame/root、module epoch reference、deadline 和 cancellation 合成原子生命周期；
- `LUX-602` 才增加中立 `AwaitRequest` 与 pointer-free `TransferValue`，并允许 foreign completion 只投递 owner queue；
- `LUX-603` 才冻结 complete/cancel/timeout/shutdown/old-generation 的单赢家 terminal race；
- `LUX-604` 才让 instruction/native/heap/retained/Host budget 跨 suspend/resume 继承且不自动补充；
- `LUX-605` 才补齐 late/duplicate/stale/cancel storm 的压力与竞态证据。

因此当前 `resume` 是 owner-thread API，不是 completion-thread API；每个 resume turn 暂时建立新的 execution/Host
meter window。YanGameServer、RPC、Repository、Timer、ActorMessage 类型均未进入 Luax。

## 可执行证据

`luax_structured_continuation_contract` 覆盖脚本内与顶层 Host 挂起、固定/开放结果恢复、重复挂起、新旧 handle、
错误线程/跨 Isolate/默认 handle、pending dispatch/unload、resume 后错误、同步兼容撤销、cancel、close-with-pending、
native protected-call fail-closed、恢复值类型和 retained-byte hard limit。
`verify_m6_structured_continuation.py` 静态锁定 public 类型、VM yield/resume/abort 路径、owner/generation 校验，
并拒绝以 `Thread::resume` 包装 public continuation。
