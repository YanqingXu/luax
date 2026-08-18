---
status: current
verified_against: include/luax/Memory.hpp; include/luax/Runtime.hpp; include/luax/Isolate.hpp; src/runtime/lua_allocator.hpp; src/runtime/runtime_services.hpp; src/luax/runtime.cpp; src/vm/state/lua_state.hpp; src/vm/state/lua_state.cpp; src/core/gc_object.hpp; src/gc/garbage_collector.hpp; src/gc/garbage_collector.cpp; tests/contract/luax_memory_resource_contract.cpp; tests/contract/luax_memory_resource_differential.cpp; tests/contract/compile_fail/unsafe_memory_resource.cpp; tools/verify_m3_memory_resource_contract.py
last_checked: 2026-08-19
applies_to: LUX-304 product allocation boundary
---

# Typed C++ memory resource 与 Isolate 预算账本

## 结论

`LUX-304` 已关闭产品 Host 配置中的 allocator callback 缺口。Host 通过 `RuntimeConfig::memoryResource`
提供一个拥有型 `std::shared_ptr<luax::MemoryResource>`；`MemoryResource` 是标准 C++
`std::pmr::memory_resource` 的 Luax 名称，不携带函数指针、用户数据或 `lua_Alloc` ABI。空资源使用进程的
`std::pmr::new_delete_resource()`。每个 Isolate 都在上游资源之上创建独立的 hard-limit ledger，因此共享同一个
Host resource 的多个 Isolate 仍拥有互不混淆的用量和拒绝记录。

这一步完成的是 M3 的类型化产品分配边界，不是 M4 的全进程 allocator-backed hard heap limit。
`LUX-400` 仍需盘点所有 façade、Runtime 元数据、诊断和第三方临时分配；`LUX-401` 仍需实现
process/service/shard/generation/module/invocation 分层预算、soft limit 和 emergency reserve。

## 公共合同

```cpp
using MemoryResource = std::pmr::memory_resource;

struct RuntimeConfig {
    std::shared_ptr<MemoryResource> memoryResource;
    MemoryLimits isolateMemory;
};

Result<MemorySnapshot> Isolate::memorySnapshot() const noexcept;
```

- `Runtime` 取得 `shared_ptr` 的共同所有权，资源至少存活到最后一个关联 Isolate 分配全部归还。
- `MemoryLimits::heapBytes` 是每个 Isolate 的独立 hard limit；`unlimited` 是默认值，零是合法的 fail-closed 策略。
- snapshot 公开 `hardLimitBytes/liveBytes/peakBytes`、成功分配、释放、失败、hard-limit 拒绝以及最近一次拒绝的请求量和拒绝时 live bytes。
- snapshot 只允许 owner thread 读取，且 Host、byte-I/O 或 execution observer callback 中的重入会返回 `invalid_state`。
- Host resource 的分配异常在 Isolate 创建、编译、加载或执行边界归一化为
  `resource_limit + memory_limit`，不会穿过 `noexcept` façade。

## 当前计费域

产品 `EngineContext` 内部保留 `LuaAllocator` 作为迁移适配器，但它在产品模式只持有 C++ memory resource，
不持有 callback/user-data 配置。以下分配已经进入 per-Isolate ledger：

- 产品根 `LuaState`、协程状态、VM value stack 和 call stack；
- GC object block、字符串内容与驻留池、table/proto/function/upvalue/userdata；
- allocator-aware parser token/AST node/code generator buffer、私有 LUX2 reader/writer buffer；
- typed standard-library frame、临时 vector/string 和 GC worklist；
- allocator-aware 容器重新绑定产生的产品实现元数据。

对象块同时记录精确 size 和 alignment，归还时使用同一 C++ resource 合同。需要增长的旧 `realloc` 路径在
PMR 模式先分配 replacement，再复制并释放旧块；失败时旧指针和逻辑状态保持不变。由于 hard limit 约束真实
同时存活字节，这种事务性增长要求旧块与 replacement 的瞬时总量也必须有预算，绝不会为“逻辑净增长可容纳”
而暂时突破 `liveBytes <= hardLimitBytes`。

## 尚未计费的边界

以下内容不在 `LUX-304` 的 per-Isolate VM/compiler 账本中，不能借本任务宣称完整 heap hard limit：

- `RuntimeControl`、Runtime 的 isolate slot vector、`IsolateState` 外壳、module/function slot 元数据和 ledger 对象本身；
- 仍使用默认 allocator 的 AST payload、parser diagnostic、codegen 临时对象与其他尚未盘点的 compiler 辅助存储；
- façade 的 detached `OwnedValue/Error`、调用者拥有的 source/sink/callback 捕获与返回容器；
- Host 提供的 `MemoryResource` 实例自身及其实现元数据；
- OS、动态模块、调试器、未来 Continuation/Effect/Bundle 和第三方库的带外分配。

这些遗漏由 `LUX-400/401/406` 建立 allocation domain、分层 ledger 和 Host 边界计费后关闭。在此之前，
安全声明必须写成“支持的产品 VM/compiler allocation domain 有 per-Isolate hard limit”，不能写成“Luax 进程
所有内存均有硬上限”。

## 生命周期、失败与证据

- Isolate 的 ledger resource 先于 `EngineContext` 构造、晚于根状态和上下文析构；allocator snapshot 通过
  `shared_ptr` 保持 resource 有效，不会因编译临时值移动而悬空。
- 创建过程中任何分配失败都会销毁已构造成员并归还上游字节；零预算创建的错误包含 limit 为零的
  `BudgetSnapshot`。
- 编译 hard-limit 失败后，source/AST 临时存储回滚，live bytes 回到操作前值，Isolate 可按合同继续编译和执行。
- `luax_memory_resource_contract` 覆盖 owned resource 生命周期、ledger 精确性、hard limit、事务回滚、重试、
  wrong-thread/reentry、上游异常和关闭归零。
- `luax_memory_resource_differential` 对同一 corpus 比较 legacy `lua_Alloc` oracle 与产品 C++ resource 的结果，
  并要求两条路径关闭后各自归零。
- `unsafe_memory_resource.cpp` 证明四参数 raw allocator callback 不能赋给 `RuntimeConfig`。

legacy `lua_newstate(lua_Alloc, userData)` 仍只由兼容 `lua_core` 保留，供差分与已有 OOM corpus 使用；其声明和
实现受 `LUA_CPP_LEGACY_C_ABI` 隔离。`LUX-305` 将删除 C API、C consumer、shared export 和 legacy native
module loader；`LUX-306` 再删除 Function/trampoline 与剩余过渡布局。当前实现没有提前完成这些删除任务。
