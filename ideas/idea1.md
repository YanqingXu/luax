我想根据项目https://github.com/YanqingXu/lua 和 https://github.com/luau-lang/luau ，打造一个适合游戏开发的定制化lua解释器，目标是和我的其他项目（game-net-core、yangameserver）能够紧密结合起来，你有什么好的建议吗？


# 总体判断

从当前四个仓库的实际结构看，**不建议把 YanLua 和 Luau 做源码级拼接，也不建议直接放弃 YanLua、改为 fork Luau**。

更合适的路线是：

> **YanLua 继续作为你完全可控的语言内核；Luau 作为工业化设计参考；YanGameServer 定义游戏脚本宿主契约；game-net-core 只负责网络传输和有界消息交付。**

你的 YanLua 已经是完整的现代 C++23 Lua 5.1.5 解释器，并且已经具备稳定 C ABI、game-server 配置、指令预算、native work 预算、超时和跨线程取消能力。Luau 则提供了编译器与 VM 分离、沙箱、内存分类、VM 回调、tagged userdata、静态分析和编译优化等成熟设计样本。两者更适合“架构思想融合”，而不是直接合并代码。  

更重要的是，YanGameServer 其实已经完成了大量脚本运行时基础设施：

- `IScriptRuntime`
- 版本化 `ScriptHostApiDescriptor`
- Capability Manifest
- `ScriptBridgeBudget`
- Actor-shard 脚本状态拓扑
- `ExecutionCell`
- 模块 epoch/generation 热更模型
- Replay、RNG、时钟和 Effect 模型
- `YanLuaRuntime` 与 `game-net-core` 适配器

所以你现在不是在“从零设计一个游戏 Lua”，而是在把已经存在的几套契约真正闭环。   

---

# 一、第一优先级不是 JIT，而是修复整数精度

这是我检查代码后发现的最重要问题。

YanLua 当前定义：

```cpp
typedef double lua_Number;
typedef ptrdiff_t lua_Integer;
```

但 `lua_pushinteger` 的实际实现是：

```cpp
void lua_pushinteger(lua_State* L, lua_Integer n) {
    fromC(L)->pushNumber(static_cast<Lua::LuaNumber>(n));
}
```

也就是说，**所谓的 integer 最终仍然存入 double**。而 `YanLuaRuntime` 正在把 `PlayerId`、`RequestId` 等 `u64` 值通过 `lua_pushinteger` 传入 Lua。  

当 ID 大于 `2^53` 时，double 无法保证整数精确表示，这会造成非常危险的静默错误：

- 玩家 ID 在 Lua 中发生变化；
- Lua table 使用玩家 ID 作 key 时查找失败；
- RPC 请求 ID 无法正确对应；
- 序列化后 ID 与原始值不同；
- 热更、回放、日志中的 ID 不一致；
- 两个不同 ID 可能在 double 层面变成同一个值。

这应该列为 **P0 阻断项**。

## 建议采用“双数值类型”

保留 Lua 的 `number`：

```text
number = IEEE-754 double
```

同时增加真正的：

```text
integer = int64_t
```

在 `Value` 中显式区分：

```cpp
using ValueStorage = std::variant<
    Nil,
    bool,
    double,
    std::int64_t,
    GCString*,
    Table*,
    Function*,
    Userdata*,
    Thread*
>;
```

对应增加：

```cpp
lua_isinteger()
lua_pushinteger64()
lua_tointeger64x()
lua_pushunsigned64()
lua_tounsigned64x()
```

Luau 当前已经把整数作为独立类型处理，并提供 `LUA_TINTEGER`、`lua_pushinteger64` 和 `lua_tointeger64`，这部分设计很值得借鉴。

但对 `PlayerId`、`ActorId`、`RequestId` 这种领域 ID，我进一步建议不要允许随意做算术，而是提供生成的强类型 userdata：

```lua
local playerId: PlayerId = ctx.player_id

if playerId == otherId then
end

-- 不允许：
local value = playerId + 100
```

最终形成两层：

- `integer`：普通 64 位整数；
- `PlayerId`、`ActorId`：带类型标签的领域 ID。

