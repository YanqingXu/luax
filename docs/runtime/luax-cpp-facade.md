---
status: current
verified_against: include/luax/; src/common/lua_types.hpp; src/common/owned_types.hpp; src/luax/hierarchical_memory_resource.cpp; src/luax/memory_budget_group.cpp; src/luax/runtime.cpp; src/luax/host_internal.hpp; src/luax/byte_io_internal.hpp; src/luax/cli_main.cpp; src/runtime/binary_chunk.cpp; src/runtime/execution_policy.hpp; src/stdlib/; src/vm/vm.cpp; src/vm/vm_call.cpp; CMakeLists.txt; cmake/LuaxConfig.cmake.in; examples/luax_embedding.cpp; tests/contract/luax_runtime_facade.cpp; tests/contract/luax_host_function_contract.cpp; tests/contract/luax_typed_integer_stdlib_contract.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tests/contract/luax_typed_byte_io_contract.cpp; tests/contract/luax_execution_control_contract.cpp; tests/contract/luax_memory_resource_contract.cpp; tests/contract/verify_luax_cli.py; tests/contract/luax_public_types_contract.cpp; tests/packaging/consumer/; tools/verify_m1_facade_contract.py; tools/verify_m3_host_function_contract.py; tools/verify_m3_typed_stdlib_contract.py; tools/verify_m3_typed_byte_io_contract.py; tools/verify_m3_execution_control_contract.py; tools/verify_m4_hierarchical_memory_contract.py; tools/verify_m3_no_c_abi_contract.py; tools/verify_m3_internal_trampoline_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py
last_checked: 2026-10-19
applies_to: M1 Luax C++23 public host boundary
---

# Luax C++23 门面合同

M1 建立的 façade 现由 M5 分为 compiler-free production `Luax::Runtime` 与允许可信源码编译的显式 `Luax::DevelopmentRuntime`。公开头只位于 `include/luax`，不暴露 `luax::core` 内部命名空间、C ABI、VM state、栈索引、GC pointer 或 `void*`。产品目标从经审计的内部源码构建独立组件；旧 `lua_core`/`LuaCpp::Lua` 兼容目标已由 `LUX-305` 删除。

## 生命周期

1. `Runtime::create(RuntimeConfig)` 在调用线程创建唯一 runtime identity，并验证所有配置上限。
2. `Runtime::createIsolate()` 分配或复用一个带 generation 的 Isolate slot；创建线程成为所有 VM 操作的固定 owner。
3. `Isolate::compile` 与 `loadBytecode` 只在 `Luax::DevelopmentRuntime` 中启用；production target 会在读取 provider 前稳定拒绝 source/raw LUX3。
4. production `Isolate::loadBundle` 依次验证 signature/key、九组 compatibility、epoch/language 与 bounded LUX3，全部成功后才发布 module。完整合同见 [Production signed-Bundle Runtime](../architecture/production-bundle-runtime.md)。开发目标的 typed source/raw-bytecode 合同见 [Typed byte-I/O](../architecture/typed-byte-io.md) 与 [LUX3 格式](../architecture/frozen-bytecode-format.md)。
5. `Isolate::registerHostFunction(module, name, callback)` 可在初始化前向该 module 环境绑定 move-only typed callback，并返回不可伪造的 `FunctionHandle`；回调合同与剩余边界见 [Typed HostFunction](../architecture/typed-host-function.md)。
6. `Isolate::call(module/function, arguments, ExecutionOptions)` 为该次顶层调用启动独立 limits/deadline/observer 窗口；无 options overload 使用默认无限窗口。初始化后可用 `findFunction(module, name)` 从 module 环境取得不可伪造的 `FunctionHandle`。完整合同见 [Typed execution control](../architecture/typed-execution-control.md)。
7. 调用将有界 `ValueView` 参数复制进调用帧，并把支持的结果从 VM 对象图分离为 `OwnedValue`。不同 module 的环境和导出互不可见；`executionSnapshot()` 在 callback 外读取上一窗口计量。
8. owner 可预先取得弱生命周期 `CancellationHandle`，只有它能跨线程发出单向 atomic cancellation；其他 façade 操作仍为 owner-thread only。
9. `unload`、`close` 和 `shutdown` 释放 function/module roots 并推进相应 generation。旧 module/function handle 随即稳定返回 `stale_handle`，cancellation handle 失效且迟到请求成为 no-op。
10. `Runtime` 析构要求发生在 owner thread；析构后的 `Isolate`/handle 可继续作为普通 C++ 值存在，但不能再进入 VM。

