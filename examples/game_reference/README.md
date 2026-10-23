# 玩家奖励参考宿主

完整构建、演示命令、资源边界与 YanGameServer 接入清单见
[RuntimeV2 参考宿主](../../docs/architecture/game-reference-host.md)。

| 文件 | 职责 |
|---|---|
| `common.hpp` | typed ID codec、同一 Bind descriptor factory、Host catalog 与示例 Bundle 身份 |
| `build_assets.cpp` | 离线编译、示例签名和 catalog 导出 |
| `reward_v1.lua` / `reward_v2.lua` | 行为相同的奖励脚本与重构版本 |
| `main.cpp` | P0–P5 单请求、codec、顺序回放与 reload 演示入口 |
| `driver.hpp` | 通用 dispatch/resume/cancel 步骤、detached 返回值与执行错误 |
| `execution.hpp` | 签名 Bundle 加载、奖励响应适配与 invocation Effect 暂存 |
| `await_router.hpp` | 本地 Repository handler、Timer 路由和同步辅助驱动 |
| `concurrent.hpp` / `concurrent.cpp` | P6/P7 owner 实例池、每轮等待准入、去重、玩家顺序、代际与事件回放 |
| `completion_workers.hpp` | 有界仓储作业/完成队列、固定 worker 与背压；不接触 VM |
| `concurrent_cli.cpp` | 非阻塞 stdin、入口选择、控制命令与并发/过载/多轮短演示 |
| `records.hpp` | 业务记录、精确字段比较与 LXT 存取 |
| `lint_bad.lua` | 预期失败的 capability、Await、ID 算术与参数类型演示 |

单个构建目标：`cmake --build build-fast --target luax_reference_demo --parallel`。
产物位于 `build-fast/reference-assets`。签名 seed 是公开可推导的示范输入，不能用于生产授权。

## P6 演示

单配置生成器（Windows 多配置把 executable 改为 `build-fast/Release/luax-game-reference.exe`）：

```bash
build-fast/luax-game-reference build-fast/reference-assets concurrent
build-fast/luax-game-reference build-fast/reference-assets overload
build-fast/luax-game-reference build-fast/reference-assets concurrent-record build-fast/concurrent.lxt
build-fast/luax-game-reference build-fast/reference-assets concurrent-replay build-fast/concurrent.lxt
build-fast/luax-game-reference build-fast/reference-assets concurrent-tamper build-fast/concurrent.lxt build-fast/altered-concurrent.lxt
build-fast/luax-game-reference build-fast/reference-assets concurrent-replay build-fast/altered-concurrent.lxt
```

最后一条预期退出码 **2**，报告首个分歧事件及字段；正常退出 0，输入/加载/配置错误退出 1。
`concurrent` 包含快慢请求、同玩家顺序、重复提交、超时、取消重试、重复/迟到完成、旧代多个请求 Await、
激活/回滚/commit/collect 和 stage 后脚本错误。`overload` 默认四个请求配额，六次提交中两次拒绝。
运行时、请求、队列、代际和去重指标均打印到 stdout。

## P7 多轮 Await

```bash
build-fast/luax-game-reference build-fast/reference-assets multiawait
build-fast/luax-game-reference build-fast/reference-assets multiawait-record build-fast/multi.lxt
build-fast/luax-game-reference build-fast/reference-assets concurrent-replay build-fast/multi.lxt
build-fast/luax-game-reference build-fast/reference-assets concurrent-tamper build-fast/multi.lxt build-fast/altered-multi.lxt
build-fast/luax-game-reference build-fast/reference-assets concurrent-replay build-fast/altered-multi.lxt
```

最后一条预期退出 **2**；篡改优先修改第二轮资料值，报告 event、request、invocation、await_seq=2 与
首处分歧路径。原始记录回放退出 0，无 worker、仓储 I/O 或自主 Timer 完成。
并发记录升级为 `luax.reference.concurrent` **v2**，只读取 v2；P6 v1 明确报版本不支持。
旧独立 `record/replay` 模式继续保留，新 Host catalog/Bundle 须配套重建。

`multiawait` 包含同步探针、profile.load → profile.load → timer.wait_ms(40)、第二轮期间切换版本、
同玩家新请求排队和旧完成重投。正常时四个请求成功、三次 Effect 提交；旧请求仍在原代完成。
默认 `grant` 保留一次 Await；`serve --entrypoint probe_sync` 零次 Await、不发奖励；
`serve --entrypoint grant_multi` 第一轮后暂存奖励，第二轮核对，Timer 后成功提交一次。
`request-error` 在多轮入口第二轮恢复后报错，暂存奖励丢弃。不存在的入口及响应格式错误形成请求失败，
宿主继续运行；`probe_bad_response` 用于响应格式诊断。

## 非阻塞 stdin

```bash
build-fast/luax-game-reference build-fast/reference-assets serve --instances 4 --workers 2 --record build-fast/input.lxt
build-fast/luax-game-reference build-fast/reference-assets serve --entrypoint grant_multi --job-capacity 1 --max-await-rounds 64
```

输入行语法（最多 511 bytes；ID 按 uint64 十进制解析，不经过浮点）：