这样既解决精度问题，也防止把 `PlayerId` 和 `ActorId` 错传。

---

# 二、目标架构：紧密集成，但不要形成循环依赖

建议保持如下依赖方向：

```text
┌─────────────────────────────────────────┐
│              YanGameServer              │
│                                         │
│  Script Contracts    Actor / RPC / Effect
│          │                    │         │
│          └──── YanLua Adapter ┘         │
│                                         │
│          GameNet Adapter                │
└──────────────┬───────────────┬──────────┘
               │               │
        ┌──────▼──────┐  ┌─────▼────────┐
        │   YanLua    │  │ game-net-core│
        │ VM/Compiler │  │ I/O/Transport│
        └─────────────┘  └──────────────┘
```

依赖规则应当非常严格：

1. **YanLua 不依赖 YanGameServer。**
2. **game-net-core 不依赖 YanLua。**
3. YanGameServer Core 只定义 `IScriptRuntime` 等抽象。
4. `adapters/yanlua` 同时依赖 YanLua 和 YanGameServer 脚本契约。
5. `adapters/game_net` 同时依赖 game-net-core 和 YanGameServer Gateway 契约。

所谓“紧密结合”，不应表现为 YanLua VM 内部出现：

```cpp
ActorRef
PlayerId
RpcClient
TcpConnection
GameCommand
MySQLRepository
```

而应表现为：

- ABI 能力紧密；
- 调度模型紧密；
- 预算模型紧密；
- 调试与指标紧密；
- 类型声明和代码生成紧密；
- 热更、回放和部署工具链紧密。

这能避免三个项目最终互相 include、互相锁死版本。

---

# 三、明确唯一的脚本执行所有者

`game-net-core` 已经有：

- `PacketFramer`
- `GameCommand`
- 有界 `GameCommandQueue`
- `LogicLoop`
- payload 大小与队列字节限制
- `QueueFull`、`PayloadTooLarge`、`Stopped` 等明确拒绝结果

`GameCommand` 已携带 session、transport、messageId、requestId、priority、payload 和入队时间，完全可以作为网络层向业务层交付消息的稳定载体。  

YanGameServer 则已经有 `ActorScheduler` 和 `ExecutionCell`，其中明确保存：

- owner thread；
- mailbox；
- timer；
- pending coroutine；
- RPC depth；
- retained logical bytes；
- 每轮消息和 work token 预算。

 

因此建议规定：

> **ActorScheduler/ExecutionCell 是 YanLua state 的唯一所有者。**

完整路径应当是：

```text
Network EventLoop
    │
    ▼
PacketFramer / Session / Protocol Validation
    │
    ▼
GameCommandQueue 或 GameNetPreparedRequest
    │
    ▼
GatewayService
    │
    ▼
ActorScheduler / ExecutionCell
    │
    ▼
YanLuaRuntime::dispatch()
    │
    ├── Completed → Effect/Reply
    │
    └── Suspended → Continuation Registry
```

网络线程绝不能：

```cpp
lua_pcall(...)
lua_resume(...)
lua_getglobal(...)
lua_close(...)
```

异步完成也不能直接从 RPC、MySQL 或网络线程恢复 Lua 协程，而必须：

```text
I/O completion
    → ActorScheduler continuation queue
    → 对应 ExecutionCell 获得执行权
    → owner thread 调用 lua_resume
```

如果仍保留 `game-net-core::LogicLoop`，它应当只是向 YanGameServer Actor 系统转交消息的边界，不能再成为第二套业务调度器。否则会出现两个调度系统都认为自己拥有脚本状态的问题。

---

# 四、把 `IScriptRuntime` 从“业务接口”升级为“通用脚本执行接口”

当前 `IScriptRuntime` 中已经出现了：

```cpp
beginProfile(...)
resumeProfile(...)
decidePlayerLevelAdvances(...)
```

这说明 PlayerProfile 和等级提升业务已经渗透进脚本运行时抽象。

对于早期 Demo 这样做没有问题，但长期会导致每新增一个玩法，都要修改：

