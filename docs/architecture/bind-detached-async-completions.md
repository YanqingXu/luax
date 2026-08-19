---
status: current
owner: BIND-403
verified_against: include/luax/bind/AsyncCompletion.hpp; include/luax/bind/AsyncReturn.hpp; include/luax/bind/Function.hpp; include/luax/Async.hpp; include/luax/Isolate.hpp; tests/contract/luax_bind_async_completion_contract.cpp; tests/contract/compile_fail/bind_async_completion_object_handle.cpp; tests/contract/compile_fail/bind_async_completion_direct_packet.cpp; tests/packaging/consumer/bind_main.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_bind_async_completion.py; CMakeLists.txt
last_checked: 2026-08-20
applies_to: BIND-403 typed completion encoding and application owner-queue packets
---

# Bind detached 异步完成包

`BIND-403` 关闭 C++ Task 完成线程与 M6 owner-only resume 之间的类型化空隙，但不把 scheduler、ExecutionCell、
队列或 continuation registry 放进 Luax：

```text
owner dispatch/suspend                         foreign completion producer
    │ keeps generation-bound owner capability       │ owns typed completion
    │                                                ├─ AsyncCompletionEncoder<Task>
    │                                                ├─ strict ValueCodec encoding
    │                                                ├─ TransferValue validation
    │                                                ▼
    │                                  move-only AsyncCompletionPacket
    │                                                │
    └──────── application correlation + bounded owner queue ────────┘
                                                     │
                                         owner dequeues packet
                                                     ▼
                                  existing resume(values) / cancel(error)
```

## 按批准类型编码

`AsyncCompletionEncoder<AsyncReturnType>` 的输入精确等于该类型已批准的
`AsyncReturnCodec<AsyncReturnType>::completion_type`。它复用 `ValueCodec<T>` 和 `ReturnSink`，因此整数、number、
字符串、buffer、scoped enum、TaggedScalar、optional、tuple、`Result`、`Status` 与 void 不建立第二套转换矩阵。
borrowed `string_view`/`ValueView`、`OwnedValue` 和 descriptor 明确为 object-handle 的 codec 不满足
`CompletionPacketEncodable`；自定义 codec 即使违反声明产生 object handle，运行期转换仍 fail closed。

`AsyncCompletionLimits::fromRuntimeConfig` 在 owner 启动工作前复制 max results、string/buffer、diagnostic、
TransferValue tree 和 TaggedScalar registry 限制。encoder 只拥有该快照，可以 move 到 worker，不保存 Runtime 或 VM
对象。生产者先受 `ReturnSink` 的 strict result 限制，再受 `validateTransferValues` 的 total bytes、nodes、depth、
collection 与 payload 限制；owner resume 仍执行 Runtime 权威校验和继承预算，不信任生产者预检。

## Packet 与失败语义

`AsyncCompletionPacket` 是不可复制、可移动、immutable-by-interface 的 owner-queue payload。成功分支仅含
`vector<TransferValue>` 与已验证统计；构造函数私有，因此不能伪造“已验证”状态。失败分支保存 code、phase、stop reason、
有界 message/module/location 和可选 budget，不保存 `Error::cause` 的 shared ownership。owner 出队后才通过 `toError()`
物化终态 Error 并调用既有 cancel；这让 codec、allocation、limit 和 Task `Result` failure 都能有界投递，而不是在 foreign
thread fallback 执行 VM。若 Task 错误错误地携带 `completed/yielded` stop reason，encoder 会将其归一化为
`invalid_argument/runtime_fault`，保证 failure packet 能进入既有 terminal arbitration，而不是让 pending frame 泄漏。

包本身不含 continuation identity 或 correlation key。应用的 ExecutionCell adapter 在 owner 保存真正 handle，并用自己的
有界 correlation/envelope 把 packet 对应回等待项。这样 producer 永远不持有 Isolate/ContinuationHandle，Luax 也不假装
拥有 YanGameServer 队列。多 operation 的 queue saturation/backpressure policy 属于 M7 adapter。

## 终态复用与证据

owner 对 values packet 调用既有 `resume`，对 failure packet 调用既有 `cancel`。没有 Bind terminal flag、future registry 或
二次释放路径；duplicate、late、cancelled、deadline、shutdown、retired generation 和 stale handle 全部继续进入 M6 的同一
winner/loser 状态机。

动态合同用真实 `std::jthread` producer 和容量为 2 的 application queue 证明 worker 函数签名只含 encoder、typed
completion 与 queue；覆盖 tuple/Result、void、RuntimeConfig limit snapshot、成功 resume、duplicate/late loser、detached
failure、非法 terminal 归一化、超限 failure、retained 归零和 exactly-once release。configure-time 负合同拒绝 object-handle completion 与直接
packet 构造；容量填满时 queue 明确返回拒绝而不在 caller thread fallback 执行；installed Bind/Runtime consumers 编译并
执行同一公开路径。
