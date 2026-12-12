# Luax

Luax 是面向大型在线游戏服务器的独立脚本语言与运行时，使用 C++23 实现。项目源自 YanLua，
并持续研究 Lua 各版本及 Luau 的语言、运行时和工具链设计；它不依赖 YanLua 或 Luau 运行库，
也不提供 Lua C ABI。

## 项目目标

**Luax 的目标是吸收 Lua 各版本的优秀特性，摒弃不适合自身使用场景的历史设计，并创造方便、
实用的新特性。它不以兼容某一个或任意一个 Lua 版本为目标。**

- **选择吸收**：根据表达能力、正确性、性能和实现成本，采纳适合 Luax 的语言与运行时设计，
  保留简洁的语法、闭包、table 和元表等有用机制，不受某一 Lua 版本的特性集合约束。
- **主动取舍**：按 Luax 自身语义约束隐式行为和运行风险，例如严格配置拒绝隐式全局写入、
  有损数值混算和修改只读标准库；历史接口的存在不构成 Luax 必须保留它的理由。
- **独立创新**：围绕游戏逻辑和宿主开发体验设计便利能力，让精确数据、类型化绑定、结构化异步、
  资源预算和工具链共同服务于易用、可控的脚本开发。

长期目标是让复杂游戏逻辑能够安全、精确、可观测地运行，并支持 Actor 调度、代际热更和确定性
回放。Luax 持有自己的语言规范、值语义、宿主 API、字节码格式与演进节奏。技术说明见
[文档索引](docs/index.md)，版本验收要求见 [发布清单](docs/release/release-checklist.md)。

## 当前状态

RuntimeV2 已补齐 Luax 仓库内的本地业务参考宿主：签名 Bundle、资料 Await、奖励 Effect、精确响应、
跨代回放及热更/回滚。P6 补齐本地 owner 非阻塞调度、有界实例池、同玩家串行、有限请求去重和
并发事件回放。P7 补齐通用执行步骤、多轮 Await、独立等待准入、本地 Repository/Timer 路由与
按轮并发记录 v2；本地 Linux/Windows 动态合同已运行。新增 detached binary codec、descriptor catalog 和 AST lint；本轮状态为
**已实现／待验证**。构建见 [参考宿主](docs/architecture/game-reference-host.md)，
并发演示见 [示例入口](examples/game_reference/README.md)。

当前定位是 `0.1 Core Preview`，首个集成候选固定为 `v0.1.0-rc.1`。M0–M6 与
`Luax::Bind` 已有远端验证基线；YanGameServer `c58d176` 已远端承载 M7 真实适配、M8
热更/Effect/Replay、M9 TCP 纵向链路及历史 MySQL 8.4.11/8.4.12 重基线，并生成成功
exact-SHA 制品。当前集成输入已改为 client/server 统一 MySQL 8.4.9；该新输入仍需重新生成
exact-SHA 证据。最终 Luax RC pin、签名授权、长时 fuzz/soak、性能和观察证据仍未完成。
因此本仓库可以用于开发期脚本执行和集成候选验证，但尚不生产就绪，也不宣称 `v1.0.0` 稳定发布。

## 当前支持的特性

Luax 只有一套自身语言语义，编译器、VM、Runtime 与 CLI 使用相同规则。完整规范见
[Luax 语言语义](docs/architecture/language-semantics.md)。

### 语言与标准库

| 特性 | 当前行为 |
|---|---|
| 核心语言 | 词法作用域、局部函数、递归、闭包与 upvalue、变参、多返回值、短路表达式，以及条件、数值/泛型 `for`、`while`、`repeat` 控制流 |
| table 与元表 | 序列/键值字段、遍历、精确整数键，以及 `__index`、`__newindex`、运算符、比较、调用和字符串转换等元方法；支持方法调用与原型式对象组合 |
| 精确数值 | 独立的 64 位有符号 `integer` 和浮点 `number`；大于 `2^53` 的整数仍保持精确，整数算术溢出与有损混算明确报错，整数循环不会在边界回绕 |
| 整除与位操作 | `//` 与 `__idiv`；`integer` 提供有明确区别的截断/floor 除法和余数、比较、位运算等；`bit32` 提供 32 位位运算、移位、旋转与位字段操作 |
| 产品标准库 | 类型化 base、`math`、`string`、`table`、`integer`、`bit32` 和 `buffer`；支持受保护调用、排序、模式处理与确定性随机数，按 Luax 的参数和返回值语义执行 |
| 数据处理扩展 | `utf8` 严格码点处理、`json` 精确整数与明确容器映射、`codec` Hex/Base64/Base64URL，以及独立可重放的 `random` 流 |
| 时间、日志与诊断 | `time` 精确毫秒和纯 UTC 转换、`log` 结构化日志、只读 `debug.info/traceback` 与错误栈帧；时钟和日志后端需要模块显式授权 |
| 二进制 buffer | 创建、复制、填充和字符串转换；按固定小端格式读写多种宽度的整数及浮点值，所有访问检查类型与边界 |
| 模块环境 | 模块隔离、只读标准库和受保护 Host 绑定；拒绝隐式全局写入与通过 `_G` 越权修改，顶层 `function name(...)` 可显式导出模块函数 |
| 垃圾回收 | 自动管理脚本对象、闭包捕获值、字符串和循环引用；通过 Runtime 指标读取 GC 工作量、完成周期及回收对象数 |

