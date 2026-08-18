---
status: provisional-m1
verified_against: include/luax/; src/luax/runtime.cpp; src/luax/cli_main.cpp; CMakeLists.txt; cmake/LuaxConfig.cmake.in; examples/luax_embedding.cpp; tests/contract/luax_runtime_facade.cpp; tests/contract/luax_facade_differential.cpp; tests/contract/verify_luax_cli.py; tests/packaging/consumer/luax_main.cpp
last_checked: 2026-08-18
applies_to: M1 Luax C++23 public host boundary
---

# Luax C++23 门面合同

M1 的首个产品切片提供独立静态目标 `Luax::Runtime`。公开头只位于 `include/luax`，不暴露 YanLua 内部命名空间、C ABI、VM state、栈索引、GC pointer 或 `void*`。过渡期目标私下链接 `LuaCpp::Lua` 实现；该依赖只用于 M3 前的实现迁移和差分验证，不是新宿主 API。

## 生命周期

1. `Runtime::create(RuntimeConfig)` 在调用线程创建唯一 runtime identity，并验证所有配置上限。
2. `Runtime::createIsolate()` 分配或复用一个带 generation 的 Isolate slot；创建线程成为所有 VM 操作的固定 owner。
3. `Isolate::compile(source, chunkName)` 在当前 M1 切片中原子完成编译与加载，为 module 创建独立环境，并返回只含 identity/slot/generation 的 `ModuleHandle`。
4. `Isolate::call(module, arguments)` 执行初始化 chunk；初始化后可用 `findFunction(module, name)` 从该 module 的环境取得不可伪造的 `FunctionHandle`。
5. `Isolate::call(function, arguments)` 将有界 `ValueView` 参数复制进调用帧，并把支持的结果从 VM 对象图分离为 `OwnedValue`。不同 module 的环境和导出互不可见。
6. `unload`、`close` 和 `shutdown` 释放 function/module roots 并推进相应 generation。旧 `ModuleHandle` 和 `FunctionHandle` 随即稳定返回 `stale_handle`。
7. `Runtime` 析构要求发生在 owner thread；析构后的 `Isolate`/handle 可继续作为普通 C++ 值存在，但不能再进入 VM。

除未来明确声明为线程安全的弱取消句柄外，公开运行时操作均为 owner-thread only。错误线程调用在接触 VM 前返回 `wrong_thread`，不会改变 Isolate 状态。

## 值与错误

当前 `OwnedValue` 是从 VM 分离的有界值，只覆盖 `nil`、`boolean`、`number` 和 `string`。`ValueView` 是非拥有观察者；不得比被观察的 `OwnedValue` 活得更久。调用期间 runtime 会同步读取视图，不保存其地址。table、function、userdata 和 thread 结果会返回 `unsupported_value`，不会泄漏内部地址。

公开预期失败统一返回 `Result<T>`/`Status`。`ErrorCode` 和 `ErrorPhase` 是程序判断依据；message 受 `maxDiagnosticBytes` 限制，仅供诊断。语法错误同时携带 source/line/column。VM fault、资源错误、owner 违规与 stale handle 不依赖字符串解析区分。

## 当前资源边界

`RuntimeConfig` 直接限制 Isolate 数、每 Isolate module/function 数、源码、chunk/export name 字节、参数数量、参数字符串总字节、返回值数量、返回字符串总字节和诊断字节。它们是 M1 API 边界，不等于 M4 的 allocator-backed hard heap limit。当前切片不能据此宣称可在生产进程内运行恶意或不可信源码。

## 开发期 CLI

安装目标 `luax` 只包含 `<luax/Runtime.hpp>` 并只链接 `Luax::Runtime`。它支持 `-e`、脚本文件或 stdin，以及通过 `--entry` 调用 module-local 函数；`--nil`、`--bool`、`--number` 和 `--string` 产生公开 API 的 typed arguments。源码读取上限为 1 MiB，usage/input/runtime failure 分别返回 64/66/1。旧 `lua_app` 仍承担尚未迁移的 REPL、标准库和兼容行为，并作为过渡期差分工具，不是 Luax 的宿主边界。

## 验证

- 静态扫描拒绝公开头中的 C ABI、内部 include、内部命名空间和无类型指针。
- 配置期负向编译证明宿主不能用 raw identity/slot/generation 构造 `ModuleHandle` 或 `FunctionHandle`。
- 运行合同覆盖所有公开入口的错误线程调用、跨 Runtime/Isolate、module 隔离、typed argument、卸载、Isolate close、Runtime shutdown/destruction 和 generation 失效。
- 同一 corpus 和同一 typed function call 同时通过 `Luax::Runtime` 与过渡期 Lua C API 执行并比较结果。
- CLI 契约覆盖 inline/file、typed entry、missing symbol、syntax/usage 分类和版本输出；静态扫描同时保证 CLI 不越过公开边界。
- 安装测试从独立 CMake 工程 exact-prefix 查找 `LuaxConfig.cmake`，只链接 `Luax::Runtime`，并执行安装后的 `luax`。

M1 后续仍需完成全目标图拆分、Host function/call frame、旧 CLI 剩余开发能力迁移、更多 compile-fail case，以及 Linux/Clang/TSan 证据。精确整数和领域 ID 属于 M2；彻底删除过渡 C ABI 属于 M3。
