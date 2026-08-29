# Luax

Luax 是面向大型在线游戏服务器的 C++23 脚本语言与运行时。项目源自 YanLua，并选择性吸收
Luau 的整数、沙箱、资源治理和工具链经验；它不依赖 YanLua 或 Luau 运行库，也不再提供 Lua
C ABI。

当前定位是 `0.1 Core Preview`，首个集成候选固定为 `v0.1.0-rc.1`。M0–M6 与
`Luax::Bind` 已有远端验证基线；YanGameServer `c58d176` 已远端承载 M7 真实适配、M8
热更/Effect/Replay、M9 TCP 纵向链路及历史 MySQL 8.4.11/8.4.12 重基线，并生成成功
exact-SHA 制品。当前集成输入已改为 client/server 统一 MySQL 8.4.9；该新输入仍需重新生成
exact-SHA 证据。最终 Luax RC pin、签名授权、长时 fuzz/soak、性能和观察证据仍未完成。
因此本仓库可以用于开发期脚本执行和集成候选验证，但尚不生产就绪，也不宣称 `v1.0.0` 稳定发布。
长期方向见 [goal.md](goal.md)，当前执行任务、依赖和完成口径见 [plan.md](plan.md)。

## 当前能够完成什么

| 能力 | 当前可用方式 |
|---|---|
| 脚本语言 | Lua 5.1 主体语义、闭包、table、metatable、coroutine，以及版本化的 `Lua51CompatV1` / `YanGameStrictV1` profile |
| 精确游戏数据 | 独立的 `integer` 与 `number`；`PlayerId`、`ActorId` 等完整 `uint64_t` 通过 `TaggedScalar` 保真，不经过 `double` |
| C++ 嵌入 | `Runtime` / `Isolate` / module-local function / typed value / protected `Result` 调用，不使用 VM 栈或 `lua_State` |
| Host API | 手写 `HostFunction`，或用 `Luax::Bind` 绑定函数、Lambda、确定性重载、多返回值、`Result` / `Status` 和强类型值 |
| Host 对象 | 通过带 type、generation、owner shard、module epoch 和 capability 的句柄绑定 class；不暴露裸指针或通用 `shared_ptr` |
| 异步执行 | `dispatch / suspend / resume / cancel`、`AwaitRequest`、deadline、跨 turn 预算继承和单赢家终态 |
| 资源治理 | Isolate/module/value/Host/Continuation 数量限制，分层 heap hard limit，指令/native work/GC/deadline 预算及指标快照 |
| 生产加载 | compiler-free `Luax::Runtime` 只加载签名且兼容的 LUXB Bundle；源码和 raw LUX3 会 fail closed |
| 发布与热更 | 可达 YanGameServer 候选覆盖 active/candidate/retiring generation、shadow、rollback、Effect、Replay 和真实 TCP 链路；远端关闭证据尚未形成 |
| 离线工具 | `luax`、`luaxc`、`luax-bytecode`、`luax-bundle`、`luax-api-gen`、`luax-lint` |

## 构建与测试

要求 CMake 3.20+ 和 C++23 编译器。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Windows 多配置生成器：

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

主要构建选项：

| 选项 | 默认值 | 含义 |
|---|---:|---|
| `LUA_CPP_BUILD_TOOLS` | `ON` | 构建 CLI、artifact/Host API/lint 工具与 C++ embedding example |
| `LUA_CPP_BUILD_TESTS` | `ON` | 构建并注册 Luax contract tests |
| `LUA_CPP_BUILD_FUZZERS` | `OFF` | 使用 Clang 构建六个纯 C++ libFuzzer target |
| `LUA_CPP_SANITIZER` | 空 | `address`、`undefined` 或 `thread` |
| `LUA_CPP_ENABLE_COVERAGE` | `OFF` | 启用 Clang source-based coverage |

## 用例一：从命令行执行脚本

`luax` 是链接 `DevelopmentRuntime` 的开发与迁移工具，可以执行源码、调用 module-local 入口，并从
命令行传入有明确类型的参数。每个返回值输出一行。

```bash
luax -e 'return 20 + 22'
# 42

luax -e 'return "hello, " .. "Luax"'
# hello, Luax

luax -e 'function add(a, b) return a + b end return true' \
  --entry add --integer 20 --integer 22
# 42
```

