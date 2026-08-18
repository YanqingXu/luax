---
status: historical
verified_against: src/lua.h; src/api/lapi.cpp; src/runtime/runtime_services.hpp; src/runtime/execution_policy.hpp; src/runtime/sandbox_policy.hpp; src/runtime/native_module_registry.hpp; src/runtime/native_module_registry.cpp; src/core/string_pool.hpp; src/vm/state/global_state.hpp; src/vm/state/global_state.cpp; src/vm/state/lua_state.hpp; src/vm/state/lua_state.cpp; src/gc/garbage_collector.hpp; src/gc/gc_strategy.hpp; src/gc/gc_sweep.cpp; src/vm/vm_dispatch_strategy.hpp; src/vm/vm.cpp; src/main.cpp; src/repl.cpp; src/bytecode/bytecode_main.cpp; src/compiler/parser/parser.hpp; src/compiler/codegen/codegen.hpp; src/vm/vm.hpp; tests/compatibility/public_native_module.c; tests/compatibility/public_native_module_host.cpp; tests/unit/vm/test_runtime_services.cpp; tests/unit/vm/test_vm_dispatch.cpp; tests/unit/gc/test_gc.cpp; tests/unit/api/test_lua_c_api.cpp
last_checked: 2026-07-23
applies_to: LUX-305 前的 EngineContext/RuntimeServices 兼容实现；不描述当前 Luax 产品边界
---

# 运行时服务（Runtime Services）

> 历史说明：本页记录的是 LUX-305 前的 YanLua 兼容实现。原生模块 registry、C API host、
> 旧 CLI 和对应测试已删除；当前可消费边界以 `include/luax`、
> [Luax product targets](../architecture/luax-product-targets.md) 与
> [C API removal](../architecture/c-api-removal.md) 为准。内部 trampoline 已由
> [LUX-306](../architecture/internal-trampoline-removal.md) 删除。

`RuntimeServices` 是一个小型显式依赖束：

```cpp
struct RuntimeServices {
    GlobalState& globalState;
    StringPool& strings;
    GarbageCollector& gc;
    VM::DispatchStrategy* dispatchStrategy;
};
```

它刻意保持轻薄。主要可执行路径现在创建 owning `EngineContext`，而 `GlobalState::getInstance()` 和旧有的 `GarbageCollector::getInstance()` 保留为旧式重载和测试的兼容垫片。新增的编译器、VM、标准库和 GC 路径接收它们使用的服务，而非在每个调用点访问单例。VM 执行可接收可选的分发策略用于测试或教学 switch/table 分发差异；GC 执行通过回收器访问活跃的 `GCStrategy`。

## 为什么存在

项目正在从隐式全局访问向显式运行时边界迁移。`RuntimeServices` 为此迁移提供了窄第一步：

- parser/codegen 入口点可共享同一字符串池
- VM 执行可以是上下文感知的
- VM 分发可使用默认的 `SwitchDispatch` 或注入的 `TableDispatch`
- CLI 工具可创建一个服务束并传递它
- GC 清除在移除驻留字符串时显式接收相关的 `StringPool&`
- GC 策略选择保持在 `RuntimeServices.gc` 之后
- 测试可断言边界而无需进行大规模所有权重写

## 当前使用者

| 使用者 | 路径 |
|---|---|
| 解释器应用 | `src/main.cpp` |
| REPL | `src/repl.cpp` |
| 字节码工具 | `src/bytecode/bytecode_main.cpp` |
| Parser 重载 | `src/compiler/parser/parser.hpp`, `src/compiler/parser/parser.cpp` |
| CodeGenerator 构造函数 | `src/compiler/codegen/codegen.hpp`, `src/compiler/codegen/codegen.cpp` |
| VM execute 重载 | `src/vm/vm.hpp`, `src/vm/vm.cpp`, `src/vm/vm_entry.cpp` |
| 标准库调用点 | `src/lib/baselib.cpp`, `src/lib/debuglib.cpp`, `src/lib/packagelib.cpp`, `src/lib/stringlib.cpp`, `src/lib/tablelib.cpp` |
| 测试 | `tests/unit/vm/test_runtime_services.cpp` |