- `IScriptRuntime`
- YanLuaRuntime
- Mock Runtime
- 测试
- Host API Version
- ScriptBridge
- 业务 Service

建议逐渐统一成通用调用模型：

```cpp
struct ScriptInvocation {
    ActorRef actor;
    MessageEnvelope envelope;
    ScriptMessageView input;
    ScriptExecutionBudget budget;
};

struct ScriptCompleted {
    EffectBatch effects;
    Optional<ScriptReply> reply;
};

struct ScriptSuspended {
    ScriptContinuationId continuation;
    ScriptAwaitRequest await;
};

using ScriptStep =
    std::variant<ScriptCompleted, ScriptSuspended>;

class IScriptRuntime {
public:
    virtual Result<ScriptStep> dispatch(
        const ScriptInvocation& invocation) = 0;

    virtual Result<ScriptStep> resume(
        ScriptContinuationId continuation,
        const ScriptResumeValue& value) = 0;

    virtual Result<Unit> cancel(
        ScriptContinuationId continuation,
        Error terminal) = 0;
};
```

PlayerProfile、DB 查询、RPC、定时器都变成不同的 `ScriptAwaitRequest`：

```cpp
using ScriptAwaitRequest = std::variant<
    RpcAwait,
    RepositoryAwait,
    TimerAwait,
    ActorMessageAwait
>;
```

这样脚本运行时只理解：

- 调用；
- 完成；
- 挂起；
- 恢复；
- 取消；
- Effect。

它不需要理解具体的“玩家档案”或“等级提升”。

---

# 五、把 C++ Task 和 Lua coroutine 统一成一种 Continuation

你目前已经有 C++20 `Task<T>`、`TaskContinuation`、Actor continuation queue，同时 `YanLuaRuntime` 也已实现 Lua coroutine 保存和 profile resume。 

下一步建议定义统一的 `ScriptContinuation`：

```cpp
struct ScriptContinuation {
    ScriptContinuationId id;

    ActorRef actor;
    CellRef ownerCell;

    std::uint64_t moduleEpoch;
    RequestId requestId;

    lua_State* coroutine;
    int registryReference;

    MonotonicTimePoint deadline;
    CancellationToken cancellation;

    std::size_t retainedBytes;
    std::size_t frameBytes;
    std::size_t rpcDepth;

    AwaitKind awaitKind;
};
```

它必须同时持有：

- Actor generation；
- module epoch；
- owner shard；
- deadline；
- cancellation token；
- Lua thread registry reference；
- 占用的逻辑字节数；
- 占用的 ExecutionCell 资源。

恢复时依次检查：

```text
Actor generation 是否仍有效
Module epoch 是否仍在驻留
ExecutionCell 是否仍在运行
Deadline 是否过期
Cancellation 是否已经请求
Capability grant 是否仍匹配
```

当前 `ScriptObjectHandle` 已经保存 actor generation、module epoch、shard 和 capability，这个思路非常正确，应当扩展到所有跨 yield 的对象句柄。

另外，当前 `db.load_player` 是在 Lua C 函数中直接同步调用 repository。对于内存缓存可以接受，但一旦 repository 背后是 MySQL、Redis 或 RPC，就会阻塞整个 Actor shard。所有潜在 I/O 都应转换为 yield/resume 模型。

---

# 六、直接使用现有 `ModuleBundleRuntime` 完成真正的代际热更

你当前的 `YanLuaRuntime::loadModule` 仍然是：

1. 从文件系统读取 `.lua`；
2. 读取 `.capabilities`；
3. 清空旧 handler reference；
4. 在当前 state 中加载新源码；
5. 如果存在挂起 profile coroutine，则拒绝替换。

 

这属于“重新加载脚本”，还不是真正的生产级热更。

但 YanGameServer 已经有相当完整的 `ModuleBundleRuntime`：

- active/prepared/rollback epoch；
- 最多两个驻留 generation；
- verifier；
- preloader；
- 状态 export/import；
- canary/shadow；
- coroutine/timer/closure/effect/capability reference；
- prepare/activate/commit/rollback；
- 旧 generation collect。



