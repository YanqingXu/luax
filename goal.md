# Luax 长期目标

> 文档性质：长期愿景、产品边界与成功定义  
> 时间视角：2026–2030  
> 基线日期：2026-08-18  
> 上位输入：[idea1.md](ideas/idea1.md)  
> 执行路线：[plan.md](plan.md)  
> 复审周期：每年一次；发生重大架构变化时额外复审

## 1. 北极星目标

将 Luax 建设为一个面向现代游戏服务器的、完全可控的脚本语言与运行时：

> **以 Lua 5.1 的简洁语义为起点，以纯 C++23 宿主契约为边界，原生适配 Actor 调度、结构化异步、能力安全、硬资源预算、确定性回放和代际热更，使游戏逻辑能够安全、精确、可观测地长期运行和演进。**

Luax 的最终价值不在于成为“功能最多的 Lua 方言”，也不在于单项 benchmark 中成为最快的 VM，而在于成为 YanGameServer 值得长期依赖的脚本基础设施：

- 业务数据不会静默失真；
- 脚本故障不会突破资源和线程边界；
- 异步操作不会破坏 Actor 所有权；
- 热更和回放具有明确的版本与代际语义；
- 网络、脚本、状态、Effect 和故障能够形成完整证据链；
- 语言、运行时和宿主项目可以独立升级而不形成循环依赖。

## 2. 长期使命

Luax 的使命是降低大型在线游戏服务器中脚本逻辑的长期工程风险，同时保留脚本开发的表达力和迭代速度。

它需要同时服务四类使用者：

1. **游戏逻辑开发者**：获得清晰、严格、可检查的语言和 Host API。
2. **服务器框架开发者**：获得类型安全、无 C ABI、owner-thread 明确的嵌入接口。
3. **运维与可靠性工程师**：获得资源上限、指标、回放、审计和可回滚发布能力。
4. **运行时维护者**：获得边界清晰、来源可追溯、能够持续验证和优化的代码库。

## 3. 2030 目标状态

到 2030 年，Luax 应达到以下稳定状态：

### 3.1 独立且可控的语言内核

- Luax 拥有独立的语言规范、字节码格式、运行时版本和发布周期。
- YanLua 是历史与实现基础，Luau 是持续研究和选择性采纳来源；Luax 不依赖任何一个上游 VM 才能构建或运行。
- 所有上游移植都有 commit、文件、许可、修改内容与验证证据记录。
- 核心语言保持小而稳定；新增语法或值类型必须有明确的游戏服务器收益。

### 3.2 完全原生的 C++23 宿主边界