参数还支持 `--nil`、`--bool true|false`、`--number` 和 `--string`。生产服务不应通过该 CLI
现场编译源码，而应使用后文的签名 Bundle 流程。

## 用例二：在 C++ 中编译并调用可信源码

源码编译只属于开发工具、测试和离线构建，因此消费方必须链接 `Luax::DevelopmentRuntime`：

```cmake
find_package(Luax 0.1 CONFIG REQUIRED)
target_link_libraries(my_script_tool PRIVATE Luax::DevelopmentRuntime)
target_compile_features(my_script_tool PRIVATE cxx_std_23)
```

```cpp
#include <luax/Runtime.hpp>

int main() {
    auto runtime = luax::Runtime::create();
    if (!runtime) return 1;

    auto isolate = (*runtime)->createIsolate();
    if (!isolate) return 2;

    auto module = isolate->compile("return integer.add(20, 22)", "=example");
    if (!module) return 3;

    auto result = isolate->call(*module);
    if (!result || result->values.size() != 1) return 4;

    const auto* value = result->values[0].integerIf();
    if (value == nullptr || *value != 42) return 5;

    if (!isolate->close()) return 6;
    return (*runtime)->shutdown() ? 0 : 7;
}
```

更完整的可执行示例见 [examples/luax_embedding.cpp](examples/luax_embedding.cpp)，其中还演示了
module-local function、手写 typed `HostFunction` 和 memory ledger。

## 用例三：用 `Luax::Bind` 暴露普通 C++ 函数

`Luax::Bind` 把普通函数或 Lambda 降低为同一套 `HostFunction`，自动执行严格参数解码、返回值编码、
错误传播和 Host 边界计费。下面代码接续前一个用例中的 `isolate`：

```cpp
#include <luax/bind/Bind.hpp>

auto module = isolate->compile(R"lua(
    function add(left, right)
        return host_add(left, right)
    end
    return true
)lua", "=bind-example");
if (!module) return 1;

auto hostAdd = isolate->registerHostFunction(
    *module,
    "host_add",
    luax::bind::function([](std::int64_t left, std::int64_t right) {
        return left + right;
    }));
if (!hostAdd || !isolate->call(*module)) return 2;

auto add = isolate->findFunction(*module, "add");
if (!add) return 3;

auto sum = luax::bind::callAs<std::int64_t>(
    *isolate, *add, std::int64_t{20}, std::int64_t{22});
if (!sum || *sum != 42) return 4;
```

使用 Bind 时同时链接运行时和 header-only 绑定组件：

```cmake
target_link_libraries(my_script_tool PRIVATE Luax::DevelopmentRuntime Luax::Bind)
```

常用返回形式已经覆盖：

```cpp
auto pair = luax::bind::function([](std::int64_t value) {
    return std::tuple{value + 1, std::string("owned")};
});

auto checked = luax::bind::function([](std::int64_t value)
                                        -> luax::Result<std::int64_t> {
    if (value < 0) {
        return std::unexpected(luax::Error(
            luax::ErrorCode::invalid_argument,
            luax::ErrorPhase::execution,
            "value must be non-negative"));
    }
    return value;
});

auto selected = luax::bind::overload(
    [](std::int64_t value) { return value + 1; },
    [](std::string value) { return value + "!"; });
```

重载选择由值种类、类型标签和无损转换等级决定，与注册顺序无关；同分候选返回
`ambiguous_overload`，不会采用 first-match。

## 用例四：保真传递完整 `uint64_t` 领域 ID

领域 ID 不应伪装为浮点数或普通整数。Host 定义强类型并把唯一公开扩展点
`ValueCodec<T>` 映射到稳定的 `TypeTag`：

```cpp
#include <luax/bind/Bind.hpp>

struct PlayerId {
    std::uint64_t bits = 0;
};

inline constexpr luax::TypeTag playerIdTag{0x504c4159U, 1};

constexpr PlayerId playerIdFromBits(std::uint64_t bits) noexcept {
    return PlayerId{bits};
}

constexpr std::uint64_t playerIdBits(const PlayerId& value) noexcept {
    return value.bits;
}

template <>
struct luax::bind::ValueCodec<PlayerId>
    : luax::bind::TaggedScalarCodec<
          PlayerId, playerIdTag, playerIdFromBits, playerIdBits> {};

luax::RuntimeConfig config;
config.taggedScalarTypes.push_back({playerIdTag, "Game.PlayerId", 64});

auto echoPlayer = luax::bind::function([](PlayerId id) { return id; });
```

