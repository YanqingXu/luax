# 玩家奖励参考宿主

完整构建、演示命令、资源边界与 YanGameServer 接入清单见
[RuntimeV2 参考宿主](../../docs/architecture/game-reference-host.md)。

| 文件 | 职责 |
|---|---|
| `common.hpp` | typed ID codec、同一 Bind descriptor factory、Host catalog 与示例 Bundle 身份 |
| `build_assets.cpp` | 离线编译、示例签名和 catalog 导出 |
| `reward_v1.lua` / `reward_v2.lua` | 行为相同的奖励脚本与重构版本 |
| `main.cpp` | P0–P5 单请求、codec、顺序回放与 reload 演示入口 |
| `execution.hpp` | 签名 Bundle 加载、单实例 dispatch/resume/cancel、暂存与提交 Effect |
| `concurrent.hpp` / `concurrent.cpp` | P6 owner 实例池、准入、去重、玩家顺序、代际与事件回放 |
| `completion_workers.hpp` | 有界仓储作业/完成队列、固定 worker 与背压；不接触 VM |
| `concurrent_cli.cpp` | 非阻塞 stdin、控制命令与并发/过载短演示 |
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
`concurrent` 包含快慢请求、同玩家顺序、重复提交、超时、取消重试、重复/迟到完成、旧代多 Await、
激活/回滚/commit/collect 和 stage 后脚本错误。`overload` 默认四个请求配额，六次提交中两次拒绝。
运行时、请求、队列、代际和去重指标均打印到 stdout。

## 非阻塞 stdin

```bash
build-fast/luax-game-reference build-fast/reference-assets serve --instances 4 --workers 2 --record build-fast/input.lxt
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
`--delay-ms` / `--timeout-ms` 覆盖。delay 范围 0–2000，TTL 1–60000，TTL 包括排队等待。
EOF 排空请求和仓储结果后关闭；`quit` 取消待处理请求并中断模拟延迟，stdin 保持打开也能退出。
`request-error` 在 stage 后报错，展示丢弃暂存 Effect。仅在有限缓存窗口内按 RequestId 去重，
业务内容变化会拒绝，失败可重试；缓存被淘汰后该键可以再次执行。

## 并发配置

数量与 byte 配额同时检查，byte 上限按 logical/编码 bytes 加固定元数据计费。

| 选项 | 默认 | 支持范围／含义 |
|---|---|---|
| `--instances` | 4 | 1–8，每代独立 Runtime/Isolate 数量 |
| `--workers` | 2 | 1–8，固定仓储线程数 |
| `--max-requests` | 64 | 1–256，排队＋执行中的唯一请求 |
| `--request-bytes` | 65536 | 256–1048576，请求和最多八个重复等待 ticket |
| `--job-capacity` | 16 | 1–64，待完成仓储 reservation 数；作业队列也使用此上限 |
| `--job-bytes` | 65536 | 96–1048576，每个 reservation 计 96 bytes |
| `--completion-capacity` | 8 | 1–64，完成队列项数；满时 worker 等待空间 |
| `--completion-bytes` | 65536 | 128–1048576，detached logical bytes＋64 bytes/项 |
| `--dedup-capacity` | 64 | 1–256，成功响应 FIFO cache 数量 |
| `--dedup-bytes` | 65536 | 1024–1048576，成功缓存编码＋64 bytes/项 |
| `--record FILE` | 关闭 | 保存有界 owner 事件会话，可用 concurrent-replay 回放 |

原始输入队列固定 64 行、每行最多 511 bytes；仓储最多 256 个玩家。内置 `concurrent` 场景需要
至少四实例、两 worker、八请求/作业/缓存及足够 byte 预算；较小配置通过 serve 演示。
普通 serve 不累积 journal；记录会话限 4096 事件／2 MiB，超限明确报错并清理，自动轮转后续实现。
调用、终态、完成身份、去重和回放合同见 [调度架构](../../docs/architecture/reference-host-scheduling.md)。
