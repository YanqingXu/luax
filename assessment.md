## 总体判断

**Luax 已经跨过了“自研 Lua 解释器实验”阶段，进入了“游戏服务器脚本运行时产品化”的后半程。**

它现在不是一个只具备词法、语法、字节码和 VM 的教学型项目，而是已经形成了：

`语言内核 → C++ Host API → 类型安全绑定 → 结构化异步 → 资源治理 → 签名 Bundle → 发布工具链`

这一条完整的纵向能力链。

但我不会把它评价为“已经可以用于 YanGameServer 正式生产”。更准确的状态是：

> **Luax 核心 SDK 已达到 Beta 后期；YanGameServer 生产集成仍处于部分完成状态；整个项目当前应标记为 `0.1 Core Preview / M10 稳定化阶段`。**

2026-08-24 复核后，README 与计划已不再把 M7–M9 标记为关闭；当前重点是最终 Luax RC exact pin、
同 SHA 聚合 CI、长时 fuzz、24/72 小时 endurance、独立 production artifact 和正式发布观察期。

---

# 一、目前真正取得的成果

## 1. 已经建立了清晰的 Luax 产品边界

这是目前最有价值的成果。

Luax 不再以 Lua C API 为产品边界，而是采用纯 C++23 类型化接口。构建图已经拆分为：

* `Luax::Common`
* `Luax::Ast`
* `Luax::Bytecode`
* `Luax::Bundle`
* `Luax::VM`
* `Luax::Compiler`
* `Luax::Host`
* `Luax::Runtime`
* `Luax::DevelopmentRuntime`
* `Luax::Bind`

其中 `Luax::Runtime` 是 compiler-free 的生产运行时，`Luax::DevelopmentRuntime` 才允许可信源码编译。这个拆分比“运行时里保留一个开关决定是否允许编译”更加可靠，因为生产目标在链接图上就不依赖 Compiler。

同时，仓库已经明确删除：

* `lua_State`
* 栈索引 API
* `lua_CFunction`
* `luaopen_*`
* 动态 C 模块
* `lua.h/lauxlib.h/lualib.h`
* 旧 `LuaCpp::*` 消费接口

并建立了 public header、installed SDK、符号扫描和纯 C consumer 负向编译门禁。

这意味着 Luax 已经不再是“Lua 5.1 的 C++ 包装”，而是一个独立的 C++23 脚本运行时产品。

---

## 2. 语言定位开始稳定下来

Luax 当前选择的不是“完整复制 Lua 5.4”，而是：

> **Lua 5.1 主体语义 + 精确整数 + 游戏领域强类型 + 严格服务端 Profile。**

目前已经明确区分：

* `Lua51CompatV1`
* `YanGameStrictV1`
* `integer`
* `number`
* `TaggedScalar`
* `PlayerId/ActorId/RequestId` 等完整 64 位领域 ID

这对游戏服务器非常重要。游戏资产、角色 ID、请求 ID、版本号不能为了兼容 Lua 的 `double` 数值模型而静默损失精度。README 已经展示了完整 `uint64_t` 从 Host 进入脚本再返回时 bit-exact 的绑定路径。

不过当前兼容性声明仍然需要克制：Lua 官方 5.1 测试集目前主要作为迁移参考，并没有被定义为全量 required PASS。也就是说，现阶段适合表述为：

> “兼容已声明的 Lua 5.1 主体语言语义。”

而不是笼统表述为：

> “完整兼容 Lua 5.1。”

仓库自己的兼容性文档也明确说明了这一点。

---

## 3. C++ Host API 与 Bind 已经基本成型

公开 API 已经形成比较合理的分层：

