---
status: current
verified_against: examples/game_reference/concurrent.hpp; examples/game_reference/concurrent.cpp; examples/game_reference/concurrent_cli.cpp; examples/game_reference/completion_workers.hpp; examples/game_reference/execution.hpp
last_checked: 2026-10-01
applies_to: P6 Luax local reference host; not the public Runtime scheduler
---

# 本地宿主的非阻塞调度与有界并发

P6 的调度、玩家仓储、请求去重和代际协调全部位于 `examples/game_reference`。RuntimeV2 的
`dispatch/resume/cancel`、Bind `AsyncReturn` 和每个 Isolate 一个 pending continuation 的合同保持不变。
构建及运行入口见 [示例 README](../../examples/game_reference/README.md)。

## Owner 与实例池

`ConcurrentHost` 的创建、全部方法、快照及销毁属于同一个 owner thread。每代拥有配置数量的 Slot，
每个 Slot 含独立 Runtime/Isolate/模块；一次 invocation 只能占用一个 Slot。模块内存不在实例间共享。
业务状态显式存放在宿主仓储，示例脚本不依赖模块持久可变状态。

```mermaid
flowchart LR
    Input[输入线程：有界原始行队列] --> Owner[Owner：接收／超时／取消／路由]
    Owner --> Pool[Active 实例池：dispatch]
    Pool --> Jobs[有界仓储作业队列]
    Jobs --> Workers[固定数量 worker：快照读取]
    Workers --> Outbox[有界 detached 完成队列]
    Outbox --> Owner
    Owner --> Resume[原实例 resume]
    Resume --> Commit[成功后提交状态与 Effect]
```

stdin reader 只生成原始字符串，worker 只拿不可变 `State` 快照和完成身份。它们不持有 Runtime、
Isolate、ContinuationHandle、模块或 VM 对象。POSIX 输入使用 poll/read；Windows pipe 使用
PeekNamedPipe，console 使用带超时的输入事件读取。owner 不执行 getline、仓储等待或逐请求 join。
线程仅在 shutdown/异常清理时 join，仓储模拟延迟可以被 shutdown 中断。

owner 每轮处理至多 32 行输入与 32 个完成值，检查逻辑时间和超时，空闲时最多等待 2 ms。
有限的脚本执行和 Bundle prepare/shadow 仍在 owner turn 内同步完成，受执行及内存预算保护。

## 请求准入与玩家顺序

请求按输入顺序进入有界队列。pump 选择当前 active 代的空闲 Slot；同 PlayerId 在全部代际中只能
占用一个 Slot。被同玩家阻塞的请求可被其他玩家越过，同玩家请求不会互相越过。排队请求在真正
dispatch 时选择版本；已经挂起的请求继续使用原代和原 Slot。

请求数与字节预算覆盖排队及执行中的唯一请求；一个 in-flight RequestId 最多关联八个提交 ticket。
配额不足时返回 `request_queue_full` / `duplicate_waiter_limit` / `profile_capacity`，不执行脚本或提交
Effect。字节计费是编码或 detached logical bytes 加固定元数据估算；宿主容器数量也有硬上限，
这些宿主分配不是 VM memory ledger 的组成部分。

每个请求从 owner 准入时间计算 TTL，包含排队及 Await 时间。P6 在 owner 上判断 deadline 并 cancel
continuation，终态标记 `deadline`；Runtime 的 continuation cancellation 指标仍计为 cancel。
P6 不向 VM 注入不可回放的 steady-clock deadline；指令/native-work 各 100000，保持有限片段。
旧 `timeout` 演示继续展示 Runtime 本身的跨 turn deadline 检查。

## 完成身份与背压

完成身份是 `(epoch, InstanceId, InvocationId, RequestId)`。InstanceId 和 InvocationId 在宿主会话内
单调分配，重新 prepare 同一 epoch 或重试同一 RequestId 都不会复用执行身份。记录中的实例、
invocation、提交 ticket 分别使用 TypeTag `103:1`、`104:1`、`105:1`；业务领域 ID 仍是 `101:1`、`102:1`。

owner 仅在完整身份匹配当前 pending Job 时 resume。取消/超时立即释放 VM frame 和玩家锁，但
仓储 reservation 保留到原作业第一次投递成功或失败。迟到完成可释放自己的 reservation，不能释放
其他 invocation 的 reservation，也不能恢复新的同 RequestId 执行。最近 256 个已处理完成身份用于
区分 duplicate/stale 指标；即使超出该窗口，完整身份检查仍拒绝旧数据。

