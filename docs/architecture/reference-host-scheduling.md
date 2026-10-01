---
status: current
verified_against: examples/game_reference/concurrent.hpp; examples/game_reference/concurrent.cpp; examples/game_reference/concurrent_cli.cpp; examples/game_reference/completion_workers.hpp; examples/game_reference/execution.hpp; examples/game_reference/driver.hpp; examples/game_reference/await_router.hpp; tests/contract/luax_reference_multiawait_contract.cpp
last_checked: 2026-10-01
applies_to: P6/P7 Luax local reference host; not the public Runtime scheduler
---

# 本地宿主的非阻塞调度与有界并发

P6/P7 的调度、玩家仓储、请求去重和代际协调全部位于 `examples/game_reference`。RuntimeV2 的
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
    Pool --> Step[通用执行步骤：终态或挂起]
    Step --> AwaitQueued[有界 AwaitQueued：等待外部配额]
    AwaitQueued --> Jobs[Repository 作业队列]
    AwaitQueued --> Timer[Owner Timer 到期队列]
    Jobs --> Workers[固定数量 worker：快照读取]
    Workers --> Outbox[有界 detached 完成队列]
    Outbox --> Owner
    Timer --> Owner
    Owner --> Resume[原实例 resume]
    Resume --> Step
    Step --> Commit[终态：提交或丢弃／释放占用]