这样 `0xffffffffffffffff` 可以从 Host 到脚本再返回且 bit-exact。把 `ActorId` 传给接收
`PlayerId` 的函数会返回类型错误；ID 也不会获得无意义的算术能力。

## 用例五：发布只读 Host namespace

可以在 module 初始化前把常量和函数按业务域组成只读 namespace。注册是事务性的：名称重复或
描述非法时，整个 namespace 都不会部分发布。

```cpp
luax::HostNamespace messages("Message");
messages.add(luax::HostNamespaceEntry::constant(
    "LoginRequest", luax::OwnedValue::integer(1001)));
messages.add(luax::HostNamespaceEntry::constant(
    "LoginResponse", luax::OwnedValue::integer(1002)));

auto registered = isolate->registerHostNamespace(*module, std::move(messages));
if (!registered) return 1;
```

脚本可以读取 `Message.LoginRequest`，但不能修改 namespace。函数型 entry 同样可以放入
namespace：

```cpp
luax::HostNamespace database("db");
database.add(luax::HostNamespaceEntry::function(
    "load_player",
    luax::bind::function([](PlayerId id) { return id; })));
```

句柄型 class binding 还支持 factory、只读 field、property 和 method，并在调用时验证类型、owner、
generation、module epoch 与 capability。完整模型见
[Bind handle classes](docs/architecture/bind-handle-classes.md)。

## 用例六：挂起并在 Actor owner 上恢复异步调用

Host 函数可以返回批准的 `AsyncReturn<T>`，产生中立的 `AwaitRequest`，而不是在 owner thread 上
阻塞 I/O：

```cpp
auto module = isolate->compile(R"lua(
    function wait_and_add()
        local value = wait_value(1000)
        return integer.add(value, 1)
    end
    return true
)lua", "=async-example");
if (!module) return 1;

auto waitValue = luax::bind::function(
    [](std::int64_t delayNanoseconds)
        -> luax::bind::AsyncReturn<std::int64_t> {
        return luax::bind::AsyncReturn<std::int64_t>(
            luax::AwaitRequest{
                luax::TimerAwait{static_cast<std::uint64_t>(delayNanoseconds)}},
            0);
    });

auto registered = isolate->registerHostFunction(
    *module, "wait_value", std::move(waitValue));
if (!registered || !isolate->call(*module)) return 2;
```

Actor owner 使用统一执行面处理挂起和恢复：

```cpp
auto function = isolate->findFunction(*module, "wait_and_add");
if (!function) return 3;

auto step = isolate->dispatch(*function);
if (!step) return 4;

if (auto* pending = std::get_if<luax::ExecutionSuspended>(&*step)) {
    // 把 pending->request 交给 timer/RPC/repository adapter。
    // 完成线程只投递数据；回到 Actor owner queue 后才能恢复 VM。
    const std::array completion{luax::TransferValue::integer(41)};
    auto resumed = isolate->resume(pending->continuation, completion);
    if (!resumed) return 5;
}
```

超时、关闭、外部取消或旧 generation 到达时，owner 也可以调用
`isolate->cancel(pending->continuation)`。网络/RPC/数据库完成线程不得直接调用 `resume` 或进入 VM。

## 用例七：限制一次执行并读取资源指标

每次调用可以设置指令、native work、finalizer 和 wall-clock deadline；Runtime 还可以限制 Host
参数/结果、Await、Continuation、module 和分层内存预算。

```cpp
luax::ExecutionOptions options;
options.limits.instructionBudget = 100'000;
options.limits.nativeWorkBudget = 10'000;
options.limits.deadline =
    std::chrono::steady_clock::now() + std::chrono::milliseconds(5);

auto result = isolate->call(
    *function, std::span<const luax::ValueView>{}, std::move(options));
if (!result && result.error().code() == luax::ErrorCode::resource_limit) {
    // error.stopReason() 可区分 instruction/native-work/deadline 等终止原因。
}

auto metrics = isolate->metricsSnapshot();
if (metrics) {
    const auto liveBytes = metrics->memory.generation.liveBytes;
    const auto gcWork = metrics->gc.totalWorkUnits;
    const auto activeContinuations = metrics->continuation.activeContinuations;
}
```