* `Runtime`：进程级运行时与全局策略
* `Isolate`：隔离的脚本状态与 owner-thread 边界
* `ModuleHandle/FunctionHandle`：不可伪造的代际句柄
* `OwnedValue/ValueView/TransferValue`：不同生命周期下的值类型
* `HostFunction/HostNamespace/HostClass`：宿主能力发布
* `ExecutionStep`：同步完成或挂起
* `ContinuationHandle`：恢复凭证
* `MemorySnapshot/MetricsSnapshot`：资源可观测性

`RuntimeConfig` 已经覆盖 isolate/module/function 数量、参数与结果大小、字节码验证工作量、TaggedScalar 注册、Host 边界和分层内存预算。

`Isolate` 公开面已经具备：

* 编译与加载
* 函数查找
* Host 注册
* `dispatch/resume/cancel`
* 执行与内存快照
* module unload
* isolate close

并且没有暴露 VM 栈、GC 对象或内部 Proto。

`Luax::Bind` 也已经不只是简单函数包装，而是覆盖了：

* 普通函数与 Lambda
* 确定性 overload
* `ValueCodec<T>`
* tuple/多返回值
* `Result/Status`
* class/代际对象句柄
* 异步返回与 completion

而且它仍然建立在统一 `HostFunction` 边界之上，没有形成第二套运行时 ABI。

---

## 4. 结构化异步与资源治理方向是正确的

Luax 没有让 I/O 完成线程直接进入 VM，而是形成：

`dispatch → suspended → AwaitRequest → owner queue → resume/cancel`

`ContinuationHandle` 同时绑定：

* runtime identity
* isolate slot/generation
* module slot/generation
* continuation generation

这为旧热更代际、迟到 completion、重复 completion、模块卸载和 isolate close 提供了 fail-closed 的基础。

执行面还已经具备：

* 指令预算
* native work 预算
* GC/finalizer 预算
* wall-clock deadline
* cancellation
* safepoint
* execution observer
* Host 边界计费
* 内存 ledger
* continuation retained bytes

这说明 Luax 的核心目标已经不是“让 Lua 跑起来”，而是：

> **保证脚本只能在被授权、可计量、可取消、可回收的边界内运行。**

这是游戏服务器生产脚本运行时与普通解释器之间最本质的区别。

---

## 5. 签名 Bundle 与生产加载链路已经有完整设计

Bundle 已经定义了明确的 LUXB 格式和 Ed25519 签名，并且把兼容性拆成九组 identity：

* Bundle
* Bytecode
* Compiler
* Runtime
* Language
* Host API
* Capabilities
* State Schema
* Effect Schema

生产加载不仅验证签名，还验证 epoch、key ID、payload digest、语言 Profile 和各层兼容性。

这是一个很好的方向，因为脚本热更不应该只是：

> “把一份 `.lua` 文件覆盖到服务器目录。”

而应该是：

> “部署一个有来源、有签名、有版本、有兼容性身份、可审计、可回滚的运行制品。”

---

## 6. 工程验证体系已经具备较好的骨架

当前 CI 配置已经覆盖：

* Windows MSVC Debug/Release
* Linux GCC Debug/Release
* Linux Clang Debug/Release
* ASan/UBSan/TSan
* allocator failure contract
* Linux ARM64
* macOS ARM64
* 六个 libFuzzer 安全边界
* installed SDK consumer
* 符号和 C ABI 扫描
* release packaging、SBOM 和 checksum

仓库还记录了本地 Clang 19 下 107 个测试分别通过 ASan、UBSan 和 TSan，以及六个 fuzz target 各运行 30 秒无发现。不过文档正确地把这些结果称为“本地预提交观察”，没有冒充 exact-SHA release evidence。

这说明测试思路是成熟的，只是正式证据还没有完全闭环。

---

# 二、目前最关键的未完成问题

## 1. YanGameServer 集成的旧事实不一致已经修正，但最终 RC pin 尚未形成

最初扫描时，旧 `plan.md` 宣称 M7–M9 已关闭并记录了：

* ExecutionCell owner queue
* production composition
* 代际热更
* Effect/Replay
* 真实 TCP
* 多进程闭环

