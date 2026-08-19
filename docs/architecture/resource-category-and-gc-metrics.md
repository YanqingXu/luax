---
status: current
verified_against: include/luax/Memory.hpp; include/luax/Metrics.hpp; include/luax/Isolate.hpp; src/runtime/allocation_domain.hpp; src/runtime/allocation_domain_resource.hpp; src/runtime/lua_allocator.hpp; src/luax/hierarchical_memory_resource.hpp; src/luax/hierarchical_memory_resource.cpp; src/gc/garbage_collector.hpp; src/gc/garbage_collector.cpp; src/gc/gc_mark.cpp; src/gc/gc_sweep.cpp; src/gc/gc_finalize.cpp; src/luax/runtime.cpp; tests/internal/luax_hierarchical_memory_contract.cpp; tests/contract/luax_resource_metrics_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m4_resource_metrics_contract.py; CMakeLists.txt
last_checked: 2026-08-19
applies_to: LUX-403 category and GC-work metrics
---

# Resource category 与 GC work 指标

## 结论

`LUX-403` 在既有六层内存账本上增加了正交的 subsystem category，并通过
`Isolate::metricsSnapshot()` 一次返回内存与 GC 工作量。category 回答“哪个子系统拥有这次物理分配”，
scope 回答“这次分配属于哪个部署/执行层级”；两者不能互相替代。

公开 category 是固定的四项：

| Category | 当前含义 | LUX-403 状态 |
|---|---|---|
| `Runtime` | VM、GC、stdlib、Isolate 与普通 PMR 默认分配 | 精确计费 |
| `Compiler` | parser、codegen、Proto 构建等 compiler domain | 精确计费 |
| `Debugger` | typed trace/debug domain | 接线完成；当前退役 debugger workspace 后通常为诚实零值 |
| `Host` | Runtime physical allocator 中由 Host domain 发起的块 | 稳定物理 category；`LUX-406`/`BIND-200` 另以 `IsolateMetricsSnapshot::host` 发布 logical boundary bytes，不把外部 Host heap 冒充为本 category |

公开枚举顺序、名称和 `memoryCategoryCount == 4` 是 SDK 合同。新增 category 必须经过版本/消费面复审，
不能把内部任意整数直接暴露为 Host 可选择的计费标签。

## 账本规则

每个 process/service/shard/generation/module/invocation ledger 都保存每 category 的：

- 当前物理 `liveBytes`；
- 历史 `peakBytes`；
- 成功分配、释放和失败分配次数。

`LuaAllocator` 通过内部 `AllocationDomainResource` 扩展把 Runtime/Compiler/Debugger/Host domain 送到同一个
`HierarchicalMemoryResource`。普通 `std::pmr::memory_resource` 调用按 Runtime 归类，因此自定义 Host upstream
不需要实现 Luax 私有接口。

category 与父 ledger 使用同一次锁定、同一个 allocation header 和同一笔物理 charge。charge 包含 header 与
alignment padding；reallocate 在旧块仍存活时先计 replacement，因此 category peak 会如实看到事务重叠。
释放使用 allocation header 中保存的原 category、module 和 invocation，而不是释放时的当前 scope。

任一 snapshot 中，各 category 的 live bytes、成功次数、释放次数和失败次数必须分别精确汇总为 ledger 总数。
category peak 是各子系统在不同时间的独立高水位，其和不要求等于 ledger peak。hard-limit 拒绝和 upstream
失败在发布 live bytes 前记到发起请求的 category，失败不会留下逻辑 charge。

## GC work 单位

`GcWorkSnapshot` 发布六个单调、饱和的 `uint64_t` 计数：

| 字段 | object-level 工作定义 |
|---|---|
| `markWorkUnits` | 对象重新着色、灰对象传播，以及 finalizer 候选扫描 |
| `sweepWorkUnits` | sweep 对一个属于当前类型 pass 的对象完成检查 |
| `finalizerWorkUnits` | 一个非空 `__gc` callback 开始执行 |
| `totalWorkUnits` | 上述三个工作分量的饱和总量 |
| `completedCycles` | 完整或增量回收周期完成数 |
| `collectedObjects` | 已完成周期实际回收对象数 |

这些单位刻意不是耗时、分配字节或 Lua 5.1 debt 的复刻。它们可跨平台稳定比较工作趋势，也能让调用方用
两次绝对 snapshot 的差值得到一个 owner turn 的 GC 工作量。`LUX-404` 已以该绝对计数建立每次 call 共享的
baseline，把对象注册/写屏障与自动收集实际产生的非零差值发布为统一 `gc_assist` safepoint；事件单位之和、
execution snapshot 消费量和 ExecutionCell turn delta 必须相等。当前 GC work 只观测，不虚构独立 hard budget。

## ExecutionCell 映射

ExecutionCell 在 owner thread 开始一次 call/resume 前采样，在 turn 返回后再次采样；两份 snapshot 的饱和差值
就是该 turn 的 category allocation/GC-work 观测。Luax 不保存 ExecutionCell 指针、不创建第二套 per-turn
counter，也不允许 foreign thread 进入 Isolate。

`metricsSnapshot()` 与其他 Isolate lifecycle API 一致：

- 只允许 owner thread；
- Host callback 活跃时拒绝重入；
- stale/closed Isolate 返回稳定错误；
- 成功路径不从 Isolate resource 分配；
- memory 部分直接复用权威六层 snapshot，GC 部分读取同一 Isolate collector 的绝对计数。

`LUX-406`/`BIND-200` 随后在同一组合 snapshot 增加正交的 `host` logical counter 和 descriptor live/peak；
ExecutionCell 仍用 turn 前后差值消费它。该字段不改变 memory category 的物理含义，也不提前实现跨线程 completion
或业务 telemetry exporter。

## 来源与边界

设计研究了固定 Luau commit 中 `VM/src/lmem.cpp` 的 `totalbytes/memcatbytes` 同步增减，以及
`VM/include/lua.h` 的 running-thread memory category 入口。Luax 没有复制实现：它使用 C++ PMR、物理
allocation header、六层共享 ledger 和稳定四分类，并额外记录 peak、失败次数与 object-level GC work。
逐文件来源与语义差异记录在 [upstream porting ledger](../../upstream/porting-ledger.md)。

## 可执行证据

- 内部合同直接验证 Runtime 默认归类、Compiler/Debugger domain 穿透、reallocate peak、失败归类、释放归零和
  六层 category 汇总。
- public contract 以 strict 脚本的覆盖写入驱动自动 GC，验证内存/GC 绝对值、turn delta、owner thread、重入、
  stale handle 与 allocation-free snapshot；它不重新发布被 capability 边界拒绝的 `collectgarbage`。
- installed consumer 从安装后的 `Luax::Runtime` 实际读取 category 与组合 metrics；符号 Gate 继续证明无 C ABI。
- 静态合同把 public surface、PMR domain 路由、mark/sweep/finalizer 计数点、文档、provenance、CTest 和计划状态
  绑定为一个 fail-closed Gate。
- `LUX-404` 合同进一步验证自动 GC 入口不绕过统一 helper、absolute delta 不因 coroutine 或增量 barrier 重复/
  漏计，并把该设计冻结在 [统一 execution safepoint](unified-execution-safepoints.md)。