## 当前契约

- `RuntimeServices::fromSingletons()` 是兼容构造函数。
- `RuntimeServices(GlobalState&, VM::DispatchStrategy* = nullptr)` 从该全局状态派生字符串池和回收器。
- `RuntimeServices(GlobalState&, StringPool&, GarbageCollector&, VM::DispatchStrategy* = nullptr)` 用于显式装配。
- `dispatchStrategy == nullptr` 表示 VM 执行使用 `VM::defaultDispatchStrategy()`。
- 它不拥有服务，其生命周期不得超过引用的运行时对象。

## Owning EngineContext

`EngineContext` 是 `RuntimeServices` 的所有权对应物：

```cpp
class EngineContext {
public:
    RuntimeServices services(VM::DispatchStrategy* dispatch = nullptr);
    GlobalState& globalState();
    StringPool& strings();
    GarbageCollector& gc();
    NativeModuleRegistry& nativeModules();
    ExecutionPolicy& executionPolicy();
    SandboxPolicy& sandboxPolicy();
    ExecutionCancellationHandle cancellationHandle();
};
```

每个上下文拥有：

- 独立的 `StringPool`
- 独立的 `GlobalState`
- 由该全局状态拥有的 `GarbageCollector`
- 由该全局状态拥有的 `NativeModuleRegistry`
- 由该全局状态拥有、供所有 LuaState/coroutine 共享的 `ExecutionPolicy`
- 由该全局状态拥有、控制库暴露与文件/进程/原生模块能力的 `SandboxPolicy`
- 在该全局状态内创建的注册表、基础类型元表、保留字符串、元方法名称和主线程簿记

`LuaState::newState(EngineContext&)` 在该上下文内创建主状态。一个 `EngineContext` 同时只允许
一个根 `LuaState`；第二次根创建抛出 `RuntimeError`，coroutine 必须从该根状态派生。根状态
销毁后会释放上下文的主线程槽，允许同一上下文创建替代根。回归测试覆盖二次创建拒绝、强制
GC 保持原根、关闭释放以及随后重建。测试还断言两个上下文将相同文本驻留为不同的
`GCString` 对象，且这些字符串属于不同的回收器。

## Owner-thread 合同

`GlobalState` 在构造时固定当前线程为 runtime owner，身份在整个生命周期内不可转移或重新绑定。`EngineContext` 的服务访问器、`RuntimeServices` 构造、VM 公开入口和 Lua C API 必须在该线程调用；可抛入口在读取或修改可变状态前抛出 `RuntimeOwnerThreadError`。预先取得的 `RuntimeServices` 只是非 owning 引用束，不能授权其他线程进入 VM。

关闭异常边界的 API 不传播该异常，也不改动栈：`lua_checkstack` 返回 `0`，`lua_pcall`/`lua_cpcall`/`lua_resume` 和 load API 返回 `LUA_ERRRUN`，`lua_trynewthread` 返回 `nullptr`，`lua_dump` 返回 `1`。foreign-thread `lua_close` 是无操作；宿主仍须回到 owner thread 关闭 State。若 owning `EngineContext`/`GlobalState` 最终在其他线程析构，运行时以 `std::terminate` fail-fast，避免在错误线程执行 GC、finalizer 或模块卸载。

唯一支持的跨线程操作是 owner 预先取得 `ExecutionCancellationHandle`，并由外部线程调用其原子 `requestCancellation()`；handle 不能超过 context 生命周期。长期运行的 owner-thread 原生 callback 在有界工作切片之间调用项目扩展 `lua_checkexecution`，以观察该请求和 monotonic deadline；该轮询不消费 Lua instruction budget，也不能替代阻塞调用自己的中断机制。直接调用内部 `LuaState`/GC/编译器辅助函数不属于公开嵌入合同，也不提供绕过线程约束的兼容承诺。完整合同见 [ExecutionPolicy](execution-policy.md)，脚本能力边界见 [SandboxPolicy](sandbox-policy.md)。

