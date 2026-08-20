# Luax 具体执行计划

> 状态：M0–M9 已关闭 / M10 稳定化进行中
> 基线日期：2026-08-20
> 输入：[idea1.md](ideas/idea1.md)、[idea2.md](ideas/idea2.md)
> 初始范围：C++23、Windows x64 与 Linux x64、服务端脚本运行时  
> 估算口径：工程人周（不等于自然周），不包含完整 Luau 类型系统与 JIT

## 0. 当前执行状态

| 里程碑 | 状态 | 已形成的证据 | 尚未完成 |
|---|---|---|---|
| M0 产品边界、仓库与证据基线 | 已关闭 | 上游 exact SHA、移植账本、7 个 Accepted ADR、Windows/Linux 基线、fuzz smoke、YanGameServer 后继 Stage/ADR 治理门禁 | 长时 sanitizer/fuzz/soak 属于 M10，不计入 M0 |
| M1 C++ façade 与产品骨架 | 已关闭 | installed `Luax::Common/Ast/Bytecode/VM/Compiler/Host/Runtime` 真实静态目标图；BIND-101 后追加独立 header-only `Luax::Bind` 导出 target；`LuaxConfig` 不加载 `LuaCpp`；typed arguments、module-local environment、不可伪造的代际 handle；公开 API-only CLI；Windows/WSL-GCC 行为、差分、负向编译、安装与最终符号合同 | typed stdlib 与仓库级 C ABI 清零属于 M3；Compiler 与生产 Runtime 的最终物理分离属于 M5；Clang/TSan 属于持续 CI/M10 |
| M2 精确整数、领域 ID 与语言配置 | 已关闭 | `LUX-200`–`LUX-207` 已完成精确 integer 链路、checked VM/标准库语义、有界 `TaggedScalar` 注册表、19 个 YanGameServer 标量强 ID 往返、版本化语言配置门禁、跨层边界矩阵和 Luau integer 差异账本；`LUX-300` 补齐 typed Host scalar，`LUX-506/507` 关闭 Bundle profile/恶意输入，M8 Replay compatibility 已保存并校验 runtime/bytecode/profile/Host/bundle identity | 无；长时门禁归 M10 |
| M3 原生 C++ Host 调用与 C ABI 清零 | 已关闭 | `LUX-300`–`LUX-304` 完成 typed Host/stdlib/byte-I/O/execution/memory；`LUX-305/306` 删除产品 C API、内部 trampoline、栈式注册层与退役工具；`LUX-307` 建立无 allowlist 的仓库/public/install/符号/纯 C 负向总 Gate | 全路径 heap hard limit、safe environment 与 capability 属于 M4；六层 ledger 已由 LUX-401 完成 |
| M4 资源硬边界、沙箱与可观测性 | 已关闭 | `LUX-400`–`LUX-407` 已关闭内存账本、allocator-backed hard limit、指标、统一 safepoint、safe environment/capability buffer、Host/Bind logical boundary 计费，以及 OOM/finalizer/TSan cancellation race/五边界 fuzz 证据 | 后续 Bundle verifier 属于 M5，Continuation terminal race 属于 M6，endurance 属于 M10 |
| M5 编译器/VM 分离、verifier 与签名 Bundle | 已关闭 | `LUX-500`–`LUX-507` 已冻结 LUX3、分离 VM/Compiler、建立 bounded verifier/确定性工具/LUXB 签名流水线、compiler-free production Runtime，并以认证前 allocation 顺序、公开 work limit、重新签名 mutation corpus 与六 target fuzz 关闭恶意输入门禁 | 长时 release-candidate fuzz/endurance 属于 M10 |
| M6 通用异步与结构化 Continuation | 已关闭 | `LUX-600`–`LUX-604` 已交付 suspension/resume、原子 frame/root/epoch/control/ledger owner、中立 AwaitRequest/TransferValue、单赢家 terminal state 与跨 turn 预算继承；`LUX-605` 以 512 轮代际/重复 completion、8 线程 cancel storm/owner violation、64 轮 close-with-pending/新旧 generation 和 ASan/UBSan/TSan/installed consumer 关闭压力竞态证据 | 应用 owner queue/ExecutionCell 集成属于 M7；24/72 小时 endurance 属于 M10 |
| M7 YanGameServer Luax 适配器与 Host 单一真相源 | 已关闭 | `LUX-700`–`LUX-705` 完成授权、通用 port、installed-SDK private adapter、canonical registry、policy/capacity mapping 与首批纵向；`LUX-706`–`LUX-708` 已在 YanGameServer `1b8e56af4e10c5c3792be66a0717b58092db063c` 关闭 ExecutionCell/Actor owner queue、exact Luax `v0.1.0-rc.1` package pin、production composition 和 YanLua/LuaCpp/MinGW patch 删除 | 无；长时运行观察归 M10 |
| M8 代际热更、Effect 与 Replay | 已关闭 | YanGameServer `1b8e56af4e10c5c3792be66a0717b58092db063c` 完成 signed Bundle preload、独立 generation、prepare/shadow/activate/commit/rollback/collect、旧代 continuation 保留、Effect/Await-only 副作用、完整 Replay identity/state/effect hash 和故障矩阵 | 72 小时集成 RC 观察归 M10 |
| M9 game-net-core 到 Luax E2E | 已关闭 | 同一 YanGameServer 提交固定 TCP → validation → Gateway → Actor → ExecutionCell → Luax 唯一路径、背压/关联链、断线/重复/超时/迟到 completion，并通过真实 OpenSSL TCP 与多进程 profile 重复门禁；game-net-core 依赖图仍不含 Luax | 原生平台与 72 小时集成观察归 M10 |
| M10 工具、性能、发布与稳定化 | 进行中 | Luax `29c5771caf06ed1485874842f556ea9ad35c88c2` 完成 Host API generator、strict lint、四层 benchmark 和 soak runner；YanGameServer 已建立 exact-SHA service baseline；本地 Clang 19.1.1 ASan/UBSan/TSan 各 107/107，六 target ASan+UBSan fuzz 各 30 秒通过 | exact-SHA 六 target 各 600 秒、24h/72h soak、原生 Ubuntu GCC 14/Clang release、compiler-free production service artifact、授权发布与观察期 |
| BIND 原生 C++23 绑定工作流 | 已关闭 | 已完成 sol2 `c1f95a...` 设计扫描并冻结边界；`BIND-101`–`BIND-105` 已交付同步函数绑定主链；`BIND-200` 已交付共享 meter/descriptor；`BIND-300` 已交付 value-only 代际 class handles；`BIND-401/402/403` 已形成批准 async return → suspension → bounded detached completion → M6 owner resume/cancel 的单一主链；具体 ExecutionCell queue/backpressure 已由 M7 关闭 | 无 |

M1 产品骨架最初只承诺 `nil/bool/number/string` 的 borrowed `ValueView` 参数与 detached `OwnedValue` 结果、开发期源码编译、module-local 函数查找和基础 CLI。后续 M2/M3 已扩展精确 integer/tagged scalar、typed stdlib、byte-I/O、执行和内存合同，并由 `LUX-305` 删除可消费 C API 图；这仍不构成运行不可信脚本的生产安全声明。

M2 已在该骨架上增加 exact `integer` Host/Value 通道、source-literal/Proto/chunk 保真、checked VM runtime、integer-aware 标准库与调试格式化、不可由脚本构造的 `TaggedScalar` Host/VM/table/result 通道、稳定 profile wire ID、编译传播、当时的 `LUX2` 私有 chunk 和 VM fail-closed 门禁，以 `LUX-206` 把整数/全宽 ID/NaN/±0/table/序列化证据收敛为可重复矩阵，并以 `LUX-207` 固化 pinned Luau integer case 的 adopt/adapt/reject/defer 决策及直接回归；`LUX-300` 随后已把这些 scalar 纳入 typed Host 参数/结果合同，`LUX-500` 又将当前私有格式升级并冻结为 LUX3，`LUX-506/507` 已关闭 Bundle profile 与恶意 loader input gate。M8 现已把 replay runtime/bytecode/profile/Host/bundle identity、状态和 Effect hash 接入持久链路，因此 M2 退出门禁关闭。

## 1. 执行结论

Luax 采用以下产品路线：

1. 以 YanLua 的现代 C++23 编译器、VM、GC、Lua 5.1 语义测试和资源治理代码为可控内核。
2. 以 Luau 当前的整数值、编译器/VM 分离、safe environment、readonly table、memory category、interrupt、tagged userdata、buffer、分析工具和优化策略为参考，不把 Luau VM 作为运行时依赖，也不做两个 VM 的源码拼接。
3. 以 sol2 的 callable traits、value conversion、usertype DSL 和 protected-call 体验为研究参考，重新实现独立的 `Luax::Bind`；不引入 sol2 依赖，不复制其 Lua C API、栈、registry、first-match 或 userdata 指针模型。
4. 删除 Lua C ABI，建立只面向 C++23 的类型安全宿主 API；`Luax::Bind` 只能编译为现有 `HostFunction`，不能形成第二套执行边界。
5. Luax 本身不依赖 YanGameServer 或 game-net-core；适配代码留在 YanGameServer 的 `adapters/luax`，game-net-core 永远只负责网络、传输、会话与有界交付。
6. 以 `ExecutionCell`/Actor shard 为脚本状态唯一执行所有者，以 `dispatch / suspend / resume / cancel` 为唯一异步模型，以 `EffectBatch` 为副作用出口。
7. 先完成语义正确性、C ABI 清零和资源硬边界，再完成离线编译、热更、开发工具与性能优化；JIT 不进入首个稳定版本。

本计划中的“完全摒弃 C ABI”特指完全移除 Lua/Luau 风格的嵌入 ABI，并不禁止内部调用操作系统或 C/C++ 标准库：

- 不安装 `lua.h`、`lauxlib.h`、`lualib.h`、`lua_runtime.h`；
- 不公开或内部保留 `lua_State`、`lua_CFunction`、`lua_Reader`、`lua_Writer`、`lua_Hook`；
- 不提供栈索引、伪索引、`lua_push*`、`lua_to*`、`lua_pcall`、`lua_resume`、`lua_yield`；
- 不支持 `luaopen_*`、动态 C 模块或 Lua C 扩展二进制兼容；
- 构建产物不导出 `lua_*`、`luaL_*` 或 `luau_*` C 符号；
- 对外错误使用 `std::expected` 风格结果，对外所有权使用 RAII/代际句柄，不以 `void*` 传递脚本对象；
- 预 1.0 只发布静态库和源码级 C++ API 合同，不承诺跨编译器、跨 STL 的 C++ 二进制 ABI。

## 2. 已核对的代码基线