并引用了若干 YanGameServer exact SHA。

该判断的输入已经过期。当前已验证 YanGameServer 实现基线是
`c58d17657ecddf36e70cea1eced5af30dd1266bd`：production composition 为 Luax-only，真实
Runtime/Isolate、signed Bundle、owner queue、代际热更、Effect/Replay 与 real game-net TCP 均在远端
可达。M0 run `32654553975` 9/9 成功；exact-SHA run `32654553987` 发布 artifact `9497250375`，绑定
YanGameServer `c58d176`、Luax `58abedd` 与 game-net-core `8e4a6ed`。

因此当前重新定级为：

| 里程碑          | 我的判断                               |
| ------------ | ---------------------------------- |
| M0–M6        | 仓库内代码与合同证据较强，基本可信                  |
| `Luax::Bind` | 已成型                                |
| M7           | 真实 Runtime 主链与 exact artifact 已形成；等待最终 Luax RC pin 重跑 |
| M8–M9        | 同一旧 Luax pin 的远端报告已形成；最终 candidate 证据仍缺 |
| M10          | 普通 CI 已闭环；长时、性能、发布与观察未完成       |

因此，**下一步仍不增加新功能，而是冻结通过 required-equivalent aggregate 的 Luax RC candidate，
让 YanGameServer 改绑该 exact SHA 并重新生成跨仓证据。**

---

## 2. M10 仍缺少真正的发布证据

当前 nightly 已经能够让六个 fuzz target 各运行至少 600 秒。

但发布定义还要求：

* exact-SHA 六目标 fuzz
* 24 小时 Luax candidate soak
* 72 小时 YanGameServer integration RC
* 原生平台安装消费
* sanitizer 证据
* compiler-free production service artifact
* 授权 RC 发布与观察期

当前一秒 soak 只能证明 runner、JSON schema、生命周期恒等式和错误退出有效，不能替代 24/72 小时运行。仓库文档对此区分得比较清楚。

---

## 3. 发布治理采用 private-free 补偿控制，长时与授权证据仍未完成

Luax 与 YanGameServer 当前私有免费仓库无法启用所需保护规则，GitHub API 返回 403。因此
ADR-0009/ADR-0028 不再虚构 branch protection：候选必须位于远端 `main` 历史，并由同 SHA CI 在八组
required job 全部成功后产生 required-equivalent aggregate。证据明确记录
`direct_push_prevention=false`，所以它能拒绝未经验证的提交冒充候选，却不能阻止 direct push。

在 RC 发布前仍必须完成：

* 同 SHA required-equivalent CI artifact
* 签名 annotated candidate/final tag
* 两名不同人员、最长 30 天的发布授权
* SBOM、checksum 与 provenance
* exact-SHA artifact verification 和发布后重新下载复验

release verifier 已改为只接受 `private-free-required-equivalent` 决策，并校验原始 aggregate ZIP 的 API
摘要、exact-main run identity、八组 job、双人限时授权与完整补偿控制。它恢复的是发布接线，不会把尚未
执行的长时、签名 tag、授权、资产和重下载证据冒充为已完成发布制度。

---

## 4. 文档已经出现明显漂移

目前几个文档之间存在直接冲突：

* README 宣称 M0–M9、YanGameServer 热更、Effect/Replay 和真实 TCP 已完成。
* `rc-notes-0.1.0.md` 又把 signed Bundle、YanGameServer integration、hot reload、Effect/Replay 等列为未来工作。
* `CHANGELOG.md` 仍然记录已经删除的 `lua_runtime.h`、C 风格 loader、production worker、native module soak 和旧调试器。
* 部分平台文档仍然写 7 个静态组件，而当前构建图实际已经扩展为 10 个导出组件。

这不是单纯的文字问题。对运行时项目而言，文档漂移会直接影响：

* 消费者选择错误的 API
* AI 根据过期说明重新引入已删除设计
* 发布制品和清单不一致
* 对项目成熟度作出错误判断