- 产品中不存在 Lua/Luau 风格 C ABI、`lua_State`、栈索引 API、`lua_CFunction` 或 `luaopen_*`。
- 宿主通过 `Runtime`、`Isolate`、`ValueView`、`OwnedValue`、`HostFunction`、`ExecutionStep` 等类型化契约工作。
- 错误通过稳定的 `Result/ErrorCode` 传播；对象通过 RAII 和代际句柄管理。
- public API 不暴露 GC 指针、内部栈、Proto 布局或 VM 私有类型。
- C++ 二进制兼容边界保持诚实：在没有跨工具链方案前，以静态链接、固定工具链和源码 API 兼容为主。
- `LUX-305/306` 已删除产品 C API、内部 callback alternative、raw hook/panic/allocator callback、栈式注册层和退役工具图；`LUX-307` 又删除 symbol debt allowlist 与最后的 C API benchmark/soak/helper/tool，建立仓库/public/install SDK、build/install symbols、CXX-only CMake、C++ 正向与纯 C 负向消费总 Gate。M3 的“只有 C++23 宿主接口”长期边界已形成可执行证据，见 [zero C ABI gate](docs/architecture/zero-c-abi-gate.md)。
- `LUX-302` 已以 move-only `SourceProvider`、borrowed byte spans 和 `BinarySink` 关闭产品 reader/writer C ABI，并建立有界、profiled、verified 的私有字节码往返；当时保留的兼容差分 oracle 已由 `LUX-305` 删除。该进展不等于已完成 M5 的签名生产 Bundle，边界见 [typed byte-I/O](docs/architecture/typed-byte-io.md)。
- `LUX-303` 已以 per-call typed limits、move-only observer、typed instruction safepoint/snapshot 和弱生命周期 `CancellationHandle` 关闭产品 hook/panic callback 类型债务；`LUX-306` 已删除内部 raw hook/panic alternative 和过渡 layout reserve。执行终止只经 `Result/ErrorCode/StopReason` 返回；M4 的 unified safepoint 与资源硬边界尚未完成，详见 [typed execution control](docs/architecture/typed-execution-control.md)。
- `LUX-304` 已用 owned C++ `MemoryResource`、per-Isolate hard limit/ledger 和 owner-thread `MemorySnapshot` 关闭产品 `lua_Alloc` 配置合同；产品根 State、VM、GC、compiler 与 typed stdlib 的已路由分配进入同一预算资源，失败保持旧块和逻辑状态、关闭后上游字节归零。该 M3 基线现已由 `LUX-401` 的六层账本替代；Runtime/Host/Continuation/Effect 等带外分配仍不能据此宣称全进程 heap hard limit，历史边界见 [typed memory resource](docs/architecture/typed-memory-resource.md)。
- `LUX-400` 已建立 Runtime、Compiler、Debugger allocation domain 身份与 Host 外部所有权边界，把 Isolate/module/function 元数据、compiler budget 和 ring trace 首批路由到对应域，并用逐文件精确清单 fail closed 锁定所有已知默认/未绑定分配构造。清单是 `LUX-402/406` 的显式债务而非 allowlist；全路径 hard limit 与任意 OOM 注入证明仍属于后续 M4，边界见 [allocation domain inventory](docs/architecture/allocation-domain-inventory.md)。
- `LUX-401` 已实现 Process → Service → Shard → Generation → Module → Invocation 六层原子账本、跨 Runtime 共享 process/service group、soft/hard limit 和受保护 emergency reserve。每块物理分配保存原始 module/invocation owner，延迟 GC 或 slot 复用仍精确归还；默认 allocator 与 Host 带外路径仍由 `LUX-402/406` 关闭，见 [hierarchical memory ledgers](docs/architecture/hierarchical-memory-ledgers.md)。
- `LUX-402` 已建立 owner-thread 可嵌套 allocator scope，把内部 `Str/Vec/HashMap/HashSet/makePtr` 和 Compiler 对象所有权改为保存原始 resource/domain 的快照，并将 Compiler 源码可见默认分配债务归零；active VM trace 也已进入 Debugger scope 并移除显式 format/to-string 临时值。精确 header、失败扩容回滚、延迟销毁、多态 concrete 析构及 Debug 序列化失败重试已有动态合同；第二阶段又删除 `Upvalue/Userdata` 裸所有权工厂，并用 fail-on-N 覆盖 rooted userdata 分配—注册—root 发布、finalizer 入队和 drain copy 的失败保持与重试。未进入 CMake 图的旧 debugger workspace、死 feature switch 和 VM hook 随后退役，使 Debugger 默认债务归零。Proto/Table/VM 使用的 `LuaReallocVector` 又改为保存 allocator 快照并删除 C heap 回退；GC 对象块、长字符串、userdata payload 与 Runtime-owned HostFunction holder 随后也保存创建资源，HostFunction 对象/root 失败与环境 table node 发布失败均不遗留未发布对象，解除故障可用同名重试；allocator 改绑也不能改变旧块释放 owner。`findFunction` miss 也改为只读 StringPool 查询，不再把任意 Host 输入持久 intern，后续同名注册保持可用。默认 `makeUnique` 工厂与 LuaState 手写对象分配/借用 allocator 销毁分支又被删除，根状态和子线程所有初始化分配点已证明失败回滚及同上下文重试。Proto/StringPool hash storage 与 typed Host bridge 的两组内部参数暂存现也保存 Runtime allocator 快照；fail-on-N 证明 Host callback 不会在暂存失败时被发布，invocation 账本归零且同一调用可重试。execution cancellation state 与公开句柄背后的 Runtime request/control block 也进入 Isolate generation resource，失败不发布、allocator 改绑不改 owner，foreign thread 最后释放后归零。不可达且永不发布条目的 MSVC proxy 全局注册表也已删除，未配置实现元数据改为显式对称释放。Runtime 默认债务现为 40。其余 Runtime/GC 路径与 Host callback/公开值计费尚未关闭，不能据此声明 `LUX-402` 或 M4 完成，见 [域感知默认所有权](docs/architecture/domain-owned-allocators.md) 和 [退役 debugger 工作区](docs/architecture/retired-debugger-workspace.md)。

