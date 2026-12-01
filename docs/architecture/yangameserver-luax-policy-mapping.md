# YanGameServer Luax 策略与容量映射证据

> 证据状态（2026-08-24）：本页记录的阶段提交已位于当前已验证 YanGameServer 实现基线
> [`c58d176`](https://github.com/YanqingXu/YanGameServer/commit/c58d17657ecddf36e70cea1eced5af30dd1266bd)
> 的 `main` 历史。更早的
> [`e2066a3`](https://github.com/YanqingXu/YanGameServer/commit/e2066a3901cc49cc4e3af44a871f8e067a2ac7f2)
> 是历史恢复基线，不是当前远端起点。本页只证明 LUX-704 policy mapping 阶段，不能替代
> [发布清单](../release/release-checklist.md) 要求的成功 exact-SHA 制品与治理门禁，也不能单独关闭 M7。

## 决议与精确提交

LUX-704 已在 YanGameServer 主线提交
[`661f671ee652f428cb9b2ba3d61f963cb5cd5ea8`](https://github.com/YanqingXu/YanGameServer/commit/661f671ee652f428cb9b2ba3d61f963cb5cd5ea8)
完成。该提交把已接受的 `ScriptStatePolicy` 与 `ScriptBridgeBudget`/`ScriptBridgeLimits`
投影到一个私有、有限、可验证的 `LuaxPolicyMapping`；在该阶段尚未创建 production Runtime、
加载 Bundle 或切换 YanLua application composition。当前 `c58d176` 实现基线已经完成私有
Luax Runtime selection 和签名 Bundle 路径，但 package 晋级仍受 exact-SHA 与治理证据约束。

## 策略、预算与容量

YanGame Actor-shard policy 的 steady State/Isolate 容量保持 1，reload-burst 总容量固定为 2，
只表示 active 加一个 candidate，不形成通用池。映射把总容量写入 `RuntimeConfig.maxIsolates`，
并把 module/source/bytecode/retained State 上限、Host argument/result/copy/conversion/retained/
diagnostic/descriptor 上限，以及 Await/TransferValue 的 bytes/nodes/depth/name 上限映射到对应
Luax public SDK 配置。对双方都能表达的边界始终取 YanGame 与 Luax 默认值中更严格的一方；
YanGame 自己的 count/allocation gate 不因 Luax 只有 byte/work counter 而失效。

六层内存账本都有非零有限 soft/hard/reserve：process/service reload-burst hard limit 为
32 MiB，shard/generation 每个 Isolate hard limit 为 16 MiB，module 为 8 MiB，invocation 为
4 MiB。每个 owner turn 重新生成 `ExecutionOptions`，映射 instruction、native-work、finalizer
预算和 steady-clock deadline；native-work 取 State 与 bridge 中更严格的值，deadline overflow
在发布前以 `invalid_argument` fail closed。

production mapper 不设置 `RuntimeConfig.bundlePolicy`，也不调用 `Runtime::create`。容量单测只在
复制出的配置中注入 structurally valid、test-only `ProductionBundlePolicy`，创建两个真实
Isolate，验证第三个以 `resource_limit` 拒绝，并关闭两个 Isolate 与 Runtime。这样证明 1 steady /
2 reload-burst 的 public Runtime 行为，但不提前取得 production Bundle authority。

## 指标与惰性组合边界

YanGame 的 adapter-neutral `ScriptRuntimeResourceMetrics` 新增 heap live/peak/hard-limit rejection、
Runtime/Compiler/Debugger/Host category、GC/finalizer work、Host logical boundary 与 continuation
active/retained/release/loss 字段。`LuaxPolicyMapping::projectMetrics` 从 allocation-free
`IsolateMetricsSnapshot` 饱和聚合这些字段，同时发布 live State 和 reload candidate 数；超过两个
snapshot 在任何部分结果发布前以 `queue_full` 拒绝，整数累加不会 wrap。

`LuaxRuntime` PImpl 只保存已验证的 immutable mapping、既有惰性 binding registry、null Runtime
ownership slot 与 invalid Isolate。它仍不创建 Runtime/Isolate、不注册 live Host function、
不加载 module，也不执行 `dispatch/resume/cancel`；所有未实现路径继续以 bounded
`service_unavailable` 拒绝。现有 YanLua 指标只为新中立字段发布零值，行为与运行时选择不变。

## 可执行证据

YanGameServer 精确提交包含：

- `tests/unit/luax_policy_mapping_tests.cpp`：验证 exact State/bridge/Host/Await/source/bytecode/
  execution/memory 映射、更严格上限、deadline overflow、真实 two-Isolate capacity、第三个
  admission rejection、饱和 metrics projection、超容量 snapshot 与 malformed policy；
- `tests/conformance/luax_policy_mapping_contract_test.cmake`：验证 public type isolation、私有
  mapper、有限字段、LUX-704 标签、无 production `Runtime::create` 与规范规则；
- `tests/unit/script_state_owner_tests.cpp` 与 installed consumer：验证 1 steady / 2 reload-burst
  public State policy；
- `tests/unit/luax_runtime_skeleton_tests.cpp` 与既有 governance/isolation contracts：验证
  adapter construction 仍无 VM 状态且 production/install graph 不变。

最终验证矩阵：使用当前 installed Luax public SDK 的 opt-in YanGame adapter 在 Windows/MSVC 与
WSL/Linux GCC 全量 CTest 各为 102/102；Windows default-off fallback 为 99/99；真实 YanLua
Windows 与 WSL/Linux 全量回归各为 102/102。仅外部 DB、TLS 与 multiprocess fixtures 按既有环境
条件跳过；所有已运行测试通过。

下一步 LUX-705 只能迁移 login/profile/RPC await/level Effect 与 ModuleBundle/Replay 的首批
垂直测试切片，并继续使用 tagged scalar 表示全部 u64 领域值；不得提前完成 LUX-706 owner queue、
LUX-707 package pin 或 LUX-708 production cutover/YanLua 删除。
