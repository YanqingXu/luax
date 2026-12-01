---
status: current
verified_against: examples/game_reference/common.hpp; examples/game_reference/main.cpp; examples/game_reference/execution.hpp; examples/game_reference/driver.hpp; examples/game_reference/await_router.hpp; examples/game_reference/concurrent.cpp; examples/game_reference/concurrent_cli.cpp; examples/game_reference/records.hpp; examples/game_reference/build_assets.cpp; CMakeLists.txt
last_checked: 2026-10-01
---

# RuntimeV2 本地业务参考宿主

`luax-game-reference` 展示玩家资料加载和奖励发放：签名 Bundle → typed 请求 → Repository Await →
完成队列 → owner resume → 暂存奖励 → 原子提交状态与 Effect → typed 响应。代码只依赖 Luax；
业务、仓储、完成队列与代际协调器位于 `examples/game_reference`，生产宿主仅链接 `Luax::Runtime`
和 `Luax::Bind`。独立的离线 asset builder 链接 `DevelopmentRuntime`，执行编译和签名。

P6/P7 的 `serve` 使用非阻塞 owner loop、有界实例池与固定 worker，支持同步终态、多轮 Repository/Timer
Await、同玩家跨代串行、有限请求去重及并发控制事件回放。调度合同见 [本地宿主调度](reference-host-scheduling.md)，命令与配额见
[示例入口](../../examples/game_reference/README.md)。单请求与顺序回放模式继续保留。

## 构建和运行

需要 C++23、CMake 3.20+、Python 3 和线程库。从仓库根目录运行一次配置与构建命令：

```bash
cmake -S . -B build-fast -DCMAKE_BUILD_TYPE=Release -DLUA_CPP_BUILD_TESTS=OFF -DBUILD_TESTING=OFF
cmake --build build-fast --target luax_reference_demo --parallel
```

这个构建目标生成 executable、v1/v2 签名 Bundle、公钥、Host schema 和五类开发产物。
Windows Visual Studio 使用 `cmake --build build-fast --config Release --target luax_reference_demo --parallel`；
以下 executable 路径相应改为 `build-fast/Release/luax-game-reference.exe`，工具也在 `Release` 子目录。
`reference-assets` 在单配置和多配置生成器中均位于 build directory 根部。

```bash
build-fast/luax-game-reference build-fast/reference-assets run
build-fast/luax-game-reference build-fast/reference-assets cancel
build-fast/luax-game-reference build-fast/reference-assets error
build-fast/luax-game-reference build-fast/reference-assets timeout
build-fast/luax-game-reference build-fast/reference-assets codec
build-fast/luax-game-reference build-fast/reference-assets reload
build-fast/luax-game-reference build-fast/reference-assets record build-fast/session.lxt
build-fast/luax-game-reference build-fast/reference-assets replay build-fast/session.lxt
build-fast/luax-game-reference build-fast/reference-assets tamper build-fast/session.lxt build-fast/altered.lxt
build-fast/luax-game-reference build-fast/reference-assets replay build-fast/altered.lxt
```

最后一条演示预期返回 exit code **2**，输出首次分歧的 entry、request 和字段路径。
其他演示正常完成返回 0；输入、签名或加载失败返回 1。`error` / `cancel` / `timeout` 的 0 表示
演示流程完成，业务失败信息仍由 `stop` / `error` 字段报告。

默认玩家 ID 为 `18446744073709551601`，请求 ID 为 `18446744073709551361`。它们通过
`PlayerId(101:1)` / `RequestId(102:1)` 保持完整 64 位；余额初始 100、版本 1，奖励 25，随机种子 42
产生 bonus 1，成功后余额 126、版本 2、一个 Effect。取消、脚本在 stage 后报错及 Await 超时均保持
初始状态、零已提交 Effect、零 pending continuation。`codec` 演示 NaN payload、负零、int64 下界、
uint64 上界领域 ID、buffer、含零字节 string、规范对象键，以及截断输入拒绝。

## 本地请求输入

单次请求的十进制字段在 C++ 侧严格解析；ID 不经过浮点数。

```bash
build-fast/luax-game-reference build-fast/reference-assets request 18446744073709551601 18446744073709551361 25 42 1700000000123
```