建议把版本、组件列表、当前里程碑、兼容性状态、已完成能力和未完成门禁改为机器生成或至少集中在一份 canonical manifest 中。

---

# 三、下一步最合理的方向

## 第一优先级：停止扩展功能，完成“远端事实闭环”

当前不应优先做 JIT、新语法、完整调试器或更多标准库。

首先完成 YanGameServer 中真正可运行的：

* `LuaxRuntime::loadModule`
* `dispatch`
* `resume`
* `cancel`
* `shutdown`
* capability grant
* metrics mapping
* signed Bundle production load
* owner queue completion
* generation rollback

然后固定一条不可伪造的纵向测试：

```text
真实 TCP 请求
→ game-net-core framing/session
→ YanGameServer Gateway
→ Actor / ExecutionCell
→ Luax dispatch
→ AwaitRequest
→ RPC/数据库/定时器完成
→ owner queue
→ Luax resume
→ EffectBatch
→ 游戏状态提交
→ 网络响应
```

这条链路需要同时覆盖：

* 正常完成
* deadline
* 外部取消
* 客户端断线
* 重复 completion
* 迟到 completion
* module epoch 变化
* candidate rollback
* isolate close
* OOM
* Bundle 签名错误
* Host API hash 不兼容

完成后，把 YanGameServer exact SHA 推送到可访问远端，再由 Luax 的 integration workflow 拉取、构建并运行，而不是只在文档中记录本地 SHA。

---

## 第二优先级：关闭 M10，而不是继续创造 M11 功能

M10 应当只有四个出口：

### 1. 稳定性证据

* 六个 fuzz target × 600 秒以上
* ASan/UBSan/TSan 全量测试
* 24 小时 Luax core soak
* 72 小时 YanGameServer integration soak
* 无持续 heap、continuation、generation reference 增长
* shutdown 后 live bytes 为零

### 2. 生产制品证据

不能只证明 `Luax::Runtime` 的 CMake 链接闭包不包含 Compiler，还要生成一个真实 production service artifact，并对归档内容和符号执行检查，证明物理上不包含：

* Compiler
* AST
* 源码加载路径
* 开发 CLI
* 临时编译工具
* Lua C ABI 遗留符号

### 3. 发布治理证据

* 保护 `main`
* required checks
* exact-SHA artifact
* annotated tag
* SBOM/checksum
* 外部 clean-directory consumer
* release 后重新下载并验证

### 4. 文档一致性证据

发布前必须让：

* README
* goal
* plan
* CHANGELOG
* RC notes
* platform support
* exported CMake targets
* package manifest

描述同一个产品状态。

---

## 第三优先级：把“兼容性”从口号变成正式合同

建议为 Luax 建立正式的语言 conformance 表：

| 类别           | 状态        |
| ------------ | --------- |
| Lua 5.1 原样支持 | Adopt     |
| 修改后支持        | Adapt     |
| 明确不支持        | Reject    |
| 暂不实现         | Defer     |
| Luax 扩展      | Extension |

并分别冻结：

* `Lua51CompatV1`
* `YanGameStrictV1`
* Bytecode compatibility version
* Bundle compatibility version
* Host API schema version
* Effect schema version
* State schema version
* cost model version

所有声明支持的 corpus 必须 100% 通过；未支持内容必须明确记录，而不是模糊地使用“基本兼容”。

---

## 第四优先级：从 benchmark 数字升级为生产 SLO

项目已经有第一版分层性能基线，包括 Compiler、VM、Host call、GC 和 YanGameServer Actor/network 数据；但文档明确说明这些只是单台 Windows runner 的观察值，不是跨机器 SLO。

下一阶段应该定义实际游戏负载下的指标：