```text
PLAYER REQUEST AMOUNT [SEED CLOCK [DELAY_MS TIMEOUT_MS]]
request PLAYER REQUEST AMOUNT [SEED CLOCK [DELAY_MS TIMEOUT_MS]]
request-error PLAYER REQUEST AMOUNT [SEED CLOCK [DELAY_MS TIMEOUT_MS]]
cancel REQUEST
prepare EPOCH
shadow
activate
commit
rollback
collect
metrics
quit
```

示例输入：第一条需要 500 ms，第二条的玩家不同，可先完成；第三条与第一条相同，共用一次发奖：

```text
request 18446744073709551601 18446744073709551361 25 42 1700000000123 500 1500
request 18446744073709551602 18446744073709551362 25 43 1700000000124 0 1500
request 18446744073709551601 18446744073709551361 25 42 1700000000123 500 1500
metrics
```

省略 seed/clock 使用默认 42/1700000000123，默认模拟延迟 0、TTL 5000 ms；全局可用
`--delay-ms` / `--timeout-ms` 覆盖。delay 范围 0–2000，仅用于每轮 Repository 模拟延迟；TTL 1–60000，
包括请求排队、等待外部配额和全部 Await。Timer 由 owner 到期队列处理，不占仓储线程。
EOF 排空请求和仓储结果后关闭；`quit` 取消待处理请求并中断模拟延迟，stdin 保持打开也能退出。
`request-error` 在 stage 后报错，展示丢弃暂存 Effect。仅在有限缓存窗口内按 RequestId 去重，
业务内容或 entrypoint 变化会拒绝，失败可重试；缓存被淘汰后该键可以再次执行。

## 并发配置

数量与 byte 配额同时检查，byte 上限按 logical/编码 bytes 加固定元数据计费。

| 选项 | 默认 | 支持范围／含义 |
|---|---|---|
| `--instances` | 4 | 1–8，每代独立 Runtime/Isolate 数量 |
| `--workers` | 2 | 1–8，固定仓储线程数 |
| `--max-requests` | 64 | 1–256，排队＋执行中的唯一请求 |
| `--request-bytes` | 65536 | 256–1048576，请求和最多八个重复等待 ticket |
| `--job-capacity` | 16 | 1–64，Repository/Timer reservation 数；仓储作业队列也使用此上限 |
| `--job-bytes` | 65536 | 104–1048576，reservation 总 logical bytes；每项 104 bytes 加 Await 请求和作业快照 |
| `--completion-capacity` | 8 | 1–64，完成队列项数；满时 worker 等待空间 |
| `--completion-bytes` | 65536 | 128–1048576，detached logical bytes＋72 bytes/项 |
| `--dedup-capacity` | 64 | 1–256，成功响应 FIFO cache 数量 |
| `--dedup-bytes` | 65536 | 1024–1048576，成功缓存编码＋64 bytes/项 |
| `--record FILE` | 关闭 | 保存有界 owner 事件会话，可用 concurrent-replay 回放 |
| `--entrypoint` | grant | serve 的脚本入口，纳入请求指纹；内置短演示使用固定入口 |
| `--max-await-rounds` | 64 | 1–1024，每个 invocation 的实际挂起轮数；超限取消并返回 await_round_limit |

外部配额暂满时，已执行并挂起的请求进入有界 AwaitQueued，保留 Slot、玩家锁与原代。等待队列先于
新挂起获得释放的配额；有空闲 Slot 的同步请求仍可完成。等待项最多一个/占用 Slot，每项受 job-bytes
限制，额外输出等待数量和字节。单项过大、未知 Repository、RPC/ActorMessage 明确失败并清理。
完成身份含 `(epoch, InstanceId, InvocationId, AwaitSeq, RequestId)`；旧轮不能恢复或释放新轮等待。
Repository 取消保留已投递 reservation 至完成或 shutdown；Timer 取消立即移除计时项及 reservation。

原始输入队列固定 64 行、每行最多 511 bytes；仓储最多 256 个玩家。内置 `concurrent` 场景需要
至少四实例、两 worker、八请求/作业/缓存及足够 byte 预算；较小配置通过 serve 演示。
普通 serve 不累积 journal；记录会话限 4096 事件／2 MiB，超限明确报错并清理，自动轮转后续实现。
调用、终态、完成身份、去重和回放合同见 [调度架构](../../docs/architecture/reference-host-scheduling.md)。

## 开发合同测试

```bash
cmake -S . -B build-fast -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DLUA_CPP_BUILD_TESTS=ON
cmake --build build-fast --target luax_reference_multiawait_contract luax_continuation_budget_contract luax_continuation_terminal_contract --parallel
ctest --test-dir build-fast -R "luax_reference_.*contract|luax_continuation_budget_contract|luax_continuation_terminal_contract|luax_host_api_tooling_contract" --output-on-failure
```

Windows Visual Studio 多配置构建与 CTest 均追加 `--config Release` / `-C Release`；MSVC Ninja 使用以上
单配置命令。内部支持目标由 executable 和 CTest 共用，不安装为公共 scheduler。
动态合同使用无 worker 模式注入完成值和逻辑时间，覆盖零/一/三轮、旧轮隔离、配额等待、取消/超时、
错误、预算累计、热更/回滚、记录/第二轮篡改及 shutdown；另有有界真实 worker/Timer 背压短运行。
两份奖励脚本检查 Timer capability 和 async void 调用，既有 Host 工具合同继续覆盖异步有值诊断。
这些开发检查不替代 [发布清单](../../docs/release/release-checklist.md) 要求的同 SHA 正式验证证据。