字段为 `PLAYER REQUEST AMOUNT [SEED CLOCK]`。省略 seed/clock 时使用示例默认值。`serve`
从独立输入线程接收有界原始行，owner 持续处理请求、完成、取消和超时，EOF 排空后结束。
每行最多 511 bytes，可附加 `DELAY_MS TIMEOUT_MS`，也可输入热更、取消等控制命令；语法见
[示例入口](../../examples/game_reference/README.md#非阻塞-stdin)。内存仓储最多 256 个玩家。
同玩家按顺序执行，其他玩家可先完成；单个 Isolate 仍只拥有一个 pending continuation。

```powershell
@('18446744073709551601 18446744073709551361 25 42 1700000000123',
  '18446744073709551601 18446744073709551362 25 43 1700000000124') |
    build-fast/Release/luax-game-reference.exe build-fast/reference-assets serve
```

输入请求应具有宿主认可的 RequestId。宿主在有限内存窗口内合并 in-flight 请求并缓存成功响应，
同键业务内容或入口变化会拒绝；缓存淘汰后可重新执行。默认入口 `grant`，可在 serve 加
`--entrypoint probe_sync` / `--entrypoint grant_multi`。后者两次读资料、一次等待 Timer，成功仅提交
一次奖励；同步入口零次 Await、无 Effect。示例没有跨进程持久幂等、TCP listener 或数据库事务。

## 执行与提交边界

- `profile.load(PlayerId)` 使用 Bind 的 `AsyncReturn<tuple<int64,int64>>`，生成带类型标签的
  `RepositoryAwait{profiles,load,payload}`；完成线程从不可变资料快照构造 detached 完成值，只投递数据。
- 通用 `ExecutionDriver` 在 dispatch 与每轮 resume 后返回挂起或 detached 终态；奖励适配层才检查
  五字段响应与 Effect。同步辅助调用和 shadow 循环处理合法挂起；响应格式错误属于请求失败。
- 完成队列默认限制 **8 项 / 64 KiB**，入口先执行 `validateTransferValues`，满时 worker 背压。
  owner 检查 epoch/instance/invocation/await_seq/request 和 pending context，再调用 `resume`；worker 持有的
  内容不包括 Isolate、ContinuationHandle 或 VM 对象。单次旧演示直接准备完成值，用于便利调用。
- `reward.stage` 在当前 invocation 独立暂存区保存玩家、请求、expected state version 和余额。
  暂存区限制 **8 项 / 4096 logical bytes**。成功后对私有 next-state 检查所有 Effect，最后一次发布状态；
  冲突、错误、取消、超时丢弃暂存区。示范 grant 每次 stage 一个奖励。
- `timer.wait_ms(Integer)` 用 `AsyncReturn<void>`，Timer capability 独立授权；0–2000 ms 范围内由
  owner 的有界到期队列完成。Repository 按 repository/operation 注册处理器，未知操作及 RPC/ActorMessage
  明确失败并清理。外部配额满时保留 AwaitQueued，Slot 准入独立于外部作业准入。
- Instruction/native work 各 100000、默认 TTL 5 秒；并发 TTL 由 owner 检查，包含排队及全部等待，
  回放注入记录中的逻辑时间。generation/module/invocation heap 分别 64/16/4 MiB。
  每轮恢复继承原预算；maxAwaitRounds 默认 64，支持 1–1024，超限取消 frame 并丢弃 Effect。
  reload 与并发实例共用各自宿主的 128 MiB process/service memory ledger。
- Host descriptor 的 capability 在注册前对照宿主授予的 Repository/Effect/Timer mask；签名、Bundle 身份、
  owner、类型和执行预算仍由现有 Runtime 合同执行。畸形完成值若被 Runtime 拒绝并保持 frame pending，
  示例选择 owner cancel；其他宿主可选择保留 frame 并重试。

## 记录和回放

旧 `record/replay` 使用有界 LXT detached tree，保存九类兼容身份、每代 Bundle digest、初始化时钟和返回值、初始业务
状态，以及按序的 request、epoch、Await、完成值、seed、clock、Effect、响应、失败与前后状态。
演示记录包含 v1 → v2 → v1 请求顺序及错误、取消。回放创建全新的每代 Runtime/Isolate，从模块初始化
开始，按记录顺序恢复每代上下文，使用记录中的完成值和注入时钟。状态和 Effect 只作用于私有副本。

比较包含类型和浮点位模式，按规范对象键顺序和数组下标报告首次分歧路径；不比较资源计数和 wall-clock
耗时。它没有 VM 堆快照、公开 GC 状态、生产数据库访问或权威 Effect 提交。调用初始化时钟的脚本需把
初始化服务输入一起记录；本例初始化固定为 clock 0，随机流在每次请求中通过显式 seed 创建。

`concurrent-record/concurrent-replay`、`multiawait-record` 和 `serve --record` 使用独立事件 schema
`luax.reference.concurrent` v2，仅接受 v2；旧并发 v1 明确拒绝。每轮保存等待身份、操作、准入状态及
完成值；回放禁止 worker 和自主 Timer 完成，从 owner 事件顺序重建并发实例、完成乱序、超时/取消、
去重及代际控制。第二轮篡改报告 event/request/invocation/await_seq 和首个字段路径，详细边界见
[本地宿主调度](reference-host-scheduling.md#代际与并发回放)。

## 热更与回滚

旧 `reload` 的 `Generations` 管理 active、candidate 和 retiring 的引用。prepare 完整创建新 Runtime/Isolate、完成加载
和初始化，再发布 candidate；shadow 使用私有新实例与两份业务状态副本执行同一请求，比较响应、Effect、失败和状态。
v2 是保持输出语义的业务重构。shadow 成功才可 activate；rollback window 保留旧 active，commit 关闭
window。旧 continuation 保持原 Runtime/Isolate、Bundle 和服务上下文；collect 只释放既无 role pin 又无
pending continuation 的代。最多同时驻留三代。

`reload` 展示旧代 Await、激活 v2、旧代恢复、v2 执行、回滚 v1、再次激活并 commit/collect；shutdown
打印 `resident=0 process_live=0`。shadow 适用于本例无模块持久可变业务状态的脚本；包含模块全局业务状态
的宿主应从该代请求日志重建 shadow baseline，并记录代际控制事件。

`ConcurrentHost` 管理每代实例池，在旧代多个请求或同一请求多轮 Await 挂起时可以切换、回滚或 commit；
shadow 使用私有新实例，不修改 live 模块。池在全部 role pin 和 pending Slot 释放后回收。

## 指标和接入范围

请求输出含 request/player/epoch、root trace=request、causation=0、状态版本、完整 typed 响应、Effect
数量与 logical bytes、stop、instruction/native 剩余量、heap live/peak、GC work、累计 Await/release 和
Host rejection。Effect 与 Await 完成 packet 用请求 ID 关联；代际输出含 action、active/candidate/retiring、
rollback pin、pending、resident 和共享 process live。这里是控制台指标，不是生产监控后端。
并发输出另含 ticket/instance/invocation/await_seq、请求/作业/完成队列峰值与字节、背压、去重及
迟到/重复/旧轮完成计数，新增多轮 Await、AwaitQueued 数量/字节和 Repository/Timer 指标。

## YanGameServer 接入清单

| 接入点 | 实施动作 |
|---|---|
| ExecutionCell | owner 创建、dispatch/resume/cancel、metrics、回收全部在 cell turn 内执行；独立 invocation 选择独立实例 |
| 请求入口 | framing 后校验 typed PlayerId/RequestId 和唯一请求键，延续真实 trace/causation；给 owner queue 设置数量/字节上限 |
| Repository | 注册 repository/operation handler；完成线程只投递 detached values 和 epoch/instance/invocation/await_seq/request 身份 |
| Timer | owner 有界到期队列；cancel 移除计时项与 reservation；replay 仅使用记录完成值 |
| Effect | 暂存每次 invocation 的奖励，成功后使用 expected version 和请求去重键在真实事务中一次提交；失败丢弃 |
| Host catalog | 对实际注册的同一 descriptor 导出 schema，生成声明/补全/docs/mock；使用 semantic hash 与 capability hash 填 Bundle manifest |
| 签名 | 替换公开的示例 key 与其可推导 seed，使用正式离线签名和受保护公钥授权；替换示例 compiler/language/schema 身份定义 |
| 热更 | prepare/shadow/activate/commit/rollback 在 owner 上协调；对旧 continuation、对象和 in-flight completion 逐类持有原代引用 |
| Replay | 保存每代初始化、全部请求及外部完成/时钟/RNG/版本输入；重建私有执行上下文，关闭权威 I/O 和 Effect |
| 指标 | 控制台字段映射到请求关联日志与监控，累计计数求 delta；保留终态、拒绝、共享账本和代际控制审计 |
| 后续验证 | 集中补 fuzz、sanitizer、跨平台 CI、24/72 小时 endurance、性能门、正式签名授权和 Release 观察期 |

开发构建与动态合同的复现命令见 [示例入口](../../examples/game_reference/README.md#开发合同测试)。
短演示和动态合同不替代 [发布清单](../release/release-checklist.md) 要求的同 SHA 制品、集成与长时稳定性证据。