配置 generation hard limit 的示例：

```cpp
luax::RuntimeConfig config;
config.memory.generation.softLimitBytes = 48 * 1024 * 1024;
config.memory.generation.hardLimitBytes = 64 * 1024 * 1024;
config.memory.generation.emergencyReserveBytes = 512 * 1024;
```

指标快照和所有 VM 操作一样受 owner-thread 约束，适合在 `ExecutionCell` turn 边界采样。

## 用例八：生成、检查并签名生产 Bundle

开发期源码先离线编译为确定性的 LUX3，再构建并签名 LUXB。工具使用 create-new 语义，不会静默
覆盖已有产物。

```bash
luaxc --profile strict --chunk-name @combat \
  -o combat.lux combat.lua

luax-bytecode --verify-only combat.lux
luax-bytecode --digest-only combat.lux
luax-bytecode --disassemble combat.lux
```

Bundle 流程：

```text
luax-bundle build --source combat.lua --bytecode combat.lux \
  --public-key release.pub --epoch 42 --profile strict \
  --bundle-hash HEX --bytecode-hash HEX --compiler-hash HEX \
  --runtime-hash HEX --language-hash HEX --host-api-hash HEX \
  --capability-hash HEX --state-hash HEX --effect-hash HEX \
  -o combat.unsigned.luxb

luax-bundle inspect combat.unsigned.luxb
luax-bundle sign --secret-key release.seed \
  -o combat.luxb combat.unsigned.luxb
luax-bundle verify --public-key release.pub combat.luxb
```

这里每个 `HEX` 都是部署流水线给出的 64 字符十六进制 SHA-256 identity，不是随意占位值。生产服务
链接 `Luax::Runtime`，配置相同的 public key、epoch、language profile 和九组 compatibility identity
后调用 `Isolate::loadBundle`。签名错误、payload 篡改、profile/Host API/capability/state/effect 不兼容，
或 verifier 拒绝都会在 module 发布前失败。详细字段见
[signed Bundle tools](docs/architecture/signed-bundle-tools.md) 和
[production Bundle Runtime](docs/architecture/production-bundle-runtime.md)。

当前 `--runtime-hash` 使用 canonical `RuntimeV1` SHA-256
`ca3f5185c8563d10a25ec08b4b3fdf838bc7e764cfc774b5f09d09babe8dde30`；该描述组合了
`CostModelV1` SHA-256 `10db39ea399f5ee45d0b2038fccf24af58a3db25befa6eaff7d1ac548b342745`。
`python tools/verify_cost_model_identity.py --root . --print-json` 会从冻结描述与计费源码清单复算二者。

```cmake
target_link_libraries(my_game_server PRIVATE Luax::Runtime Luax::Bind)
```

`Luax::Runtime` 不包含 Compiler/Ast/DevelopmentRuntime；生产服务不能临时切回源码编译。

## 用例九：从同一 Host schema 生成文档并执行 lint

宿主可以从 canonical binding descriptor 生成版本化 `.luaxapi` schema，再让同一份 schema 驱动声明、
编辑器补全、Markdown API 文档和 capability lint：

```text
luax-api-gen --format declarations -o host.decl host.luaxapi
luax-api-gen --format completions -o host-completions.json host.luaxapi
luax-api-gen --format markdown -o host-api.md host.luaxapi

luax-lint --api host.luaxapi \
  --capability Network --capability Effect player.lua
```

lint 当前检查真实 strict-profile 语法错误、隐式 global、禁止 API、非确定性源、未处理 async、ID
算术和 capability 越权。它提供部署前反馈，但不会替代 Runtime 的 `TaggedScalar`、capability 和资源
门禁。schema 格式见
[Host API tooling 与 strict lint](docs/architecture/host-api-tooling-and-strict-lint.md)。

## 当前产品边界

- 公开接口只位于 `include/luax`，以 `Runtime`、`Isolate`、`ModuleHandle`、`FunctionHandle`、
  `ValueView`、`OwnedValue`、`HostFunction`、`ExecutionOptions` 和 `MemoryResource` 为核心。
