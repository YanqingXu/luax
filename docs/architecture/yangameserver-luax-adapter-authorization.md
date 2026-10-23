# YanGameServer Luax adapter 授权证据

> 证据状态（2026-08-24）：本页记录的阶段提交已位于当前已验证 YanGameServer 实现基线
> [`c58d176`](https://github.com/YanqingXu/YanGameServer/commit/c58d17657ecddf36e70cea1eced5af30dd1266bd)
> 的 `main` 历史。更早的
> [`e2066a3`](https://github.com/YanqingXu/YanGameServer/commit/e2066a3901cc49cc4e3af44a871f8e067a2ac7f2)
> 是历史恢复基线，不是当前远端起点。本页只证明 LUX-700 阶段授权，不能替代
> [发布清单](../release/release-checklist.md) 要求的成功 exact-SHA 制品与治理门禁，也不能单独关闭 M7。

## 决议与精确基线

LUX-700 已在 YanGameServer 主线提交
[`213944d047ef92f93cda287bc2f790330cb08a7f`](https://github.com/YanqingXu/YanGameServer/commit/213944d047ef92f93cda287bc2f790330cb08a7f)
完成授权。该提交以 Luax
`9f060b244244124a1a2a477cb4bf8b61eeac1c85` 为开发与证据基线；它明确不是 release tag
或生产 package pin，tag/package/SBOM/install promotion 保留给 LUX-707。

在该历史阶段，这次授权只改变 YanGameServer 治理与 conformance artifacts。当时的 `IScriptRuntime`、YanLua
`87c15e69ceb94eb74e28226ccbefb7e196635711` pin、production CMake、release manifest、公开头和
runtime behavior 均保持不变，因此核心契约修改没有先于 intent 与接口测试发生。

## 权威证据

| 合同 | YanGameServer artifact |
|---|---|
| active Stage 与 exact development SHA | `intents/architecture/milestone_luax_runtime_integration.intent.md` |
| accepted Option A 与分阶段 cutover | `docs/adr/0027-luax-runtime-adapter-migration.md` |
| dependency、owner、queue、budget、failure 规则 | `rules/luax_runtime_adapter_rules.md` |
| Stage/ADR/pin/无生产 wiring 门禁 | `tests/conformance/luax_integration_governance_test.cmake` |
| generic interface 与公开隔离门禁 | `tests/conformance/luax_adapter_interface_contract_test.cmake` |

冻结的下一接口只有 YanGame-owned `ScriptDispatchRequest`、`ScriptResumeRequest`、
`ScriptCancelRequest`、`ScriptContinuation`、`ScriptCompleted`、`ScriptSuspended` 与
`ScriptExecutionStep`，其 owner-only 操作为 `dispatch / resume / cancel`。ExecutionCell
仍是唯一 mutable script executor/Isolate owner；foreign completion 只能提交 bounded、owned、
pointer-free packet 到 YanGameServer count/byte-bounded FIFO，由后续 owner turn 恢复或取消。

依赖方向保持无环：Luax 不依赖 YanGameServer 或 game-net-core；game-net-core 不依赖 Luax 或
YanGameServer；只有未来私有 `adapters/luax` 可以同时依赖 YanGame script ports 与 Luax public
SDK。Luax 不拥有 application queue、Actor scheduler、业务 continuation registry 或 overload
fallback。

## 验证与后继

授权提交在 Windows/MSVC 配置后的 CTest 中通过
`yangame-intent-structure`、`yangame-active-stage-governance`、`yangame-adr-structure`、
`yangame-luax-integration-governance` 和 `yangame-luax-adapter-interface-contract`，同一组纯 CMake
治理脚本也在 WSL/Linux 通过。

LUX-701 已按授权修改 `IScriptRuntime`：加入通用 carriers 与 `dispatch / resume / cancel`，业务
方法仅保留为短期 wrapper。LUX-702 已增加 default-off 私有 inert adapter target，仍不增加 Luax
production dependency。LUX-703 至 LUX-708 依次负责单一 binding registry、policy/metrics、垂直
切片、ExecutionCell owner queue、不可变 package pin/install evidence，以及 shadow cutover 与
YanLua 删除。
