---
status: current
verified_against: include/luax/Async.hpp; include/luax/Host.hpp; include/luax/Execution.hpp; include/luax/Isolate.hpp; include/luax/Runtime.hpp; src/luax/runtime.cpp; tests/contract/luax_structured_continuation_contract.cpp; tools/verify_m6_async_transfer.py; CMakeLists.txt
last_checked: 2026-08-20
applies_to: LUX-602 neutral AwaitRequest and pointer-free TransferValue
---

# 中立 AwaitRequest 与跨线程 TransferValue

`LUX-602` 把 continuation 的“为什么等待”和“完成了什么”冻结为 Luax 自己的中立数据合同。Host 返回的
`HostSuspend` 必须拥有一个 `AwaitRequest`；Runtime 校验并计费后，通过 `ExecutionSuspended::request` 把它发布给
ExecutionCell。RPC、Repository、Timer 或 Actor adapter 可以据此发起外部工作，但 YanGameServer 类型、future、socket、
callback 和 VM 指针都不进入 Luax public ABI。

```text
Isolate owner                         foreign completion thread
    │ HostSuspend(AwaitRequest)                   │
    ├─ validate / retained meter                  ├─ build detached TransferValue
    ▼                                             ▼
ExecutionSuspended.request              bounded application owner queue
    │                                             │
    └──────── adapter starts work ────────────────┘
                                                  │
                                      owner dequeues completion
                                                  ▼
                                  Isolate::resume(handle, values)
                                      validate / meter / VM materialize
```

foreign thread 不能调用 `resume`、`cancel` 或其他 Isolate API；它只构造 detached 值并投递应用拥有的 owner queue。
Luax 不在本切片中提供第二套 scheduler 或隐式线程池。`validateTransferValue(s)` 可在生产者或队列入口提前拒绝超限值，
而 owner-thread `resume` 在接触 VM 前仍执行权威校验。错误线程直接调用 `resume` 返回 `wrong_thread`，不消费 pending
continuation。

## AwaitRequest

`AwaitRequest` 是以下四种不可含业务对象的 variant：

| kind | 中立字段 | 用途边界 |
|---|---|---|
| `RpcAwait` | service、method、payload | 请求一个命名服务方法 |
| `RepositoryAwait` | repository、operation、payload | 请求一个命名存储操作 |
| `TimerAwait` | delay nanoseconds | 请求 owner/scheduler 的延迟唤醒 |
| `ActorMessageAwait` | tagged recipient、message、payload | 请求向强类型 actor identity 发消息 |

payload 统一为 `TransferValue`。名称非空并受单字段与请求总字节上限约束；Timer delay 有独立上限；actor recipient 与
payload 中的 tagged scalar 必须出现在 Runtime 的有界类型注册表且符合 bit width。请求的逻辑大小在发布 suspension
前进入 retained-byte hard limit，因此超限请求不会发布 handle，VM frame 会回滚且 Isolate 可复用。

## TransferValue

`TransferValue` 是 immutable-by-interface 的 detached tree，支持 nil、bool、精确 int64、double、string、buffer、
tagged scalar、array 与 object。它的存储不含 `ObjectHandle`、GC object、raw pointer、Runtime handle、callback 或
shared ownership。number 相等按 IEEE-754 位模式比较，array 保持顺序，object factory 按 key byte order canonical
排序并拒绝重复 key，因而同一输入不会依赖 hash/container 遍历顺序。

每次校验同时限制总逻辑字节、节点、深度、累计 string/buffer 字节、array elements、object entries 和 object key
字节；所有加法先检查 underflow/overflow。Runtime 还把 completion 的 string/buffer 累计上限与暂停 Host function 的
结果限制取更严格值，并在入 VM 前验证所有 tagged scalar。失败返回稳定错误且 pending continuation 保持可取消/可重试。

owner 恢复时才递归创建 VM table、string 与 buffer：array 使用从 1 开始的整数 key，object 使用 canonical string key。
Lua table 本身不保存 nil entry，因此 nil array element 表现为 hole，nil object value 读取为 nil；跨线程 tree 仍保留原始
shape，VM 物化遵循 Lua table 语义。逻辑 result、copy 与 conversion bytes 在物化前计费，物理 VM allocation 继续归原
module/invocation ledger。

## 本切片边界

`LUX-602` 只关闭中立表达、pointer-free completion 与 owner-only materialization；后继状态为：

- `LUX-603` 已冻结 complete/cancel/timeout/shutdown/old-generation 的 owner-turn 单赢家 terminal race，详见
  [Continuation 单赢家终态仲裁](continuation-terminal-arbitration.md)；
- `LUX-604` 已统一 suspend/resume 前后的剩余 instruction/native/heap/retained/Host budget，见
  [Continuation 跨 turn 预算继承](continuation-budget-inheritance.md)；
- `LUX-605` 已补齐 late completion、duplicate resume、cancel storm 与 close race 压力证据，见
  [Continuation 压力与竞态证据](continuation-race-stress-evidence.md)。

应用仍负责把 completion 投递到 owner queue；Runtime 已负责 generation handle 的 winner/loser 仲裁和 exactly-once frame
release。该应用 owner queue 仍属于 M7 adapter，不因 M6 压力合同而伪装成 Luax 内建 scheduler。

`BIND-401/402` 在这条边界上增加显式 `AsyncReturnCodec<T>`：typed callable 只能下降为同一个 `HostSuspend/AwaitRequest`，
Runtime 才生成 ContinuationHandle。`BIND-403` 已用 handle-free encoder 把批准 completion type 编码为有界、move-only
owner-queue packet；Runtime owner 仍执行权威校验与 resume/cancel。见
[Bind 结构化异步返回](bind-structured-async-returns.md) 和
[Bind detached 异步完成包](bind-detached-async-completions.md)。

## 可执行证据

`luax_structured_continuation_contract` 覆盖四种 neutral request 的公开校验、RPC request 发布与 retained 计费、foreign
thread 只生产/排队而 owner 恢复、标量与嵌套 array/object/buffer/tagged scalar 物化、重复 object key、未注册 tag、
request name、Timer delay、TransferValue depth/result count hard limit，以及所有 resume 校验失败后 pending 状态保持。
installed consumer 编译并校验同一 public tree/request API。`verify_m6_async_transfer.py` 静态锁定四种 variant、pointer-free
storage、owner-only resume、Runtime validation/meter/materialization、文档与计划状态，并拒绝 YanGameServer 类型进入边界。