数值规则见 [integer runtime semantics](docs/architecture/integer-runtime-semantics.md)，
标准库与模块规则见 [typed standard-library frames](docs/architecture/typed-standard-library-frames.md)
和 [safe environments / buffers](docs/architecture/safe-module-environments-and-buffers.md)。

首批 7 个扩展库已经实现：

| 库 | 主要接口与边界 |
|---|---|
| `debug` | `info`、`traceback`；最多 32 帧，模块边界截断与路径脱敏，不开放变量修改或 registry |
| `time` | `now_ms`、`parse_utc`、`format_utc`；精确 Unix 毫秒，固定 UTC 文本，不包含 sleep |
| `log` | `debug`、`info`、`warn`、`error`；最多 32 个标量字段，非阻塞提交，丢弃计数由 Host 读取 |
| `utf8` | `validate`、`len`、`char`、`codepoint`、`codes`、`offset`；严格 UTF-8，以字节定位、码点计数 |
| `json` | `encode`、`decode`、`array`、`object`、`null`；保留 int64 精度、浮点身份及空容器种类 |
| `codec` | Hex、Base64、Base64URL 编解码；编码返回 string，解码返回 buffer，严格检查填充与尾位 |
| `random` | `new`、`number`、`integer`、`clone`；独立 SplitMix64 流，不影响 `math.random` |

生产宿主在模块首次执行前通过 `configureStandardServices` 配置 `ClockProvider` / `LogSink`；
成功配置后不可替换。`time.now_ms()` 在每次 call/dispatch/resume 执行片段内缓存首次结果，
包括错误。纯 UTC 转换不需要时钟授权。JSON 默认限制输入/输出各 1 MiB、深度 32、4096 个节点，
仍受内存和 native-work 预算约束。JSON 用于通用数据交换，领域 ID 等特殊类型需要显式转换。
完整参数、资源和失败语义见 [标准库扩展契约](docs/architecture/standard-library-v2.md)。

后续 **规划中，尚未实现**：`collections`、`task`、受控 `module`、强类型 `serde`、`math3d`，
以及授权文件工具。可信本地开发交互调试器现由相邻的 [LuaxDebugger](../LuaxDebugger/README.md)
提供源码断点、单步和只读检查；它不开放生产宿主远程接入。标准库后续迭代
不替代当前 RC 的远端发布与集成关闭证据。

### 宿主、执行与工具链

| 特性 | 当前可用方式 |
|---|---|
| C++ 嵌入 | `Runtime` / `Isolate`、模块函数、typed value 和受保护的 `Result` 调用，不需要操作 VM 栈或 `lua_State` |
| 强类型游戏数据 | `PlayerId`、`ActorId` 等完整 `uint64_t` 通过 `TaggedScalar` 保真，不经过 `double`；不同领域类型隔离，并拒绝无意义运算 |
| Host API 与 Bind | 手写 `HostFunction`，或通过 `Luax::Bind` 绑定函数、Lambda、确定性重载、多返回值、`Result` / `Status` 和强类型值 |
| Host 对象 | 通过带 type、generation、owner shard、module epoch 和 capability 的句柄绑定 class；访问前校验，不暴露裸指针或通用 `shared_ptr` |
| 结构化异步 | 通过 Host/AwaitRequest 与 `dispatch / suspend / resume / cancel` 挂起和恢复；支持 deadline、跨 turn 预算继承及单赢家终态，调度由宿主承担 |
| 资源治理 | Isolate/module/value/Host/Continuation 数量限制，分层 heap hard limit，指令/native work/GC/deadline 计量与预算控制，以及指标快照 |
| 编译与加载 | 开发期由 `DevelopmentRuntime` 编译源码；LUX3 字节码经过有界验证，compiler-free `Luax::Runtime` 的生产入口只加载签名且身份匹配的 LUXB Bundle |
| 离线工具 | `luax`、`luaxc`、`luax-bytecode`、`luax-bundle`、`luax-api-gen`、`luax-lint`，覆盖脚本执行、编译、制品检查、签名、Host API 生成和检查 |
| 开发调试 | [LuaxDebugger](../LuaxDebugger/README.md) 通过本地 DAP 与 VS Code 扩展提供源码断点、单步、栈帧及只读变量检查；使用 DevelopmentRuntime，旧 debugger 工作区保持退役 |
| 精确记录 | `Luax::Host` 的 LXT detached value 编码，保留整数、浮点位模式、TypeTag、完整 uint64 ID、buffer 与规范容器 |
| Host 开发产物 | `HostApiCatalog` 由注册 descriptor 导出 schema v2，生成 capability/兼容 hash、声明、补全、文档和 mock；lint 使用 parser/AST |
| 本地业务宿主 | `luax-game-reference` 提供有界并发、同玩家串行、有限请求去重、奖励提交、并发事件回放、shadow、激活、回滚和旧 continuation 保留 |

