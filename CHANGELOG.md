# Changelog

本文件记录面向 SDK 使用者的可见变化。版本遵循 Semantic Versioning；`0.x` 阶段仍可能调整扩展 API，但任何 ABI 或配置结构变化都必须显式记录。

## [Unreleased]

### Changed

- 发布证据验证对齐当前七个 Luax 覆盖率组件及 CI 已有阈值，
  并要求 14 个矩阵作业与 required-equivalent 聚合作业全部通过。

- 发布 ZIP 的独立消费验证覆盖 DevelopmentRuntime、production Runtime、Bind 和 Bundle 四个入口，
  显式校验源码 SHA 与发布 tag；普通 CTest 增加真实 ZIP 解压消费，防止打包验证器与 SDK 测试漂移。

- 日常 CI、同仓 PR 检查和长时间 fuzz 迁至 GitHub 托管的 Windows 和 Ubuntu x64。
  24 小时长稳测试、发布与 RC 观察保留自托管环境。Windows 包基线为 VS 2026/MSVC v145，
  Linux 包基线为 WSL2 Ubuntu 24.04 / GCC 14。当前验证范围不含 macOS 和 ARM64。

### Added

- P7 参考宿主通用执行驱动与奖励响应适配：支持零/一/多轮 Await、AwaitQueued 外部准入、完整
  epoch/instance/invocation/await_seq/request 身份、本地 Repository handler 和 owner Timer；签名资产
  新增同步探针与三轮奖励入口，新增内部共享目标及跨平台动态合同测试，RuntimeV2 ABI/身份不变。
- P6 本地参考宿主：非阻塞 stdin/owner loop、有界实例池和仓储 worker、数量/字节背压、同玩家跨代
  串行、有限 RequestId 去重，以及 epoch/instance/invocation/request 完整完成身份；支持 owner 超时、
  取消重试、并发代际切换和有界 owner 事件回放。调度位于示例，RuntimeV2 合同与身份保持不变。
- `Luax::Host` 的 `encodeTransferValue` / `decodeTransferValue`（LXT v1）与 `HostApiCatalog`（schema v2）；
  保留精确数据，由同一注册 descriptor 驱动兼容身份、capability、声明、补全、文档及 mock scaffold。
- RuntimeV2 本地 `luax-game-reference`、离线示例签名 builder 与 `luax_reference_demo` 构建入口：
  玩家资料 Await、奖励 Effect 提交、typed 响应、跨代记录回放、shadow、切换和回滚；正式验证后置。
- ADR-0009 private-free release governance and a same-SHA required-equivalent CI aggregate that
  waits for all seven required job groups, publishes bounded evidence, and truthfully records
  `direct_push_prevention=false` when GitHub branch protection is unavailable.
- `luax::MoveOnlyFunction` 可移植 move-only callback 表面，统一支持 Host、Bind、Byte I/O 与执行观察器，
  不再要求消费方标准库实现 `std::move_only_function`；兼容影响与迁移方式见 ADR-0008。
- 纯 C++23 `Runtime` / `Isolate` façade、typed HostFunction、结构化
  `ExecutionStep` / `ContinuationHandle`，不暴露 Lua C ABI 或 VM 栈。
- `Luax::Bind` 的严格 codec、确定性重载、class handle、同步及异步完成路径；全部降低到既有
  HostFunction/Continuation 边界。
- `TypeTag` / `TaggedScalar`、完整 `uint64_t` 往返、checked `int64_t` 算术，以及统一的
  Luax 语言语义和编译产物语言版本校验。
- 分层 memory hard limit、Host/Continuation/queue 资源预算、deadline/cancellation 和只读指标快照。
- LUX3 bytecode verifier、签名 LUXB Bundle、canonical Host API/capability/compatibility identity，
  以及 compiler-free production `Luax::Runtime`。
- 10 组件 Developer SDK、源码树外安装消费、制品/SBOM/checksum/符号验证和 exact-SHA release
  evidence 工具。
- `v0.1.0-rc.1` release gate 的 24 小时 Luax soak、六目标 600 秒 fuzz、分支治理、发布后重下载
  复验及 YanGameServer 跨仓证据验证合同。
- 独立 `CostModelV1` canonical descriptor/hash 与源码漂移门禁；`RuntimeV1` hash 组合 exact cost
  identity 后继续使用既有 LUXB `runtime` 字段，不增加 public API 或 Bundle wire 字段。
- Integration RC performance artifact 合同：Luax raw VM/Host 分布、真实 YanGameServer TCP→script
  →reply 分布、5 组同 runner 交替 base/head、双仓 exact SHA、有限 heap hard limit，以及发布前后
  独立下载/重算的 `yangame-performance-evidence.json`。
- Integration RC 72 小时 endurance 合同：真实长驻 TCP/Profile Await/resume、十分钟资源 checkpoint、
  前后 M8/M9 故障矩阵、Luax/YanGameServer/game-net-core 三 SHA、shutdown 全归零，以及发布前后
  独立下载/重算的 `yangame-endurance-evidence.json`。
