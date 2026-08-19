---
status: current
verified_against: include/luax/Memory.hpp; include/luax/Metrics.hpp; include/luax/Runtime.hpp; include/luax/Isolate.hpp; src/luax/hierarchical_memory_resource.hpp; src/luax/hierarchical_memory_resource.cpp; src/luax/memory_budget_group.cpp; src/luax/runtime.cpp; tests/internal/luax_hierarchical_memory_contract.cpp; tests/contract/luax_memory_resource_contract.cpp; tests/contract/luax_resource_metrics_contract.cpp; tools/verify_m4_hierarchical_memory_contract.py; tools/verify_m4_resource_metrics_contract.py; CMakeLists.txt
last_checked: 2026-08-19
applies_to: LUX-401 hierarchical heap accounting
---

# 分层内存账本、软硬上限与应急储备

`LUX-403` 已在这六层结构上增加正交的 subsystem category 与 GC work 观测；分类、汇总和 ExecutionCell
采样规则见 [resource category 与 GC work 指标](resource-category-and-gc-metrics.md)。

## 结论

`LUX-401` 已把受支持的 allocator-aware 路径从单一 per-Isolate 计数扩展为
Process → Service → Shard → Generation → Module → Invocation 六层账本。一次分配必须在持有全部相关账本锁时
同时通过每层 normal/hard 检查，随后才调用上游 `MemoryResource`；上游失败不产生逻辑 charge。释放使用分配块中
保存的原始 module/invocation owner，而不是当前正在执行的上下文，因此调用结束、module slot 复用或延迟 GC
都不会把字节退错账本。

这完成的是层级预算模型本身，不单独构成 M4 全路径 heap hard-limit 退出门禁。`LUX-402` 后续已关闭受支持
Runtime/Compiler/Debugger 路径并把剩余默认命中按责任 fail closed 分类；`LUX-406` 仍负责
Host/detached/retained/Effect bytes，这些带外分配不会因六层账本存在而自动受限。

## 公共拓扑

```cpp
auto process = MemoryBudgetGroup::createProcess(processLimits, upstream);
auto service = (*process)->createService(serviceLimits);

RuntimeConfig config;
config.memoryBudget = *service;
config.memory.shard = shardLimits;
config.memory.generation = generationLimits;
config.memory.module = moduleLimits;
config.memory.invocation = invocationLimits;
```

- Process group 共同拥有上游 C++ resource 和 process ledger；它可以创建多个 service group。
- 同一 service group 可交给多个 Runtime，因而 YanGameServer 的多个 shard owner thread 可以共享真实的
  process/service aggregate，而不要求跨线程进入同一个 Runtime。
- 每个创建成功的 Isolate 当前建立独立 shard 与 generation ledger；在显式热更 generation API 到来前，
  Isolate generation 是现有最小代际边界。
- module ledger 在 compile/load 开始前建立，但只在模块完整提交时进入 slot；失败不会留下半提交 slot。
- 每次 `call` 创建独立 invocation ledger。`moduleMemorySnapshot(handle)` 与
  `lastInvocationMemorySnapshot()` 提供 owner-thread、非重入观察。
- 未提供共享 group 时，`RuntimeConfig::memoryResource` 加 `memory.process/service` 会创建仅供该 Runtime 使用的
  隐式 process/service 根，适合单 Runtime 嵌入；跨 Runtime 聚合必须显式复用 service group。

共享 group 与裸 `memoryResource` 互斥；传入 Runtime 的 group 必须是 service scope，且 process/service policy
由 group 唯一拥有，避免两套相互矛盾的上限。

## 原子 charge 与归还

每个物理分配的 charge 包含请求字节、归属 header 和对齐余量。它因此与实际上游 resource 的 live bytes 精确
相等，而不是只统计脚本请求的逻辑 payload。分配按固定父到子顺序锁定 process、service、shard、generation、
可选 module 和可选 invocation：

```text
检查所有 normal/hard limit
→ 上游 allocate
→ 同时 charge 所有参与账本
→ 保存 module/invocation shared owner
```

任一层拒绝时不会调用上游；上游抛出或返回失败时，每层只增加 failure/upstream counter，live bytes 不变。
deallocate 从 header 恢复原始 owner，以相同锁顺序先归还上游再从所有账本扣减。process ledger 的锁覆盖上游调用，
因此共享同一 process group 的多个 Runtime 不会并发进入一个非线程安全上游 resource。

## Soft、hard 与 emergency reserve

每层 `MemoryBudgetLimits` 独立定义：

- `softLimitBytes`：跨越时允许分配并记录 crossing/当前 exceeded 状态；回落后再次跨越会产生新事件；
- `hardLimitBytes`：任何时刻的绝对上限，包含物理记账开销；
- `emergencyReserveBytes`：从普通路径可用容量中预留，故 normal limit 为 `hard - reserve`；
- 只有显式 emergency scope 可使用 reserve，仍不得使 `liveBytes > hardLimitBytes`。

无限 hard limit 不能配置非零 reserve；有限预算必须满足 `soft <= hard - reserve`。普通分配若本可落入 hard
但会侵占 reserve，会增加 `reserveProtectedRejections`。emergency live/peak/allocation 独立公开，避免储备被普通
流量静默消费。当前 Isolate/module 清理进入 emergency scope；任意储备消耗和归还由内部合同直接验证。

## 证据与边界

- `luax_hierarchical_memory_contract` 直接验证跨 sibling resource 聚合、物理 charge、soft crossing、module/
  invocation 延迟归还、reserve 保护、显式 emergency 使用、上游失败回滚与最终六层归零。
- `luax_memory_resource_contract` 通过公开 façade 验证跨 Runtime 的 process/service 聚合及拒绝、独立 generation、
  module/invocation 快照、各层 hard failure、失败后继续使用、owner-thread/reentry 和关闭归零。
- `luax_m4_hierarchical_memory_contract` 锁定公共 API、共享拓扑、分配 header、固定锁序、scope 接线和测试注册。

当前账本只覆盖 [allocation domain inventory](allocation-domain-inventory.md) 中 domain-aware 的产品分配。
Runtime/group/ledger 控制块本身、公开 detached 值、默认 compiler/debug 临时值及第三方内部 heap 仍是已登记债务；
因此安全声明仍必须限定为“受支持的 allocator-aware 路径具有六层 hard-limit ledger”。