### 3.3 面向游戏数据的精确语义

- `number` 与 `integer` 是独立类型，所有整数算术、比较、hash、table key 和序列化语义均被正式定义。
- `PlayerId`、`ActorId`、`RequestId`、`SessionId` 等完整 64 位领域 ID 从 Host 到脚本、回放和网络响应始终 bit-exact。
- 领域 ID 带稳定类型标签，不允许不同 ID 类型混用或参与无意义算术。
- `LUX-204` 已建立有界类型注册表和当前 YanGameServer 19 个标量强 ID 的 Host → VM → table key → detached-result 精确基础；`LUX-300` 已把注册、参数/结果转换和位宽校验接入 typed Host 产品路径。Bundle/effect/replay 与网络响应仍须沿用同一身份并按后继门禁完成，详见 [TaggedScalar 设计证据](docs/architecture/tagged-scalar-domain-ids.md) 与 [Typed HostFunction](docs/architecture/typed-host-function.md)。
- `Lua51Compat` 与 `YanGameStrict` 都有版本化规范；`LUX-205` 已冻结首批 wire ID、Proto/chunk 传播和执行门禁，未来 Bundle 必须复用同一身份，详见 [语言配置设计证据](docs/architecture/versioned-language-profiles.md)。
- `LUX-206` 已将整数、全宽领域 ID 边界类、溢出、混合数值、NaN、±0、table key 和现有序列化证据收敛为跨层矩阵，并修复 ±0 常量去重缺陷；Bundle/effect/replay 的持久格式仍属于后继门禁，详见 [M2 边界矩阵](docs/architecture/m2-boundary-matrix.md)。
- `LUX-207` 已对 pinned Luau integer 语言、库、buffer 与 native/JIT corpus 完成逐类审计，选择性移植适用 case，并把后缀语法、环绕溢出、mixed numeric identity、signed-only 解析、命名及延期项固化为可执行差异账本，详见 [Luau integer case matrix](docs/architecture/luau-integer-case-matrix.md)。
- 时钟、随机数、排序、浮点边界和错误分类拥有可回放的确定性规则。

### 3.4 Actor 原生的执行与异步模型

- YanGameServer `ExecutionCell` 是 Luax Isolate 的唯一执行所有者。
- 网络、RPC、数据库、定时器完成线程只能投递 continuation，不能进入或恢复 VM。
- 所有脚本调用统一为 `dispatch / suspend / resume / cancel`，不再存在业务专用的运行时入口。
- coroutine、C++ Task、deadline、cancellation、Actor generation 和 module epoch 收敛为一个结构化 Continuation 生命周期。
- 完成、超时、取消、关闭和旧代回收竞态始终只有一个终态赢家。

### 3.5 可证明的安全与资源治理

- 每个 Isolate、generation、module、invocation 和 Host 边界都有明确的数量、字节与工作量预算。
- heap hard limit 覆盖受支持的运行时路径；OOM 不产生部分提交、UAF、双释放或无法回收的状态。
- 指令、native work、GC work、wall-clock deadline、Host 参数/结果、retained value、Continuation 和 Effect 全部可计量。
- 标准库只读、模块环境隔离、能力最小授权；文件、进程、动态模块及任意带外 I/O 在严格配置中不可用。`LUX-301` 已用 [typed frame](docs/architecture/typed-standard-library-frames.md) 完成 strict `integer`、`bit32`、[17 函数 base 产品面](docs/architecture/typed-base-library-migration.md)、[完整 math 产品面](docs/architecture/typed-math-library-migration.md)、[13 函数 string 产品面](docs/architecture/typed-string-library-migration.md)和[11 函数 table 产品面](docs/architecture/typed-table-library-migration.md)，共 124 个 per-module typed callback；base omission 与 `string.dump` 已逐项绑定拒绝或 capability owner。`LUX-301` 产品范围已完成，但 M4 的标准库/环境只读化和其他 capability/continuation 库 owner 仍是达到本目标的必要条件。
- 不可信脚本的安全声明始终区分语言沙箱、运行时资源边界与进程/容器隔离，不夸大单层防护能力。

