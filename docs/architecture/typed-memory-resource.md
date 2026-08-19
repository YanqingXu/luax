---
status: current
verified_against: include/luax/Memory.hpp; include/luax/Metrics.hpp; include/luax/Runtime.hpp; include/luax/Isolate.hpp; src/runtime/allocation_domain.hpp; src/runtime/allocation_domain_resource.hpp; src/runtime/lua_allocator.hpp; src/runtime/runtime_services.hpp; src/luax/hierarchical_memory_resource.hpp; src/luax/hierarchical_memory_resource.cpp; src/luax/memory_budget_group.cpp; src/luax/runtime.cpp; src/vm/state/lua_state.hpp; src/vm/state/execution_state.cpp; src/core/gc_object.hpp; src/gc/garbage_collector.hpp; src/gc/garbage_collector.cpp; tests/contract/luax_memory_resource_contract.cpp; tests/contract/luax_resource_metrics_contract.cpp; tests/internal/luax_hierarchical_memory_contract.cpp; tests/contract/luax_allocation_inventory.json; tests/contract/compile_fail/unsafe_memory_resource.cpp; tools/verify_m3_memory_resource_contract.py; tools/verify_m4_allocation_domains.py; tools/verify_m4_hierarchical_memory_contract.py; tools/verify_m4_resource_metrics_contract.py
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
`LUX-400` 已在其上建立 Runtime/Compiler/Debugger allocation domain 身份和逐文件源码清单；`LUX-401` 又实现
process/service/shard/generation/module/invocation 分层预算、soft/hard limit 和 emergency reserve。清单中的
Runtime/Compiler/Debugger 默认路径已由 `LUX-402` 按 hard-limit 标准关闭；Host 边界仍由 `LUX-406` 计费。

## 公共合同

```cpp
using MemoryResource = std::pmr::memory_resource;

struct RuntimeConfig {
    std::shared_ptr<MemoryBudgetGroup> memoryBudget;
    std::shared_ptr<MemoryResource> memoryResource;
    MemoryLimits memory;
};

Result<MemorySnapshot> Isolate::memorySnapshot() const noexcept;
Result<MemoryLedgerSnapshot> Isolate::moduleMemorySnapshot(ModuleHandle) const noexcept;
Result<MemoryLedgerSnapshot> Isolate::lastInvocationMemorySnapshot() const noexcept;
```

- `Runtime` 取得 `shared_ptr` 的共同所有权，资源至少存活到最后一个关联 Isolate 分配全部归还。
- `MemoryBudgetLimits` 为每层定义 soft/hard/reserve；无限是默认值，零 hard limit 是合法的 fail-closed 策略。
- snapshot 公开每层 limit/live/peak/emergency、成功分配、释放、失败、soft crossing、hard/reserve 拒绝及最近请求。
- snapshot 只允许 owner thread 读取，且 Host、byte-I/O 或 execution observer callback 中的重入会返回 `invalid_state`。
- Host resource 的分配异常在 Isolate 创建、编译、加载或执行边界归一化为
  `resource_limit + memory_limit`，不会穿过 `noexcept` façade。

## 当前计费域

产品 `EngineContext` 内部保留 `LuaAllocator` 作为迁移适配器，但它在产品模式只持有 C++ memory resource，
不持有 callback/user-data 配置。以下分配已经进入 generation 及其父级账本，并在适用时进入 module/invocation：

- 产品根 `LuaState`、协程状态、VM value stack 和 call stack；
- GC object block、字符串内容与驻留池、table/proto/function/upvalue/userdata；
- allocator-aware parser token/AST node/code generator buffer、私有 LUX3 reader/writer 与 buffer-constant storage；
- typed standard-library frame、临时 vector/string 和 GC worklist；
- `IsolateState` 对象块、module/function slot vector 及其他 allocator-aware 产品实现元数据。

`LuaAllocator` 现携带 Runtime、Compiler 或 Debugger 域身份；parser/codegen 明确使用 Compiler 域，allocator-aware
ring trace 明确使用 Debugger 域。这些身份现在进入同一物理 resource 上的六层账本，详见
[hierarchical memory ledgers](hierarchical-memory-ledgers.md)；domain category 与 GC work 指标现已由
`LUX-403` 完成，见 [resource category 与 GC work 指标](resource-category-and-gc-metrics.md)。

对象块同时记录精确 size 和 alignment，归还时使用同一 C++ resource 合同。需要增长的旧 `realloc` 路径在
PMR 模式先分配 replacement，再复制并释放旧块；失败时旧指针和逻辑状态保持不变。由于 hard limit 约束真实
同时存活字节，这种事务性增长要求旧块与 replacement 的瞬时总量也必须有预算，绝不会为“逻辑净增长可容纳”
而暂时突破 `liveBytes <= hardLimitBytes`。

## 尚未计费的边界

以下内容不在 `LUX-304` 的 per-Isolate VM/compiler 账本中，不能借本任务宣称完整 heap hard limit：

- `RuntimeControl`、`RuntimeImpl`、Runtime 的 isolate slot vector 和 ledger/control block 对象本身；
- 仍使用默认 allocator 的 AST payload、parser diagnostic、codegen 临时对象与其他尚未盘点的 compiler 辅助存储；
- façade 的 detached `OwnedValue/Error`、调用者拥有的 source/sink/callback 捕获与返回容器；
- Host 提供的 `MemoryResource` 实例自身及其实现元数据；
- OS、动态模块、调试器、未来 Continuation/Effect/Bundle 和第三方库的带外分配。

这些遗漏已由 `LUX-400` 登记；`LUX-401` 已完成分层 ledger，`LUX-402` 已关闭受支持的内部默认分配路径，Host
边界计费仍由 `LUX-406` 关闭。安全声明必须写成“支持的产品 Runtime 路径有六层 hard limit”，不能写成“Luax
进程所有内存均有硬上限”。

## 生命周期、失败与证据

- Isolate 的 ledger resource 先于 `EngineContext` 构造、晚于根状态和上下文析构；allocator snapshot 通过
  `shared_ptr` 保持 resource 有效，不会因编译临时值移动而悬空。
- 创建过程中任何分配失败都会销毁已构造成员并归还上游字节；零预算创建的错误包含 limit 为零的
  `BudgetSnapshot`。
- 编译 hard-limit 失败后，source/AST 临时存储回滚，live bytes 回到操作前值，Isolate 可按合同继续编译和执行。
- `luax_memory_resource_contract` 覆盖 owned resource 生命周期、ledger 精确性、hard limit、事务回滚、重试、
  wrong-thread/reentry、上游异常和关闭归零。
- `LUX-305` 前使用的 `luax_memory_resource_differential` 已随 legacy `lua_Alloc` oracle 删除；保留的
  `luax_memory_resource_contract` 直接验证 typed C++ resource 的完整事务和关闭归零。
- `unsafe_memory_resource.cpp` 证明四参数 raw allocator callback 不能赋给 `RuntimeConfig`。

legacy allocator 入口、兼容构建图、C consumer、shared export 和 native module loader 已由
`LUX-305` 删除；LUX-306 又从内部 `LuaAllocator` 删除 raw callback/userdata alternative，只保留共享
拥有的 C++ `std::pmr::memory_resource`。六层账本已由 `LUX-401` 完成；默认旁路关闭、category 和 Host 计费仍属于 M4。