- 正式签名资产授权合同：受保护 `release` environment 将两人审批记录与 exact SHA、RC 版本及
  service tar 内公钥/Bundle/capability digest 绑定，并拒绝当前 Integration fixture 指纹。
- 三天观察 evidence 合同：重新下载不可变 Release，要求窗口内的新 72 小时 endurance、相对性能、
  至少三个无长间隙 nightly、零 P0/P1/安全回归/silent corruption 和一次 rollback drill。

### Changed

- 参考宿主并发记录升级为 `luax.reference.concurrent` v2，只读取 v2，明确拒绝旧并发 v1；每轮记录
  身份、操作、完成值和调度状态，回放禁用自主 Timer 完成，第二轮篡改立即定位轮次与字段路径。
  Timer descriptor/capability 改变示例 Host API hash，示例 Bundle 和 catalog 配套重建。
- AST lint 允许 async void Host API 作调用语句，继续诊断丢弃有值异步结果；旧文本 schema 合同保留。
- `luax-lint` 改为现有 parser/AST 驱动的作用域、简单 alias、领域类型、参数、capability 和异步结果
  检查，识别 RuntimeV2 七个扩展库；Host 工具同时支持旧文本 schema v1 和 structured schema v2。
- CI 的格式和 clang-tidy 门禁对历史基线文件继续执行全文件检查，对其他变更执行 changed-line 检查；
  clang-tidy 仍编译全部自有 translation unit 并排除 vendored third-party；Linux 构建与证据 job 使用
  完整 Git history，确保 exact ancestor 合同可在 GitHub Actions checkout 中复现。
- 生产加载只接受签名且兼容的 Bundle；源码编译仅属于 `DevelopmentRuntime`、CLI、离线工具和测试。
- YanGameServer 集成状态重新按远端证据定级：M7–M9 为“部分验证”，不能由本地 adapter、短时
  smoke 或不可访问 SHA 关闭。
- Integration RC 使用同 runner/工具链/负载的相对性能回归门；绝对生产 SLO 延后到候选观察数据
  形成后冻结。
- 正式 RC RID 收敛为 `windows-x64` 与 `linux-x64`；`macos-arm64` 保持 Core CI-only。
- release workflow、release-body validator 与发布后资产集合现只接受两个正式 RID，阻止
  `macos-arm64` Core portability 包被误发布为 Integration RC 资产。

### Fixed

- Clang 18/libc++ 18 与 AppleClang 因缺少 `std::move_only_function`、`<exception>`、浮点
  `std::from_chars` 和 `std::jthread` 支持差异而无法构建的问题，并消除显式 free-function 选择与普通
  callable overload 在 Clang 下的歧义；link-map 合同也会按 MSVC、Apple ld 与 GNU-compatible linker
  选择各自参数。同步修复 allocator contract 的 CTest configuration 参数、soak runner 的隐式整数扩展
  lint，以及 continuation race 夹具未显式同步 handle 发布而触发的 TSan 报告。
- Buffer 标准库合同覆盖全部整数/浮点宽度、copy/fill、字符串转换和错误输入，使新增 buffer 实现继续
  满足既有 `typed_stdlib` 81% 行覆盖门槛。
- 文档一致性门禁只读取当前 CMake binary directory 的权威 export graph，不再让嵌套 package consumer、
  历史构建或安装前缀中的 `LuaxTargets.cmake` 造成误失败或冒充当前 10 组件导出结果。
- release evidence 不再接受旧 45 分钟或 native-module soak；候选 Runtime soak 必须达到 24 小时并
  绑定 exact SHA、权威 step duration 和关闭归零结果。
- release workflow 在发布后重新下载全部资产、校验全局 SHA-256、逐平台验证 SDK，并重新下载及
  独立核验 YanGameServer exact-SHA integration、relative-performance 与 72-hour endurance artifacts。
- production service scanner 同时拒绝 Compiler/Ast/DevelopmentRuntime、源码工具与 Lua C ABI
  符号，并把 Luax/YanGameServer 双 SHA 写入证据。
- release workflow 从已逐成员验证的 YanGameServer artifact 导出独立
  `yangame-game-service.tar.gz`，将其 size/digest 绑定 integration evidence 与全局 checksum，
  发布后重新下载并逐字节比较。
- `release-evidence.json` 升级为 v3 canonical cross-repository index，记录三仓 SHA、integration/
  performance/endurance 三个 run ID 和四个跨仓文件 descriptor；release body 要求该索引、实际资产
  与全局 `SHA256SUMS` 三方一致。

## [0.1.0] - Unreleased

首个 `0.1 Core Preview` SDK 与 `v0.1.0-rc.1` Integration RC 候选。M0–M6 和 `Luax::Bind` 已有
远端验证基线；M7–M10、发布治理和观察期仍须满足 [发布清单](docs/release/release-checklist.md)。只有候选 exact SHA 的
required checks、长稳/长 fuzz、跨仓制品、仓库治理和发布后复验全部满足后才创建 annotated RC tag。