### 3.6 可运营的发布、热更与回放体系

- 生产环境只加载已验证、签名、版本化的字节码 Bundle，不在逻辑线程编译源码。
- Bundle 固定 compiler、bytecode、runtime、language profile、Host API、capability、state/effect schema 和 digest。
- 热更具有 active、candidate、retiring generation，支持 prepare、shadow、activate、commit、rollback 和引用归零回收。
- 旧协程继续运行在旧 generation；旧句柄不能进入新 generation。
- 脚本副作用统一表达为 Effect，需返回结果的外部操作统一表达为 AwaitRequest。
- Replay 能重建时钟、RNG、输入、状态、版本上下文和 Effect，并定位首次分歧。

### 3.7 与游戏服务器生态的清晰协作

- Luax 不依赖 YanGameServer 或 game-net-core。
- game-net-core 不依赖 Luax，只负责网络 I/O、协议 framing、传输、会话和有界消息交付。
- YanGameServer 通过 `adapters/luax` 实现紧密集成，通过 `adapters/game_net` 连接网络层。
- game-net-core 的 `LogicLoop` 若继续存在，只承担有界转交，不成为第二套游戏逻辑或脚本调度器。
- Host API descriptor 是运行时注册、capability、声明文件、文档、兼容 hash、mock 和 fuzz 输入的唯一真相源。
- 网络请求、Actor 消息、脚本执行、Await、Effect、响应和日志共享完整的 request/trace/causation 关系。

### 3.8 成熟的开发体验与工程治理

- 提供 `luaxc`、`luax-bytecode`、`luax-bundle`、`luax-api-gen`、`luax-lint` 等稳定工具。
- 游戏开发者能够在部署前发现隐式 global、领域 ID 混用、越权 Host API、非确定性来源和未处理 Await。
- Host 声明、补全、文档和兼容性检查由同一 schema 生成。
- 语言与 Runtime 变更遵循 intent/ADR、契约、测试、实现、文档的顺序。
- 每个稳定版本具有可复现构建、SBOM、第三方来源账本、exact-SHA 测试证据、升级和回滚说明。

## 4. 长期战略目标

### G1：语义可信

目标：任何影响游戏资产、身份、顺序或回放的数据都不能因语言或 Host 转换而静默变化。

长期指标：

- 精确整数和领域 ID 边界测试通过率为 100%；
- 已支持语言规范的 conformance 必须全部通过；
- 任何兼容性差异都有版本、迁移说明和自动拒绝机制；
- 零个已知 silent corruption 缺陷进入稳定版本。

### G2：执行可控

目标：任何脚本执行都有所有者、预算、截止时间、取消路径和可观察的终止原因。

长期指标：

- owner-thread 合同覆盖所有 public execution API；
- 所有执行终态都有稳定 `ErrorCode/StopReason`；
- 取消、超时、关闭和恢复竞态压力测试无双完成和资源泄漏；
- 不存在“过载时直接在调用线程执行”的 fallback。

### G3：资源有界

目标：单个脚本、Actor、分片或热更 candidate 不能无限占用进程资源。

长期指标：

- 所有可增长资源均有 count、bytes 或 work limit；
- 支持路径满足 `liveBytes <= hardLimit`，关闭后 ledger 归零；
- 72 小时 endurance 中 heap、Continuation、generation reference 无持续非预期增长；
- 预算拒绝和回收指标能够按 shard/module/generation 定位。

### G4：异步与副作用结构化

目标：外部 I/O 不阻塞 Actor owner，脚本副作用可以授权、审计、回放和比较。

长期指标：

- 潜在 I/O Host API 的同步阻塞调用数为 0；
- 外部操作 100% 归入 AwaitRequest 或 Effect；
- shadow/replay 环境真实副作用数为 0；
- pending Continuation 在所有终止路径恰好释放一次。

### G5：部署可验证、升级可回滚

目标：进入生产的每一份脚本都可验证来源和兼容性，每一次热更都能安全回退。