建议实现三个适配类：

```cpp
class YanLuaBundleVerifier
    : public IModuleBundleVerifier;

class YanLuaBundlePreloader
    : public IModuleBundlePreloader;

class YanLuaGeneration
    : public IModuleBundleGeneration;
```

其中：

```text
YanLuaGeneration
    ├── 独立 lua_State
    ├── 独立 module environment
    ├── 独立 handler references
    ├── 独立 capability grant
    ├── 独立 allocator accounting
    ├── 独立 coroutine registry
    └── 独立 module epoch
```

热更流程建议固定为：

```text
离线编译
  → 签名 Bundle
  → 校验 ABI/Host API/Capability
  → 创建 candidate state
  → 加载并执行自检
  → 导出旧状态
  → candidate 导入和迁移
  → shadow 执行相同输入
  → 比较 EffectBatch
  → 原子切换 active generation
  → 新请求进入新 generation
  → 旧协程继续运行于旧 generation
  → reference 归零后回收旧 generation
```

这里还有一个需要尽早澄清的策略冲突：

- `ActorShardScriptStatePolicy.stateCountCapacity` 当前是 `1`；
- `ModuleBundleRuntimePolicy.residentGenerationCapacity` 默认是 `2`。

 

如果每个 generation 独立拥有一个 `lua_State`——这是我推荐的方案——那么热更期间必须允许：

```text
1 个 active state + 1 个 candidate/retiring state
```

因此应该把“稳定运行状态容量”和“热更瞬时容量”分开建模，而不是简单地把 state capacity 永久改成 2。

---

# 七、生产环境不要再让逻辑线程编译源码

Luau 一个非常值得借鉴的设计是：

```text
Compiler: source → bytecode
VM: bytecode → execution
```

服务器可以只部署 VM，不部署编译器。Luau 的 `luau_compile` 还支持独立设置优化级别、调试信息、类型信息和覆盖率级别。 

建议给 YanLua 建立离线工具：

```text
yanlua-compiler
yanlua-lint
yanlua-bundle
yanlua-bytecode
yanlua-api-gen
```

生产 Bundle 不再只存源码，而是存：

```cpp
struct YanLuaBundleHeader {
    Magic magic;
    BytecodeFormatVersion bytecodeVersion;
    RuntimeAbiVersion runtimeAbi;
    LanguageProfileVersion languageProfile;

    ScriptHostApiVersion hostApi;
    ScriptCapabilityManifestVersion capabilityVersion;
    StateSchemaVersion stateSchema;

    CompilerVersion compiler;
    ModuleEpoch epoch;

    Digest sourceDigest;
    Digest bytecodeDigest;
    Signature signature;
};
```

服务器只执行：

```text
验证签名
→ 验证版本
→ 验证 bytecode
→ 加载 bytecode
```

字节码 verifier 至少要检查：

- opcode 合法性；
- 寄存器边界；
- 常量索引；
- upvalue 索引；
- jump 目标；
- Proto 递归深度；
- 指令数量；
- 栈和返回值上限；
- debug 信息边界；
- 是否包含禁止指令或能力。

开发环境仍可支持源代码即时编译，但生产环境默认禁用。

---

# 八、把 Host API Descriptor 变成唯一真相源

当前 `ScriptHostApiDescriptor` 已经非常优秀，它描述了：

- capability；
- permission；
- idempotency；
- failure policy；
- owner；
- suspension；
- argument/result lifetime；
- reentry；
- 最大参数和返回字节。



但 `YanLuaRuntime::installHostApi()` 又手工创建：

```lua
game
Message
db
rpc
await
```

这会产生两个事实来源：

```text
ScriptHostApiDescriptor
YanLuaRuntime::installHostApi()
```

未来很容易发生描述符说某个函数存在，但实际绑定缺失，或者权限、参数上限不一致。

建议改成统一注册表：

```cpp
struct YanLuaHostBinding {
    ScriptHostBindingDescriptor descriptor;
    lua_CFunction function;
    StrView nameSpace;
};
```

然后从同一份注册表生成：