- Developer SDK 导出 10 个 `Luax::*` 组件：静态
  `Common/Ast/Bytecode/Bundle/VM/Compiler/Host/Runtime/DevelopmentRuntime`，以及 header-only `Bind`。
- `Luax::DevelopmentRuntime` 用于可信源码、CLI、离线工具和测试；`Luax::Runtime` 是 compiler-free
  生产目标，只接受经过签名与兼容性验证的 Bundle。
- 不安装 `lua.h`、`lauxlib.h`、`lualib.h`、`lua_runtime.h`，不导出 `LuaCpp::*`、`lua_core`
  或共享 C API。
- 不支持 `lua_State` 栈式嵌入、`luaopen_*` 动态 C 模块或 Lua C 扩展二进制兼容。
- Luax Core 不实现网络、数据库、Actor scheduler 或游戏业务对象；这些职责通过 YanGameServer adapter
  与 `AwaitRequest` / Effect contract 接入。

零 C ABI 的实现与发布证据见
[zero C ABI gate](docs/architecture/zero-c-abi-gate.md)。

## 当前验证

- Windows MSVC 与 Linux GCC/Clang 的 CMake/CTest；
- public/install header 隔离和组件链接图；
- build-tree 与 installed SDK 的 `dumpbin`/`nm` C ABI 符号扫描；
- typed Host、Bind、标准库、byte-I/O、execution control、memory resource 与语言语义合同；
- parser、bytecode verifier、typed bytecode load、typed stdlib 参数、GC lifecycle、Bundle loader 六个
  fuzz boundary；
- `luax-api-gen` 的 Host declaration/completion/API 文档与 `luax-lint` strict/capability 门禁；
- 有限 64 MiB generation hard limit 的 Luax raw performance report，以及会重新下载并独立重算
  YanGameServer 5 组同机 base/head 的 Integration RC performance evidence verifier；
- 会按 run ID 独立复核 YanGameServer/Luax/game-net-core 三 SHA、259,200 秒时长、十分钟资源
  checkpoint、前后故障矩阵和 shutdown 全归零的 Integration RC endurance evidence verifier；
- 安装后在源码树外 `find_package(Luax)`、编译、链接和运行；
- release archive/SBOM/checksum/manifest 的 fail-closed 验证，以及从已核验 YanGameServer
  artifact 导出、证据 digest 绑定并在发布后逐字节复验的独立 compiler-free service tar；
- 正式 service tar 的签名公钥/Bundle/capability 字节授权门禁，以及重新下载 Release、复核新 72 小时
  endurance/性能/nightly/rollback/缺陷记录的三天观察 evidence verifier。

## 尚未完成

M7–M10 与发布治理尚未关闭。当前已验证的 YanGameServer `c58d176` 候选已经实现 YanLua
production composition 切换、代际热更、Effect/Replay 和真实 TCP 链路，但不能替代以下门禁：

- exact-SHA 六个 fuzz target 各 600 秒；
- 24 小时 candidate 和 72 小时 Integration RC endurance 的 exact-main 远端制品（72 小时 runner、
  workflow、双层 verifier 和发布资产绑定已在本地候选实现，但短时 smoke 不计）；
- 原生 Ubuntu GCC 14/Clang Release 安装消费与 sanitizer 证据；
- language throughput 10%、Host p99 15%、TCP→script→reply p99 10% 的可下载 exact-SHA
  same-runner performance artifact；
- 来自 YanGameServer remote-main exact SHA、通过 required-equivalent 聚合、可重新下载且物理不携带
  Compiler 的 production service artifact；
- 替换仓库内 Integration 签名 fixture、完成受保护环境授权，并实际运行 RC 发布和三天观察期。

这些门禁完成前，不发布或宣称 `v1.0.0`。

## 来源与许可

- YanLua：<https://github.com/YanqingXu/lua>
- Luau：<https://github.com/luau-lang/luau>
- YanGameServer：<https://github.com/YanqingXu/YanGameServer>
- game-net-core：<https://github.com/YanqingXu/game-net-core>

固定上游提交和逐项来源记录见 [upstream/manifest.json](upstream/manifest.json)、
[upstream/porting-ledger.md](upstream/porting-ledger.md) 与
[upstream/luau-feature-matrix.md](upstream/luau-feature-matrix.md)。项目使用 MIT License；第三方归属
见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
