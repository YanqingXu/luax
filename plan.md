# Luax 具体执行计划

## 当前 CI 范围（2026-10-22）

CI 与发布辅助作业统一路由到本机 Windows x64 和 WSL2 Ubuntu 24.04 x64；保留 Debug/Release、
GCC/Clang、sanitizer、coverage、lint、fuzz、安装消费和长测检查，取消 macOS/ARM64 执行与当前支持声明。
短 CI 使用 `luax-windows` / `luax-linux`，长测使用独立的 `luax-endurance` 服务和工作目录。
聚合门禁为七组、14 个矩阵作业；历史多平台结果不替代新范围下的 exact-SHA 证据。
部署、复现与限制见 [本机 CI](docs/testing/local-ci.md)。以下历史记录保留原验证环境和时间。

## 快速实施主线（2026-10-01）

当前实施基线为 `RuntimeV2`。仅修改 Luax 仓库，按以下顺序交付本地参考宿主与通用 SDK 能力；
正式 CI、fuzz、长稳、性能、跨仓和 Release 证据集中后置，既有发布门禁仍保持开放。

| 阶段 | 实施成果 | 状态 |
|---|---|---|
| P0 | 可构建的 RuntimeV2 开发主线 | 已实现／待验证 |
| P1 | signed Bundle、资料 Await、奖励 Effect 与响应 | 已实现／待验证 |
| P2 | 精确 TransferValue 编码、记录与确定性回放 | 已实现／待验证 |
| P3 | candidate/active/retiring、shadow、切换与回滚 | 已实现／待验证 |
| P4 | descriptor catalog、Host 生成工具和 AST lint | 已实现／待验证 |
| P5 | 单命令构建、演示与 YanGameServer 接入说明 | 已实现／待验证 |
| P6 | 本地 owner 非阻塞调度、有界实例池、请求去重与并发事件回放 | 已实现／待验证 |
| P7 | 通用执行步骤、多轮 Await、独立等待准入、Repository/Timer 路由与并发记录 v2 | 已实现／待验证 |

示范业务为玩家资料加载与奖励发放，使用内存仓储和有界完成队列。游戏业务、状态提交、
队列调度与代际管理只进入示例宿主；VM 与 public Runtime 保持现有 dispatch/resume/cancel 合同。
状态“已实现／待验证”表示代码与短演示已经交付，不能关闭下文的正式发布证据门禁。

### 本轮交付与开发演示

- 入口：[参考宿主与 YanGameServer 接入清单](docs/architecture/game-reference-host.md)，
  `cmake --build build-fast --target luax_reference_demo --parallel` 串联离线编译、示例签名及开发产物。
- SDK：[LXT 精确编码](docs/architecture/transfer-value-codec.md)、
  [Host catalog / AST lint](docs/architecture/host-api-tooling-and-strict-lint.md)，决策见 ADR-0010。
- 已运行 Linux/GCC 开发构建及短演示：正常奖励、uint64 上界 ID、stdin 连续请求、Await 取消、stage 后
  脚本错误、deadline、codec 位模式、跨 v1/v2 五条请求回放、篡改完成值定位首次分歧、热更/回滚。
- reload 同时展示 commit 关闭回滚窗口后旧 Await 仍保留原代，完成后 collect；shutdown 的共享
  process live 与 resident 均为零。合法奖励脚本和七库示例通过 AST lint；负例输出类型、capability、
  Await 与 ID 算术诊断。catalog identity 与 Bundle 的 Host API hash 相同。
- P6 已运行 Linux/GCC 构建与短演示：跨玩家快请求先完成，同玩家跨代串行；重复请求一次提交；
  超时、取消后同 RequestId 重试、旧 invocation 迟到及重复完成被丢弃；旧代多 Await 经切换、回滚、
  commit 后完成并回收；并发 owner 事件回放匹配、篡改完成值定位首次分歧。开放 stdin、排队超时、
  及时 quit、完成队列背压、去重冲突/淘汰和 P0–P5 演示也已短跑。MSVC 对新增 Windows 输入分支
  与宿主 translation unit 做语法编译；这不等同于 Windows 运行或跨平台 CI 验证。
- P6 调度实现与资源合同见 [本地宿主调度](docs/architecture/reference-host-scheduling.md)，
  演示命令见 [示例入口](examples/game_reference/README.md)。每代独立实例池，单个 Isolate 仍只持有
  一个 pending continuation；worker 不接触 Runtime。普通 serve 不保存事件，`--record` 保存有界会话。
- P7 已交付通用驱动与奖励适配、每轮身份、AwaitQueued、owner Timer、同步/三轮签名入口、并发记录 v2
  和内部共享动态测试目标；新增 Timer descriptor 后 catalog/Bundle 配套重建，RuntimeV2 身份/ABI 不变。
  决策见 [ADR-0012](docs/adr/0012-reference-host-multiawait.md)，实际检查见下节。
- 正式验证待办：schema v2/codec/AST/调度队列的完整边界与 fuzz、sanitizer、跨平台 CI、24/72 小时
  endurance、性能门、正式签名授权及 Release 观察期。真实 ExecutionCell、TCP/数据库和持久幂等
  进入后续跨仓接入；模块持久可变业务状态的 shadow 重建、自动日志轮转为后续 Luax 本地任务。

### P7 开发检查记录

2026-10-01，在当前 Luax 工作树完成本地 Linux（WSL Ubuntu、GCC 13.3、CMake 3.28、Ninja Release）
和 Windows（VS 2026、MSVC 19.51.36256、随附 CMake 4.3.1-msvc1/Ninja Release）构建及实际运行；以下结果不是远端 exact-SHA
发布证据。动态合同复用无 worker 注入，另以真实固定 worker/owner Timer 验证短时背压。

Linux 在仓库根目录执行：

```bash
cmake -S . -B build-fast -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DLUA_CPP_BUILD_TESTS=ON
cmake --build build-fast --target luax_reference_multiawait_contract luax_continuation_budget_contract luax_continuation_terminal_contract -j4
ctest --test-dir build-fast -R "luax_reference_.*contract|luax_continuation_budget_contract|luax_continuation_terminal_contract|luax_host_api_tooling_contract" --output-on-failure
```

Windows 在 VS x64 开发环境中执行（本机使用 VS 随附的 CMake/Ninja）：

```powershell
cmake -S . -B build-fast/windows -G Ninja -DCMAKE_MAKE_PROGRAM="D:/VS2026/2026/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DLUA_CPP_BUILD_TESTS=ON
cmake --build build-fast/windows --target luax_reference_multiawait_contract luax_continuation_budget_contract luax_continuation_terminal_contract -j4
ctest --test-dir build-fast/windows -R "luax_reference_.*contract|luax_continuation_budget_contract|luax_continuation_terminal_contract|luax_host_api_tooling_contract" --output-on-failure
```

| 检查 | Linux | Windows |
|---|---|---|
| 多轮动态合同、两份奖励脚本 lint、continuation budget/terminal、既有 Host tooling | 6/6 通过 | 6/6 通过 |
| 原 run/cancel/error/timeout/codec/reload、独立 record/replay、P6 并发记录/回放及 overload | 通过 | 通过 |
| multiawait-record、原记录回放、第二轮篡改回放 | 原记录通过；篡改预期退出 2 | 原记录通过；篡改预期退出 2 |
| serve 多轮入口、同玩家顺序、脚本失败、EOF 排空及记录回放 | 通过 | 通过 |
| serve 同步入口（job-bytes=104）与立即 quit | 通过；关闭资源归零 | 通过；关闭资源归零 |
| Timer async void 正例／缺 Timer capability 负例 | 正例通过；负例 LX1006 | 正例通过；负例 LX1006 |