## 原生模块生命周期

`package.loadlib` 不再使用进程级静态 handle map，而是通过当前 `GlobalState::getNativeModules()` 获取 context-owned registry：

- 同一 context 内按规范化完整路径只取得一个 OS lease；sandbox 禁止原生模块时，新加载会在触碰 OS loader 前失败；
- 不同 context 分别取得 lease，因此一个 context 关闭不会使另一个 context 的函数指针失效；
- registry 在 `GlobalState` 中声明于 GC 之前，按 C++ 逆序析构规则晚于 GC 销毁，保证所有可能保存模块函数指针的 `Function` 先释放；
- 最后一个 context 释放 lease 后才卸载模块；Windows 当前进程的 `GetModuleHandle` 是 borrowed handle，不调用 `FreeLibrary`；
- POSIX 使用 `RTLD_LOCAL`，不把模块符号扩散到全局解析空间。

当前策略没有 eager unload 或 hot reload：只要 context 存活，已取得的 handle 就保持有效。独立纯 C fixture 只包含公开 `lua.h`，分别由 `lua_app`、纯公开 API embedding executable 和双-context 生命周期 host 加载；测试覆盖 missing file/open、missing symbol/init、一个 context 关闭后另一个继续调用，以及最后一个关闭后的实际卸载/重新加载。

隔离的是 registry cache、OS lease、Lua registry state 和关闭路径，不是动态库的 C static storage。两个并存 context 通常会由 OS loader 映射到同一模块实例，因此进程静态变量仍可共享；需要完全隔离的模块状态必须存入 `lua_State` registry 或宿主 context。模块 cache 元数据和 OS loader 分配也不计入 Lua heap hard-limit 声明，详见 [内存合同](memory-contract.md)。

## 隔离与兼容边界

`EngineContext` 现已被 `lua_app` 和 `lua_bytecode` 可执行入口点使用。一些 VM/编译器兼容重载和旧测试仍有意使用 `RuntimeServices::fromSingletons()`。对于新的隔离测试和新的嵌入面，优先使用 `EngineContext`；仅在调用者契约要求保留旧行为时才使用 `fromSingletons()`。

## 已文档化的单例例外

当前 `src/` 单例引用是有意的兼容或空上下文回退：

| 路径 | 例外说明 |
|---|---|
| `src/runtime/runtime_services.hpp` | 定义 `RuntimeServices::fromSingletons()` 作为旧式构造函数。 |
| `src/vm/state/global_state.*` | 拥有已弃用的单例访问器和默认构造函数垫片。 |
| `src/gc/garbage_collector.cpp` | 拥有已弃用的旧式 GC 访问器和用于仅回收器测试的独立字符串池回退。 |
| `src/vm/state/lua_state.cpp` | 无参 `LuaState::create()` / `newState()` 保留为旧式单例垫片；`newState(EngineContext&)` 是隔离路径。 |
| `src/vm/vm*.cpp` | 无服务的 VM 重载保留旧调用点；接收服务的重载是现代路径。 |
| `src/compiler/codegen/codegen.cpp` | `StringPool*` 构造函数保持旧测试和工具源码兼容；接收服务的构造函数是首选。 |
| `src/core/metatable.cpp` | 无 `LuaState*` 的重载回退到单例全局元表用于旧式辅助函数。 |
| `src/gc/gc_finalize.cpp`, `src/gc/gc_weak.cpp` | 没有 owning `GlobalState` 的回收器实例仅在旧式/测试回收器中使用单例。 |

新的生产或隔离测试应优先使用 `EngineContext`，避免扩大兼容单例的依赖面。official suite 的 C++ 脚手架为每个门禁创建独立上下文，因此用例隔离不依赖清理全局 singleton。
