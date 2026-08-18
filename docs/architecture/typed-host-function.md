---
status: current
verified_against: include/luax/Host.hpp; include/luax/Isolate.hpp; src/luax/host_internal.hpp; src/luax/runtime.cpp; src/core/function.hpp; src/vm/vm_call.cpp; src/vm/state/execution_state.cpp; tests/contract/luax_host_function_contract.cpp; tests/contract/compile_fail/unsafe_host_callback.cpp; tools/verify_m3_host_function_contract.py; tests/packaging/consumer/luax_main.cpp
last_checked: 2026-08-19
applies_to: LUX-300 typed product HostFunction boundary
---

# Typed HostFunction 边界

`LUX-300` 将 Luax 产品路径的原生回调冻结为纯 C++23 合同：

```cpp
Result<HostStep>(HostCallContext&, std::span<const ValueView>)
```

`HostFunction` 是 move-only 类型。`HostCallContext` 由 Runtime 创建，宿主不能自行构造、复制或移动；当前只公开稳定的绑定名和参数数量，不提供 VM state、栈索引、GC pointer 或无类型上下文。公开头不出现 `lua_State`、`lua_CFunction`、`extern "C"` 或 `void*`。

## 注册与所有权

宿主先通过 `Isolate::compile` 创建带独立环境的 module，再用 `registerHostFunction(module, name, callback)` 写入该 module 的局部绑定，最后调用 module initializer。注册返回带 runtime/isolate/module/function generation 的 `FunctionHandle`；module unload 后，该句柄稳定变为 `stale_handle`。

绑定名不能为空、不能超过 `maxExportNameBytes`，也不能覆盖环境中已经存在的绑定。Host binding 与脚本导出共享 `maxFunctionsPerModule` 句柄容量。回调由对应 VM `Function` 独占，在 module/Isolate/Runtime 生命周期内由 GC root 保活。

## 参数与结果

VM 在调用回调前把脚本参数转换为一次调用期内拥有的 `OwnedValue`，再向宿主暴露 `ValueView` span。当前允许 `nil`、`boolean`、`integer`、`number`、`string` 和已注册的 `TaggedScalar`；table、function、userdata 和 thread 在进入宿主前返回 `unsupported_value`。`ValueView` 不能逃逸回调；需要保留的数据必须显式复制。

当前 `HostStep` 只表达 `completed` 和 detached result vector。每个结果在写回 VM 前再次验证类型；`TaggedScalar` 必须存在于 Runtime 的不可变注册表且 payload 符合 bit width。结构化 suspend/continuation 属于 M6，`LUX-300` 不用特殊整数或隐式栈形状伪装尚未实现的异步能力。

`maxArguments`、`maxArgumentStringBytes`、`maxResults` 和 `maxResultStringBytes` 同时约束 public call 与 script/Host 内部边界。诊断受 `maxDiagnosticBytes` 限制。它们是边界预算，不替代 M4 的 allocator-backed heap/native-work ledger。

## 错误与重入

回调返回的 `Error` 会保留 `ErrorCode`、phase、stop reason、module、location、cause 和 budget；只有可变文本按诊断上限截断。宿主抛出的 `std::exception` 统一转换为 `internal_error/execution/runtime_fault`，异常不会越过公开 `Result` 边界。

Runtime 持锁执行 VM，因此同一 Runtime 的公开 API 不能从 Host callback 重入。所有入口在尝试加锁前检查 callback 活动状态，并稳定返回 `invalid_state`；这同时避免递归进入 VM 和自锁。callback target 的 capture 析构也在同一门禁内执行，避免 module/Isolate 清理期间由用户析构代码重入自锁。跨线程调用仍优先返回 `wrong_thread`。未来 continuation completion 必须走 owner queue，不得把该门禁改成递归锁。

## 产品与兼容路径

`Luax::Host` 已从 interface target 变为拥有 `src/luax/host.cpp` 的静态产品组件；`Luax::Runtime` 公开链接它。`luax_vm` 以 `LUA_CPP_LEGACY_C_ABI=0` 编译，产品 `Function` 和 dispatch 不包含 `CFunction/ApiCFunction` 调用分支。

YanLua 的 `lua_core`/shared 兼容目标暂以 `LUA_CPP_LEGACY_C_ABI=1` 保留旧回调、C API 和标准库，供尚未完成的 `LUX-303`–`LUX-306` 迁移与差分使用。`LUX-301` 已完成产品 `integer`、`bit32`、strict base、math、string 和 table 的 [typed-frame 批次](typed-standard-library-frames.md)，`LUX-302` 已完成 [typed source/binary I/O](typed-byte-io.md)；coroutine/package/debug/io/os 分别等待 continuation、动态模块、observer 或 capability owner。因此这些产品切片完成不等于 M3 的仓库级零 C ABI Gate 已关闭。

## 可执行证据

- 配置期负向编译证明接收 raw pointer 的 callback 不能构造 `HostFunction`。
- 运行契约覆盖 move-only capture、module initializer 调用、直接/脚本 typed round-trip、完整结构化错误、异常归一化、聚合类型拒绝、tag 注册/位宽校验、四类边界预算、重复绑定、错误线程、调用期/析构期重入和卸载后句柄失效。
- 安装消费测试通过 `find_package(Luax)`、`Luax::Runtime` 注册并调用 typed Host function。
- 静态架构契约检查公开头、产品/兼容宏分流、VM dispatch、具体 Host target 和负向 fixture。