CLI 实际命令组为 [示例 README](examples/game_reference/README.md) 的演示命令；多轮记录保存至
`build-fast/p7-linux-cli/p7.lxt` 与 `build-fast/p7-windows-cli/p7.lxt`，回放使用各自平台新生成的资产。
stdin 多轮检查使用 `serve --entrypoint grant_multi --instances 2 --job-capacity 1 --record FILE`，提交
两个同玩家正常请求和一个不同玩家 request-error，再 EOF；同步检查为 `serve --entrypoint probe_sync
--job-bytes 104`，quit 检查为 `serve --entrypoint grant_multi --delay-ms 2000` 后立即输入 quit。
第二轮篡改报告 request=`18446744073709551361`、invocation=1、await_seq=2 和 `$.events[50].kind`。
原记录无权威 I/O/Effect；shutdown 的 pending、resident、AwaitQueued、Timer、reservations 和 process_live 归零。

开发过程中修复了 async void Timer 调用的 lint 误报；最终上述检查无未解决失败项。日志位于忽略的
`build-fast/p7-tests.log`、`p7-windows-tests.log`、`p7-linux-cli.log`、`p7-windows-cli.log`。
本轮保持“已实现／待验证”：正式跨平台 CI、fuzz/sanitizer、长稳、性能及 RC 证据仍开放。
下一个本地实施阶段为 P8 任务/背包业务；安装消费及持久模块状态重建另排后续任务。

> 状态：`0.1 Core Preview`；M7–M9 生产集成重新开放，M10 稳定化受其阻塞
> 当前目标：首个可复核的 Integration RC `v0.1.0-rc.1`
> 基线日期：2026-08-24
> 上位目标：[goal.md](goal.md)
> 状态重估：[assessment.md](assessment.md)
> 产品范围：C++23、Windows x64 与 Linux x64、现代游戏服务器脚本运行时

> 2026-08-29 输入重基线：所有新 YanGameServer/Luax 集成候选统一使用 MySQL 8.4.9。
> 下文 8.4.11/8.4.12 运行号仅是历史证据，不能关闭当前 exact-SHA 门。

## 0. 文档职责与事实原则

本文件只记录当前状态、执行顺序、任务、依赖、退出门禁和证据索引。长期愿景、永久边界与
2030 成功定义由 [goal.md](goal.md) 管理；历史实现细节由 Git history、ADR 和架构文档管理。
本文件不再保存逐提交流水账，也不通过重复架构说明来替代可执行任务。

### 0.1 证据优先级

判断实现状态时按以下顺序取证，低优先级材料不能推翻高优先级事实：

1. 远端 `main` 历史或签名 annotated tag 上可访问的 exact SHA；
2. 绑定该 SHA、可重新下载并校验 digest 的自动化 workflow 制品；
3. 从 clean checkout 可复现的构建、安装消费、测试和运行结果；
4. 人工审计记录、benchmark 报告和本地日志；
5. README、计划、RC notes、CHANGELOG 等文字声明。

里程碑关闭必须同时满足：

```text
可访问 exact SHA
+ clean checkout 可复现
+ 必需测试全部通过
+ 证据制品绑定相同 SHA/toolchain/duration
+ 相关文档与制品状态一致
= 已验证
```

本地未推送提交、无法从远端取得的 SHA、dirty-worktree 结果、短时 fuzz、单秒 soak 和人工描述
只能作为调查材料，不能关闭里程碑。

### 0.2 状态词汇

| 状态 | 含义 |
|---|---|
| 已验证 | 完成全部退出门禁，并存在可访问、可复现、绑定 exact SHA 的证据。 |
| 部分验证 | 已有可复用实现或局部证据，但主链、远端提交或退出门禁尚未闭环。 |
| 未验证 | 没有足以支持完成声明的远端证据；不等同于代码一定不存在。 |
| 阻塞 | 前置里程碑、权限或外部证据未完成，当前阶段不能关闭。 |

### 0.3 当前证据纠偏

旧计划曾以 YanGameServer `1b8e56af4e10c5c3792be66a0717b58092db063c`、
`093be1c2a800eb96961397585dbaddfe08393013` 和
`1d30146ea426b8444fcfdcaf2d30ac82fc74b209` 关闭 M7–M9 和部分 M10 工作。基线复核时这些
提交不能从 YanGameServer 远端取得，因此只保留为历史声明，不作为当前完成证据。即使以后这些
SHA 变得可访问，也必须重新通过本计划规定的 exact-SHA workflow 才能恢复“已验证”状态。

### 0.4 仓库写入授权边界

本计划默认且仅授权修改当前 Luax 仓库。计划中出现 YanGameServer、game-net-core 或任何其他仓库的
任务、文件、workflow、配置和发布动作，只表示依赖或协同需求，不构成对这些仓库的写入授权。

- 对其他仓库只允许只读核验，例如查询已有远端 SHA、读取公开或已授权的仓库元数据，以及下载和
  校验不可变制品；不得因核验结果自动修复或改写其他仓库。
- 任何会修改其他仓库工作树或远端状态的动作开始前，必须立即暂停，向人工列明目标仓库、拟修改
  范围、原因、风险和验证方式，并等待明确确认。确认只对本次说明的仓库和范围有效。
- 未经上述确认，不得在其他仓库编辑或生成文件、格式化、提交、推送、创建分支/tag/PR/Issue、
  dispatch workflow、修改仓库设置或保护规则、创建 Release、上传或晋级制品。
- 如果某项退出门禁依赖其他仓库写入而尚未获得人工确认，则该项保持“部分验证”或“阻塞”；不得
  通过本地副本、缓存、文档声明或扩大本计划授权范围来绕过。

## 1. 当前交付目标

### 1.1 `v0.1.0-rc.1` Integration RC

首个可交付目标不是新增 VM 功能，而是证明 Luax 已成为 YanGameServer 中真实、受控、可回滚的
脚本执行平面。RC 必须同时具备：

- 可访问远端提交中的真实 Luax production adapter，不再是统一返回 `service_unavailable` 的
  skeleton；
- ExecutionCell/Actor owner thread 唯一执行、恢复、取消和关闭 VM；
- signed Bundle、版本兼容门禁、结构化 Await、Effect、Replay 与代际热更闭环；
- game-net-core 到 YanGameServer 再到 Luax 的真实 TCP 纵向链路；
- exact-SHA CI、sanitizer、600 秒 fuzz、24/72 小时 endurance、生产制品和安装消费证据；
- remote-main required-equivalent aggregate、signed annotated tag、双人 attestation、SBOM、checksum
  和发布后复验；治理证据明确不能阻止 direct push；
- 至少 3 天 RC 观察期，并且期间无 P0/P1 缺陷、无持续资源增长、关键门禁持续通过。

RC 通过不自动发布 `v1.0.0`。观察期数据用于冻结绝对生产 SLO；稳定版还需要独立的兼容治理、
支持周期和升级承诺复审。

### 1.2 当前不做

在 Integration RC 关闭前暂停以下扩展：

- JIT、AOT、native CodeGen、fastcall、import cache 或复杂 inline cache；
- 新语言语法、完整 Luau 类型系统、更多非必要标准库；
- 完整调试器、IDE 项目或通用 Lua 生态兼容；
- Lua C ABI、`lua_State`、栈索引、`luaopen_*`、sol2 生产依赖；
- 网络、数据库、Actor scheduler 或游戏业务职责进入 Luax Core；
- 任何绕过 AwaitRequest、Effect、资源计费、capability 或 owner-thread 的便利入口；
- M11 功能里程碑。发现的新功能需求进入候选清单，不得插入当前发布关键路径。

## 2. 已核对的事实基线

### 2.1 仓库基线