- 运行时绑定代码；
- Capability 校验；
- Lua 类型声明；
- LSP 补全；
- Markdown API 文档；
- 参数字节上限测试；
- Host API compatibility hash；
- Mock Runtime；
- Fuzz 输入。

最终最好由 C++ 接口定义生成类似声明：

```lua
export type PlayerId = integer

export type Player = {
    id: PlayerId,
    name: string,
    level: integer,
}

declare db: {
    load_player: (id: PlayerId) -> Awaitable<Player>
}

declare game: {
    on: (
        messageId: integer,
        handler: (ctx: Context, message: Message) -> EffectBatch
    ) -> ()
}
```

这样你可以先拥有“类型化游戏 API”，而不必马上重写一个完整 Luau 类型推导器。

---

# 九、从 Luau 中优先吸收什么

| 优先级 | 值得吸收 | 原因 |
|---|---|---|
| P0 | 编译器与 VM 分离 | 生产服务器无需源码编译器 |
| P0 | 真正的 int64 类型 | 游戏 ID、货币、时间戳必须精确 |
| P0 | VM interrupt/safepoint 回调 | 超时、取消、调试、采样 |
| P0 | memory category | 按 shard、module、actor 统计内存 |
| P0 | safe environment / readonly table | 防止模块污染全局和篡改标准库 |
| P1 | tagged userdata 与 destructor | 安全映射 Actor、Session、Buffer、Entity |
| P1 | 编译优化/debug/coverage 级别 | 区分开发、测试、生产 Bundle |
| P1 | buffer 类型 | 协议、序列化、压缩和二进制数据 |
| P1 | lint 与严格模块模式 | 提升大型游戏逻辑可维护性 |
| P2 | 渐进类型系统 | 很有价值，但工程量巨大 |
| P2 | fastcall、import cache、inline cache | 基准数据证明热点后再加入 |
| P3 | native CodeGen/JIT | 最后阶段，而不是当前阶段 |

Luau 当前 API 已具备 memory category、VM callbacks、tagged userdata、readonly/safeenv 和沙箱入口，这些部分比直接复制其完整类型系统更适合你当前阶段。  

---

# 十、必须补上真正的堆内存硬限制

YanLua 目前已经有大量细粒度限制：

- max string bytes；
- max source/proto bytes；
- table array/hash entry；
- stack slots；
- compilation tokens/AST/instructions；
- instruction/native work/finalizer budget；
- timeout/cancellation。

但项目 README 也明确说明：**allocator-backed hard heap limit 尚未完整实现**。 

这意味着脚本即使没有违反某一个单项上限，仍可能通过大量小对象耗尽进程内存。

建议增加：

```cpp
struct LuaHeapPolicy {
    std::size_t hardLimitBytes;
    std::size_t softLimitBytes;
    std::size_t emergencyReserveBytes;
    std::size_t gcTriggerBytes;
};
```

分配路径必须原子执行：

```text
检查 category 配额
→ 检查 state 配额
→ 检查 shard 配额
→ 预占 accounting
→ allocator
→ 失败则回滚 accounting
```

建议采用分层预算：

```text
Process
  └── Service
       └── Actor Shard
            └── Script Generation
                 └── Module
                      └── Invocation
```

并把 YanLua 的执行指标回写给 `ExecutionCell`：

```text
consumed instructions
consumed native work
allocated bytes
peak heap bytes
GC work
suspended coroutine bytes
host boundary bytes
effect bytes
```

这样 ExecutionCell 的 `workTokensPerTurn` 才能真正和脚本成本统一，而不是两套互不知情的预算体系。

---

# 十一、面向游戏开发增加“严格语义配置”，不要直接破坏 Lua 5.1

建议同时维护两个语言配置：

```text
Lua51Compat
YanGameStrictV1
```

`Lua51Compat`：

- 尽可能兼容 Lua 5.1；
- 用于第三方库和兼容测试；
- 保留传统行为。

`YanGameStrictV1`：