除 `CancellationHandle::requestCancellation()` 外，公开运行时操作均为 owner-thread only。错误线程调用在接触 VM 前返回 `wrong_thread`，不会改变 Isolate 状态。

## 值与错误

当前 `OwnedValue` 是从 VM 分离的有界值，覆盖 `nil`、`boolean`、`integer`、`number` 和 `string`。`ValueView` 是非拥有观察者；不得比被观察的 `OwnedValue` 活得更久。调用期间 runtime 会同步读取视图，不保存其地址。table、function、userdata 和 thread 结果会返回 `unsupported_value`，不会泄漏内部地址。

公开预期失败统一返回 `Result<T>`/`Status`。`ErrorCode` 和 `ErrorPhase` 是程序判断依据；message 受 `maxDiagnosticBytes` 限制，仅供诊断。语法错误同时携带 source/line/column。VM fault、资源错误、owner 违规与 stale handle 不依赖字符串解析区分。M2 进一步把整数溢出、有损混合数值转换和整数除零直接映射为 `integer_overflow`、`precision_loss` 和 `division_by_zero`，不解析 message 文本。

`LUX-300` 允许 typed Host callback 接收同一组 scalar view 并返回 detached values。回调返回的结构化 `Error` 会保留 code/phase/stop reason/module/location/cause/budget；抛出的异常统一转成 `internal_error`。同一 Runtime 从 callback 重入公开 API 会在加锁前返回 `invalid_state`，不会递归进入 VM 或死锁。

## 当前资源边界

`RuntimeConfig` 直接限制 Isolate 数、每 Isolate module/function 数、源码 byte/piece、字节码 byte/piece、chunk/export name 字节、参数数量、参数字符串总字节、返回值数量、返回字符串总字节和诊断字节。每次 `call` 还可限制 instruction/native work 和 monotonic deadline，并以 typed observer/cancellation 停止。它们仍不等于 M4 的 allocator-backed hard heap limit、GC assist 或阻塞外部操作抢占；当前切片不能据此宣称可在生产进程内运行恶意或不可信源码。

## 公共短类型

`<luax/Types.hpp>` 提供仅依赖标准库的公共短类型集合：

- `usize/isize`、`i8/i16/i32/i64`、`u8/u16/u32/u64`、`f32/f64`、`CharPtr` 和 `StrView` 分别对应标准大小、固定宽度整数、浮点、字符指针及字符串视图类型。
- `Str`、`Vec<T>`、`HashMap<K, V>`、`HashSet<T>`、`Map<K, V>` 和 `Set<T>` 对应标准字符串及容器；容器别名保留标准库的可选分配器、哈希、相等比较和排序比较参数及其默认值。
- `Opt<T>`、`Arr<T, N>`、`Var<T...>`、`Span<T, N>` 对应 `std::optional`、`std::array`、`std::variant`、`std::span`；`Span` 默认使用动态长度。
- `Expect<T, E>`、`Unexpect<E>` 对应 `std::expected`、`std::unexpected`，保留泛型错误类型，构造显式指定错误类型。
- `Ptr<T>`、`WPtr<T>`、`UPtr<T, Deleter>` 对应 `std::shared_ptr`、`std::weak_ptr`、`std::unique_ptr`；`UPtr` 的删除器默认为 `std::default_delete<T>`，仅统一类型拼写，不改变对象或控制块的分配方式。
- `Func<Signature>`、`Atom<T>`、`Mtx` 和 `SLock<Mutexes...>` 对应 `std::function`、`std::atomic`、`std::mutex` 和 `std::scoped_lock<Mutexes...>`；`SLock` 支持零个、一个或多个互斥锁类型。

该头自包含，也可通过 `<luax/luax.hpp>` 使用。公共短类型只在 `luax` 中定义；解释器内部统一位于 `luax::core`，通过父命名空间查找直接使用 `i64`、`StrView`、`Opt`、`Str`、`Vec` 等公共名称，无需重复别名或逐项转发。公共 `Str/Vec/HashMap/HashSet/Map/Set` 使用标准分配器，`UPtr` 使用标准默认删除器。

