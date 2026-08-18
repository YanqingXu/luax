---
status: current
verified_against: include/luax/Memory.hpp; include/luax/Runtime.hpp; src/luax/hierarchical_memory_resource.hpp; src/luax/hierarchical_memory_resource.cpp; src/luax/memory_budget_group.cpp; src/luax/runtime.cpp; src/runtime/allocation_domain.hpp; src/runtime/lua_allocator.hpp; src/runtime/runtime_services.hpp; src/gc/garbage_collector.hpp; tests/contract/luax_memory_resource_contract.cpp; tests/internal/luax_hierarchical_memory_contract.cpp; tests/contract/luax_allocation_inventory.json; tools/verify_m3_memory_resource_contract.py; tools/verify_m4_allocation_domains.py; tools/verify_m4_hierarchical_memory_contract.py
last_checked: 2026-08-19
applies_to: typed MemoryResource、六层 heap ledger 与 GC managed-size accounting
---

# 运行时内存合同

当前实现明确区分三种口径，宿主不得把它们互换：

| 机制 | 负责什么 | 是否是 hard limit |
|---|---|---|
| GC managed size/debt | GC pacing 与对象图诊断 | 否 |
| 六层 memory ledger | 已路由 allocator-aware 路径的 process/service/shard/generation/module/invocation live/peak/failure | 对该明确域是 |
| 外部 process/job/cgroup 限制 | 进程或部署单元的总内存 | 由部署环境决定 |

## C++ memory resource 边界

宿主可通过共享 `MemoryBudgetGroup` 聚合多个 Runtime 的 process/service，或用 `memoryResource` 创建单 Runtime
隐式根；`MemoryLimits` 设置后四层及隐式根上限。Runtime 在上游分配前原子检查全部相关层；growth 同时计算旧块与
replacement 的瞬时占用，失败保持旧块和逻辑状态。`MemorySnapshot` 返回 live、peak、成功/
失败分配数、hard-limit 拒绝数及最近拒绝时的计数。

LUX-306 已从内部 `LuaAllocator` 删除四参数 allocator callback 和 userdata alternative；
`EngineContext` 与根 State 也不存在 raw allocator 构造入口。内部 allocator 只快照共享拥有的
C++ resource，确保容器或 AST/Token 对象跨短期 service 生命周期时仍持有有效资源。

LUX-400 已让 allocator snapshot 同时携带 Runtime、Compiler 或 Debugger 所有权身份；LUX-401 又让这些已路由
存储进入六层账本。每块物理 charge 保存原始 module/invocation owner，跨调用延迟释放不会退错层。完整模型见
[hierarchical memory ledgers](../architecture/hierarchical-memory-ledgers.md)，逐文件旁路债务见
[allocation domain inventory](../architecture/allocation-domain-inventory.md)。

## 已验证性质

`luax_memory_resource_contract` 覆盖：

- resource 所有权越过 Runtime 创建调用；
- 跨 Runtime process/service 聚合及独立 shard/generation/module/invocation；
- live/peak 与成功、失败、hard-limit 拒绝计数；
- soft crossing、zero/finite limit、reserve 保护、事务性失败和重试；
- 上游 allocation exception 的稳定错误映射；
- owner-thread、callback 非重入和关闭后 resource-owned bytes 归零。

`luax_hierarchical_memory_contract` 进一步直接覆盖原子六层 charge、跨线程 sibling resource、延迟归还、显式
emergency 消耗/归还及上游失败零 charge。

`verify_m3_memory_resource_contract.py` 进一步要求公开头没有 raw allocator 边界，内部
`EngineContext/LuaState/LuaAllocator` 也不存在 callback/userdata alternative。

## 非声明范围

该合同仍不是全路径 heap hard limit。LUX-400 清单中仍有 Runtime façade/control、compiler 临时值、
JSON/file debug sink、宿主 callback capture、未来 Continuation/Effect 和平台库带外分配。M4 仍必须关闭这些
默认路径并建立 unified safepoint；生产部署仍需使用 job/cgroup 或等价外部治理作为最终进程边界。