当前结构化异步使用 Luax 自己的 Continuation 合同；脚本层未发布传统 `coroutine` 库。模块与
生产加载通过 Runtime 和 Bundle 完成，文件、网络、进程等外部操作由宿主能力授权，不以补齐
传统 `require/package/io/os` 接口为前提。

发布与热更方面，可达 YanGameServer 集成候选覆盖 active/candidate/retiring generation、shadow、
rollback、Effect、Replay 和真实 TCP 链路；这些集成场景的远端关闭证据尚未形成。

### 特性验证原则

测试以 **Luax 当前支持的功能特性与自身语义** 为基准，核对预期结果、类型、错误、资源边界及
生命周期。已支持的功能应覆盖独立行为和复杂组合；主动禁止的行为应验证正确拒绝；规划中的
功能单独记录，不将某版 Lua 的接口缺席视为 Luax 缺陷。

可执行证据包括 [语言组合测试](tests/contract/luax_language_semantics_contract.cpp)、
[精确数值与领域 ID 边界](tests/contract/luax_m2_boundary_matrix.cpp)、
[模块和 buffer 测试](tests/contract/luax_sandbox_buffer_contract.cpp)、
[结构化异步测试](tests/contract/luax_structured_continuation_contract.cpp)
及 [tests/contract](tests/contract/) 中的各功能合同。测试范围与证据要求见
[testing strategy](docs/testing/testing-strategy.md)。

## 构建与测试

要求 CMake 3.20+ 和 C++23 编译器。

GitHub 托管的 Windows Server 2025 和 Ubuntu 24.04 x64 执行日常 CI、同仓 PR 检查和长时间 fuzz。
24 小时长稳测试、正式发布和 RC 观察使用自托管 runner。发布平台仍为 Windows x64 和
WSL2 Ubuntu 24.04 x64。队列、工具链和复现方法见 [CI 与本地复现](docs/testing/local-ci.md)。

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

CLI 自动安装标准库并注入系统时钟和异步 stderr 日志后端。
C++ Runtime 使用相同语言语义，时钟和日志后端由宿主显式提供；开发工具可使用 `makeDevelopmentStandardServices()`。

```bash
luax -e 'return 20 + 22'
# 42

luax -e 'return "hello, " .. "Luax"'
# hello, Luax

luax -e 'function add(a, b) return a + b end return true' \
  --entry add --integer 20 --integer 22
# 42

luax examples/standard_libraries.lua
# JSON → UTF-8 → 编解码 → 随机流 → 日志与诊断的组合示例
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
luaxc --chunk-name @combat \
  -o combat.lux combat.lua

luax-bytecode --verify-only combat.lux
luax-bytecode --digest-only combat.lux
luax-bytecode --disassemble combat.lux
```

Bundle 流程：

```text
luax-bundle build --source combat.lua --bytecode combat.lux \
  --public-key release.pub --epoch 42 \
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
链接 `Luax::Runtime`，配置相同的 public key、epoch、language version 和九组 compatibility identity
后调用 `Isolate::loadBundle`。签名错误、payload 篡改、language/Host API/capability/state/effect 不兼容，
或 verifier 拒绝都会在 module 发布前失败。详细字段见
[signed Bundle tools](docs/architecture/signed-bundle-tools.md) 和
[production Bundle Runtime](docs/architecture/production-bundle-runtime.md)。

当前 `--runtime-hash` 使用 canonical `RuntimeV2` SHA-256，该描述组合了 `CostModelV2`
与 `StandardLibraryV2`。运行 `python tools/verify_cost_model_identity.py --root . --print-json`
读取并核验当前三个哈希。冻结的 v1 描述保留为历史证据，新 Runtime 拒绝 v1 策略和 Bundle；
LUX3 字节码格式不变。迁移流程见 [Runtime V2 identity](docs/compatibility/runtime-v2.md)。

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

lint 当前检查真实 Luax 语法错误、隐式 global、禁止 API、非确定性源、未处理 async、ID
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
- Luax Core 的同机五组交替性能采样、主机空闲检查、原始结果独立重算与报告归档，使用方式见
  [性能对照](benchmarks/README.md#luax-core-五组对照)；本机报告不替代跨仓 RC 性能制品；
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
