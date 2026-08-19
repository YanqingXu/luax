---
status: current
owner: BIND-401/BIND-402
verified_against: include/luax/bind/AsyncReturn.hpp; include/luax/bind/Function.hpp; include/luax/bind/Overload.hpp; include/luax/Host.hpp; src/luax/runtime.cpp; tests/contract/luax_bind_async_return_contract.cpp; tests/contract/compile_fail/bind_async_raw_host_suspend.cpp; tests/contract/compile_fail/bind_async_unapproved_task.cpp; tests/contract/compile_fail/bind_async_borrowed_completion.cpp; tests/packaging/consumer/bind_main.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_bind_async_return.py; CMakeLists.txt
last_checked: 2026-08-20
applies_to: explicitly approved C++ async return types lowered through Luax::Bind
---

# Bind 结构化异步返回

`BIND-401/402` 让 Host 可以把一个显式批准的 C++ Task/async return 类型交给 `bind::function` 或
`bind::overload`，但没有在 Bind 中建立 scheduler、future registry、completion callback 或第二套 terminal state。
所有挂起仍进入 M6 已有的 `HostSuspend → ExecutionSuspended → ContinuationHandle` 主链。

```text
typed callable -> owned async return -> AsyncReturnCodec<T>::suspend
                                      -> HostSuspend{AwaitRequest, retainedBytes}
                                      -> Runtime validation/budget
                                      -> ExecutionSuspended{ContinuationHandle, ...}
```

## 显式批准点

`AsyncReturnCodec<T>` 是未定义的 public extension point。一个批准的 specialization 必须：

- 定义逻辑 `completion_type`；它只生成 descriptor result shapes，不作为 Runtime 中的 C++ 对象保存；
- 提供 `noexcept Result<HostSuspend> suspend(T&&)`，消费 owned async value；
- 只交出中立 `AwaitRequest` 与声明的 retained bytes，不能交出 VM/GC identity、ContinuationHandle 或回调。

内建 `AsyncReturn<Completion>` 是 move-only、data-only 的参考实现。自定义 Task 无 codec 时不满足
`AsyncReturnEncodable`；裸 `HostSuspend` 也不是同步 return codec。completion type 必须能使用既有严格 return codec
描述，并且不能是 reference、`string_view` 或包含 borrowed element 的 optional/tuple/Result。这样同步 API 不能靠一个
特殊值悄悄伪造挂起，host 也必须逐类型表达批准意图。

## 单一下降路径

`bind::function` 与 `bind::overload` 共用 `invokeFunction`。同步 callable 在 `ReturnSink` 中事务编码并产生
`HostStep::completed`；批准的异步 callable 通过 codec 产生 `HostStep::suspended`。mixed overload 可以包含两种
candidate，但参数 shape 选择仍遵守 BIND-105 的顺序无关、同分 fail-closed 规则。

`HostFunctionSignature::resultMode` 明确区分 `completed` 与 `structured_async`，并进入顺序无关 compatibility identity；
相同参数/结果 shape 的同步和异步 API 不会获得同一个 identity。Runtime 注册期拒绝未知 mode，descriptor logical bytes
也包含这个固定字段；这构成 distinct compatibility identities 的可执行合同。

## M6 所有权与预算复用

Bind 不创建 ContinuationHandle。Runtime 在 owner thread 校验 codec 产生的 AwaitRequest、request logical bytes 与
declared retained bytes 后，才发布已有 generation-bound handle。deadline、cancellation、module epoch、instruction/native/
heap/Host budget、late/duplicate/stale 仲裁和 exactly-once release 均继续由同一个 `ContinuationState` 负责。

动态合同覆盖内建 wrapper、自定义 move-only Task codec、Result/tuple completion descriptor、sync/async mixed overload、
codec error、非法 AwaitRequest、resume、cancel、retained accounting 与终态指标归零。configure-time 负合同拒绝裸
`HostSuspend`、未批准 Task 和 borrowed completion；installed consumers 同时编译 public codec 并实际执行
`dispatch → suspend → resume/cancel`。

## 后继边界

本切片不把 C++ Task、future 或 coroutine 对象保存在 Luax，也不提供 completion-thread queue。`BIND-403` 仍需定义
批准 completion type 到有界 `TransferValue` 的 detached 编码与 application/ExecutionCell owner-queue packet；foreign
thread 只能生产该 packet，最终 `resume/cancel` 仍由 owner 执行。YanGameServer 的具体 Task 与 ExecutionCell adapter
属于 M7，不能反向成为 Luax Core 依赖。