reservation 的数量和字节预算覆盖待完成仓储作业；实际 worker 作业队列也检查数量/字节。
完成队列先验证 detached value，再按数量和 logical bytes 计费。队列满时 worker 等待空间，owner
继续处理其他事件，正常背压不丢结果。每个 worker 另有一个固定故障身份槽，投递失败时由 owner
取消对应执行并丢弃 Effect。shutdown 关闭队列、唤醒所有等待者，再回收线程。

## 有限请求去重与提交

RequestId 是会话内的全局请求键。fingerprint 包含 PlayerId、金额、fail 标志、seed 和注入 clock，
不包含传输延迟、TTL 或重复完成故障开关。同键不同业务内容返回 `request_id_conflict`。
相同 in-flight 请求共用一次执行；成功请求在有界 FIFO cache 中保留原响应，缓存命中直接返回。
coalesced/cache 响应的 Effect 数量为零，不重复发奖；原响应余额可能早于当前仓储余额。

错误、取消、超时不进入成功缓存，可以用同 RequestId 重试，新执行获得新 InvocationId。
缓存按数量及字节淘汰；淘汰后同键可以重新执行。它提供有限内存去重窗口，没有跨进程持久幂等。
业务调用者必须知道窗口，未来真实事务仍需持久请求键。

每个 invocation 的奖励暂存区独立；成功后检查 expected version，并一次发布 next-state 和 Effect。
错误、超时、取消、仓储投递失败均清空暂存区。同玩家串行使旧代与新代不能同时提交该玩家状态。

## 代际与并发回放

prepare 完整构造 candidate 实例池再发布；shadow 使用新建的私有 Runtime 在当前状态副本执行并
比较结果，避免修改 live 实例。当前脚本无持久模块业务状态；从日志重建持久状态 baseline 留到后续。
activate 保留旧 active 的 rollback pin；rollback 恢复旧 active；commit 关闭 rollback window。
retiring 池在没有 role pin 和 pending Slot 后 collect。迟到 packet 只含 detached 数据，不阻止 VM 池
释放；完整身份阻止重新 prepare 同一 epoch 后发生 ABA 恢复。

并发记录格式 `luax.reference.concurrent` v1 保存兼容身份、池/队列配置、每个实例的签名 Bundle
digest 和初始化结果，以及 owner 输入/输出事件。事件包含 sequence、逻辑 time_ms、路由、请求、
Await、完成值、终态、状态、Effect、响应和代际控制。初始玩家状态固定 100/1，事件中的 before/after
与最终 snapshot 一并比较。seed 和业务 clock 随请求记录。

回放不创建 worker 或读取 stdin，按记录中的 owner 输入事件恢复全新实例，直接使用记录中的完成值
和逻辑时间。每次输入产生的输出立即比较，报告首个不同的事件和字段路径；处理完成乱序、取消后
迟到、重复提交、队列限制、回滚和回收。状态与 Effect 只作用于私有内存副本，不提交权威外部 Effect。
物理 worker 时序、GC/heap 计数及 wall-clock 耗时不参与比较。

普通 `serve` 不保存 journal。`--record` 和内置并发演示保存有界会话，journal 限 4096 个事件及
2 MiB 编码预算；完整记录解码限 4 MiB。超过上限明确终止并经 RAII 清理 pending frame，首版没有
自动日志轮转或超限会话恢复；需要长时间运行时使用普通 serve。

## 配额、指标与交付边界

具体 CLI 配额和默认值由 [示例 README](../../examples/game_reference/README.md#并发配置) 统一维护。
所有实例及 shadow clone 共用 128 MiB process/service VM memory group，各实例仍有 64/16/4 MiB
generation/module/invocation 限额。驻留代上限三代，当前演示资产只提供 epoch 1 和 2。

控制台输出请求、ticket、instance、invocation、版本身份、执行/预算/GC/Await/Effect；指标覆盖
inflight、waiting、请求字节、worker 队列峰值、完成队列峰值/字节/背压、去重命中/淘汰、终态、
stale/duplicate 完成、resident 和共享 process live。正常 shutdown 归零 pending、resident、reservations
及 VM process live。stdin EOF 排空执行与外部完成后退出；quit 立即取消执行并关闭队列。

当前状态为“已实现／待验证”。开发短演示支持实现进度，正式 fuzz/sanitizer、跨平台运行、长稳、性能
和发布证据继续后置，未修改 YanGameServer 或其他仓库。