- int64；
- 禁止隐式全局变量；
- 标准库只读；
- 模块环境隔离；
- 禁止 number/string 隐式转换；
- 禁止不确定性系统 API；
- 严格 Host capability；
- 精确的超时、取消和内存预算；
- 可回放的时钟和 RNG；
- 禁止带外副作用；
- 强制模块返回明确的 export table。

语言配置必须写入 Bundle：

```cpp
LanguageProfileVersion languageProfile;
```

避免某次升级改变数值、table 或协程语义后，旧脚本被新 VM 按新规则运行。

---

# 十二、让脚本尽量成为“状态 + 事件 → Effect”

YanGameServer 已有 `EffectRuntime`、shadow comparison、ReplayCompatibilityContext，并在回放记录中保存 module epoch、script epoch、时钟、RNG、输入、状态快照和 Effect。 

建议把脚本业务模型进一步收敛成：

```lua
function on_message(state, event, ctx)
    return {
        effects = {
            Effect.UpdatePlayer(...),
            Effect.SendMessage(...),
            Effect.ScheduleTimer(...),
        },
        state = newState,
    }
end
```

脚本不要直接：

```lua
db.update(...)
network.send(...)
redis.set(...)
```

而是生成 Effect，由宿主统一：

1. 校验；
2. 授权；
3. 限流；
4. 持久化；
5. 发送；
6. 记录回放。

这样会同时解决：

- shadow 执行不能产生真实副作用；
- 热更 candidate 可以安全试运行；
- 脚本异常不会产生一半成功的事务；
- Replay 可以比较 Effect hash；
- Capability 更容易治理；
- 测试可以直接断言 EffectBatch。

对于必须等待结果的操作，则走：

```text
Script → AwaitRequest → Host → ResumeValue → Script
```

而不是直接执行带外副作用。

---

# 推荐实施顺序

## 第一个里程碑：语义正确性

优先完成：

```text
真正 int64
强类型游戏 ID
数值边界测试
Lua51Compat / YanGameStrictV1
```

这是当前最紧急的一步。

## 第二个里程碑：资源治理

完成：

```text
hard heap limit
memory category
ExecutionCell 与 YanLua 预算统一
GC pause/heap/alloc metrics
```

## 第三个里程碑：通用异步 ABI

把当前 Profile 特例抽象为：

```text
dispatch
suspend
resume
cancel
deadline
continuation
```

并把 C++ `Task` 与 Lua coroutine 放到同一 Actor continuation 模型中。

## 第四个里程碑：离线编译和 Bundle

完成：

```text
yanlua-compiler
bytecode verifier
signed bundle
compiler/runtime/host API compatibility
生产环境 bytecode-only
```

## 第五个里程碑：代际热更

让现有 `ModuleBundleRuntime` 真正管理：

```text
YanLuaGeneration
active/candidate/retiring
state migration
shadow/canary
epoch reference
```

## 第六个里程碑：开发体验与性能

最后再做：

```text
类型声明
lint/LSP
buffer/vector
fastcall
inline cache
AOT/JIT
```

---

# 最适合立即启动的三个 PR

### PR 1：`YanLua Exact Integer`

增加真正的 `int64` Value、C API、字节码常量和算术语义，同时覆盖 `2^53`、`INT64_MAX`、溢出和 table key 测试。

### PR 2：`Generic Script Continuation`

引入统一的 `ScriptStep`、`ScriptSuspended` 和 `ScriptContinuationId`，先把现有 PlayerProfile 流程迁移过去。

### PR 3：`YanLua Module Generation Adapter`

实现：

```text
YanLuaBundleVerifier
YanLuaBundlePreloader
YanLuaGeneration
```

让 `ModuleBundleRuntime` 接管加载、切换、迁移、回滚和旧代回收。

---

最终最合理的技术定位不是“另一个 Luau”，而是：

> **一个兼容 Lua 5.1、具备精确游戏数据类型、Actor 原生调度、结构化并发、能力安全、资源预算、Effect 驱动、确定性回放和代际热更能力的游戏服务器脚本运行时。**

这条路线会让 YanLua、game-net-core 和 YanGameServer 既高度协同，又保持长期可独立演进。