```

stdin reader 只生成原始字符串，worker 只拿经校验的 detached Await 请求、资料快照和完成身份。它们不持有 Runtime、
Isolate、ContinuationHandle、模块或 VM 对象。POSIX 输入使用 poll/read；Windows pipe 使用
PeekNamedPipe，console 使用带超时的输入事件读取。owner 不执行 getline、仓储等待或逐请求 join。
线程仅在 shutdown/异常清理时 join，仓储模拟延迟可以被 shutdown 中断。

owner 每轮处理至多 32 行输入与 32 个完成值，检查逻辑时间和超时，空闲时最多等待 2 ms。
有限的脚本执行和 Bundle prepare/shadow 仍在 owner turn 内同步完成，受执行及内存预算保护。

## 通用执行步骤与业务适配

`driver.hpp` 的 `ExecutionDriver` 统一消费 dispatch/resume 产生的 `ExecutionStep`，返回挂起请求或
detached 返回值、错误及执行快照。每次再次挂起都会保存新的 ContinuationHandle 和 AwaitRequest；
驱动不检查奖励响应，也不管理 Effect。Runtime 拒绝完成值但保留 pending frame 时，驱动选择 cancel
后形成请求失败。脚本错误和首次 dispatch 失败也形成终态。

`execution.hpp` 的 `Generation` 负责奖励适配：校验现有五字段响应，跨等待轮次保留 invocation
暂存区，终态成功时交给 owner 提交，失败时丢弃。响应格式错误是单个请求失败，宿主继续接收请求。
仅终态释放 Slot 和玩家占用；等待外部配额与再次挂起均保留原代及原实例。

同步辅助调用和私有 shadow 也循环消费相同步骤，通过本地 provider 的完成值继续执行；这些便利调用
不实际等待 Timer 的墙钟延迟。线上 `serve` 使用 owner 到期队列。内部 `luax_reference_host_support`
目标供 executable 和 CTest 共用，不安装为公共 scheduler。

## 请求准入与玩家顺序

请求按输入顺序进入有界队列。pump 选择当前 active 代的空闲 Slot；同 PlayerId 在全部代际中只能
占用一个 Slot。被同玩家阻塞的请求可被其他玩家越过，同玩家请求不会互相越过。排队请求在真正
dispatch 时选择版本；已经挂起的请求继续使用原代和原 Slot。

Slot 准入与外部作业准入分开。owner 先取得空闲 Slot 执行，即使外部 reservation 已满，零次 Await
的同步请求仍可完成。实际挂起后才路由并申请外部配额；暂满时进入 `AwaitQueued`。该队列最多一个
等待项/占用 Slot，受每代 1–8 个实例和最多三代限制；每项 logical bytes 不超过 `jobBytes`，总量
最多为驻留 Slot 数乘 `jobBytes`，单独输出 `await_queued_bytes`。队首优先获得释放的配额，后来的
挂起不能越过它。准入外部作业后释放 owner 暂存的 detached 作业副本。

请求数与字节预算覆盖排队及执行中的唯一请求；一个 in-flight RequestId 最多关联八个提交 ticket。
配额不足时返回 `request_queue_full` / `duplicate_waiter_limit` / `profile_capacity`，不执行脚本或提交
Effect。字节计费是编码或 detached logical bytes 加固定元数据估算；宿主容器数量也有硬上限，
这些宿主分配不是 VM memory ledger 的组成部分。

每个请求从 owner 准入时间计算 TTL，包含请求队列、AwaitQueued 和全部 Await。owner 判断 deadline 并 cancel
continuation，终态标记 `deadline`；Runtime 的 continuation cancellation 指标仍计为 cancel。
并发宿主不向 VM 注入不可回放的 steady-clock deadline；指令/native-work 各 100000，恢复不重新分配
指令、native-work 或 invocation 内存预算。`maxAwaitRounds` 默认 64，可配置 1–1024；超过上限的
实际挂起立即取消 frame，以 `await_round_limit` 失败并丢弃 Effect。
旧 `timeout` 演示继续展示 Runtime 本身的跨 turn deadline 检查。

## 完成身份与背压

完成身份是 `(epoch, InstanceId, InvocationId, AwaitSeq, RequestId)`。dispatch 身份的 AwaitSeq 为 0；
每次实际挂起递增，从 1 开始，即使随后因为轮次或 provider 限制被取消，也保留该轮身份。
InstanceId 和 InvocationId 在宿主会话内
单调分配，重新 prepare 同一 epoch 或重试同一 RequestId 都不会复用执行身份。记录中的实例、
invocation、提交 ticket 分别使用 TypeTag `103:1`、`104:1`、`105:1`；业务领域 ID 仍是 `101:1`、`102:1`。

reservation 按 `(InvocationId, AwaitSeq)` 索引，再核对完整身份。owner 仅在已经准入且完整身份匹配
当前 pending Job 时 resume。取消/超时立即释放 VM frame 和玩家锁；已投递的 Repository reservation
保留到实际完成或 shutdown，owner Timer 则立即移除到期项和 reservation。
迟到完成只能释放自己的 reservation，不能释放其他 invocation 或新轮次的 reservation，也不能恢复
新的同 RequestId 执行。AwaitQueued 尚未准入的完成值被丢弃，不会污染随后合法投递的去重身份。
最近 256 个已处理完成身份用于
区分 duplicate/stale 指标；即使超出该窗口，完整身份检查仍拒绝旧数据。

reservation 的数量和字节预算覆盖 Repository 和 Timer 等待；实际 worker 作业队列也检查数量/字节。
每项计 104 bytes 身份/元数据，加 `validateAwaitRequest` 的 logical bytes 与 detached 作业快照 bytes。
完成值另计 72 bytes 元数据加 detached logical bytes；profiles/load 的两个 integer 完成值共 90 bytes。
单项作业超过预算以 `await_payload_limit` 失败，单项完成值超过预算以 `await_completion_limit` 失败。
数量或总量暂满采用等待；正常背压不会丢弃结果。
完成队列先验证 detached value，再按数量和 logical bytes 计费。队列满时 worker 等待空间，owner
继续处理其他事件，正常背压不丢结果。每个 worker 另有一个固定故障身份槽，投递失败时由 owner
取消对应执行并丢弃 Effect。shutdown 关闭队列、唤醒所有等待者，再回收线程。

## 本地 Await 路由

`AwaitRouter` 按类型选择 provider，Repository 再按 repository/operation 注册处理器；`profiles/load`
只是业务 handler，通用驱动不硬编码它。处理器验证 typed payload，从 owner 权威状态产生 detached
快照。未知 Repository 操作返回 `unsupported_repository_operation`；RPC、ActorMessage 返回
`unsupported_await_kind`，均取消该 pending frame 并形成请求失败。

`timer.wait_ms(Integer)` 由 Bind 的 `AsyncReturn<void>` 生成 TimerAwait，独立 `Timer` capability 为 4。
示例限制 0–2000 ms，Timer 与 Repository 共用 reservation 配额；owner 到期时投递空完成值，
不占仓储线程。记录的 `delay_ns` 是 uint64 十进制字符串；纳秒向上取整为逻辑毫秒，最大 2000 ms。

## 有限请求去重与提交

RequestId 是会话内的全局请求键。fingerprint 包含 entrypoint、PlayerId、金额、fail 标志、seed 和注入 clock，
不包含传输延迟、TTL 或重复完成故障开关。同键不同业务内容返回 `request_id_conflict`。
相同 in-flight 请求共用一次执行；成功请求在有界 FIFO cache 中保留原响应，缓存命中直接返回。
coalesced/cache 响应的 Effect 数量为零，不重复发奖；原响应余额可能早于当前仓储余额。

错误、取消、超时不进入成功缓存，可以用同 RequestId 重试，新执行获得新 InvocationId。
缓存按数量及字节淘汰；淘汰后同键可以重新执行。它提供有限内存去重窗口，没有跨进程持久幂等。
业务调用者必须知道窗口，未来真实事务仍需持久请求键。

每个 invocation 的奖励暂存区独立；成功后检查 expected version，并一次发布 next-state 和 Effect。
错误、超时、取消、仓储投递失败均清空暂存区。同玩家串行使旧代与新代不能同时提交该玩家状态。

默认 `grant` 保留一次资料 Await；`probe_sync` 用显式状态参数形成零次 Await 响应，无 Effect。
`grant_multi` 执行 profile.load → 暂存奖励 → profile.load 核对资料 → timer.wait_ms(40)，最后一次提交。
第二轮核对失败、取消或超时均丢弃第一轮暂存奖励。`serve --entrypoint` 选择入口，内置短演示使用
固定场景中的入口；`probe_bad_response` 是响应格式失败探针。

## 代际与并发回放

prepare 完整构造 candidate 实例池再发布；shadow 使用新建的私有 Runtime 在当前状态副本执行并
比较结果，避免修改 live 实例。当前脚本无持久模块业务状态；从日志重建持久状态 baseline 留到后续。
activate 保留旧 active 的 rollback pin；rollback 恢复旧 active；commit 关闭 rollback window。
retiring 池在没有 role pin 和 pending Slot 后 collect。迟到 packet 只含 detached 数据，不阻止 VM 池
释放；完整身份阻止重新 prepare 同一 epoch 后发生 ABA 恢复。

并发记录格式 `luax.reference.concurrent` v2 保存兼容身份、池/队列配置、每个实例的签名 Bundle
digest 和初始化结果，以及 owner 输入/输出事件。事件包含 sequence、逻辑 time_ms、路由、请求、
每轮 Await 操作、完整身份、wait_queued/wait_admitted/wait_released 调度状态、完成值、终态、状态、
Effect、响应和代际控制。初始玩家状态固定 100/1，事件中的 before/after
与最终 snapshot 一并比较。seed 和业务 clock 随请求记录。

仅接受并发 v2；v1 返回明确的 `unsupported concurrent record format: only v2 is supported`，没有隐式
升级。旧独立顺序 `luax.reference.replay` v2 模式继续保留；新增 Timer descriptor 改变示例 Host API hash，
旧资产身份不能作为新 Bundle 的兼容身份使用，RuntimeV2 的 canonical identity 和公共 ABI 保持不变。

回放不创建 worker、读取 stdin 或自主产生 Timer 完成，按记录中的 owner 输入事件恢复全新实例，直接
使用记录中的完成值和逻辑时间。每次输入产生的输出立即比较，报告 event、RequestId、InvocationId、
AwaitSeq 和首个字段路径；处理完成乱序、取消后
迟到、重复提交、队列限制、回滚和回收。状态与 Effect 只作用于私有内存副本，不提交权威外部 Effect。
物理 worker 时序、GC/heap 计数及 wall-clock 耗时不参与比较。
`concurrent-tamper` 优先修改第二轮资料完成值，无第二轮时修改第一轮；第二轮恢复后立即报告分歧。

普通 `serve` 不保存 journal。`--record` 和内置并发演示保存有界会话，journal 限 4096 个事件及
2 MiB 编码预算；完整记录解码限 4 MiB。超过上限明确终止并经 RAII 清理 pending frame，首版没有
自动日志轮转或超限会话恢复；需要长时间运行时使用普通 serve。

## 配额、指标与交付边界

具体 CLI 配额和默认值由 [示例 README](../../examples/game_reference/README.md#并发配置) 统一维护。
所有实例及 shadow clone 共用 128 MiB process/service VM memory group，各实例仍有 64/16/4 MiB
generation/module/invocation 限额。驻留代上限三代，当前演示资产只提供 epoch 1 和 2。

控制台输出请求、ticket、instance、invocation、版本身份、执行/预算/GC/Await/Effect；指标覆盖
inflight、waiting、请求字节、worker 队列峰值、完成队列峰值/字节/背压、去重命中/淘汰、终态、
stale/duplicate 完成、`old_round_completions`、`await_rounds`、`multi_await_invocations`、
`round_limit_failures`、`repository_waits`、`timer_waits`、AwaitQueued 数量/字节峰值、reservation 字节、
resident 和共享 process live。正常 shutdown 归零 AwaitQueued、Timer、pending、resident、reservations
及 VM process live。stdin EOF 排空执行与外部完成后退出；quit 立即取消执行并关闭队列。

当前状态为“已实现／待验证”。新增动态合同、continuation budget/terminal、两份脚本 lint 和既有 Host
工具合同已在本地 Linux/GCC 与 Windows/MSVC 构建运行，复现命令见示例 README。正式 fuzz/sanitizer、
跨平台 CI、长稳、性能和发布证据继续后置，未修改 YanGameServer 或其他仓库。