长期指标：

- 生产 source compilation 数为 0；
- 未签名、损坏或版本不兼容 Bundle 的拒绝率为 100%；
- 热更 prepare/activate/commit/rollback/collect 均有审计记录；
- 旧 generation 仅在引用归零后回收，零 UAF、零跨代句柄逃逸。

### G6：集成清晰而非耦合

目标：Luax、YanGameServer、game-net-core 高度协作，但各自可以独立构建、测试、发布和升级。

长期指标：

- Luax 与 game-net-core 的生产依赖图中互相引用数为 0；
- YanGameServer public runtime headers 暴露 Luax/GameNet 内部类型数为 0；
- game-net 网络线程进入 Luax VM 的次数为 0；
- 跨仓库集成全部使用不可变版本 pin 和安装消费测试。

### G7：性能可预测

目标：优化服务于真实服务器负载，并且不以牺牲正确性、确定性或资源边界为代价。

长期指标：

- 每个正式版本都有 compiler、VM、Host、GC、Actor 和 TCP E2E 基线；
- p50/p95/p99、吞吐、峰值堆、分配数和 GC work 均被持续跟踪；
- 性能回归超过冻结阈值时阻止发布；
- fastcall、import/inline cache、AOT/JIT 仅在 profile 和独立回退开关齐备后考虑。

### G8：可持续演进

目标：Luax 能够在十年尺度上维护，而不是依赖少数人记忆或一次性重写。

长期指标：

- 所有核心行为均可追溯到规范、ADR、契约和直接测试；
- 上游采纳项目均有 provenance 与差异账本；
- 稳定 API、bytecode、Bundle 和语言配置均执行版本治理；
- 无测试证据的架构行为不得被描述为已支持能力。

## 5. 核心产品承诺

| 承诺 | 对使用者的含义 |
|---|---|
| 精确性承诺 | ID、货币、时间戳、序列号和请求关联不会经 `double` 静默失真。 |
| 所有权承诺 | 每个 Isolate 和 Continuation 的执行线程、拥有者和释放路径明确。 |
| 资源承诺 | 每种可增长资源都能配置上限、拒绝过载并产生指标。 |
| 确定性承诺 | 严格配置下的时钟、RNG、输入、状态和 Effect 能够记录并回放。 |
| 安全承诺 | capability、sandbox、字节码验证和进程隔离边界被明确区分。 |
| 升级承诺 | 不兼容变化通过版本和 compatibility gate 暴露，不静默接纳。 |
| 运维承诺 | 错误、预算、热更、回放和背压都能关联到具体请求、Actor 与模块代际。 |
| 边界承诺 | Luax 不吸收网络、数据库或业务框架职责，集成发生在 adapter。 |

## 6. 永久边界

除非本文件经过显式架构复审，以下内容不应成为 Luax Core 的职责：

- 网络连接、Packet framing、会话管理、网关路由；
- Actor 调度器、跨节点路由和服务发现；
- MySQL、Redis、文件系统、进程管理或任意具体 I/O 客户端；
- 游戏业务实体、PlayerProfile、等级、背包、战斗或场景模型；
- 为兼容历史生态而重新引入 Lua C ABI；
- 绕过 Effect/AwaitRequest 的生产副作用捷径；
- 隐藏跨线程访问、无界队列或不明确共享所有权的便利封装；
- 没有真实 profile 支撑的复杂 VM 优化。

这些能力可以通过 YanGameServer contract 与 adapter 提供，但不能反向污染 Luax VM、compiler 或公共 Host SDK。

## 7. 分期愿景

| 时间 | 主题 | 目标结果 |
|---|---|---|
| 2026 | 内核重建 | 建立 Luax 仓库、纯 C++23 façade、精确整数/领域 ID、语言配置和零 C ABI 核心预览。 |
| 2027 | 运行时闭环 | 完成资源硬边界、字节码 Bundle、结构化异步和 YanGameServer 基础适配。 |
| 2028 | 生产集成 | 完成热更、Effect、Replay、game-net TCP 全链路及首个生产候选。 |
| 2029 | 工具与规模化 | 完善 lint、Host 声明、诊断、容量模型、性能优化和多项目复用。 |
| 2030 | 稳定生态 | 稳定语言/API 治理、长期支持策略、成熟发布证据和可持续维护机制。 |