| 项目 | 固定基线 | 与 Luax 相关的当前事实 |
|---|---|---|
| [YanLua](https://github.com/YanqingXu/lua) | `4ff251ccf45370cd7ddd8b3fe4dfcfeac6cf1a63` | 完整 C++23 Lua 5.1.5 实现；公开面仍以 C ABI 为主；`Value` 仅保存 `double`，`LuaInteger` 构造会转为 `double`；allocator hard limit 尚未全路径闭环。 |
| [Luau](https://github.com/luau-lang/luau) | `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` | 编译器与 VM 独立目标；当前代码已有 `LUA_TINTEGER`/`int64_t`、buffer、readonly/sandbox、memory category、interrupt 和 tagged userdata；公开 VM 接口本身仍是 Lua 风格 C ABI。 |
| [YanGameServer](https://github.com/YanqingXu/YanGameServer) | 初始审计 `89e08cfc6984358780ab6659d6c05a33dfd00827`；当前 `1d30146ea426b8444fcfdcaf2d30ac82fc74b209` | `IScriptRuntime`、ExecutionCell、ModuleBundleRuntime、Effect、Replay 与 game-net 链路现已只使用 production Luax；YanLua/LuaCpp adapter、third-party pin 和 MinGW patch 已删除，exact-SHA service baseline 已固化。 |
| [game-net-core](https://github.com/YanqingXu/game-net-core) | `944f7222d7aa7a36e12ffda4ad038ec3ae7d30d7` | C++23 Reactor/TCP 基础；已有 `PacketFramer`、`GameCommand`、有界 `GameCommandQueue`、`LogicLoop`、会话与明确背压结果；预 1.0 静态库且不承诺 ABI 稳定。 |
| [sol2](https://github.com/ThePhD/sol2) | `c1f95a773c6f8f4fde8ca3efe872e7286afe4444` | 仅研究 C++ binding API、callable traits、stack codec、usertype、overload、protected call 与 reference 分类；不得成为生产依赖。直接移植代码必须登记 MIT 来源、文件、差异和验证证据。 |
| Luax 本仓库 | 初始审计 `f2a7b4db3cafe8d91e8408c7200f44165294e32c`；当前 `29c5771caf06ed1485874842f556ea9ad35c88c2` | M0–M7/BIND 产品实现已完成；M10 已增加 Host API 工具、strict lint、public-façade benchmark、soak runner 与 exact-SHA evidence schema。 |

历史上 YanGameServer 固定较早的 YanLua `87c15e...`；该风险已由 `LUX-707/708` 关闭。当前生产集成只消费不可变 Luax `v0.1.0-rc.1` 与完整 commit `05a3e6e53bb0cd066263329fd65f28fca2ee6f64`，不跟踪分支或 HEAD。

## 3. 目标与非目标

### 3.1 首个稳定版本必须达成

- Lua 5.1 脚本主体兼容，并提供明确的 `Lua51CompatV1` 与 `YanGameStrictV1` 语言配置。
- `integer = int64_t` 与 `number = IEEE-754 double` 为两个真实值类型。
- `PlayerId`、`ActorId`、`RequestId`、`SessionId` 等完整 `uint64_t` 领域 ID 使用不可算术的 tagged scalar，不能经过 `double`。
- 只有 C++23 宿主接口，无 Lua C ABI。
- 提供可选 `Luax::Bind`：普通函数/Lambda/成员函数签名展开、严格 `ValueCodec<T>`、确定性重载、类型化 `callAs`，以及 capability + generation 约束的句柄型 class binding。
- Actor shard owner-thread 约束、结构化挂起/恢复/取消、deadline 与跨线程协作式取消。
- 指令、native work、堆内存、GC、Host 边界、协程保留量、模块代际均有有界预算和指标。
- 生产环境仅加载已验证、版本化、签名的字节码 Bundle；源码编译器不链接进生产服务。
- 与 YanGameServer 的 Host API、ExecutionCell、Effect、Replay、ModuleBundle 完整集成。
- 与 game-net-core 的网络到脚本再到响应/Effect 的全链路集成，且网络线程绝不执行或恢复脚本。
- Windows x64/MSVC 与 Linux x64/GCC/Clang 的安装、消费、测试和发布证据。

### 3.2 首个稳定版本明确不做

- Lua C 扩展、`luaopen_*`、LuaRocks C 模块兼容。
- Roblox API 或 Roblox 数据模型兼容。
- 完整移植 Luau 渐进类型推导器。
- JIT、native CodeGen、AOT 本地机器码。
- UDP/KCP、TLS、HTTP、WebSocket 等网络能力下沉到 Luax。
- 数据库、Redis、RPC 客户端或业务实体进入 Luax VM 内核。
- 同一 Isolate 的并发执行或任意线程访问。
- 在沙箱内直接进行网络、文件、进程、数据库等带外副作用。
- 直接集成 sol2，或为兼容 sol2 恢复 `lua_State`、栈索引、registry、`luaopen_*`、Lua userdata 指针布局。
- 自动暴露任意裸指针、`std::shared_ptr<T>` 或宿主地址；允许脚本隐式延长 Actor/热更 generation 生命周期。
- first-match 重载、依赖注册顺序的歧义消解、可配置的宽松数值转换或默认 unsafe call。

## 4. 不可破坏的架构约束

```text
game-net-core
  PacketFramer / Transport / Session / bounded GameCommandQueue
             │
             ▼
YanGameServer adapters/game_net
  protocol validation / RuntimeEnvelope / Gateway admission
             │
             ▼
ActorScheduler ──► ExecutionCell（唯一脚本执行所有者）
                         │
                         ▼
YanGameServer adapters/luax
                         │
                         ▼
          Luax::Bind（可选）/ Host SDK
                         │
                         ▼
                Luax Runtime / VM
                         │
                 Completed│Suspended
                         ▼
               Reply / EffectBatch / AwaitRequest
```

依赖方向必须固定：

```text
Luax                         -> 不依赖 YanGameServer / game-net-core
game-net-core                -> 不依赖 Luax / YanGameServer
YanGameServer runtime ports  -> 不暴露 Luax 或 GameNet 内部头文件
YanGameServer adapters/luax  -> 依赖 Luax + YanGameServer script contracts
YanGameServer adapters/game_net -> 依赖 game-net-core + YanGameServer gateway contracts
```

执行与资源不变量：

1. 一个 Isolate 在任意时刻只有一个 owner thread；网络、数据库、RPC 完成线程只能投递 continuation，不能进入 VM。
2. Actor shard 稳态允许一个 active Isolate；热更瞬态允许一个 active 加一个 candidate/retiring Isolate，必须单独设置瞬态数量与字节预算。
3. 所有队列、mailbox、Continuation、Host 参数/结果、Bundle、Proto、栈、GC 工作队列和 Effect 都有数量与字节上限。
4. 任意跨 yield 对象都携带 Actor generation、module epoch、owner shard、deadline、cancellation 和逻辑字节计账。
5. shadow、canary、replay 只产生可比较的 Effect，不能执行真实副作用。
6. 生产逻辑线程不编译源码；不可信字节码在创建可执行 Proto 前必须通过有界 verifier。
7. `game-net-core::LogicLoop` 若保留，只能转交消息到 Actor ingress，不能成为第二个脚本调度器。
8. `Luax::Bind` 只依赖 public `Common/Host/Runtime` 契约并生成 `HostFunction`；它不能 include VM/GC 私有头，也不能建立绕过 Runtime 限制的转换或调用路径。
9. Bind 的异步返回只能在 M6 Continuation 完成后映射为 `HostStep::suspended + ContinuationHandle + AwaitRequest`，完成线程仍只能投递到 ExecutionCell。

## 5. Luax 代码与发布结构

Luax 已建立独立 Git 仓库。YanLua、Luau 与 sol2 都只作为锁定版本的研究/移植来源，不进入生产依赖图；本地参考目录必须保持在 `.gitignore` 中，所有实际采纳通过 `upstream/manifest.json`、porting ledger 和第三方声明追踪。

```text
luax/
  CMakeLists.txt
  cmake/
  include/luax/
    Error.hpp
    Value.hpp
    Runtime.hpp
    Isolate.hpp
    Module.hpp
    Host.hpp
    Execution.hpp
    Bundle.hpp
    Metrics.hpp
    bind/
      Function.hpp
      FunctionTraits.hpp
      ValueCodec.hpp
      ReturnCodec.hpp
      Overload.hpp
      Diagnostic.hpp
      Bind.hpp
  src/
    common/
    ast/
    compiler/
    bytecode/
    vm/
    runtime/
    host/
    gc/
    stdlib/
  tools/
    luaxc/
    luax-bytecode/
    luax-bundle/
    luax-api-gen/
    luax-lint/
  tests/
    unit/
    contract/
    conformance/
    integration/
    differential/
    fuzz/
    stress/
    soak/
    performance/
  docs/
    adr/
    architecture/
    language/
    embedding/
    operations/
  upstream/
    manifest.json
    porting-ledger.md
```

CMake 目标：

```text
Luax::Common
Luax::Ast
Luax::Bytecode
Luax::Compiler       # 仅工具链/开发环境
Luax::VM
Luax::Runtime
Luax::Host
Luax::Bundle
Luax::Bind           # 小型可选 INTERFACE/template 组件；不向 VM/GC 扩散

luaxc
luax-bytecode
luax-bundle
luax-api-gen
luax-lint
```

生产服务器只允许链接：

```text
Luax::VM + Luax::Runtime + Luax::Host + Luax::Bundle [+ Luax::Bind]
```

CI 必须检查生产消费目标的 link graph 中没有 `Luax::Compiler`、源代码 parser 或分析器。

## 6. C++23 宿主 API 目标形态

下面是要冻结的接口形态，不要求逐字采用名称，但不允许退回 `lua_State* + 整数栈索引 + 返回值数量` 模型：

```cpp
namespace luax {

template<class T>
using Result = std::expected<T, Error>;

class Runtime;
class Isolate;
class ModuleHandle;
class FunctionHandle;
class ContinuationHandle;

class ValueView;        // 仅当前调用期有效，不拥有 GC 对象
class OwnedValue;       // 与 VM 分离的宿主拥有复制值
class RetainedValueHandle; // VM 内显式强引用；携带代际并计费
class TransferValue;    // 可跨线程的有界、序列化值，不引用 GC

struct HostReturn {
    std::vector<OwnedValue> values;
};

struct HostSuspend {
    AwaitRequest request;
    std::size_t retainedBytes;
};

using HostStep = std::variant<HostReturn, HostSuspend>;
using HostFunction = std::move_only_function<
    Result<HostStep>(HostCallContext&, std::span<const ValueView>)>;

struct Completed {
    std::vector<OwnedValue> values;
    ExecutionMetrics metrics;
};

struct Suspended {
    ContinuationHandle continuation;
    AwaitRequest request;
    ExecutionMetrics metrics;
};

using ExecutionStep = std::variant<Completed, Suspended>;

Result<ExecutionStep> dispatch(Isolate&, const CallRequest&);
Result<ExecutionStep> resume(
    Isolate&, ContinuationHandle, std::span<const TransferValue>);
Result<void> cancel(Isolate&, ContinuationHandle, Error terminal);

} // namespace luax
```

API 细则：

- `ValueView` 不得保存到调用结束之后；需要跨 yield 的值必须显式转换为 `OwnedValue` 或 `TransferValue` 并计费。
- 所有 handle 都包含 runtime identity、slot generation 和 module epoch；过期、跨 Isolate、跨 owner 使用返回确定错误。
- `TransferValue` 只能包含 nil、bool、int64、double、string、buffer、结构化数组/对象和 tagged scalar；不能含 VM 指针。
- public API 的预期失败返回 `Result`；内部异常必须在 public boundary 转成稳定 `ErrorCode`，不能穿过 YanGameServer adapter。
- Host callback 可返回 Completed 或 Suspended；不再允许通过特殊返回整数、异常或隐式栈形状表达 yield。
- `CancellationHandle` 是弱生命周期、线程安全、仅能发出取消请求的句柄；其他 Runtime/Isolate API 均为 owner-thread only。

### 6.1 `Luax::Bind` 目标形态

绑定层只负责把类型化 C++ 调用翻译为上述 `HostFunction`/`Result` 合同：

```cpp
auto awardExp = luax::bind::function(
    [](PlayerId playerId, std::int64_t amount)
        -> luax::Result<std::int64_t> {
        return addPlayerExperience(playerId, amount);
    });

auto result = luax::bind::callAs<std::int64_t>(
    isolate, function, playerId, amount);
```

核心扩展点：

```cpp
enum class MatchRank : std::uint8_t {
    exact,
    lossless,
    explicit_conversion,
    no_match,
};

template <typename T>
struct ValueCodec {
    static MatchRank match(ValueView, const DecodeContext&) noexcept;
    static Result<T> decode(ValueView, DecodeContext&) noexcept;
    static Status encode(ReturnSink&, T&&, EncodeContext&) noexcept;
};
```

首批 codec：`bool`、有符号/无符号整数、`float/double`、`std::string`、调用期 `std::string_view`、`std::optional<T>`、`enum class`、强类型 `TaggedScalar`、`std::tuple<T...>`、`Result<T>`、`Status` 与 `void`。

强制规则：

1. integer 到窄整数检查范围；number 到 integer 不隐式截断；可能失真的 integer 到 double 不自动匹配。
2. 不同 `TypeTag` 不互换，强类型 ID 不隐式退化为原始整数。
3. `string_view` 不能逃逸回调；返回字符串必须编码成拥有所有权的值。
4. 重载按 arity 和逐参数 `MatchRank` 选择唯一最优候选；同分返回 `ambiguous_overload`，绝不依赖注册顺序。
5. 匹配成功路径不分配；完整诊断只在失败时构造，并受诊断字节预算限制。
6. 不提供默认 unsafe call，不把异常、特殊整数或隐式栈形状用作错误/yield 协议。

对象绑定采用不可伪造句柄：`TypeTag + slot + generation + owner shard + module epoch + capability`。真实 C++ 对象仍归 Actor、ExecutionCell、宿主注册表或服务层所有；不把 `T*`、`T` 或通用 `shared_ptr<T>` 放入 VM userdata。

## 7. 语言与值语义先行决策

### 7.1 数值模型

```text
number  = IEEE-754 double
integer = int64_t
```

`YanGameStrictV1` 先冻结以下规则：

- 整数字面量能被 `int64_t` 表示时生成 integer 常量；带小数点或指数的字面量生成 number。
- integer 的 `+ - * // % unary-` 使用 checked arithmetic；溢出产生 `integer_overflow`，不 wrap、不静默转 double。
- `/` 始终返回 number；位运算只接受 integer。
- integer 与 number 的混合算术只有在 integer 可无损转换时才允许；否则产生 `precision_loss`。
- integer/number 比较不得先无条件转 double；table key 的等价与 hash 规则必须写入语言规范并做差分测试。
- bytecode 常量、调试显示、序列化、反序列化、table key、标准库和 Host 转换全链路保留类型。

`Lua51CompatV1` 可保留 Lua 5.1 的 number 主导行为，但兼容配置也不得把 Host 传入的领域 ID 转为 double。

### 7.2 领域 ID

仅有 `int64_t` 仍不能覆盖完整 `uint64_t`。因此 `PlayerId`、`ActorId`、`RequestId`、`SessionId` 等采用：

```cpp
struct TaggedScalar {
    TypeTag type;       // 稳定、版本化类型标签
    std::uint64_t bits;
};
```

脚本只允许：同类型相等/不等、hash、受限格式化和传回匹配的 Host 参数；禁止算术、禁止不同 ID 类型比较、禁止隐式转 number/integer。类型标签由 Host API schema 生成，不能由脚本伪造。

`LUX-204` 已完成其中的公共值表示、有界不可变注册表、VM 操作边界、诊断格式和当前 YanGameServer 全部 19 个标量 `StrongId` 契约探针；`LUX-300` 已补齐 typed `HostFunction` 参数/结果的注册与位宽校验，replay/Bundle 传输仍按后继里程碑关闭。实现证据见 [tagged-scalar-domain-ids.md](docs/architecture/tagged-scalar-domain-ids.md) 与 [typed-host-function.md](docs/architecture/typed-host-function.md)。

### 7.3 语言配置

| 能力 | `Lua51CompatV1` | `YanGameStrictV1` |
|---|---|---|
| Lua 5.1 语义兼容 | 优先 | 有文档的受控差异 |
| 隐式全局 | 允许 | 禁止 |
| 标准库修改 | 允许 | readonly |
| 模块环境 | 兼容环境 | 每模块隔离 safe env |
| number/string 隐式转换 | 兼容 | 禁止 |
| int64 | 可用 | 强制精确语义 |
| 文件/进程/动态模块 | 宿主可配置 | 永久禁用 |
| 时钟/RNG | 兼容实现 | 仅宿主注入、可回放 |
| 副作用 | 宿主决定 | Effect/AwaitRequest only |

语言配置版本必须进入 bytecode 与 Bundle；没有显式版本的脚本不得在生产环境运行。

`LUX-205` 已冻结 `Lua51CompatV1=0x00010001` 与 `YanGameStrictV1=0x00020001`，将身份传播到完整 Proto 树和 `LUX2` chunk，并在 dump、load、verifier、公开 Runtime 与 VM 执行入口拒绝缺失、未知、混合或不匹配身份。Bundle 尚未实现，M5 必须在签名兼容元数据中复用同一 ID；safe env、readonly、Host capability、时钟/RNG 和 Effect 等后续子系统不得被本项提前视为完成。设计证据见 [versioned-language-profiles.md](docs/architecture/versioned-language-profiles.md)。

## 8. YanGameServer 与 game-net-core 契约映射

| 现有契约 | Luax 对接方式 | 必须改变的内容 |
|---|---|---|
| `IScriptRuntime` | `dispatch / resume / cancel` adapter | 移除 `beginProfile`、`resumeProfile`、`decidePlayerLevelAdvances` 等业务特例；迁移期可保留兼容 wrapper。 |
| `ScriptHostApiDescriptor` | 生成 `luax::HostRegistry` | descriptor、运行时绑定、capability、声明文件、文档、compatibility hash 使用同一注册表。 |
| `ScriptBridgeBudget` | `HostCallContext` 的边界预算 | 参数/结果、copy、allocation、native work 和延迟统一计账并回写。 |
| `ScriptStatePolicy` | `RuntimeConfig`/`IsolatePolicy` | 拆分稳态容量与热更瞬态容量，增加 heap/category/GC/continuation 上限。 |
| `ExecutionCell` | Isolate 唯一 owner | VM 指令、native work、GC work 和 retained bytes 映射到 cell work token。 |
| `ModuleBundleRuntime` | verifier/preloader/generation 实现 | 增加 bytecode、语言配置、VM ABI、Host hash 和签名验证；每 generation 独立 Isolate。 |
| `EffectRuntime` | `Completed.effects` | shadow/canary/replay 禁止真实提交；正式 owner turn 统一验证并提交。 |
| `CellReplayRuntime` | 确定性输入/输出适配 | 记录 runtime version、bytecode version、language profile、module/script epoch、RNG/clock 与 Effect hash。 |
| `GameNetPreparedRequest` | 转为 `RuntimeEnvelope` 后进入 Actor ingress | network/LogicLoop handler 只能有界投递，不调用 Luax。 |
| `GameCommandQueue::SubmitResult` | 网关背压映射 | `QueueFull`、`PayloadTooLarge`、`Stopped`、`StaleBinding` 各自映射为稳定错误、指标与连接策略。 |

推荐最终的通用 YanGameServer 接口：

```cpp
using ScriptStep = std::variant<ScriptCompleted, ScriptSuspended>;

class IScriptRuntime {
public:
    virtual Result<ScriptStep> dispatch(
        const ScriptInvocation&) = 0;
    virtual Result<ScriptStep> resume(
        ScriptContinuationId,
        const ScriptResumeValue&) = 0;
    virtual Result<Unit> cancel(
        ScriptContinuationId,
        Error terminal) = 0;
};
```

`ScriptContinuation` 至少保存：

```text
id / ActorRef / CellRef / owner shard
actor generation / module epoch / handler generation
Luax ContinuationHandle
request/correlation/causation identity
deadline / cancellation
retained bytes / frame bytes / rpc depth
capability grant hash / await kind
ModuleEpochReference
```

## 9. 分阶段执行路线

### BIND：跨里程碑的原生 C++23 绑定工作流（6–10 人周）

`Luax::Bind` 不重开已经关闭的 M3，也不作为 sol2 兼容层。它是建立在 M3 typed HostFunction 之上的可选工作流，按依赖分四阶段交付：

#### BIND-100：同步函数与严格 codec（已完成，P0）

- `BIND-101`（已完成）建立独立 `Luax::Bind` CMake INTERFACE target 和 `include/luax/bind/` public surface；源码、installed SDK 与符号 Gate 证明无 sol2/Lua C API/VM 私有依赖；sol2 exact pin 与未来逐文件采纳规则写入 upstream manifest/ledger。设计证据见 [bind-component-boundary.md](docs/architecture/bind-component-boundary.md)。
- `BIND-102`（已完成）实现普通函数、函数指针/引用、唯一 Lambda/函数对象、成员函数完整 cv/ref/noexcept 组合的 `FunctionTraits`；公开 return/argument/object/signature 元数据，泛型 Lambda 与重载 callable 自动推导在 configure-time 负向合同中失败，只有 exact return/argument/noexcept 显式 `Signature` 可用。设计证据见 [bind-function-traits.md](docs/architecture/bind-function-traits.md)。
- `BIND-103`（已完成）实现 `ValueCodec<T>`、`DecodeContext`、`EncodeContext`、事务化 `ReturnSink` 和首批标量/optional/scoped-enum/tuple/Result/Status/void codec；转换复用现有 `ValueKind`、TaggedScalar registry 与 RuntimeConfig 上限，窄整数、integer/number/float、全宽强 ID、字符串生命周期和失败回滚由直接/安装/负向合同冻结。设计证据见 [bind-value-codecs.md](docs/architecture/bind-value-codecs.md)。
- `BIND-104`（已完成）实现 `bind::function` 和 `bind::callAs<R...>`；生成现有 move-only `HostFunction`，每次调用从已绑定 `HostCallContext` 派生限制/TaggedScalar 策略，严格按签名解码并事务化编码；`callAs` 只返回 owning 类型并继续使用 protected `Isolate::call`。手写/Bind 正反向等价、泛型/重载选择、move-only callable、tuple/Result/Status/void、异常归一化、installed consumer 和成员指针/borrowed-result 负编译合同已冻结。设计证据见 [bind-typed-functions.md](docs/architecture/bind-typed-functions.md)。
- `BIND-105`（已完成）实现确定性 `bind::overload`：注册期形成不可变 arity/shape matcher，调用期先最小化 explicit conversion 数、再最小化 lossless conversion 数，只解码并调用唯一最佳候选；同分稳定返回新增 `ambiguous_overload`，候选顺序全排列不改变成功或歧义结果。显式泛型/重载自由函数签名、move-only 候选、full-width TaggedScalar、安装消费与空集合/泛型推导/成员指针负编译合同均已冻结。设计证据见 [bind-deterministic-overloads.md](docs/architecture/bind-deterministic-overloads.md)。

退出门禁：

- 手写 HostFunction 与 Bind 对相同输入产生相同结果、错误分类和 exact integer/TaggedScalar 行为；
- integer/number/TaggedScalar 的非法或有损转换全部 fail closed；
- 候选顺序全排列不改变成功选择或歧义结果；
- installed consumer 可只链接 public Luax targets 使用 Bind，生产依赖图不含 sol2。

#### `BIND-200`（已完成）：与 M4/LUX-406 的计费整合

- `BIND-201`（已完成）注册期生成不可变 `FunctionDescriptor`：名称、arity、参数/返回形状、capability、base native work 和顺序无关 compatibility identity。
- `BIND-202`（已完成）类型匹配保持编译期数组零分配；decode/encode 进入统一 native work 与 conversion bytes，诊断只在失败路径构造并受硬上限约束。
- `BIND-203`（已完成）Host 参数、结果、copy、conversion、retained value 与 descriptor storage 全部纳入 LUX-406 logical 账本和指标。
- `BIND-204`（已完成）descriptor/注册、参数转换、结果编码和诊断失败均不发布部分结果且可重试；overload 不建立运行期 cache。外部 Host callback/调用者 heap 不冒充 Runtime physical hard limit。

退出门禁：Bind 不建立第二套预算，`liveBytes <= hardLimit`，失败后 invocation ledger 归零，计费结果与手写 HostFunction 等价。

#### BIND-300（已完成）：M4/LUX-405/406 后的句柄型 class binding

- `BIND-301`（已完成）定义 value-only `ObjectHandle`/`ClassBuilder<Handle>`，包含 type、slot、generation、owner shard、module epoch 与 capability；VM 只保存内部 tagged userdata 身份，脚本不能构造或修改。
- `BIND-302`（已完成）支持只读字段、getter/setter property、成员方法和显式构造/工厂；每次调用经 Runtime router、approved codec 与 resolver 验证 type、generation、owner、epoch、capability 并进入现有预算。
- `BIND-303`（已完成）仅为显式批准的 `ActorObjectHandle<T>`、`SharedServiceHandle<T>`、`ImmutableResourceHandle<T>` 提供 typed codec；通用 `ObjectHandle`、裸指针和 `shared_ptr` 无 codec，immutable handle 编译期拒绝 mutating member。
- `BIND-304`（已完成）bound script object identity 使用显式 `RetainedValueHandle`，申请、33-byte logical 计费、四层代际校验、owner-thread resolve/release 和卸载回收均可观察；Runtime 只为 value-only identity 建立专用 opaque-userdata GC root，不引入任意 registry reference 或 Host 对象所有权。设计与证据见 [句柄型 class](docs/architecture/bind-handle-classes.md)。

退出门禁：stale/wrong-owner/wrong-capability/wrong-type 均确定拒绝；热更与关闭后宿主对象不被脚本引用延寿，错误线程不析构对象。

#### BIND-400：M6 后的结构化异步返回

- `BIND-401`（已完成）在 M6 关闭后加入未定义 primary `AsyncReturnCodec<T>` 批准点和 move-only/data-only `AsyncReturn<Completion>`；codec 必须给出 owning completion shape 与 `noexcept Result<HostSuspend>`，未批准 Task、裸 HostSuspend 和 borrowed completion 在 configure-time 负合同中失败。
- `BIND-402`（已完成）让 `bind::function/overload` 共用单一 invoke lowering：同步结果仍事务编码为 completed，async 只能产生 `HostSuspend{AwaitRequest, retainedBytes}`，Runtime 校验后才生成 generation-bound ContinuationHandle；per-signature result mode 进入 compatibility identity。动态合同覆盖自定义 Task、Result/tuple shape、mixed overload、非法 request、resume/cancel 与 M6 指标归零，设计见 [Bind 结构化异步返回](docs/architecture/bind-structured-async-returns.md)。
- `BIND-403`（已完成）提供从 RuntimeConfig 复制限制的 handle-free `AsyncCompletionEncoder<AsyncReturnType>` 和不可直接构造的 move-only `AsyncCompletionPacket`；成功只含经 strict ValueCodec 与 TransferValue 双重校验的值，失败只含有界且无 shared ownership 的 terminal fields。真实 foreign producer/容量 2 application queue 合同证明 worker 不持有 Isolate/ContinuationHandle；owner 出队后仍调用同一 resume/cancel，duplicate/late/stale 使用 M6 单赢家与 exactly-once release。设计见 [Bind detached 异步完成包](docs/architecture/bind-detached-async-completions.md)。

退出门禁：同步 Bind API 无法伪造挂起；异步 Bind 与手写 Continuation 在 owner、deadline、cancel、retained bytes、Effect/Replay 上语义等价。

### M0：产品边界、仓库与证据基线（2–3 人周）

任务：

- `LUX-000` 以 YanLua 历史建立 Luax 主仓库，确定 `main`、版本号、命名空间、CMake package 与静态库策略。
- `LUX-001` 固定四个上游 commit，创建 `upstream/manifest.json` 和逐文件 `porting-ledger.md`；保留 MIT notice 与移植来源。
- `LUX-002` 编写 ADR：无 C ABI、依赖方向、数值语义、owner-thread、错误模型、异步模型、生产 bytecode-only。
- `LUX-003` 运行并归档 YanLua 当前单元、Lua 5.1 official、differential、fuzz smoke、benchmark 和安装消费基线。
- `LUX-004` 建立 Luau 特性采纳矩阵：adopt、adapt、defer、reject；每项记录来源 commit、目标模块和验证方式。
- `LUX-005` 在 YanGameServer 新建授权 Luax 集成的 intent/ADR；现有 active Stage 未授权的热更接线不得直接越级实现。

退出门禁：

- 主仓库可从干净 checkout 在 Windows/Linux 构建和测试；
- 所有上游代码来源可追溯；
- 基线报告含正确性、耗时、峰值内存和产物导出符号；
- 七个架构决策获得冻结版本，后续 PR 能引用具体 ADR。

### M1：C++ façade 与 Luax 产品骨架（4–6 人周）

任务：

- `LUX-100` 拆分 `Luax::Common/Ast/Bytecode/Compiler/VM/Runtime/Host` 目标和 installed headers。
- `LUX-101` 引入 `Runtime`、`Isolate`、`ModuleHandle`、`ValueView`、`OwnedValue`、`Error`、`RuntimeConfig`。
- `LUX-102` 把源码编译、模块加载、函数查找、调用和关闭封装为无栈索引的 C++ API。
- `LUX-103` 引入 runtime identity + slot generation 的 handle table，禁止 public raw GC pointer。
- `LUX-104` 将 CLI、embedding example 与一条完整测试链迁移到 C++ API；旧 C API 暂时只作为内部对照构建。
- `LUX-105` 建立 API contract、compile-fail、安装消费和 owner-thread 违规测试。

退出门禁：

- C++ 示例能完成 `compile -> load -> call -> result -> shutdown`，不 include 任何 C API 头；
- 所有 public handle 的有效期、线程和失效语义有直接测试；
- 新 API 与旧 C API 对同一 corpus 结果一致。

### M2：精确整数、领域 ID 与语言配置（6–8 人周，P0）

任务：

- `LUX-200` （已完成）在 `Value`、`ValueType`、hash/equality 中加入真实 `int64_t` alternative，并建立 C++ Host/CLI 精确 round-trip。设计证据见 [exact-integer-values.md](docs/architecture/exact-integer-values.md)。
- `LUX-201` （已完成）修改 lexer/parser/AST/constant table/Proto/bytecode dump-load，按语言配置保留 integer 常量类型。设计证据见 [integer-literal-pipeline.md](docs/architecture/integer-literal-pipeline.md)。
- `LUX-202` （已完成）实现 VM integer checked 算术、精确混合比较、integer/mixed for-loop、table key、`//`/`__idiv` 与结构化 numeric ErrorCode。设计证据见 [integer-runtime-semantics.md](docs/architecture/integer-runtime-semantics.md)。
- `LUX-203` （已完成）修改 base/math/string/table/debug 库与诊断格式化，增加严格 `integer`/`bit32` 库，并以统一参数层禁止不明确的整数到 double 转换。设计证据见 [integer-standard-library-semantics.md](docs/architecture/integer-standard-library-semantics.md)。
- `LUX-204` （已完成）实现 `TaggedScalar`、有界不可变类型注册表、受限 VM/stdlib/debug 语义，并以无依赖契约探针覆盖当前 YanGameServer 全部 19 个标量强 ID。设计证据见 [tagged-scalar-domain-ids.md](docs/architecture/tagged-scalar-domain-ids.md)。
- `LUX-205` （已完成）实现 `Lua51CompatV1`、`YanGameStrictV1` 的稳定 wire ID、现有 V1 数值语义开关、Proto/chunk 传播和 fail-closed 执行门禁。设计证据见 [versioned-language-profiles.md](docs/architecture/versioned-language-profiles.md)。
- `LUX-206` （已完成）建立边界矩阵：`2^53±1`、`INT64_MIN/MAX`、全宽 `uint64_t` ID 边界类、溢出、混合运算、NaN、±0、table key、现有序列化 round-trip；同时修复 Proto 常量去重导致 ±0 符号依赖源码顺序的问题。设计证据见 [m2-boundary-matrix.md](docs/architecture/m2-boundary-matrix.md)。
- `LUX-207` （已完成）对照 pinned Luau `tests/conformance/integers.luau`、native spill corpus、compiler 与 integer library 实现，移植适用的构造/解析、算术/比较、位模式 case，直接锁定不采纳的字面量与 checked/signed 语义，并将 buffer/JIT case 延期到对应里程碑。设计证据见 [luau-integer-case-matrix.md](docs/architecture/luau-integer-case-matrix.md)。

退出门禁：

- 任意 YanGameServer 领域 ID 经 Host → script → table key → reply/replay round-trip 后 bit-exact；
- sanitizer 与 differential matrix 无 UB、无静默精度损失；
- 语言配置版本改变会被 bytecode/Bundle compatibility gate 拒绝，而不是静默运行。

### M3：原生 C++ Host 调用与 C ABI 清零（6–9 人周）

任务：

- `LUX-300` （已完成产品路径）用 `HostFunction(HostCallContext&, span<ValueView>) -> Result<HostStep>` 替换 Luax 产品的栈式 callback dispatch，提供 module-local 注册、结构化错误、边界预算、tag 校验与非重入门禁；当时保留的旧 alternative 已由 `LUX-305/306` 删除。设计证据见 [typed-host-function.md](docs/architecture/typed-host-function.md)。
- `LUX-301` （已完成产品路径）将标准库改为 typed call frame/argument reader/result builder，不再以栈顶整数表达返回值。当前 strict module 自动获得独立的完整 `integer`/`bit32`/`math`/`string`/`table` 表和 17 个 base 全局，共 124 个 callback 均走 `void(NativeCallFrame&)`。base 的 17 项产品面和 10 项 omission owner、math 的 29 函数/2 常量/exact mixed numeric/RNG、string 的 13 函数/`gfind`/pattern/resource 规则、table 的 11 函数/exact index/rooted sort 与 callback snapshot 均已完成；`string.dump` 由 `LUX-302`/M5 Bundle 边界明确拒绝。coroutine/package/debug/io/os 分别归 continuation、动态模块、observer 或 capability owner，不按普通同步 value 库机械搬运；原 `src/lib` 栈式实现已由 `LUX-306` 删除，不能作为这些能力已迁移的证据。设计证据见 [typed-standard-library-frames.md](docs/architecture/typed-standard-library-frames.md)、[typed base 迁移矩阵](docs/architecture/typed-base-library-migration.md)、[typed math 迁移](docs/architecture/typed-math-library-migration.md)、[typed string 迁移](docs/architecture/typed-string-library-migration.md)、[typed table 迁移](docs/architecture/typed-table-library-migration.md) 与 [M3 核心边界复审](docs/architecture/m3-core-boundary-review.md)。
- `LUX-302` （已完成产品路径）用 move-only `SourceProvider`、borrowed `SourceChunk`、`std::span<const std::byte>` 与 `BinarySink` 替换产品 `lua_Reader/lua_Writer`。源码分片与字节码分片在 callback 返回前复制进 runtime allocator，piece/byte 上限、owner thread、异常映射和不可重入合同均 fail closed；Host 可加载经过 profile 检查和 verifier 的私有 LUX2，或在完整序列化成功后一次性发布到 sink。配置期负向编译拒绝 raw-pointer callback，运行合同覆盖分片 buffer 复用、精确 integer、错误/异常/重入、资源限制、跨 profile、畸形输入和 stale handle，安装 consumer 真实往返；当时的 `lua_load/lua_dump` 差分 oracle 已由 `LUX-305` 删除。该能力不是签名 Bundle，也不向 strict 脚本发布 `load*` 或 `string.dump`；生产 Bundle 仍由 M5 完成。设计证据见 [typed-byte-io.md](docs/architecture/typed-byte-io.md)。
- `LUX-303` （已完成产品路径）用每次 `call` 的 `ExecutionOptions/ExecutionLimits`、move-only `ExecutionObserver`、typed instruction `Safepoint`、`ExecutionSnapshot` 与弱生命周期线程安全 `CancellationHandle` 替换产品 raw hook 与 panic callback。instruction/native-work/deadline/cancellation 映射到稳定 `StopReason`，有限预算附带 snapshot；observer 只能在 owner thread 的有界间隔观察、不可重入，可继续、取消或返回结构化错误。兼容图已由 `LUX-305` 删除，feature switch、raw callback 和中立 pointer-slot reserve 已由 `LUX-306` 删除。设计证据见 [typed-execution-control.md](docs/architecture/typed-execution-control.md)。
- `LUX-304` （已完成产品路径）用 owned C++ `MemoryResource` 与每 Isolate `MemoryLimits/MemorySnapshot` 替换产品 `lua_Alloc` 配置合同。产品 EngineContext、根 State、VM/GC/compiler/typed stdlib allocator-aware 存储统一进入独立 ledger；hard limit 在上游分配前拒绝，事务性 growth 同时计入旧块与 replacement，错误映射为稳定 memory stop reason 和有限预算 snapshot。运行合同覆盖 owned resource 生命周期、live/peak 精确性、zero/finite limit、失败回滚/重试、wrong-thread/reentry、上游异常与 close 归零；legacy callback differential 已由 `LUX-305` 删除。该单层基线已由 M4 `LUX-401` 的六层账本取代；默认 allocator 与 Host/Continuation/Effect 带外路径仍由 `LUX-402/406` 关闭。设计证据见 [typed-memory-resource.md](docs/architecture/typed-memory-resource.md)。
- `LUX-305` （已完成）删除 `src/api/lapi.cpp`、`src/api/lauxlib.cpp`、四个 C 头、C consumer、C differential probe、shared C export target 和 native C module loader；CMake/安装/release consumer 只保留 C++23 `Luax::*` 静态图，语言语义改由 public Runtime corpus 验证，四个仍相关的 fuzz boundary 已迁移到纯 C++ 路径。设计证据见 [c-api-removal.md](docs/architecture/c-api-removal.md)。
- `LUX-306` （已完成）以 `Script/Host/Native` 精确表示替换 `Function` 的 C callback alternative，删除 raw API hook/panic/allocator callback 与布局 reserve，并按依赖闭包删除 `src/lib`、旧宿主/REPL/bytecode 工具、失效 VS 工程及 `luaopen_*` 遗留测试；内部脚本 `Function*` debug hook 保留为 VM 私有语义。设计证据见 [internal trampoline removal](docs/architecture/internal-trampoline-removal.md)。
- `LUX-307` （已完成）加入仓库/public header/CMake/runtime consumer 静态扫描，删除 symbol debt allowlist 与最后的 C API benchmark/soak/TestC/helper/tool 图；build tree 与 installed SDK 的七组件、CLI、embedding 通过 `dumpbin`/优先 `llvm-nm` 的零符号检查，同一安装前缀的 C++23 consumer 必须成功而纯 C consumer 必须在真实 public header 编译处失败。设计证据见 [zero-c-abi-gate.md](docs/architecture/zero-c-abi-gate.md)。

退出门禁（零 C ABI Gate）：

```text
public/install headers: 0 个 lua_State/lua_CFunction/LUA_API
product sources:        0 个 extern "C" Lua embedding entry
exported symbols:       0 个 lua_*/luaL_*/luau_*
product CMake:          LANGUAGES CXX，0 个产品 .c source
runtime tests/examples: 100% 使用 Luax C++ API
pure C consumer:        find_package 成功，编译 <luax/luax.hpp> 必须失败
```

Lua 5.1 C API 兼容测试从发布门禁移除，但 Lua 语言语义测试必须继续保留。

### M4：资源硬边界、沙箱与可观测性（8–12 人周，P0）

任务：

- `LUX-400`（已完成）盘点所有已知 `std::string/vector/map/function`、项目别名和显式临时分配构造；建立 Runtime/Compiler/Debugger allocation domain 与 Host 外部边界。逐文件精确清单是债务而非 allowlist，见 [allocation domain inventory](docs/architecture/allocation-domain-inventory.md)。
- `LUX-401`（已完成）实现 process/service/shard/generation/module/invocation 分层 ledger、跨 Runtime process/service group、soft/hard limit 和 emergency reserve，见 [hierarchical memory ledgers](docs/architecture/hierarchical-memory-ledgers.md)。
- `LUX-402`（已完成）关闭 YanLua 文档中列出的 allocator 绕行路径；建立 scope-aware `Str/Vec/HashMap/HashSet/makePtr`、精确 allocation header、allocator-owned 多态对象，将 Compiler 默认债务归零，并关闭 active Debug 显式 format/to-string 绕行。随后删除 `Upvalue/Userdata` 裸所有权工厂，用 fail-on-N 枚举 rooted userdata 的对象/payload/root 发布，以及 finalizer 入队/drain copy 的失败点，证明 GC 计数、队列和账本保持、可重试及关闭归零；旧 debugger workspace、feature switch 和未接入测试材料也被正式退役，使 Debugger 默认债务归零。产品 `LuaReallocVector` 改为 allocator 快照所有权并删除 C heap 回退；GC 对象块、长字符串、userdata payload 与 Runtime-owned HostFunction holder 统一使用 allocator 快照，HostFunction 对象/root 与环境 table node 任意失败均不发布 binding、即时归还私有对象且可用同名重试；allocator 改绑后的原资源归还也有动态合同。`findFunction` miss 改为 StringPool 只读查询；默认 `makeUnique` 工厂与 LuaState 手写对象分配/借用 allocator 销毁分支删除；根/子线程的对象、双栈、global table/root 任意失败已证明回滚与重试。Proto/StringPool hash storage、typed Host bridge 参数暂存及 cancellation state/request control block 均进入相应账本。最终删除未使用的 `Func` 默认函数别名，并把 Runtime 38 个剩余语法命中 fail-closed 分类为 6 个 allocator adapter 定义、10 个数量有界且失败可重试的 Host/control-plane 元数据、1 个显式配对的实现元数据与 21 个转交 `LUX-406` 的 Host boundary 值；受支持 Runtime hard-limit 路径无未分类默认 heap 旁路，见 [域感知默认所有权](docs/architecture/domain-owned-allocators.md) 和 [退役 debugger 工作区](docs/architecture/retired-debugger-workspace.md)。
- `LUX-403`（已完成）借鉴 Luau memory category，增加固定 Runtime/Compiler/Debugger/Host category 的 byte/peak/allocation/failure 指标，以及单调饱和的 mark/sweep/finalizer/cycle/object GC work；`Isolate::metricsSnapshot()` 提供 owner-thread、不可重入、allocation-free 的绝对 snapshot，ExecutionCell 通过 turn 前后差值映射，见 [resource category 与 GC work 指标](docs/architecture/resource-category-and-gc-metrics.md)。Host category 的真实 conversion/retained/Effect 计费仍明确属于 `LUX-406`/`BIND-200`。
- `LUX-404`（已完成）以单一 execution policy authority 汇总 instruction、native work、deadline、cancellation、debug interrupt 与自动 GC assist；保持 cancellation → deadline → budget 优先级和 instruction observer interval 兼容，native/GC 发布真实工作量。GC 使用每次 call 共享的 absolute work baseline，覆盖对象注册/写屏障并避免 coroutine 重复计量；弱生命周期 `DebugInterruptHandle` 只提供跨线程合并信号，由 owner observer 决定继续/取消，且不构成交互式 debugger API。设计证据见 [统一 execution safepoint](docs/architecture/unified-execution-safepoints.md)。
- `LUX-405`（已完成）冻结 strict module 的 readonly base/library bindings 与 per-module safe env；源码拒绝普通/嵌套隐式 global，verifier 只接受 root closure 紧邻的显式函数 export，VM 以独立 export 发布路径阻止 `_G` 绕过。Host binding key 受保护；内部 userdata 携带稳定 type tag、capability、destructor/mark callback，public buffer 采用有界 copy-owned `OwnedValue`，脚本获得固定 little-endian、0-based、bounds-checked typed buffer library。设计证据见 [safe module environment 与 capability-owned buffer](docs/architecture/safe-module-environments-and-buffers.md)。
- `LUX-406`（已完成）对 Host 参数、结果、copy、conversion、retained value、Effect 与诊断建立稳定 logical byte 计费；手写 Host 与 Bind 共用 immutable descriptor、ExecutionPolicy native work、per-invocation snapshot 和累计指标，见 [Host boundary 计费与 Bind descriptor](docs/architecture/host-boundary-metering-and-bind-descriptors.md)。
- `LUX-407`（已完成）以 Windows/Linux 三组 fail-on-N 合同覆盖 public hard limit、domain-owned Host/control storage、GC/State publication 与关闭归零；把 `finalizerBudgetPerDrain` 发布到 public execution limits，并在 Isolate close 真实排空获准回调。新增 8 线程 cancellation storm、所有 mutable API wrong-thread、取消后复用及 cancellation-vs-close 竞态合同，纳入 ASan/UBSan/TSan；新增有界 `gc_lifecycle` fuzzer，使 loader/bytecode/parser/stdlib/GC 五 target 同时进入 30 秒 CI smoke、600–1200 秒 nightly 与 exact-SHA release verifier。退出证据见 [M4 failure、race 与 fuzz](docs/architecture/m4-failure-race-fuzz-evidence.md)。

退出门禁：

- 支持的运行时执行路径可正式声明 allocator-backed hard heap limit；
- 任意预算耗尽返回稳定 stop reason，Isolate 可按合同继续使用或进入明确 faulted 状态；
- `liveBytes <= hardLimit`，关闭后 ledger 归零；
- 网络/数据库线程只有 cancellation/queue API 可跨线程调用。

### M5：编译器/VM 分离、字节码 verifier 与签名 Bundle（8–12 人周）

任务：

- `LUX-500`（已完成）冻结 Luax bytecode format/version/endian/word-size 合同，升级 integer 与 buffer 常量编码；当前只写入/接受固定 little-endian LUX3，32-bit word/instruction 与 64-bit integer/number 不依赖宿主宽度，tag `9` exact integer 和 tag `11` 内建 buffer 均受 verifier/aggregate limits 约束，旧 LUX2 不静默迁移。设计与证据见 [冻结的 LUX3 bytecode 格式](docs/architecture/frozen-bytecode-format.md)。
- `LUX-501`（已完成）使 `Luax::VM` 完全不依赖 lexer/parser/AST/compiler：共享 opcode ABI 从 `src/compiler` 迁到独立 `src/bytecode` owner；源码集合、include 扫描、CMake 方向、只链接 `Luax::VM` 的手工 Proto 执行体及 linker map 同时证明 Compiler/Ast/Runtime archive 未反向进入 VM。`LUX-506` 随后已把 production Runtime 闭包去编译器。设计与证据见 [VM 与 Compiler 物理分离](docs/architecture/vm-compiler-separation.md)。
- `LUX-502`（已完成）实现有界 verifier：全部 opcode 与 pseudo word、register/RK/range、constant type/index、upvalue、jump target、Proto profile/depth/count、stack/vararg、固定及开放返回值、debug section 均在执行前 fail closed；reader 与 Runtime 显式传播 stack/总工作量限制，所有结构扫描及辅助回扫共享 overflow-safe `maxVerificationWork`。设计与证据见 [有界 bytecode verifier](docs/architecture/bounded-bytecode-verifier.md)。
- `LUX-503`（已完成）实现 `luaxc`、VM-only `luax-bytecode` 和确定性编译：固定默认 chunk identity 消除路径/CWD 漂移，profile 与显式 chunk name 纳入配置；共享 SHA-256、create-new 输出、canonical summary/verify/digest/disassembly、安装消费及重复进程合同证明相同输入/配置产生相同 bytes/digest。设计与证据见 [确定性 LUX3 工具](docs/architecture/deterministic-bytecode-tools.md)。
- `LUX-504`（已完成）定义 LUXB v1 Bundle manifest：独立可安装的 `Luax::Bundle` 以固定 488-byte little-endian canonical prefix 承载 bundle/bytecode/compiler/runtime/language/Host API/capability/state/effect 九组 version + SHA-256 hash、nonzero epoch、source/bytecode digest、16-byte key id、Ed25519 algorithm 与 64-byte signature；前 424 bytes 是唯一签名消息。无分配 codec、secure-default signed validation、逐字段 compatibility equality、installed Bundle-only consumer 与正反矩阵已冻结，密码学实现仍明确属于 `LUX-505`。设计与证据见 [LUXB v1 compatibility manifest](docs/architecture/bundle-compatibility-manifest.md)。
- `LUX-505`（已完成）实现 `luax-bundle build/inspect/sign/verify`：build 绑定 exact source/LUX3 digest、九组 identity、epoch 与 public-key id，VM-only reader/verifier 拒绝外内 profile 漂移；sign 只在离线 create-new 路径读取 raw 32-byte seed、要求 key id 匹配、对前 424 bytes 生成 deterministic Ed25519 并立即 wipe；inspect 明示 `signed-unverified`，verify 仅以公钥依次检查 manifest、payload digest、key id、signature 与 bounded LUX3。`Luax::Bundle` 公开 allocation-free SHA/key-id/signed-Bundle gate 而不公开私钥 API。Monocypher 4.0.3 固定 commit、逐文件 hash、BSD-2/CC0 notice、SBOM dependency、RFC 8032/test tamper/path/CWD/install/symbol/zero-C-ABI/Windows/Linux Gate 齐备。设计与证据见 [LUXB build、签名与验证](docs/architecture/signed-bundle-tools.md)。
- `LUX-506`（已完成）拆分 compiler-free `Luax::Runtime` 与显式 `Luax::DevelopmentRuntime`；生产目标只接受 verified signed Bundle，按 signature → 九组 compatibility → epoch/profile → bounded LUX3 顺序验证后事务发布，source/raw LUX3 在读取 provider 前拒绝。独立源码树与 installed consumer 只链接 Runtime/VM/Host/Bundle 并执行 exact integer，linker map 证明无 Compiler/Ast/DevelopmentRuntime。设计与证据见 [Production signed-Bundle Runtime](docs/architecture/production-bundle-runtime.md)。
- `LUX-507`（已完成）强化 production Bundle/LUX3 loader：公开 `maxBytecodeVerificationWork`（默认 4,100,000、最大 67,108,864），固定 collect → signature → compatibility/epoch → module ledger → bounded reader/verifier → publication 顺序；逐 byte 完整 Bundle mutation 与重新签名 payload mutation 同时证明认证层、verifier、失败重试和唯一 module slot 不被污染。新增只链接 Runtime/VM/Host/Bundle 的四模式 `fuzz_bundle_loader` 与六 seed corpus，使六 target exact set 进入 CI/nightly/release evidence。设计与证据见 [Production Bundle/LUX3 loader hardening](docs/architecture/bundle-loader-hardening.md)。

退出门禁：

- 一个只链接 VM/Runtime/Host/Bundle 的独立 consumer 可加载并执行签名 Bundle；
- 生产服务 link graph 没有 Compiler；
- 损坏或恶意 bytecode 全部在执行前拒绝，无越界、无不受限递归/分配；
- Bundle 可复现，签名与所有 compatibility 字段都有正反测试。

### M6：通用异步与结构化 Continuation（6–9 人周）

任务：

- `LUX-600`（已完成）实现 `HostReturn/HostSuspend`、`ExecutionStep`、`ContinuationHandle` 和 owner-thread resume/cancel：Host suspend 保留真实 VM Host/Lua frame、saved PC 与调用深度，resume 以完成值替换挂起调用结果并支持再次挂起；每个 turn 消费旧代 handle，pending 期间拒绝并行 dispatch/module unload，close/cancel/sync-call fallback 安全撤销帧。retained bytes 在发布挂起前进入 Host hard limit，动态/静态合同覆盖 direct/script/re-suspend/error/stale/wrong-thread/cross-isolate/close/budget，设计与边界见 [结构化 suspension 与 continuation 主链](docs/architecture/structured-continuation-suspension.md)。
- `LUX-601`（已完成）让 execution-coroutine frame、跨 yield value root、module epoch reference、原 module/invocation ledger、deadline 和 cancellation 成为一个原子生命周期：`ContinuationState` 内联拥有 `ContinuationFrameRoot` 与 control/ledger shared identity，handle 增加 module slot/generation；resume 校验精确 epoch、保留原归因与 steady-clock deadline/foreign cancellation，完成、错误、取消、超时和 close 统一 reset；被引用 epoch 拒绝 unload 而无关 module 可卸载。动态/静态合同见 [结构化 suspension 与 continuation 主链](docs/architecture/structured-continuation-suspension.md)。
- `LUX-602`（已完成）实现 `RpcAwait/RepositoryAwait/TimerAwait/ActorMessageAwait` 的中立 `AwaitRequest` 表达与不可含 Runtime/VM identity 的 `TransferValue` tree；Host request 在发布前执行名称/Timer/payload/tag/总字节校验并进入 retained hard limit，foreign completion 只生产 detached 值并投递应用 owner queue，owner `resume` 才执行深度/节点/集合/字节/tag/Host result meter 校验及递归 VM 物化。array/object 规范化、wrong-thread、安装消费和失败保持 pending 的动静态合同见 [中立 AwaitRequest 与跨线程 TransferValue](docs/architecture/async-await-transfer-boundary.md)，未引入 YanGameServer 类型。
- `LUX-603`（已完成）实现 owner-turn terminal race 状态机：complete/cancel/timeout/shutdown/old-generation retirement 只允许一个胜者；foreign signal 在 completion 校验/物化前后采样，duplicate/late handle 只记 loser；显式 terminal `Error` 支持 generation retirement，直接 unload 仍拒绝被引用 epoch。allocation-free continuation metrics 与唯一 reset 发布点证明 frame/root/ledger/epoch owner 恰好释放一次，动静态合同覆盖 completion/cancel/timeout/foreign cancellation/shutdown/re-suspend/late reply，设计见 [Continuation 单赢家终态仲裁](docs/architecture/continuation-terminal-arbitration.md)。
- `LUX-604`（已完成）统一 instruction/native/heap/retained/Host budget 在 suspend 前后的继承规则：`ExecutionContinuationBudget` 保存原始上限、精确 remaining 与累计 work/safepoint，re-suspend 在 turn 结算后更新 checkpoint；原 module/invocation ledger 保留 heap headroom；`HostBoundarySnapshot` 跨 turn write-through 且失败重试不退款，current-await retained 仍单独发布。动态合同覆盖 instruction/native 耗尽、两次 await 的 result/retained 累计、rejection 重试和 invocation heap hard limit，installed consumer 与静态 Gate 锁定公开 snapshot 和实现顺序，设计见 [Continuation 跨 turn 预算继承](docs/architecture/continuation-budget-inheritance.md)。
- `LUX-605`（已完成）添加三组 deterministic bounded stress：512 轮双 suspension 精确验证 stale generation、duplicate resume/late cancel、每 invocation 单 release；8 个 persistent worker、64 轮、每 worker 512 次 cancellation request 与 foreign resume/cancel/close 验证 producer-only owner boundary 和单 cancelled winner；4 worker × 64 个 Isolate generation 让 cancellation request 与 close-with-pending 重叠，验证 late completion/cancel、duplicate close、新 generation 拒绝旧 handle、每轮上游回到 baseline 及最终 allocation/deallocation 相等。动态合同进入 ASan/UBSan/TSan；installed consumer 真实执行 dispatch/suspend/resume/completed 与 dispatch/cancel。证据见 [Continuation 压力与竞态证据](docs/architecture/continuation-race-stress-evidence.md)，M6 退出门禁关闭。
- M6 退出门禁通过后启动 `BIND-400`，将显式批准的异步 C++ 返回类型翻译为同一 `HostStep::suspended/ContinuationHandle/AwaitRequest`，不增加另一套 coroutine 或 terminal race 模型。

退出门禁：

- 所有潜在 I/O Host API 只能 suspend，不能阻塞 Isolate owner；
- foreign thread completion 只能生成 `TransferValue` 并入 owner queue；
- pending continuation 在所有终止路径恰好释放一次，资源指标归零。

### M7：YanGameServer Luax 适配器与 Host 单一真相源（8–12 人周）

任务：

- `LUX-700`（已完成）已在 YanGameServer `213944d047ef92f93cda287bc2f790330cb08a7f`
  提交 active intent、accepted ADR、normative rules 与接口/治理测试；当前 YanLua 生产 wiring 和
  `IScriptRuntime` 保持不变，证据见
  [YanGameServer Luax adapter 授权](docs/architecture/yangameserver-luax-adapter-authorization.md)。
- `LUX-701`（已完成）已在 YanGameServer `6c2b90c2dd3deadb01c443a42d2184eb5fd91c09`
  将 `IScriptRuntime` 收敛为通用 `dispatch/resume/cancel`、`Completed/Suspended` carriers
  与不可伪造 continuation；业务特例只保留非虚短期 wrapper，生产仍使用 YanLua，证据见
  [YanGameServer 通用 script port](docs/architecture/yangameserver-generic-script-port.md)。
- `LUX-702`（已完成）已在 YanGameServer `e234a0d9ed69ddde877c7df4bba6b0ddb39c3173`
  新建 default-off、source-build-private 的 `yangame-script-luax` 与 inert `LuaxRuntime`，只链接
  installed `Luax::Runtime/Host/Bundle`，不 include Luax 内部头、不安装/导出、不进入 application
  composition；证据见
  [YanGameServer 私有 Luax adapter target](docs/architecture/yangameserver-private-luax-adapter-target.md)。
- `LUX-703`（已完成）已在 YanGameServer `2499ee16a5e6645b7f82b6d352f3b389b1fb17be`
  把 canonical `ScriptHostApiDescriptor` 策略与 typed Bind callback 合并为私有惰性 registry，
  从同一 joined descriptor 生成 capability lookup、Luax descriptor、声明、Markdown、
  compatibility hash、mock 与 fuzz case；YanLua 名称也改用 canonical operation lookup，生产
  composition 仍未切换，证据见
  [YanGameServer Luax binding registry](docs/architecture/yangameserver-luax-binding-registry.md)。
- `LUX-704`（已完成）已在 YanGameServer `661f671ee652f428cb9b2ba3d61f963cb5cd5ea8`
  将 `ScriptBridgeBudget` 和 `ScriptStatePolicy` 映射到有限 Luax Runtime/Host/Await/memory
  配置、每 turn execution limits 与 adapter-neutral metrics；steady 容量为 1，reload-burst
  总容量为 2，production composition 仍未切换，证据见
  [YanGameServer Luax policy mapping](docs/architecture/yangameserver-luax-policy-mapping.md)。
- `LUX-705`（已完成）由 Luax `f27203d7666501423cf729d6ea596c24390ffc69` 增加有界、只读、事务发布的 Host namespace；YanGameServer `18cae8fa57652ba10ddafe6eacdf626677669d8f` 注册冻结的 19 项强 ID TypeTag，并以 DevelopmentRuntime 走通 login/profile/RPC await/level Effect 与 ModuleBundle/Replay 首批测试纵向；production adapter、owner queue、package pin 与 YanLua selection 均未改变。证据见 [vertical slices](docs/architecture/yangameserver-luax-vertical-script-slices.md)。
- `LUX-706`（已完成）在 YanGameServer `1b8e56af4e10c5c3792be66a0717b58092db063c` 由 ExecutionCell owner 创建、调用、恢复、取消和销毁 Isolate；ActorScheduler continuation queue 是唯一恢复入口。
- `LUX-707`（已完成）在同一提交更新 CMake package、third-party manifest、SBOM 与不可变 Luax `v0.1.0-rc.1` / `05a3e6e53bb0cd066263329fd65f28fca2ee6f64` pin，并增加 installed dependency consumer。
- `LUX-708`（已完成）在同一提交切换 production composition，删除 YanLua adapter、`YANGAME_USE_EXTERNAL_YANLUA`、`LuaCpp::Lua` 依赖、旧 pin 与 MinGW patch。

直接复用/扩展的 YanGameServer 测试证据：

```text
tests/unit/script_state_owner_tests.cpp
tests/unit/script_host_api_tests.cpp
tests/unit/script_bridge_tests.cpp
tests/integration/login_flow_tests.cpp
tests/integration/lua_capability_enforcement_tests.cpp  -> 重命名为 luax_*
tests/integration/lua_rpc_await_tests.cpp               -> 重命名为 luax_*
tests/integration/lua_effect_flow_tests.cpp              -> 重命名为 luax_*
tests/stress/coroutine_race_tests.cpp
tests/stress/execution_cell_terminal_race_tests.cpp
```

退出门禁：

- YanGameServer 完整测试在 `YANGAME_USE_EXTERNAL_LUAX=ON` 通过；
- 构建图中无 YanLua/LuaCpp 和 Lua C API；
- login、profile await、RPC await、Effect、cancel、timeout、shutdown 全部走通用接口；
- Host descriptor 和实际注册项双向一一对应，缺项/多项会让 CI 失败。

### M8：代际热更、Effect 与 Replay 闭环（8–12 人周）

任务：

以下任务均已在 YanGameServer `1b8e56af4e10c5c3792be66a0717b58092db063c` 完成：

- `LUX-800`（已完成）实现 `LuaxBundleVerifier`、`LuaxBundlePreloader`、`LuaxGeneration`。
- `LUX-801`（已完成）每 generation 使用独立 Isolate、module env、capability grant、allocator category、handler/continuation registry。
- `LUX-802`（已完成）接通 `prepare -> preload/self-test -> export -> stageImport -> shadow -> activate -> commit/rollback -> collect`。
- `LUX-803`（已完成）新请求进入 active generation；旧协程继续绑定旧 generation，引用归零后才回收。
- `LUX-804`（已完成）所有脚本副作用通过 Effect 或 AwaitRequest；shadow/canary/replay HostRegistry 不含 commit 能力。
- `LUX-805`（已完成）Replay compatibility 增加 Luax runtime、bytecode、language profile、Host hash 和 bundle digest，并比较状态与 Effect hash。
- `LUX-806`（已完成）覆盖迁移失败、shadow divergence、candidate OOM、过期 continuation、rollback、引用泄漏和 shutdown race。

直接复用/扩展的 YanGameServer 测试证据：

```text
tests/unit/module_bundle_runtime_tests.cpp
tests/unit/module_bundle_shadow_tests.cpp
tests/integration/module_bundle_reload_flow_tests.cpp
tests/stress/module_bundle_epoch_race_tests.cpp
tests/unit/offline_replay_runtime_tests.cpp
tests/integration/cell_record_replay_flow_tests.cpp
tests/stress/cell_replay_terminal_race_tests.cpp
tests/unit/effect_runtime_tests.cpp
tests/stress/effect_terminal_race_tests.cpp
```

退出门禁：

- active/candidate/retiring 任意时刻不超过策略容量与字节预算；
- 热更不要求中断旧协程，也不允许旧句柄进入新 generation；
- shadow/replay 无真实外部副作用；
- commit/rollback/collect 在故障和竞态下均无双提交、UAF 或引用泄漏。

### M9：game-net-core 到 Luax 的端到端闭环（4–6 人周）

任务：

以下任务均已在 YanGameServer `1b8e56af4e10c5c3792be66a0717b58092db063c` 完成：

- `LUX-900`（已完成）固定唯一链路：TCP bytes → PacketFramer → session/protocol validation → GameNetPreparedRequest → Gateway → Actor ingress → ExecutionCell → Luax。
- `LUX-901`（已完成）`LogicLoop` handler 只做有界 Actor 投递；输出只回到 transport owner，不承载 VM 状态。
- `LUX-902`（已完成）建立 framer、payload、queue、binding、mailbox、cell 与 script budget 背压矩阵。
- `LUX-903`（已完成）保留 request/session/trace/correlation/causation/module epoch 到脚本、Effect、reply 和日志的完整关联。
- `LUX-904`（已完成）验证断线、session resume、重复 request、超时、关闭顺序和迟到 completion。
- `LUX-905`（已完成）添加真实 OpenSSL TCP E2E、饱和与多进程 profile；game-net-core 本身不增加 Luax link dependency。

直接复用/扩展的 game-net-core 测试证据：

```text
tests/contract/protocol/test_packet_framer_budget.cpp
tests/contract/game_logic/test_logic_loop_contract.cpp
tests/contract/game_logic/test_logic_loop_concurrency.cpp
tests/contract/game_logic/test_logic_loop_lifecycle.cpp
tests/integration/game_pipeline/test_game_server_pipeline_handoff.cpp
tests/integration/game_pipeline/test_game_server_pipeline_saturation.cpp
tests/integration/game_pipeline/test_game_server_pipeline_shutdown.cpp
```

退出门禁：

- 代码扫描和线程探针证明 EventLoop/网络线程从不进入 Luax；
- 任意过载点都返回明确结果，不以内联执行游戏逻辑作为 fallback；
- 真实 TCP 登录、脚本 await、resume、Effect/响应、断线取消链路通过；
- game-net-core 的 public API/依赖图仍不知道 Luax。

### M10：工具、性能、发布与稳定化（8–12 人周）

任务：

- `LUX-1000`（已完成）生成 Host 声明、补全数据和 API 文档；版本化有界 schema 同时驱动 declaration、JSON completion、Markdown，并明确不承诺完整 Luau 类型推导。
- `LUX-1001`（已完成）实现 strict lint：真实 strict compiler 诊断加上隐式 global、禁止 API、非确定性源、未处理 await、ID 算术误用、Effect/capability 越权六类声明驱动规则。
- `LUX-1002`（基线已完成）Luax `29c5771caf06ed1485874842f556ea9ad35c88c2` 的 public-façade benchmark 覆盖 compiler/VM/Host/GC；YanGameServer `093be1c2a800eb96961397585dbaddfe08393013` 覆盖 Actor/network/service。两者均输出 exact revision、p50/p95/p99、吞吐、峰值内存与工作量，见 [M10 exact-SHA performance baseline](docs/quality/m10-performance-baseline.md)。
- `LUX-1003`（已完成决策）当前 profile 未证明需要 fastcall/import cache/inline cache，因此不采纳优化、不引入无证据 feature flag；后续只有新的 exact-workload profile 可重新开启提案。
- `LUX-1004`（进行中）本地 Clang 19.1.1 ASan、UBSan、TSan 各 107/107，通过六个 ASan+UBSan fuzz target 各 30 秒、Windows 114/114、YanGameServer real-TCP/multiprocess fault gates，并交付 exact-SHA soak runner；尚缺六 target 各 600 秒、24h candidate 与 72h RC 长稳证据。
- `LUX-1005`（进行中）静态开发 SDK、Config package、SBOM、third-party notice、签名、exact-SHA evidence 与不可变 `v0.1.0-rc.1` 已存在；仍需发布 compiler-free production service artifact，并在原生 Ubuntu GCC 14/Clang 上安装消费。
- `LUX-1006`（待发布授权与观察）不得用本地提交代替远端 tag/release；完成上述 exact-SHA 长门禁后发布 Integration RC，观察期通过后再发布 `v1.0`。

默认性能门禁在 M0 数据取得后冻结，建议初始值：

- Lua 5.1 corpus 几何平均吞吐相对 YanLua 不回退超过 10%；
- Host 边界 p99 相对新 C++ façade 基线不回退超过 15%；
- Actor TCP → script → reply p99 不回退超过 10%；
- steady-state 每 shard 内存必须有绝对上限；热更峰值不超过配置的 reload-burst budget；
- 任何优化不得放宽正确性、确定性、内存或 owner-thread 门禁。

退出门禁：

- 两个平台完成安装消费、故障注入和长稳证据；
- release artifact 不含 Compiler，且零 C ABI Gate 继续通过；
- upgrade/rollback/runbook、兼容矩阵、已知限制与安全边界完备；
- 无 P0/P1 缺陷，性能与容量 SLO 全部满足。

## 10. 里程碑依赖与版本交付

```text
M0 基线/ADR
 └─ M1 C++ façade
     └─ M2 integer/ID/profile
         └─ M3 C ABI 清零 ───────────────┐
             ├─ BIND-100 同步绑定 ───┼─ BIND-200 计费 ─┐
             ├─ M4 资源/沙箱 ────────┤                 ├─ BIND-300 class
             └─ M5 compiler/bundle ──┼─ M7 YanGameServer adapter
                    M6 async ─────────┘          ├─ BIND-400 async
                                                ├─ M8 热更/Replay/Effect
                                                └─ M9 game-net E2E
                                                     └─ M10 RC/稳定化
```

| 版本 | 必含里程碑 | 发布含义 |
|---|---|---|
| `v0.1.0-core-preview` | M0–M3 | C++23 API、精确值语义、零 C ABI；尚不宣称可运行不可信脚本。 |
| `v0.1.x-bind-preview` | BIND-100 | 可选 `Luax::Bind` 同步函数、严格 codec、确定性重载与类型化 call；不包含 class/async。 |
| `v0.2.0-game-runtime-preview` | M4–M7、BIND-200/300/400 | 资源硬边界、计费绑定、句柄型 class、Bundle、结构化异步与 YanGameServer 基础适配。 |
| `v0.3.0-integration-rc` | M8–M9 | 热更、Effect、Replay 和真实网络闭环。 |
| `v1.0.0` | M10 全部门禁 | Windows/Linux 稳定服务端脚本运行时；C++ 源码 API 进入兼容治理。 |

串行总量约 70–100 工程人周。单人全职通常需要 16–24 个月；3 名熟悉 VM/服务端运行时的工程师在不并行修改同一内核热点的前提下，目标为 8–12 个月。完整 Luau 类型系统或 JIT 另立项目，不计入本估算。

## 11. 当前执行队列与历史索引

### 11.1 当前下一批提交

当前只剩 M10 资格与发布工作，按证据依赖顺序执行：

1. 在 exact committed SHA 上运行六个 fuzz target 各 600 秒，并完成 24 小时 candidate soak；
   保存不可覆盖的 JSON、日志、toolchain、runner 与 candidate identity。
2. 在原生 Ubuntu x64 上用 GCC 14 与 Clang Release 完成配置、构建、安装消费、零 C ABI 和
   sanitizer 门禁；产出不携带 Compiler 的 production service-runtime artifact。
3. 以上证据通过后运行 YanGameServer 72 小时 Integration RC（含 real TCP、多进程、取消、
   热更、rollback、断连故障注入），再由有权限的发布者创建远端 RC/tag/release 并进入观察期。

任何 Bind 提交都必须同时证明：没有 sol2 生产依赖、没有 Lua C API、没有默认 unsafe call、没有宽松数值转换、没有裸指针/shared ownership 暴露。

### 11.2 历史实施序列

以下列表保留任务顺序与形成的证据，不再承担“下一步”含义：

1. `docs: freeze Luax charter, upstream SHAs and non-goals`
2. `build: establish Luax C++23 target graph and install package`
3. `api: add Runtime/Isolate/Result and C++ embedding smoke`
4. `api: add ValueView/OwnedValue and generational handles`
5. `value: add exact int64 representation and boundary tests`
6. `compiler: preserve integer literals through Proto and bytecode`
7. `vm: implement checked integer arithmetic, comparison and table keys`
8. `host: add TaggedScalar and YanGameServer ID round-trip probe`
9. `language: add Lua51CompatV1 and YanGameStrictV1`
10. `host: replace native callback trampoline with HostFunction`
11. `stdlib: migrate one complete library to typed call frames`（已完成：`integer` 产品垂直切片）
12. `contract: add no-C-ABI scans and migrate embedding example`（已完成：构建树与 installed SDK 精确债务扫描、typed Host + typed stdlib embedding）
13. `runtime: add typed source provider and binary sink`（已完成：有界 LUX2 codec、verified load、安装消费与 legacy exact-byte differential）
14. `runtime: add typed execution observer and cancellation`（已完成：per-call limits/snapshot、typed instruction safepoint、弱生命周期跨线程取消与产品 hook/panic 类型清除）
15. `runtime: add typed memory resource and isolate ledger`（已完成：owned PMR、per-Isolate hard limit/live/peak/rejection snapshot、事务回滚与关闭归零）
16. `build: remove legacy Lua C API and native module loader`（已完成：CXX-only build/install/release、空产品符号债务、typed language semantics 与四个纯 C++ fuzz boundary）
17. `runtime: remove internal Lua C callback trampolines`（已完成：typed Function kind、raw hook/panic/allocator callback 清除、退役栈式标准库/工具/VS 图删除与静态合同）
18. `build: enforce repository-wide zero C ABI gate`（已完成：无 debt allowlist 的源码/public/install/符号扫描、CXX-only 图、C++ 正向与纯 C 负向消费）
19. `runtime: establish allocation domains and exact debt inventory`（已完成：Runtime/Compiler/Debugger 域、Host owner、首批元数据路由与 fail-closed JSON 清单）
20. `runtime: add hierarchical memory ledgers and reserve`（已完成：跨 Runtime process/service、shard/generation/module/invocation、物理 charge、soft/hard/reserve 与延迟归还）
21. `runtime: make core aliases domain-owned and close Compiler allocator debt`（已完成：scope-aware aliases、精确 header、多态 owned deleter、Compiler 默认构造归零、active Debug 格式化归零与失败扩容/序列化合同；`LUX-402` 整体仍在进行）
22. `gc: prove allocation publication and finalizer queues retryable`（已完成：删除 Upvalue/Userdata 裸所有权工厂，fail-on-N 覆盖 rooted userdata 对象/payload/root 发布、finalizer 入队/drain copy、失败状态保持、重试与关闭归零；`LUX-402` 整体仍在进行）
23. `debug: retire the unbuilt debugger workspace`（已完成：删除未进入 CMake 图的旧 debugger 源码/测试/fixtures、条件 feature switch 与 VM hooks，保留 active typed trace，使 Debugger 默认债务归零；`LUX-402` 整体仍在进行）
24. `runtime: make realloc storage snapshot-owned`（已完成：Proto/Table/VM 连续存储保存 allocator/domain 快照，删除 `std::realloc/free` 回退，证明扩容失败保持、移除故障后重试及 scope 外延迟销毁；`LUX-402` 整体仍在进行）
25. `gc: make object and payload storage snapshot-owned`（已完成：GC 对象、长字符串、userdata 与 Runtime-owned HostFunction holder 保存创建资源，删除四处默认分配构造，fail-on-N 证明 HostFunction 发布可重试并验证 allocator 改绑不改变释放 owner；`LUX-402` 整体仍在进行）
26. `vm: make LuaState object storage snapshot-owned`（已完成：`UPtr` 切换为 allocator-owned alias，删除默认 `makeUnique` 与 state 手写对象块，fail-on-N 覆盖根状态/子线程全部初始化分配并证明回滚、重试和关闭归零；`LUX-402` 整体仍在进行）
27. `runtime: make core hash and Host call temporaries snapshot-owned`（已完成：Proto/StringPool hash storage 与 typed Host bridge 参数暂存进入 Runtime/invocation 账本，allocator 改绑和 fail-on-N 证明原 owner 归还、callback 不发布、失败归零及调用可重试；`LUX-402` 整体仍在进行）
28. `runtime: make cancellation control storage snapshot-owned`（已完成：execution cancellation state 与公开句柄的 Runtime request/control block 进入 generation resource，构造失败不发布、重试成功、allocator 改绑和 Isolate 关闭后由 foreign thread 最后释放仍归还原 owner；`LUX-402` 整体仍在进行）
29. `allocator: remove dead implementation allocation registry`（已完成：删除永不发布条目的 MSVC proxy `new/vector/mutex` 全局注册机制；后续退出审计又让 borrowed/snapshot adapter 的 Debug proxy 统一以显式 `operator new/delete` 对称配对，实际 payload 继续计费；`LUX-402` 当时整体仍在进行）
30. `runtime: rollback failed HostFunction environment publication`（已完成：以环境 table 写入作为发布点，fail-on-N 覆盖对象块、Runtime callback holder 与 table node；失败不留 binding 或私有 GC 对象，同名重试成功；`LUX-402` 整体仍在进行）
31. `runtime: make missing function lookup read-only`（已完成：`findFunction` 用 StringPool `find` 取代 `intern`，重复不存在的 Host 名称不产生 Runtime allocation，后续同名注册与查询正常；`LUX-402` 整体仍在进行）
32. `runtime: close LUX-402 by hard-limit exit criteria`（已完成：删除未使用的默认 `Func` 别名；将 Runtime 38 个剩余命中精确分类并对新增命中 fail closed；补充 Isolate 创建失败不消耗有界 control-plane slot、解除故障后可重试且关闭归零的动态合同；Host boundary 明确转交 `LUX-406`）
33. `bind: establish Luax::Bind target and zero-C-ABI dependency gate`（已完成：增加可安装的 C++23 INTERFACE target 与 `Bind.hpp`；源码/installed consumer 和符号 probe 证明只依赖 public Host/Common；静态 Gate 拒绝 sol2、Lua C API、VM-private 依赖并锁定 sol2 provenance）
34. `bind: add callable traits and explicit signatures`（已完成：提取普通/唯一 callable 与 24 种 member cv/ref/noexcept 组合；generic/overloaded 自动推导 fail closed；显式签名要求 exact result，显式 noexcept 还要求 nothrow invocation）
35. `bind: add strict ValueCodec and return codec`（已完成：当时六种、现含 buffer 的七种 ValueKind；定宽整数/浮点无损规则、RuntimeConfig 边界、registry 强类型 TaggedScalar、optional/scoped enum 及事务化 tuple/Result/Status/void 返回；raw/shared pointer 编译期拒绝；Host allocation 命中转交 BIND-200/LUX-406）
36. `bind: lower typed functions and callAs to HostFunction`（已完成：推导/显式 callable 生成现有 move-only HostFunction；调用期从 HostCallContext 派生 Runtime 策略，严格解码、结构化异常和事务返回；protected `callAs` 覆盖零/单/多返回与 ExecutionOptions，并拒绝成员指针和 borrowed result 逃逸；新增 2 个 Host allocation 命中转交 BIND-200/LUX-406）
37. `bind: add deterministic overload ranking`（已完成：注册期不可变 arity/shape matcher；先 explicit 后 lossless 的唯一最佳分数；成功与歧义均对候选排列不敏感；同分在解码/调用前返回 `ambiguous_overload`；显式泛型/自由函数签名、move-only、TaggedScalar、安装与负编译合同齐备）
38. `runtime: expose category and GC-work metrics`（已完成：四个稳定 category 正交映射到六层物理 ledger，Compiler/Debugger domain 穿透且 Host 延期边界保持诚实；mark/sweep/finalizer/cycle/object work 以绝对饱和计数发布；public/direct/install/static/provenance 与 owner-thread ExecutionCell 差值合同齐备）
39. `runtime: unify execution safepoints`（已完成：instruction/native/GC/poll 共用单一终止 authority，保留 cancellation → deadline → budget 优先级；native 与 absolute-baseline GC work 形成 typed observer 事件；跨线程 debug interrupt 弱生命周期、合并消费且只由 owner observer 决策；public/direct/install/static/provenance/symbol/sanitizer 合同齐备）
40. `sandbox: add readonly environment and capability-owned userdata`（已完成：strict compiler/verifier/VM 三层禁止隐式 global 与 `_G` 绕过；标准库和 Host key 只读/受保护；tagged userdata destructor/mark 与内建 buffer 共用 GC-owned capability substrate；public/direct/install/static/provenance/sanitizer 合同齐备）
41. `host: meter Host and Bind conversions end-to-end`（已完成：public/VM/手写 Host/Bind 共用唯一 per-invocation logical meter；immutable descriptor 含名称、shape、capability、base native work 与顺序无关 identity；argument/result/copy/conversion/retained/Effect/diagnostic、descriptor live/peak 和 native work 均可预算与观测，失败不发布且可重试）
42. `bind: add generation/capability checked class handles`（已完成：value-only `ObjectHandle` 以 opaque tagged userdata 往返；approved Actor/Shared/Immutable codecs、field/property/method/factory DSL 全部降低到既有 HostFunction；type/generation/owner/epoch/capability/预算确定校验；显式 `RetainedValueHandle` 只保留身份并由 owner thread 释放；负向编译、安装消费、静态 Gate、MSVC/GCC ASan 合同齐备）
43. `runtime: close M4 failure/race evidence`（已完成：public/domain/GC 三组 fail-on-N 与关闭归零；public finalizer drain budget 接入 Isolate close；8 线程 cancellation storm、owner-only API、取消后复用和 close race 进入 TSan；新增 bounded GC lifecycle fuzzer，并把五 target 接入 CI/nightly/exact-SHA release evidence）
44. `bytecode: freeze Luax format and integer/buffer constants`（已完成：公开与内部常量共用单一 LUX3 identity；固定 little-endian 32-bit wire word/instruction、64-bit integer/number、profile 与 feature header；内建 buffer tag `11` 受 aggregate limit/verifier 约束；旧格式、header tamper 与 generic userdata fail closed；public load/call/rewrite、fuzz、安装与静态合同齐备）
45. `build: separate Luax::VM from Compiler`（已完成：opcode ABI 迁入独立 Bytecode owner；VM source/include/CMake closure 不含 lexer/parser/AST/compiler；只链接 `Luax::VM` 的动态合同直接执行手工 Proto，linker map 证明未拉入 Compiler/Ast/Runtime archive；生产 Runtime 去编译器仍归 `LUX-506`）
46. `verify: bound bytecode structure and total work`（已完成：opcode/register/constant/upvalue/jump/Proto/stack/result/debug 十类执行前不变量；开放结果必须紧邻 producer；reader/Runtime 传播 stack 与 overflow-safe 总工作量上限；全部 opcode、精确 3/2 单位 work 边界、fuzz 小预算、Windows/Linux sanitizer 与静态 Gate 齐备）
47. `tools: add deterministic luaxc and luax-bytecode`（已完成：public Runtime 编译路径输出 portable LUX3；固定 `=(luaxc)` 默认 identity；create-new 发布与共享 SHA-256；VM-only reader/verifier/summary/disassembly；路径/CWD/profile/config/rejection/安装与静态 Gate 齐备）
48. `bundle: define compatibility manifest`（已完成：独立 `Luax::Bundle`；LUXB v1 固定 488-byte canonical manifest 与 424-byte signing prefix；九组 version/hash、epoch、source/bytecode digest、key id、Ed25519 signature；结构/字段/signed-state/compatibility 全量正反合同、安装与静态 Gate 齐备）
49. `bundle: implement build inspect sign and verify`（已完成：VM-only `luax-bundle` 的 unsigned build/explicit inspect/offline create-new sign/public-key verify；Monocypher 4.0.3 C++ namespace pin、RFC 8032、seed wipe、payload/key/signature/profile 全量篡改矩阵、跨路径/CWD 重放、installed/release/SBOM/zero-C-ABI Gate 齐备）
50. `runtime: enforce signed bundle production gate`（已完成：compiler-free production 与显式 development target；signature/九组 compatibility/epoch/profile/bounded LUX3 顺序门禁；source/raw bytecode provider 零读取拒绝；事务 module 发布、installed consumer、linker map 与 Windows/Linux sanitizer 证据齐备）
51. `fuzz: harden bundle and bytecode loaders`（已完成：认证前不创建 module ledger；公开 verifier 总工作量配置；完整 signed Bundle 与重新签名 payload 逐 byte mutation；provider byte/piece 和 work 极限；四模式 production-only `bundle_loader` fuzzer、六 seed corpus、六 target CI/nightly/release evidence 与 Windows Release/Linux sanitizer/libFuzzer Gate 齐备）
52. `runtime: add structured continuation suspension`（已完成：显式 HostReturn/HostSuspend 与 ExecutionStep、不可伪造代际 ContinuationHandle、真实 VM frame yield/resume/cancel、单 pending owner-thread 门禁、同步兼容安全撤销、retained hard limit 及 Windows/Linux sanitizer 动静态合同）
53. `runtime: add continuation epoch ownership`（已完成：单一 `ContinuationState` 原子拥有 frame/value roots、module epoch、原 module/invocation ledger、deadline/cancellation control 与 retained charge；module-bearing handle、精确 unload reference、resume 原归因、挂起 cancel/deadline 及全终态清理合同齐备）
54. `runtime: add neutral await requests and transfer values`（已完成：四种无业务类型 AwaitRequest；规范化、pointer-free、有界 TransferValue tree；Host request retained 计费、foreign producer/owner queue、owner-only 深度/节点/字节/tag 校验与 VM 物化；安装、Windows/Linux sanitizer 和静态 Gate 齐备）
55. `runtime: add continuation terminal state machine`（已完成：owner-turn complete/cancel/timeout/shutdown/generation-retired 单赢家；completion 物化前后 signal 采样、duplicate/late loser、显式 retirement、唯一 frame reset、allocation-free winner/loser/release 指标及 Windows/Linux sanitizer 动静态合同齐备）
56. `runtime: inherit continuation budgets`（已完成：instruction/native 原始上限、精确 remaining、累计 work/safepoint 与 finalizer 配置通过 continuation checkpoint 继承；module/invocation heap ledger 保留原 headroom；Host result/retained 等 logical meter 跨 turn 累计且失败重试不退款；current-await retained 单独发布；Windows/Linux sanitizer、installed consumer 与静态 Gate 齐备）
57. `runtime: stress continuation races`（已完成：512 轮 stale/duplicate generation、8 worker × 64 轮 continuation cancel storm/foreign owner violation、4 worker × 64 轮 close-with-pending/late completion/新旧 Isolate generation；barrier 驱动无 sleep，upstream 每轮回 baseline；installed async consumer 与 Windows/Linux ASan/UBSan/TSan Gate 齐备，M6 关闭）
58. `bind: add structured async returns`（已完成：显式 AsyncReturnCodec/内建 data-only wrapper；owning completion shape；sync/async descriptor mode 与 distinct compatibility identity；function/overload 单一下降；裸 suspend/未批准 Task/borrowed completion 负编译；实际 dispatch/resume/cancel、installed consumer 与 sanitizer Gate 齐备）
59. `bind: add detached async completions`（已完成：按批准 completion type 的 handle-free encoder；RuntimeConfig limit snapshot；strict ValueCodec → pointer-free TransferValue 双重校验；move-only/private-construction owner-queue packet；有界无 shared ownership failure；object-handle/direct-construction 负编译；真实 foreign producer/容量 2 queue、duplicate/late/failure/limit、installed consumer 与 sanitizer Gate 齐备，BIND 工作流关闭）
60. `integration: authorize YanGameServer Luax adapter`（已完成：YanGameServer `213944d047ef92f93cda287bc2f790330cb08a7f` 激活 Luax Integration Stage、接受 ADR-0027、增加 exact-SHA/依赖/ExecutionCell owner/owner-queue 规则与接口治理测试；未修改 `IScriptRuntime`、YanLua pin 或生产构建图）
61. `integration: converge generic script runtime port`（已完成：YanGameServer `6c2b90c2dd3deadb01c443a42d2184eb5fd91c09` 将适配器权威执行面收敛为 YanGame-owned `dispatch/resume/cancel`，加入 RequestId/Actor generation/module epoch continuation、严格 `Completed/Suspended` carrier、非虚迁移 wrapper、YanLua 私有 helper 与跨代际/边界测试；生产依赖与 wiring 未切换）
62. `integration: add private Luax adapter target`（已完成：YanGameServer `e234a0d9ed69ddde877c7df4bba6b0ddb39c3173` 增加 default-off installed-package gate、source-build-private `yangame-script-luax`、PImpl-only inert `LuaxRuntime`、bounded unavailable smoke 与 production/install isolation conformance；Windows/MSVC、WSL/Linux installed-SDK focused gates 及 default-off/真实 YanLua 回归通过，production wiring 未切换）
63. `integration: unify script binding registry`（LUX-703）（已完成：YanGameServer `2499ee16a5e6645b7f82b6d352f3b389b1fb17be` 以 11 个 canonical operation 将 YanGame policy 与 7 个 callable-derived Luax function descriptor/4 个 constants 合并为私有惰性 registry，生成 capability/declaration/Markdown/hash、11 个 mock 与 30 个 fuzz case；YanLua binding name 复用同一 lookup，Windows/WSL opt-in 与真实 YanLua、default-off 全量回归通过，production/install graph 未切换）
64. `integration: map script policy and runtime capacity`（已完成：YanGameServer `661f671ee652f428cb9b2ba3d61f963cb5cd5ea8` 将 canonical State/bridge policy 映射到有限 Luax Runtime/Host/Await/execution/memory 配置，固定 1 steady/2 reload-burst Isolate，饱和聚合 adapter-neutral heap/category/GC/Host/continuation metrics；真实 capacity test、Windows/WSL opt-in 102/102、default-off 99/99 与真实 YanLua 102/102 全量矩阵通过，production/install graph 未切换）
65. `integration: migrate Luax vertical script slices`（已完成：Luax `f27203d7666501423cf729d6ea596c24390ffc69` 增加 readonly transaction Host namespace；YanGameServer `18cae8fa57652ba10ddafe6eacdf626677669d8f` 注册 19 项强 ID tagged scalar，以真实 DevelopmentRuntime 走通 login/profile/RPC await/level Effect、ModuleBundle/Replay 首批纵向；Windows/WSL opt-in 104/104、default-off Windows 100/100，production/owner queue/package pin/cutover 均未改变）
66. `integration: complete Luax production cutover and runtime closure`（已完成：YanGameServer `1b8e56af4e10c5c3792be66a0717b58092db063c` 同时关闭 `LUX-706/707/708`、M8 `LUX-800`–`LUX-806` 与 M9 `LUX-900`–`LUX-905`；ExecutionCell/Actor queue 成为唯一 owner/resume 路径，production 固定 Luax RC 并删除 YanLua/LuaCpp，代际热更/Effect/Replay 与真实 TCP/多进程故障矩阵通过）
67. `perf: bind YanGame baseline to source revision`（已完成：YanGameServer `093be1c2a800eb96961397585dbaddfe08393013` 让 schema-1 service benchmark 校验 exact source revision；`1d30146ea426b8444fcfdcaf2d30ac82fc74b209` 固化登录、Luax startup/invoke、Actor/network bridge、RSS 与工作量基线）
68. `tools: add M10 host tooling benchmarks and soak runner`（已完成：Luax `29c5771caf06ed1485874842f556ea9ad35c88c2` 增加 Host API generator、strict lint、compiler/VM/Host/GC benchmark、lifecycle soak runner、安装/发布合同和只读 fuzz seed workflow；Windows 114/114 通过）

第 12 个 PR 后的 [架构复审](docs/architecture/m3-core-boundary-review.md) 已接受 Value、handle、Host call frame、typed stdlib frame 和错误模型；此后 M3–M6 与 BIND 全部关闭。YanGameServer `1b8e56af4e10c5c3792be66a0717b58092db063c` 又关闭 `LUX-706`–`LUX-905`：production 只使用 exact-pinned Luax，ExecutionCell/Actor queue 是唯一 VM owner/resume 路径，代际热更、Effect、Replay、real TCP 和多进程 fault profile 均进入正式测试图，因此 M2 与 M7–M9 同步关闭。Luax `29c5771caf06ed1485874842f556ea9ad35c88c2` 已交付 M10 工具、四层 benchmark 与 soak runner；当前下一步不再是功能迁移，而是 exact-SHA 600 秒 fuzz、24h/72h endurance、原生 Ubuntu GCC 14/Clang、compiler-free service artifact 和受权发布/观察期。短测或本地 smoke 不得替代这些剩余门禁。

## 12. 测试与持续集成矩阵

| 层级 | 必测内容 |
|---|---|
| Unit | Value/ID、算术、hash、table、GC、handle、Host conversion、verifier、Bundle、budget。 |
| Language conformance | Lua 5.1 official、Luax strict semantics、integer/number 差异、stdlib、coroutine。 |
| Differential | YanLua vs Luax 的兼容配置；Luau integer 的可采纳语义；源码编译与 bytecode 加载一致性。 |
| Contract | 零 C ABI、public include 隔离、owner thread、错误分类、CMake target/link graph、install consumer、Bind/手写 HostFunction 等价性。 |
| Integration | YanGameServer login/profile/RPC/Effect/hot reload/replay；game-net TCP pipeline。 |
| Stress/race | cancel/complete/timeout/shutdown、module epoch、GC/finalizer、queue saturation、session resume。 |
| Security/fuzz | parser、bytecode verifier、Bundle、Host/Bind conversion、重载歧义、对象句柄、buffer/serializer、coroutine state machine。 |
| Performance | compiler、VM opcode、手写/Bind Host call、重载匹配、GC、Isolate density、Actor turn、TCP E2E。 |
| Endurance | 24h 每 PR 候选、72h RC；内存斜率、pending continuation、generation reference 必须稳定。 |

必跑平台：

```text
Windows Server 2022 x64 / MSVC v143 / Debug + Release
Ubuntu 24.04 x64 / GCC 14 / Debug + Release
Ubuntu 24.04 x64 / Clang / ASan + UBSan + TSan + libFuzzer
```

macOS 可保留 Luax Core 的 CI-only 支持，但在 game-net-core 明确支持之前不宣称完整游戏服务端集成。

## 13. 风险登记与控制

| 风险 | 等级 | 控制措施 |
|---|---|---|
| C ABI 回流到 Function、测试、工具或安装包 | P0 | M3 已建立无 allowlist 的仓库/public/install/符号/纯 C 负向总 Gate；任何命中直接阻断。 |
| 为复用 sol2 重新引入 `lua_State`、栈、registry 或 Lua userdata 模型 | P0 | sol2 只作为固定 SHA 的研究来源；`Luax::Bind` 只生成 HostFunction；源码、include、link graph 和 installed consumer 全面负向扫描。 |
| Bind 易用性导致宽松数值转换、first-match 或默认 unsafe call | P0 | `ValueCodec` 共用冻结语义；确定性 `MatchRank`；同分歧义 fail closed；手写/Bind 等价矩阵作为发布阻断门。 |
| class binding 暴露裸指针/shared ownership，破坏 Actor 与热更生命周期 | P0 | 只允许 capability + generation + owner + epoch 的不可伪造句柄；通用 `T*`/`shared_ptr<T>` 编译期拒绝；关闭/热更/错误线程压力测试。 |
| integer 改变 Value 布局、hash、bytecode 和 VM 热路径 | P0 | M2 独立完成；冻结语义；全边界矩阵；在优化前记录 Value size/cache 基线。 |
| `uint64_t` ID 超出 int64 | P0 | 不把领域 ID 当 integer；统一 tagged scalar，禁止算术和伪造。 |
| YanLua 尚无全路径 heap hard limit | P0 | M4 作为不可信脚本与生产宣称的阻断门；fail-on-N + ledger + sanitizer。 |
| 异步 Host frame 的 GC root 或 terminal race 泄漏 | P0 | RAII Continuation、单赢家状态机、module epoch reference、压力与竞态测试。 |
| 热更瞬态双 Isolate 使内存翻倍 | P1 | steady/reload-burst 两套容量；prepare 前预留全量 budget；失败即丢 candidate。 |
| C++ ABI 跨工具链不稳定 | P1 | 预 1.0 静态链接、exact toolchain/package pin；版本化源码 API，不承诺跨 STL 二进制兼容。 |
| 直接复制 Luau 大模块造成双内核和升级困难 | P1 | feature ledger、最小选择性移植、逐项 provenance、Luau 不进入生产链接图。 |
| Luax 与 YanGameServer 相互 include/锁版本 | P1 | 适配器归 YanGameServer；Luax 只定义中立 Host/Execution/Bundle 契约。 |
| `IScriptRuntime` 业务特例迁移影响现有流程 | P1 | 通用接口先并存，wrapper 保持行为，E2E 对比后删除特例。 |
| 为追求 Luau 性能过早引入 JIT/复杂 inline cache | P2 | M10 之前禁止；只对 profile 证明的热点逐项采纳并保留回退开关。 |

## 14. 最终完成定义

只有同时满足以下条件，才能称为“Luax 完成并完全适配”：

- [x] Luax 仓库、安装 SDK、运行库和工具中没有 Lua C ABI。
- [x] `Luax::Bind` 提供函数签名展开、严格 codec、确定性重载、类型化调用和句柄型 class/async 扩展；不依赖 sol2，不形成第二套 Host、预算、对象或 Continuation 模型。
- [x] `integer`、`number`、完整 `uint64_t` 领域 ID 均按冻结语义通过 round-trip 与边界测试。
- [x] Luax 不依赖 YanGameServer/game-net-core；game-net-core 不依赖 Luax。
- [x] YanGameServer 只通过 `yangame-script-luax` 使用 Luax，已删除 YanLua adapter 和 pin。
- [x] ExecutionCell 是所有 call/resume/cancel/close 的唯一 owner。
- [x] 所有已注册脚本 I/O 通过 AwaitRequest 挂起并由 owner queue 恢复，无 owner thread 阻塞 I/O。
- [x] 所有脚本副作用通过 EffectRuntime；shadow/replay 无真实副作用。
- [ ] production Runtime 已 bytecode-only，Bundle verifier、签名和兼容性检查 fail closed；仍需发布不携带 Compiler 的独立 service artifact。
- [x] heap、instruction、native work、Host boundary、continuation、generation、queue 全部有硬上限和指标。
- [x] active/candidate/retiring 热更、rollback、旧代回收和 Replay 全部通过竞态与故障注入。
- [x] 真实 TCP 全链路通过，所有背压与 shutdown 路径有确定结果。
- [ ] Windows/Linux CI、sanitizer、fuzz、性能、24h/72h endurance 和安装消费全部通过 exact-SHA 门禁。
- [x] 文档、ADR、语言差异、Host API、升级/回滚 runbook、SBOM 与第三方来源账本齐全。

达到这些条件后，Luax 的定位应当是：

> 一个以 Lua 5.1 为语义起点、以纯 C++23 宿主契约为边界，兼具严格底层合同与易用 C++ 绑定层，并具备精确游戏数据类型、Actor 原生调度、结构化异步、能力安全、硬资源预算、Effect 驱动、确定性回放和代际热更能力的游戏服务器脚本运行时。