* `dispatch` p50/p95/p99
* `resume` p50/p95/p99
* Host call p99
* 每 Isolate 基础内存
* 每 suspended continuation 内存
* GC pause 与 GC work
* 单 ExecutionCell 每秒脚本 turn 数
* candidate shadow 开销
* hot reload activate pause
* rollback 时间
* stale completion 丢弃率
* resource-limit reject 数量
* 每请求 Effect 数量
* replay 首次分歧定位时间

只有 profiler 证明 VM dispatch、table、GC 或 Host codec 是瓶颈后，才针对性优化。现在不应该为了“比 Lua/Luau 更快”而贸然引入 JIT。

---

# 四、Luax 最终应该达成什么目标

我建议把 Luax 的最终定位压缩成一句话：

> **Luax 应成为 YanGameServer 的受控脚本执行平面：让游戏逻辑可以快速迭代和热更新，但不能逃逸 Actor 所有权、资源预算、类型边界、版本边界与发布审计。**

它不应以“另一个通用 Lua 实现”为目标，也不应把网络、数据库、Actor scheduler 或游戏状态管理搬进自身。

三个项目的责任边界应该长期保持为：

```text
game-net-core
    负责网络 I/O、framing、session、backpressure

YanGameServer
    负责 Actor、ExecutionCell、状态、RPC、服务编排、热更决策

Luax
    负责确定性、有界、可挂起、可恢复的脚本执行
```

这与当前长期目标文档提出的独立语言内核、C++23 Host 边界、Actor 原生异步、硬资源预算、签名 Bundle、Effect/Replay 和无循环依赖方向是一致的。

## Luax 1.0 应满足的完成定义

1. **语义可信**
   游戏关键整数、ID、状态和序列化不存在静默精度损失。

2. **执行有界**
   每次执行都有 owner、指令预算、native work 预算、内存预算、deadline、取消路径和终止原因。

3. **异步安全**
   I/O 线程永远不进入 VM；重复、迟到、取消、超时和旧代 completion 始终只有一个终态赢家。

4. **生产加载安全**
   正式服务只接受签名、验证通过且兼容的 Bundle，不允许线上源码编译或回退到 raw bytecode。

5. **热更可回滚**
   active/candidate/retiring generation 有清晰生命周期，旧协程留在旧代，旧句柄不能进入新代。

6. **副作用可审计**
   外部读取通过 `AwaitRequest`，业务副作用通过 `Effect`，shadow 和 replay 不产生真实副作用。

7. **资源可观测**
   可以按 shard/module/generation/invocation 定位内存、GC、continuation、Host 和拒绝指标。

8. **交付可证明**
   remote-main exact SHA、required-equivalent aggregate、签名 tag、双人限时授权、exact-SHA fuzz/soak、
   SBOM、安装消费和发布后复验全部成为强制门禁，并如实声明这些补偿控制不能阻止 direct push。

9. **生态无循环依赖**
   Luax 不依赖 YanGameServer 和 game-net-core；YanGameServer 只通过 adapter 消费 Luax；game-net-core 永远不感知脚本 VM。

10. **性能满足真实业务，而不是 benchmark 竞赛**
    优化必须建立在 YanGameServer 的真实 Actor、RPC、热更和网络负载上。

仓库的长期目标文档本身已经给出了相当成熟的方向：独立构建发布、无 Lua C ABI、精确游戏数据、Actor 所有权、硬资源预算、签名 Bundle、Effect/Replay、清晰集成和长期维护流程。现在的问题不是目标不够清楚，而是需要把这些目标逐项变成连续、可访问、不可伪造的生产证据。

**最终结论：Luax 的架构方向已经基本正确，下一步不应继续“做更多”，而应完成“事实对齐、真实接入、长期验证和正式交付”。当 YanGameServer 主干不再是 adapter skeleton，并且 M10 的 exact-SHA、24/72 小时、production artifact 和发布治理全部闭环时，Luax 才真正从一个优秀的运行时项目，成长为可长期依赖的游戏服务器基础设施。**