年份用于表达战略顺序，不替代 [plan.md](plan.md) 中的验收门禁。若正确性或安全门禁未完成，不以日历日期推动后续阶段进入生产。

## 8. 成功衡量体系

### 8.1 发布阻断指标

以下任一项不满足，就不能发布稳定版本：

- C ABI 清零检查失败；
- integer/领域 ID 精确性或语言 conformance 失败；
- owner-thread、terminal race、OOM 事务性或资源归零失败；
- verifier、Bundle 签名或 compatibility fail-closed 失败；
- shadow/replay 产生真实副作用；
- EventLoop/foreign thread 进入 VM；
- 安装消费、sanitizer、fuzz smoke、性能阈值或 endurance 失败；
- 产物无法对应 exact source SHA、SBOM 和第三方来源账本。

### 8.2 长期健康指标

每个季度至少跟踪：

```text
语言：conformance、差分、已知语义偏差
质量：缺陷密度、崩溃、silent corruption、回归逃逸
资源：heap 峰值/斜率、GC work、Continuation、generation reference
性能：VM/Host/Actor/TCP p50-p95-p99、吞吐、分配数
运维：预算拒绝、超时、取消、热更回滚、Replay divergence
工程：构建时间、测试时间、fuzz 时长、发布频率、升级成功率
```

指标必须提供绝对值和相对基线。只有百分比、没有容量上限的结果不能证明可运营性。

## 9. 决策优先级

发生目标冲突时，按以下顺序决策：

1. 数据与语言语义正确性；
2. 内存、线程、所有权和生命周期安全；
3. 确定性、可回放性和故障可诊断性；
4. 资源有界与过载行为；
5. YanGameServer/game-net-core 集成清晰度；
6. 开发体验与兼容性；
7. 性能和实现复杂度；
8. 新功能数量。

性能优化不得越过前四项；兼容需求不得重新引入 C ABI、静默精度损失或带外副作用。

## 10. 目标治理

本文件描述长期方向，不记录日常完成状态。具体实施、依赖、任务 ID、估算和退出条件统一维护在 [plan.md](plan.md)。

年度复审需要回答：

1. 北极星目标是否仍符合 YanGameServer 的真实需求？
2. 哪些长期目标已有可重复证据，哪些仍只是设计意图？
3. 当前性能、容量和运维数据是否要求调整优先级？
4. Luau、YanLua 或 C++ 标准的新能力是否值得选择性采纳？
5. 是否出现了对 game-net-core、YanGameServer 或某个业务模块的反向耦合？
6. 是否有已经失去价值、应明确删除而不是永久维护的兼容能力？

修改本文件必须同时说明：改变的目标、原因、被影响的不变量、迁移方式和验证证据。短期交付压力不能隐式改变长期边界。

## 11. 长期完成定义

当以下状态能够持续跨多个正式版本成立时，Luax 才算实现长期目标：

- [ ] 它是独立构建、独立发布、来源可追溯的 C++23 语言与运行时。
- [ ] 它没有 Lua C ABI，也不需要 Luau 或 YanLua 运行库才能工作。
- [ ] 它对所有游戏关键整数和领域 ID 提供端到端精确保证。
- [ ] 它的执行、异步、取消和生命周期天然服从 ExecutionCell/Actor 所有权。
- [ ] 它能在硬资源预算下安全拒绝过载，并提供完整指标。
- [ ] 它只执行经过验证和签名的生产 Bundle，支持安全热更和回滚。
- [ ] 它能通过 Effect 与 Replay 证明脚本输入、状态变化和输出的一致性。
- [ ] 它与 YanGameServer、game-net-core 紧密协作但不存在循环依赖。
- [ ] 它拥有稳定的开发工具、兼容治理、发布证据和长期维护流程。
- [ ] 它的性能满足真实游戏服务器负载，并且优化没有破坏前述保证。

最终，Luax 应成为这样一种基础设施：游戏逻辑开发者感受到的是快速、安全和清晰；框架开发者看到的是严格的类型、所有权和版本边界；运维人员获得的是可限制、可观察、可回放和可回滚的生产系统。