| 项目 | 2026-08-24 可访问基线 | 当前可验证事实 | 本计划中的用途 |
|---|---|---|---|
| Luax | `f15798e52eca9c18f312d2aa9de698b2845860c2` | 当前远端 `main` 可达；CI 运行 `32651456415` 的 16/16 job 全部成功，覆盖 Windows/Linux/macOS ARM64、GCC/Clang、ASan/UBSan/TSan、allocator、lint、coverage、bounded fuzz smoke 与 Release clean install/consumer。 | 这是 P1-03 变更前审计基线；最终 RC pin 只取本次事实/治理修正后通过 required-equivalent aggregate 的新 exact SHA，不追随 `main`。 |
| YanGameServer | [`c58d17657ecddf36e70cea1eced5af30dd1266bd`](https://github.com/YanqingXu/YanGameServer/commit/c58d17657ecddf36e70cea1eced5af30dd1266bd) | M0 `32654553975` 9/9 成功；exact-SHA `32654553987` 发布 artifact `9497250375`，绑定 Luax `58abedd` 与 game-net-core `8e4a6ed`。production composition 为 Luax-only，MySQL 8.4.11/8.4.12 live gate 已通过。 | P0、game-net-core 与 MySQL 输入已验证；下一次 exact-SHA 必须改绑最终 Luax RC candidate。历史 `e2066a3901cc49cc4e3af44a871f8e067a2ac7f2` 只作恢复 provenance。 |
| game-net-core | `8e4a6edfe22ca43e3308e36ec31bf7f2dea14ac7` | 正式 `v0.3.0` peeled commit，Apache-2.0；已由 YanGameServer M0、installed consumer 与 exact-SHA artifact 验证。 | M9 网络输入、session、framing 与背压的最终 RC pin；旧 `95a6ab5` 因许可事实不符只允许历史复现。 |

### 2.2 当前证据索引

| 证据面 | 输入 SHA | 权威 workflow / required job | 必需 artifact | 当前结果 |
|---|---|---|---|---|
| Luax exact-SHA core CI | Luax `f15798e52eca9c18f312d2aa9de698b2845860c2` | Luax `CI` run [`32651456415`](https://github.com/YanqingXu/luax/actions/runs/32651456415) | 16 个 job 日志；coverage evidence | 16/16 成功；本次 P1-03 新 candidate 仍须重新通过同一矩阵及新增 required-equivalent aggregate。 |
| M7–M9 exact integration | YanGameServer `c58d17657ecddf36e70cea1eced5af30dd1266bd`、Luax `58abedd242e5ed7bc77a8cb7155f908a4145f729`、game-net-core `8e4a6edfe22ca43e3308e36ec31bf7f2dea14ac7` | YanGameServer `Luax exact-SHA integration` run [`32654553987`](https://github.com/YanqingXu/YanGameServer/actions/runs/32654553987) | `luax-exact-sha-evidence-c58d176...-58abedd...-8e4a6ed...`，artifact `9497250375`，digest `sha256:6bd6ae85e4fe65c85a3bdb73566195608f2fd31c05db739474ff41c9f6d90223` | clean checkout、JUnit、M8×2、M9、compiler-free service tar 和四份 inspection report 已形成；它验证 P1-02 后链路，但 Luax 仍是旧 pin，不能替代最终 P1-03 重跑。 |
| Integration performance | 同一 base/head YanGameServer、Luax、game-net-core exact SHA | YanGameServer `Luax Integration RC performance` / `Integration RC relative performance / same runner` | `luax-integration-rc-performance-{head Yan SHA}-{head Luax SHA}-{head game-net SHA}`，报告内部必须绑定三仓 SHA 和 raw samples | 只有本地 smoke/verifier；候选远端 artifact 不存在。 |
| Luax fuzz / core soak | 冻结的 Luax 候选 exact SHA | Luax `Nightly endurance` / `Long sanitizer fuzz`、`Luax 24-hour candidate soak` | `long-fuzz-evidence`、`runtime-soak-evidence` | 合同已改为六目标各 600 秒和 24 小时；候选远端长时 artifact 不存在。 |
| Integration endurance | 冻结的 YanGameServer、Luax、game-net-core exact SHA | YanGameServer `Luax 72-hour integration endurance` / `Luax Integration RC / 72-hour endurance` | `luax-integration-endurance-{Yan SHA}-{Luax SHA}-{game-net SHA}`，报告内部必须绑定相同三个 SHA、259,200 秒与 shutdown zero | 仅有 2 秒本地 smoke；远端长时 artifact 不存在。 |
| RC release / observation | 受保护 `main` 的 Luax/YanGameServer 候选、exact game-net-core pin、annotated `v0.1.0-rc.1` | Luax `Release candidate packages` / `Verify exact-SHA release evidence`；随后 `RC three-day observation evidence` | `release-evidence`、Release assets、`rc-observation-evidence-v0.1.0-rc.1-{Luax SHA}` | 治理 API 不可核验，tag、Release 与观察 artifact 均不存在。 |

### 2.3 里程碑状态

| 工作面 | 当前状态 | 已形成的证据 | 尚缺的关闭条件 |
|---|---|---|---|
| M0–M6 Luax Core | 已验证 | 精确值语义、零 C ABI、typed Host、资源硬边界、签名 Bundle、结构化 Continuation、安装消费和直接测试均在 Luax 远端主干。 | 长时发布证据归 M10。 |
| `Luax::Bind` | 已验证 | 严格 codec、确定性重载、class handle、async return/completion 均降低到统一 HostFunction/Continuation 边界。 | 不得因集成工作形成第二套转换、对象或异步模型。 |
| M7 YanGameServer adapter | 部分验证 | `c58d176` 的 real Runtime/Isolate、signed Bundle、owner queue、Luax-only Game composition 与 exact-SHA artifact 已远端验证。 | artifact 仍绑定旧 Luax `58abedd`；最终 RC candidate pin 后必须重跑。 |
| M8 热更、Effect、Replay | 部分验证 | `32654553987` 的可下载 artifact 含 generation 与 Effect/Replay 两份报告，并绑定同一三仓 SHA。 | 最终 Luax RC candidate 尚未进入该证据。 |
| M9 TCP E2E | 部分验证 | `32654553987` 含 real game-net TCP、Gateway、Actor、Luax Await/owner queue/resume、Effect/state commit、故障矩阵和 Luax-only/OpenSSL 3.5.7 四进程证据。 | 最终 Luax RC candidate 尚未进入该证据。 |
| C1 兼容性合同 | 部分验证 | 统一 Luax 语言版本；`CostModelV1` 与 `RuntimeV1` 保留为冻结归档；Luax `f15798e` 的 16/16 CI 已复验可移植 move-only callback SDK 与 clean installed consumer。 | 最终 candidate required-equivalent aggregate 和 YanGameServer exact-SHA 仍须通过。 |
| M10 工具与稳定化 | 部分验证 | Luax `f15798e` 已取得 16/16 CI 成功；YanGameServer `c58d176` exact artifact 已证明 compiler-free service scan、M8/M9 和 clean identities。performance/endurance verifier 与 runner 已存在。 | 六目标各 600 秒 fuzz、24 小时 core soak、最终 Luax-pin integration、五组性能和 72 小时 integration endurance 尚未绑定同一冻结 candidate。 |
| 发布治理 | 部分验证 | ADR-0009 接受 private-free required-equivalent 模式；CI candidate aggregate 明确记录 `direct_push_prevention=false`，签名资产 gate 仍要求双人限时授权并拒绝 Integration fixture。 | aggregate 不能阻止 direct push；signed tag、SBOM/checksum/provenance、最终授权资产与重新下载证据留到 P4。 |
| 文档一致性 | 部分验证 | README、RC notes、计划、六份 YanGameServer 阶段证据和机器门禁已切换到 `c58d176`、game-net-core `8e4a6ed` 与 truthful private-free 治理。 | 最终 candidate、发布与观察结果尚未形成，因此 D1 不关闭。 |

当前产品状态统一表述为：

> **Luax Core SDK 处于 Beta 后期；YanGameServer production integration 仍为部分完成；整个项目是
> `0.1 Core Preview`，尚不能宣称生产就绪。**

### 2.4 2026-08-24 可达候选与验证观察（不关闭里程碑）

- YanGameServer `c58d176` 默认 Game composition 已从 YanLua 切换为 exact-pinned Luax；YanLua 默认关闭并仅保留
  历史回归测试，release manifest 不再把它列为生产依赖。
- 签名 Bundle、公钥和 capability manifest 作为独立 service component 安装；当前仓库内 key/Bundle
  仅是 Integration 候选材料，正式 RC 必须替换为授权签名资产并进入 attestation/SBOM。
- 独立 WSL Release、warnings-as-errors、Luax-only/OpenSSL 3.5.7 production composition 全量 CTest
  当前包含 111 项，其中 108 项通过、3 项因缺失 MySQL 或仅适用于 legacy YanLua 而明确跳过；
  exact-SHA 等价子矩阵 17/17 通过，包含真实四进程 mTLS Profile。workflow 已改为从官方 archive
  校验并构建 OpenSSL 3.5.7，把该多进程测试列入同一 JUnit/evidence contract。这些仍是 dirty
  worktree 本地结果，不是 clean checkout 远端证据。
- 2026-08-23 本地候选的独立 WSL Release 回归为 117/117 通过（含文档一致性、Luax 语言语义、
  Integration RC performance/endurance artifact 独立重算，以及 cost-model/runtime identity
  正向/负向门禁）；
  远端 `999a794` 的 clean checkout
  已完成 Release 安装并被 YanGameServer 作为 installed package 消费。前者仍是 dirty-worktree
  回归，后者只证明既有 Luax SHA 可安装，二者都不能替代 YanGameServer 的远端 exact-SHA workflow。
- 远端 `f15798e` 的 exact-SHA CI run
  [`32651456415`](https://github.com/YanqingXu/luax/actions/runs/32651456415) 已 16/16 job 成功：Windows
  MSBuild Debug/Release、GCC/Clang Debug/Release、Linux/macOS ARM64、allocator Windows/Linux、
  ASan/UBSan/TSan、libFuzzer bounded smoke、clang-format/clang-tidy、component coverage 和 Release
  clean install/consumer 全部通过。本地同一工作序列的 Release CTest 为 125/125 通过。
- `typed_stdlib` 远端覆盖率为 `2790/3381`（82.52%），高于 81% 门槛；其他 component threshold
  同样通过。Apple ld link-map、libc++ 18、TSan continuation fixture 与 changed-line lint 诊断缺口均已
  在 `7fe478f`、`3a0bc98`、`7a6a135` 的 Luax-only 修复序列中关闭，并由 `f15798e` 重验。
- `CostModelV1` `10db39ea…2745` 与 `RuntimeV1` `ca3f5185…dde30` 保持不变，因而本轮 Luax 修复本身
  不要求其他仓库同步 identity。普通 CI 的全绿仍不能替代六目标 600 秒 fuzz、24/72 小时 endurance、
  最终 Luax-pin YanGameServer exact-SHA artifact、长时与发布证据，因此 D1 与 M10 继续保持“部分验证”。
- Luax required CI 的 Windows/Linux runner 已固定为 `windows-2022`/`ubuntu-24.04`，并由 `f15798e`
  的远端 exact-SHA CI 验证；
  Linux GCC matrix 显式安装 `gcc-14/g++-14`，GCC 14 与 Clang 18 的 Release job 都安装到新 prefix
  并运行禁用 registry/default lookup 的四项 package consumer。RC release workflow 只产生
  `windows-x64`/`linux-x64` 两个正式 RID，`macos-arm64` 保持 Core portability CI-only；尚未运行冻结
  候选的 RC release job/artifact，因此 LUX-1005B 仍未满足。
- 本地 `yangame-game-service` component 含 6 个文件；artifact scan v2 已同时核对 tar member、
  target-specific link map、154 个 production target transitive inputs、49 个 object、777 个 compiler
  include dependency、demangled symbols、动态 `NEEDED` 依赖、SBOM 和文件 digest，结果为
  `compiler_free/source_free/lua_c_abi_free = true`，并绑定 YanGameServer `e2066a3`、Luax `999a794`
  与 game-net-core `95a6ab5`。四份原始 inspection report 及其 digest 会进入 exact-SHA artifact，
  但 YanGameServer 输入仍是未推送工作树，因此该结果只保持 M10“部分验证”。
- Luax `f15798e` 与 YanGameServer `c58d176` 均在各自远端 `main` 可达；后者已经是 Luax-only
  production composition，并在 run `32654553987` 生成可下载 exact-SHA artifact。两个私有免费仓库
  的 protection/ruleset API 均返回 403；ADR-0009 与 YanGameServer ADR-0028 采用 required-equivalent
  evidence gate，并明确 `direct_push_prevention=false`，不得伪装成 branch protection。
- 文档一致性 verifier 已拒绝版本、export component、正式 RID、旧 C API、退役 worker/debugger/fuzz、
  “M0–M9 已关闭”和 7 组件漂移；当前结果仍是本地工作树证据，不能把 D1 定级为“已验证”。
- Luax 常见语言机制 corpus 已直接运行闭包、vararg/multiret、控制流、generic iterator、table/string
  core；compatibility verifier 会拒绝非法状态、缺失证据和 identity 漂移。`CostModelV1`
  `10db39ea…2745` 与组合后的 `RuntimeV1` `ca3f5185…dde30` 已在本地生成并被 YanGameServer
  signed Bundle 使用；Lua.org 全量 corpus 继续只作非 required 的迁移参考，当前关闭条件是已声明 corpus
  100% 通过以及两个仓库形成同一组远端 exact-SHA identity 证据。
- Luax runtime benchmark 现使用 64 MiB generation hard limit 并报告 limit/peak/live/rejection；
  YanGameServer 真实 loopback TCP benchmark 已在本地生成 31 个 raw sample，原 M9 纵向回归仍通过。
  两仓的 5-pair comparator、artifact digest/revision verifier、release asset 和发布后重新下载链均有
  直接单元合同；尚未发生的远端 workflow run 不能被这些本地结果替代。
- YanGameServer 72 小时 workflow 现以专用 Linux runner 保持一个真实 TCP/Profile Luax service
  进程，前后运行 generation/Effect/Replay/TCP/四进程矩阵；本地 2 秒 smoke 完成 17,000 余次
  Await/resume 且 live heap 稳定、shutdown 归零。Luax release verifier 会按 run ID 独立检查
  YanGameServer/Luax/game-net-core 三 SHA、原始文件 digest、259,200 秒权威时长、checkpoint 间隔
  和零资源关闭，并发布 `yangame-endurance-evidence.json`；目前没有远端 72 小时制品。
- 正式 integration artifact 现要求同一 `workflow_dispatch` run 的 `Production signing
  authorization` 经 YanGameServer `release` environment 通过，并用外部 attestation 绑定
  YanGameServer/Luax/game-net-core 三仓 exact SHA、RC 版本、独立复核人与最终 service tar 中三个
  签名资产；基础 artifact 还必须包含独立 M9 场景报告，晋级 artifact 名同时携带三个 SHA。当前仓库
  公钥/Bundle 的已知 fixture digest 被双仓 verifier 明确拒绝，因此必须先替换资产，不能把本地候选
  直接晋级为 RC。
- 发布后观察 workflow 与独立 verifier 已在本地形成：重新下载 annotated RC 的全部资产，要求窗口内
  新的 72 小时 endurance、新 performance 和至少三个间隔不超过 26 小时的 nightly，复核资源稳定、
  shutdown 归零、rollback drill 及零 P0/P1 双人 attestation，并只生成独立 observation artifact。
  目前 tag、远端运行和 259,200 秒观察数据均不存在，R1 仍未验证。

## 3. 不可破坏的架构合同

后续实现和修复不得改变以下边界：

1. Luax 只提供 C++23 public API，不提供 Lua/Luau 风格 C ABI。
2. `integer`、`number` 和完整 `uint64_t` `TaggedScalar` 保持 bit-exact 与严格转换。
3. `Luax::Bind` 只能生成既有 `HostFunction`；转换、重载、计费和错误语义与手写 HostFunction 一致。
4. public API 不暴露 VM 栈、GC 指针、Proto、裸宿主指针或通用 `shared_ptr`。
5. ExecutionCell 是 Isolate 的唯一执行 owner；完成线程只能投递数据，不能进入或恢复 VM。
6. 脚本执行统一使用 `dispatch / suspend / resume / cancel`；每个 continuation 只有一个终态赢家。
7. 外部读取只通过 `AwaitRequest`，副作用只通过 `EffectBatch`；shadow/replay 不执行真实副作用。
8. production 只加载签名、验证并兼容的 Bundle；源码和 raw bytecode 路径 fail closed。
9. Luax 不依赖 YanGameServer 或 game-net-core；game-net-core 不依赖 Luax；集成代码归 YanGameServer。
10. 任何可增长资源都有 count、bytes 或 work 上限；过载必须返回明确结果，不能以内联执行作为 fallback。
11. 预 1.0 发布静态 C++ 源码 API，不承诺跨编译器、跨 STL 或跨工具链二进制 ABI。
12. 性能优化不得放宽正确性、确定性、资源、capability、代际或 owner-thread 合同。

## 4. 执行依赖

```text
R0 事实与治理基线
 ├─ C1 兼容性合同 ─────────────────────────┐
 └─ M7 真实 YanGameServer Luax 主链          │
      └─ M8 热更 / Effect / Replay           │
           └─ M9 真实 TCP E2E                │
                └─ M10 exact-SHA 稳定化 ◄────┘
                     └─ v0.1.0-rc.1 发布
                          └─ 3 天观察与 v1.0 SLO 输入
```

R0 必须先关闭。C1 可以与 M7–M9 的代码工作并行，但必须在 M10 候选 SHA 冻结前关闭。M8 依赖
M7 的真实 Runtime 主链，M9 的最终关闭依赖 M8 的 Effect/代际语义。M10 的普通 CI 可以持续运行，
但 24/72 小时和发布证据只能针对完成 M7–M9 后冻结的候选 SHA。

## 5. 分阶段执行计划

### R0：事实、远端与治理闭环

目标：建立不可由本地记录或文档绕过的完成口径。

任务：

- `R0-001`：在 Luax、YanGameServer 与 game-net-core 记录当前远端 `main`、默认分支、可访问 tag、依赖 pin、
  workflow 名称和 required artifact；任何 SHA 更新都必须在同一变更中更新证据索引。
- `R0-002`：接受 ADR-0009/对应 YanGameServer ADR-0028。两个私有免费仓库不升级套餐；候选必须位于
  remote `main` 历史，并为同 SHA 生成 required-equivalent aggregate，明确不能阻止 direct push。
- `R0-003`：聚合器只接受完整成功的命名 job set，并输出 candidate SHA、run identity、observed
  protection state 与 `direct_push_prevention`。缺失、失败、跳过、错误 ref 或跨 SHA 输入均 fail closed。
- `R0-004`：修正 release evidence 合同中的遗留语义。本地 schema/workflow/verifier 已统一为 Luax
  24 小时候选 soak，并明确拒绝 45 分钟 runtime soak 与已删除的 `native-module-soak.json`；仍需在
  可访问候选 exact SHA 上生成相同合同的远端 artifact。
- `R0-005`：在集成 workflow 中验证 YanGameServer、Luax 与 game-net-core 三个仓库的 SHA 都可从远端 clean checkout 取得，禁止使用
  工作区路径、分支 HEAD、未推送对象或缓存中的旧包作为依赖。

退出门禁：

- 两个候选都位于 remote `main` 历史，并各自生成 truthful required-equivalent aggregate；记录
  `direct_push_prevention=false`，不得声称 branch protection；
- aggregate/release verifier 对缺失 required job、本地 SHA、错误仓库、错误 ref 或跨 SHA artifact
  全部拒绝；
- 新 runtime soak schema、workflow 和 verifier 使用同一字段、时长与生命周期合同；
- 当前状态表中的每个“已验证”条目都有可访问 SHA 和直接证据入口。

### M7：恢复 YanGameServer 真实 Luax 主链

输入：YanGameServer `c58d176`、当前 Luax pin `58abedd`，以及只在 ADR-0008 SDK 兼容与
required-equivalent aggregate 通过后选定的明确 Luax RC SHA。

任务：

- `LUX-706`：实现 `LuaxRuntime` 的真实生命周期：创建 production `luax::Runtime/Isolate`、应用
  policy/capability、注册 canonical Host namespace、加载 signed Bundle、映射 module/function handle，
  实现 `dispatch/resume/cancel/shutdown` 和资源指标。
- `LUX-706A`：删除 `SkeletonUnavailable` 主路径。未初始化、签名失败、配置不兼容、错误线程、
  stale handle 和资源拒绝分别返回稳定错误，不能统一折叠为 `service_unavailable`。
- `LUX-706B`：把 `LuaxOwnerQueue` 接入 ExecutionCell turn：foreign completion 只携带有界 owning
  payload；owner turn 执行 resume/cancel；deadline、module epoch、重复/迟到 completion 和 close
  竞态只有一个终态赢家。
- `LUX-707`：在 YanGameServer manifest、CMake、SBOM 和 installed consumer 中固定可访问的 Luax
  exact SHA/package digest；禁止 branch/HEAD pin、源码树 fallback 和跨 SHA cache 命中。
- `LUX-707A`：先保留 default-off/opt-in composition 完成对比测试；退出门禁通过后再将 production
  composition 切换为 Luax，并删除 YanLua/LuaCpp production target、pin、include 和补丁。
- `LUX-708`：增加三仓 clean-checkout 跨仓库 workflow，覆盖 production Bundle load、login/profile、
  RPC/timer await、Effect、指标、owner queue、shutdown 和 installed-package consumption。

动态验收：

- capability grant 与 Host API hash 来自同一 canonical descriptor；未授权 API fail closed；
- 正确 Bundle 可以加载，错误签名、epoch、profile、Host/capability/state/effect identity 在发布前拒绝；
- `dispatch` 同步完成和挂起均可用，`resume/cancel` 只能消费本 Runtime/Isolate/generation 的 handle；
- foreign thread 调用 VM 被拒绝，owner queue 满返回 `queue_full`，没有 inline fallback；
- close 会关闭 admission、取消全部 pending、忽略迟到 completion，并使 ledger/pending 回到零；
- adapter metrics 正确映射 heap/category/GC/Host/continuation/queue 的绝对值和拒绝计数。

关闭证据：可访问的 YanGameServer exact SHA、Luax exact pin、clean-checkout workflow URL/run ID、
测试日志和 artifact digest。缺少任一项时 M7 保持“部分验证”。

### M8：代际热更、Effect 与 Replay

任务：

- `LUX-800`：将 signed Bundle 接入 active/candidate/retiring generation；prepare 时预留完整
  reload-burst budget，验证失败时不改变 active generation。
- `LUX-801`：实现 shadow、activate、commit、rollback、collect。旧 coroutine/continuation 继续使用
  原 generation，旧对象句柄和 retained value 不能进入新 generation。
- `LUX-802`：将全部已注册外部读取归入 `AwaitRequest`，全部业务提交归入 `EffectBatch`；脚本不能
  从 Host namespace 获得带外 I/O 或直接状态提交入口。
- `LUX-803`：Replay 保存并校验 Bundle/runtime/bytecode/profile/Host API/capability/state/effect identity、
  输入、时钟、RNG、状态快照和 Effect hash；定位首次分歧。
- `LUX-804`：建立 prepare OOM、shadow divergence、activate 失败、commit 失败、rollback、旧代 pending、
  duplicate/late completion、close 与 collect 竞态矩阵。

退出门禁：

- active/candidate/retiring 生命周期转换和审计记录完整；
- shadow/replay 真实副作用计数恒为零；
- rollback 后 active 状态、响应和 Effect 序列可预测；
- retiring generation 仅在 module/continuation/object 引用归零后回收；
- 所有故障路径无部分提交、UAF、双完成、跨代逃逸或 ledger 泄漏；
- 证据绑定独立、可访问的 YanGameServer SHA，不与 M9 共用一个无细分的完成勾选。

### M9：game-net-core 到 Luax 的真实 TCP 闭环

输入：game-net-core 正式 `v0.3.0` peeled exact pin
`8e4a6edfe22ca43e3308e36ec31bf7f2dea14ac7`，
以及已经关闭 M8 的 YanGameServer/Luax 组合。

固定生产链路：

```text
TCP request
→ game-net-core framing / session / bounded delivery
→ YanGameServer Gateway validation
→ Actor / ExecutionCell
→ Luax dispatch
→ AwaitRequest
→ RPC / database / timer completion
→ bounded owner queue
→ Luax resume
→ EffectBatch / state commit
→ network response
```

任务：

- `LUX-900`：固定 request/trace/causation、Actor generation、module epoch 和 session generation 在
  全链路的传递与日志关联。
- `LUX-901`：确保 EventLoop、网络、RPC、数据库和 timer completion thread 永不执行或恢复 VM；
  所有交付点有 count/bytes 上限和稳定背压结果。
- `LUX-902`：覆盖正常响应、脚本 Await、deadline、外部取消、客户端断线、重复/迟到 completion、
  session resume、module epoch 变化、rollback、isolate close、OOM 和 shutdown。
- `LUX-903`：在真实 OpenSSL TCP 与多进程 profile 中重复运行纵向链，验证 game-net-core 的 public
  API、CMake graph 和符号仍不知道 Luax。

退出门禁：

- 同一测试同时证明真实 socket、Actor owner、Luax suspension/resume、Effect/state commit 和响应；
- 任意过载点返回明确错误或丢弃策略，不阻塞 owner，不以内联逻辑作为 fallback；
- disconnect/cancel/timeout/shutdown 竞态只有一个对外结果，pending 与 session reference 归零；
- M9 使用自己的可访问 exact SHA 与 E2E artifact 关闭，不以 M8 组件单测替代。

### C1：正式兼容性合同

任务：

- `C1-001`：在 `docs/architecture/language-semantics.md` 定义自身语言支持表，状态固定为
  `Supported / Rejected / Deferred`，每项链接规范、直接测试和迁移说明。
- `C1-002`：冻结 Luax 自身的语法、值、算术、table key、stdlib、
  coroutine、错误、确定性时钟/RNG/排序规则；禁止笼统宣称“完整兼容 Lua 5.1”。
- `C1-003`：统一 Bytecode、Bundle、Runtime、Language、Host API、Capability、State、Effect 和 cost
  model 的版本/identity；未知版本、缺失 identity 和不支持组合全部 fail closed。
- `C1-004`：声明为支持的 corpus 必须 100% 通过；Rejected/Deferred 项必须有负向证据；实现变化必须更新
  Luax 规范和 language version gate。

退出门禁：语言语义表无不可验证状态；每个 Supported
条目都能从 clean checkout 运行对应测试；Bundle/Replay/网络响应使用相同 language version。

### M10：兼容、性能、稳定性与生产制品

#### 已形成但需保持的能力

- `LUX-1000`：Host API generator 已存在；后续必须继续由 canonical descriptor 生成 declaration、
  completion 和 Markdown。
- `LUX-1001`：strict lint 已存在；继续覆盖隐式 global、禁止 API、非确定性源、未处理 Await、ID
  算术和 capability/Effect 越权。
- `LUX-1003`：当前无 profile 证明需要 VM 优化，维持 defer；不得为 RC 引入新优化状态。

#### 需要重新闭环的任务

- `LUX-1002`：在可访问的 Luax 和 YanGameServer exact SHA 上重新生成 compiler/VM/Host/GC 与
  Actor/network/service benchmark。当前本地候选已实现 raw report、真实 Luax TCP workload、5 组
  交替 same-runner workflow 和双重独立 verifier；不可访问 YanGameServer SHA 上的旧 baseline 只作
  历史参考，任务仍等待远端 artifact 才能关闭。
- `LUX-1002A`：Integration RC 使用同 runner、toolchain、mode、workload 的相对回归门：
  Lua 5.1 声明 corpus 几何平均吞吐回退不超过 10%，Host p99 回退不超过 15%，
  TCP→script→reply p99 回退不超过 10%；heap 和 reload burst 继续服从配置绝对上限。
- `LUX-1004`：六个 fuzz target `undump`、`bytecode_verifier`、`parser`、
  `stdlib_numeric_arguments`、`gc_lifecycle`、`bundle_loader` 在候选 exact SHA 上各运行至少 600 秒；
  保存 metadata、原始日志、corpus、artifact digest、runner/toolchain 和权威 step 时长。
- `LUX-1004A`：Windows MSVC Debug/Release、Ubuntu 24.04 GCC 14 Debug/Release、Clang Release、
  ASan、UBSan、TSan 和 allocator failure contract 全部绑定同一候选 SHA。
- `LUX-1004B`：运行 24 小时 Luax candidate soak；校验 heap/ledger/continuation/generation/live object
  斜率、生命周期恒等式、最大值和关闭归零。CTest 一秒 smoke 与旧 45 分钟证据不能替代。
- `LUX-1004C`：M7–M9 关闭后运行 72 小时 YanGameServer Integration RC；包含真实 TCP、多进程、
  Await、Effect、热更、rollback、断线、取消、超时、OOM 和 shutdown 故障注入，并同时记录 Luax、
  YanGameServer、game-net-core 三个 exact SHA。长驻 TCP/Profile runner、专用 workflow、前后矩阵、
  原始报告校验器、Luax 独立下载校验器及 release asset 已在本地实现；只有受保护候选产生完整
  259,200 秒 artifact 后才可关闭。
- `LUX-1005`：发布两个相互区分的制品：包含 10 个导出组件的 developer SDK，以及物理不含
  Compiler/Ast/DevelopmentRuntime/源码 CLI 的 `yangame-game-service.tar.gz` production service
  runtime；后者必须来自已验证的 exact-SHA integration artifact，而非本地重新打包。
- `LUX-1005A`：production service runtime 只包含服务所需的 `Common/Bytecode/Bundle/VM/Host/Runtime/Bind`
  及必要元数据；扫描 archive member、link map、include、动态依赖和符号，拒绝 parser/compiler、
  `lua_*`、`luaL_*`、`luau_*`、`lua_State` 和源码加载入口。
- `LUX-1005B`：正式 RC RID 为 `windows-x64` 和 `linux-x64`；macOS ARM64 保留 Core CI-only，
  在 game-net-core 未形成完整支持前不宣称游戏服务端集成。
- `LUX-1006`：所有上述证据进入发布证据集；core 使用 `release-evidence.json`，跨仓集成、性能、
  endurance 分别使用 `yangame-integration-evidence.json`、`yangame-performance-evidence.json`、
  `yangame-endurance-evidence.json` 并共同进入全局 checksum。跨仓库、跨 SHA、过期、缺字段、
  短时或无权威时长的 artifact 必须 fail closed。

M10 退出门禁：

- C1、M7、M8、M9 均已验证；
- exact-SHA CI、sanitizer、600 秒 fuzz、24 小时 core 和 72 小时 integration 全部通过；
- production service runtime 物理 compiler-free，developer SDK 的 10 组件安装消费通过；
- 无 P0/P1 缺陷；相对性能门和绝对资源上限通过；
- release evidence 能从远端重新下载并用同一 verifier 复验。

### D1：文档收敛与防漂移 Gate

真相源固定为：

- `CMakeLists.txt` 与 `include/luax/Version.hpp`：源码版本；
- 安装后生成的 `LuaxTargets.cmake`：导出组件集合；
- `release-evidence.json`：候选 SHA、workflow、artifact、duration 和 digest；
  v3 同时索引 Luax/YanGameServer/game-net-core 三仓 SHA、三个跨仓 run ID 和四个发布文件 descriptor；
- 本文件：当前里程碑状态和执行顺序；
- `docs/compatibility`：语言/版本 兼容性声明。

任务：

- `DOC-001`：将 README 的“M0–M9 已关闭”和 production-ready 暗示改为本文件的状态口径。
- `DOC-002`：重写 CHANGELOG，删除 `lua_runtime.h`、C loader、production worker、native module soak、
  已退役调试器等旧产品描述，只保留真实 public C++23 API 变化。
- `DOC-003`：将 RC notes 从过期 Core Preview 限制改为 `v0.1.0-rc.1` Integration RC 的真实能力、
  已知限制、三个仓库 SHA 和证据清单。
- `DOC-004`：将 platform support、release checklist、package manifest 与当前 10 个 developer SDK
  组件、2 个正式 RC RID 和独立 production service runtime 对齐。
- `DOC-005`：新增文档一致性检查，从 CMake/Version.hpp 和安装导出图读取版本与组件；扫描 README、
  plan、CHANGELOG、RC notes、platform support，拒绝不存在的 tag/SHA、旧 C API、7 组件、
  “M0–M9 已关闭”和把 smoke 描述为长稳证据的文本。

退出门禁：上述文档描述同一个版本、组件集合、完成状态、平台范围和未完成门禁；修改版本、导出
组件或里程碑状态时，CI 能在漏改任一消费者文档时失败。

### R1：发布、复验与 3 天观察

任务顺序：

1. 冻结通过 M10 的 Luax 与 YanGameServer 候选 SHA，确认都位于远端 `main` 历史，并各自绑定同 SHA
   required-equivalent aggregate。
2. 生成 `governance-evidence.json`、source-readiness evidence 和最终 `release-evidence.json`。
3. 创建解析到 Luax 候选 SHA 的 annotated `v0.1.0-rc.1` tag；轻量 tag 或错误 SHA fail closed。
4. 通过需要授权的 `release` environment 发布 developer SDK、production service runtime、SBOM、
   manifest、checksum 和 evidence。
5. 从 GitHub Release 重新下载全部资产，在全新目录执行 digest、archive/symbol、安装消费、Bundle
   load 和最小 production service 验证；禁止回退到源码树、package registry 或旧缓存。
6. 进入至少 72 小时观察：持续运行 nightly、真实集成负载、错误/资源/性能监控和 rollback drill；
   结束后通过 `rc-observation.yml` 重新下载 Release，并用 exact run ID 与受治理的双人 attestation
   生成独立、不可冒充发布资产的 observation evidence。

观察期通过条件：

- 无 P0/P1 缺陷、安全边界回归或 silent corruption；
- heap、continuation、generation reference、owner queue 和 session reference 无持续非预期增长；
- required checks、nightly、相对性能门和资源 hard limit 持续通过；
- rollback runbook 至少执行一次，发布资产仍可下载和复验；
- 收集 dispatch/resume/Host/GC/Actor/TCP p50/p95/p99、吞吐、内存、拒绝与 stale completion 数据，
  作为 v1.0 绝对 SLO 的输入。

观察期失败时不覆盖或移动 tag；发布新的修复候选 `v0.1.0-rc.N`，重新执行候选所影响的全部门禁
和完整 3 天观察。`v1.0.0` 需要另行接受绝对 SLO、兼容治理和支持政策，不由 RC 自动晋级。

## 6. Public API、包与兼容边界

本轮集成闭环默认不新增或改变 Luax public C++ API；为修复受支持 libc++/AppleClang 无法消费 SDK 的
唯一已审议例外是 [ADR-0008](docs/adr/0008-portable-move-only-callbacks.md)：

- 保持 `Runtime`、`Isolate`、`ValueView`、`OwnedValue`、`HostFunction`、`ExecutionStep`、
  `ContinuationHandle`、memory/metrics snapshot 的现有合同；
- public callback alias 统一使用 `luax::MoveOnlyFunction`；普通 callable 调用方无需迁移，命名旧
  `std::move_only_function` exact alias 的 pre-1.0 消费方按 ADR-0008 迁移；
- YanGameServer 继续使用通用 `dispatch/resume/cancel` port；实现变化限制在私有 Luax adapter、
  production composition 和测试证据；
- `ValueCodec<T>` 仍是公开转换扩展点，不新增宽松转换、first-match 或 unsafe 默认轨道；
- class/async binding 继续使用 capability + generation + owner + epoch 句柄，不暴露裸指针；
- 任何确需改变 public header、错误码、language version、Bundle wire format 或 evidence schema 的工作，
  必须先提交 ADR、兼容影响和迁移测试，不能夹带在集成修复中。

发布包合同：

| 制品 | 必含 | 必须排除 |
|---|---|---|
| Developer SDK | 10 个 `Luax::*` 导出组件：Common、Ast、Bytecode、Bundle、VM、Compiler、Host、Runtime、DevelopmentRuntime、Bind；离线工具、头文件、CMake config、文档、SBOM。 | Lua C ABI、旧 LuaCpp target、shared C runtime、未登记依赖。 |
| Production service runtime | Common、Bytecode、Bundle、VM、Host、Runtime、Bind 及生产装载所需元数据。 | Ast、Compiler、DevelopmentRuntime、源码 CLI/REPL、parser/compiler archive、Lua C ABI。 |

## 7. 测试与证据矩阵

| 层级 | 必测内容 | RC 证据要求 |
|---|---|---|
| Unit/contract | Value/ID、Bind 等价性、owner thread、预算、verifier、Bundle、Continuation、零 C ABI、install consumer。 | 候选 SHA 的 Windows/Linux required checks。 |
| Language conformance | Supported 全部声明语义；Rejected/Deferred 负向行为。 | 声明支持 corpus 100% PASS，报告 profile/版本。 |
| Sanitizer | Runtime、GC、Host、Continuation、owner queue、热更和 shutdown。 | Clang ASan/UBSan/TSan exact-SHA 全量通过。 |
| Fuzz | 六个 parser/bytecode/stdlib/GC/Bundle 边界。 | 每目标至少 600 秒，日志/corpus/step 时长/digest 完整。 |
| M7 integration | signed load、dispatch/suspend/resume/cancel、metrics、queue、close、installed package。 | 同时记录 Luax 与 YanGameServer SHA。 |
| M8 race/fault | prepare/shadow/activate/rollback/collect、Effect/Replay、旧代 continuation、OOM。 | 独立 M8 artifact，所有 ledger/reference 归零。 |
| M9 E2E | 真实 TCP、session、Gateway、Actor、Luax Await/Effect/response、背压和多进程。 | 同时记录三个仓库 SHA，网络线程进入 VM 次数为零。 |
| Performance | Compiler、VM、Host、GC、Actor、TCP 的 raw sample、p50/p95/p99、吞吐和内存。 | 同 runner 相对回归门；跨机器数据仅作观察。 |
| Endurance | 24h Luax core、72h YanGameServer integration RC。 | 权威持续时长、绝对峰值、斜率、生命周期恒等式和关闭归零。 |
| Package/release | Developer SDK、production runtime、SBOM、manifest、checksum、tag、下载复验。 | clean directory、禁用 fallback、archive/symbol/digest 全部 fail closed。 |

公共执行 API 和资源边界的失败矩阵至少包括：

```text
success / script error / host error / verifier rejection / bad signature
profile or Host API mismatch / OOM / instruction budget / native-work budget
deadline / external cancel / disconnect / duplicate completion / late completion
stale actor generation / stale module epoch / rollback / isolate close / shutdown
queue count limit / queue byte limit / malformed transfer payload
```

每种失败必须有稳定 ErrorCode/StopReason、明确终态赢家、无部分 Effect/state commit，并能关联 request、
Actor、module generation 和 trace/causation。

## 8. 当前执行队列

按以下提交序列推进；前一项未满足退出门禁时不得用后续提交掩盖：

以下序列是依赖和协同顺序，不扩大第 0.4 节的仓库写入授权。凡某一步需要修改 YanGameServer、
game-net-core 或其他仓库，执行到该写入边界时必须暂停并取得人工明确确认；未确认前只能继续当前
Luax 仓库内的实现和只读核验。

1. `governance: enforce remote evidence and current soak schema`（R0-001–R0-005）：**部分验证**；
   ADR-0009 已接受，Luax required-equivalent aggregate 与负向合同已加入；aggregate 不能阻止 direct
   push，最终 candidate 的远端 artifact 仍须由本次提交后的 CI 生成。
2. `integration: replace YanGame Luax skeleton with production runtime`（LUX-706/706A）：**部分验证**；
   YanGameServer `c58d176` 实现与 artifact 已远端验证，但仍绑定旧 Luax pin。
3. `integration: connect ExecutionCell owner queue and terminal lifecycle`（LUX-706B）：**部分验证**；
   `32654553987` 已验证 owner-thread/terminal 路径，但仍绑定旧 Luax pin。
4. `integration: pin remote Luax package and close M7 workflow`（LUX-707/708）：**下一步**；用户已通过
   YanGameServer `task.md` 明确授权本轮跨仓 pin 更新，待 Luax candidate aggregate 成功后执行。
5. `integration: close generational reload, Effect and Replay`（LUX-800–804）：**部分验证/等待授权**；
   实现候选可达，双 M8 artifact 未形成。
6. `integration: close real TCP to Luax vertical path`（LUX-900–903）：**部分验证/等待授权**；实现候选
   可达，独立 M9 artifact 未形成。
7. `compat: freeze declared conformance and compatibility identities`（C1-001–004）：**部分验证**；Luax
   `f15798e` 的 16/16 CI 与 ADR-0008 portable SDK 已通过，仍缺最终 candidate 的 aggregate 和
   YanGameServer 同 identity exact-SHA artifact。
8. `stabilization: regenerate accessible benchmarks and exact-SHA evidence`（LUX-1002–1004C）：**部分验证**；
   Luax 普通 CI 16/16 已通过，600 秒 fuzz、24/72 小时和跨仓 performance/integration artifact 尚缺。
9. `release: build and verify compiler-free service runtime`（LUX-1005–1006）：**部分验证/等待授权**；
   本地 verifier 合同存在，最终 service runtime 依赖 YanGameServer 写入和远端制品。
10. `docs: converge product state and add drift gate`（DOC-001–005）：**部分验证**；当前事实与
    private-free 治理已进入 drift gate；最终集成、发布与观察结果尚未闭环。
11. `release: publish v0.1.0-rc.1 and run three-day observation`（R1）：**阻塞**；前述门禁、发布资产和
    三天观察数据均未完成。

每个提交说明必须列出：输入仓库 SHA、实现范围、未改变的 public contract、直接测试、workflow/artifact、
剩余门禁。不得再使用“全部完成”但无法拆分复核的跨里程碑提交说明。

## 9. 风险与控制

| 风险 | 等级 | 控制 |
|---|---|---|
| 文档或本地 SHA 再次冒充远端完成状态 | P0 | 远端 main 可达性、required-equivalent aggregate、exact-SHA artifact 和 release verifier 四重门禁。 |
| adapter skeleton 被误当 production composition | P0 | 动态纵向测试必须成功执行 signed load、dispatch、Await、resume、Effect 和 response。 |
| foreign completion 进入 VM 或 terminal race 双完成 | P0 | owner queue 唯一恢复入口、单赢家状态机、TSan 与 disconnect/close/late completion 压力测试。 |
| 热更跨代句柄、旧 continuation 或部分 Effect 逃逸 | P0 | generation/epoch/capability 检查、prepare 事务、rollback 与引用归零门禁。 |
| production artifact 通过 target graph 但物理携带 Compiler | P0 | archive member、link map、symbol、include 和 clean consumer 直接扫描。 |
| 发布 workflow 无法阻止 direct push | P0 | 如实记录 `direct_push_prevention=false`；每个新 head 重跑 aggregate，并用 signed annotated tag、双人限时 release-environment attestation、SBOM/checksum/provenance 与重下载复验阻止其被冒充为 RC。 |
| release verifier 接受旧时长、旧治理或解压后伪造 aggregate | P1 | verifier 绑定 24 小时 schema、原始 artifact ZIP/API digest、exact-main CI 与 private-free 授权，并以负向合同锁定。 |
| README、CHANGELOG、RC notes、组件数继续漂移 | P1 | 真相源分工和 DOC-005 CI Gate。 |
| 为赶进度恢复 YanLua 双主链或 inline fallback | P1 | production composition 单一、依赖图扫描、过载必须返回明确错误。 |
| 性能数字来自不同机器或旧 SHA | P1 | RC 只比较同 runner/工具链/负载的 raw sample；跨机器结果只观察。 |
| 3 天观察不足以发现低频泄漏 | P1 | 3 天是 RC 最低门；v1.0 仍要求绝对 SLO 和后续 endurance，不自动晋级。 |
| 过早增加 JIT、新语法或调试器扩大状态空间 | P2 | 冻结 M11 功能，只有 RC 后基于真实 profile 重新立项。 |

## 10. Integration RC 完成定义

只有以下条件全部成立，才可称 `v0.1.0-rc.1` 已完成：

- [ ] Luax 与 YanGameServer 候选 SHA 位于远端 `main` 历史，并绑定同 SHA required-equivalent aggregate；
  证据如实记录 `direct_push_prevention=false`，再由签名 tag、双人限时授权与资产复验补偿。
- [ ] M0–M6 和 `Luax::Bind` 的既有合同在候选 SHA 上保持通过。
- [ ] YanGameServer `LuaxRuntime` 不再是 skeleton，production composition 只使用 exact-pinned Luax。
- [ ] ExecutionCell 是所有 dispatch/resume/cancel/close 的唯一 owner。
- [ ] signed Bundle load、capability、Host API hash 和 compatibility identity 全部 fail closed。
- [ ] active/candidate/retiring、shadow、rollback、Effect 和 Replay 通过独立 M8 故障证据。
- [ ] 真实 TCP → Actor → Luax Await/resume → Effect/state → response 通过独立 M9 证据。
- [ ] game-net-core 不依赖或感知 Luax，网络/完成线程进入 VM 次数为零。
- [ ] 声明支持的语言 conformance 100% 通过，Reject/Defer/Extension 状态明确。
- [ ] Windows/Linux CI、ASan/UBSan/TSan、六目标 600 秒 fuzz 全部绑定候选 SHA。
- [ ] 24 小时 Luax soak 与 72 小时 YanGameServer integration endurance 通过并在关闭后归零。
- [ ] Developer SDK 导出 10 个组件；production service runtime 物理不含 Compiler/Ast/DevelopmentRuntime。
- [ ] README、CHANGELOG、RC notes、platform support、manifest 与本计划描述同一状态。
- [ ] annotated tag、attestation、SBOM、checksum、clean consumer 和发布后下载复验全部通过。
- [ ] 至少 3 天观察期无 P0/P1、无资源增长、nightly 和相对性能门持续通过。

达到上述条件后，Luax 的准确定位是：

> **一个已形成首个可复核集成候选的 C++23 游戏服务器脚本运行时：精确、有界、Actor 原生、
> 可挂起、可热更、可回放且交付证据可追溯；它仍处于 pre-1.0，稳定 API/SLO/LTS 承诺需要后续复审。**

## 11. 历史记录策略

旧计划中的 M0–M6/BIND 设计说明、PR 序列和详细验收不再复制到本文件。需要追溯时使用：

- `git log` 与可访问 exact SHA：实现历史；
- `docs/adr`：被接受的架构决策；
- `docs/architecture`：Core、Bind、资源、Bundle、Continuation 和工具合同；
- `docs/compatibility`：语言/版本 差异；
- `docs/release` 与 release evidence：候选和发布证据。

任何历史材料与当前远端代码冲突时，以本文件第 0 节的证据优先级重新定级，不通过修改文字来维持
已经失效的完成结论。