内部计费容器在 `src/common/owned_types.hpp` 中明确命名为 `OwnedStr/OwnedVec/OwnedHashMap/OwnedHashSet/OwnedMap/OwnedSet`，保留创建时的分配器快照；拥有型对象直接使用带定制删除器的 `LuaOwnedPtr`。`LuaOStringStream` 与 `makeStr/integerToStr/makePtr` 也在该内部头中，继续使用快照分配器。`src/common/lua_types.hpp` 包含该头，仅补充运行时类型和前向声明，不再遮蔽公共短类型。

`src/` 中可等价替换的标准类型使用公共短名；依赖模板参数推导的构造表达式、分配器适配器的底层定义、第三方源码和少量独立轻量声明保留标准拼写。源码门禁将显式 `luax::` 短名按标准底层类型检查，公共容器不会因此被误判为内部计费容器。

CLI 和共享 SDK 可使用公共别名，现有业务接口保持不变。Debugger 的资源类型复用既有 `MemoryResource`，其 `DebugAllocator` 不变。
这不改变数值精度、容器布局、错误优先级或公开 API 与 ABI。CLI 仍只消费公开头。

## 开发期 CLI

安装目标 `luax` 只包含公开头并链接 `Luax::DevelopmentRuntime`。它支持 `-e`、脚本文件或 stdin，以及通过 `--entry` 调用 module-local 函数；`--nil`、`--bool`、`--integer`、`--number` 和 `--string` 产生公开 API 的 typed arguments。源码读取上限为 1 MiB，usage/input/runtime failure 分别返回 64/66/1；它是开发工具，不进入生产服务链接图。

## 验证

- 静态扫描拒绝公开头中的 C ABI、内部 include、内部命名空间和无类型指针，并验证产品源码所有权中没有 `src/api`、`src/lib` 或 `src/debugger`。LUX-307 又把无 allowlist 的符号检查扩展到七个构建组件、CLI、typed embedding 及 installed SDK，并增加纯 C 负向消费；见 [zero C ABI gate](../architecture/zero-c-abi-gate.md)。
- 配置期负向编译证明宿主不能用 raw identity/slot/generation 构造 `ModuleHandle` 或 `FunctionHandle`。
- 配置期负向编译同时证明 raw-pointer callback 不能构造 `HostFunction`；M3 运行合同覆盖注册、typed 往返、错误、tag、预算、重入和卸载失效。
- 配置期负向编译还证明 raw-pointer reader/writer 不能构造 provider/sink；LUX-302 typed contract、LUX-500 exact LUX3 header/integer/buffer contract、verifier 与安装消费覆盖 typed 源码和 verified bytecode 往返。迁移期双向 differential 已随旧兼容图删除。
- 配置期负向编译证明 raw-pointer observer 不能构造 `ExecutionObserver`；LUX-303 运行与安装合同覆盖 limits/snapshot、typed safepoint、observer failure/reentry、跨线程 cancellation 和 teardown。
- 配置期负向编译证明 `lua_Alloc` 风格函数指针不能配置产品 allocator；LUX-304 建立 owned C++ `MemoryResource`，LUX-401 在其上覆盖跨 Runtime process/service、shard/generation/module/invocation hard limit、事务回滚、重试和关闭归零。
- 运行合同覆盖所有公开入口的错误线程调用、跨 Runtime/Isolate、module 隔离、typed argument、卸载、Isolate close、Runtime shutdown/destruction 和 generation 失效。
- typed runtime、语言语义、标准库、byte-I/O、execution 与 memory contracts 直接锁定当前产品行为；迁移期 Lua C API differential 已删除。
- CLI 契约覆盖 inline/file、typed entry、missing symbol、syntax/usage 分类和版本输出；静态扫描同时保证 CLI 不越过公开边界。
- 安装测试先在 `LuaCpp` 尚未加载时 exact-prefix 查找 `LuaxConfig.cmake`，验证七个具体组件目标、独立依赖图和普通 include 优先级，再链接 `Luax::Runtime`、注册 typed Host function 并执行安装后的 `luax`。
- Windows `dumpbin` 与 Linux 优先 `llvm-nm` 检查最终 `luax`，拒绝 `lua_*`、`luaL_*`、`luaopen_*` 和 `luau_*` 符号。

M1–M5 的相应门禁已经关闭；`LUX-506/507` 已完成 production Runtime 去 compiler、signed-Bundle gate 以及 loader/verifier hardening。coroutine/package/debug/io/os 继续等待各自 continuation、动态模块、observer 或 capability owner。
