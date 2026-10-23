# YanGameServer 通用 script runtime port 证据

> 证据状态（2026-08-24）：本页记录的阶段提交已位于当前已验证 YanGameServer 实现基线
> [`c58d176`](https://github.com/YanqingXu/YanGameServer/commit/c58d17657ecddf36e70cea1eced5af30dd1266bd)
> 的 `main` 历史。更早的
> [`e2066a3`](https://github.com/YanqingXu/YanGameServer/commit/e2066a3901cc49cc4e3af44a871f8e067a2ac7f2)
> 是历史恢复基线，不是当前远端起点。本页只证明 LUX-701 阶段 port 变更，不能替代
> [发布清单](../release/release-checklist.md) 要求的成功 exact-SHA 制品与治理门禁，也不能单独关闭 M7。

## 决议与精确提交

LUX-701 已在 YanGameServer 主线提交
[`6c2b90c2dd3deadb01c443a42d2184eb5fd91c09`](https://github.com/YanqingXu/YanGameServer/commit/6c2b90c2dd3deadb01c443a42d2184eb5fd91c09)
完成。该提交实现 LUX-700 已授权的 YanGame-owned 通用 port，但在当时没有增加 Luax
dependency、`yangame-script-luax` target 或 production composition；当时生产仍使用原 YanLua
pin 与适配器。当前 `c58d176` 实现基线已选择 Luax-only production composition。

## 权威接口与边界

`IScriptRuntime` 的适配器权威执行面现在只有：

- `dispatch(ScriptDispatchRequest) -> Result<ScriptExecutionStep>`；
- `resume(ScriptResumeRequest) -> Result<ScriptExecutionStep>`；
- `cancel(ScriptCancelRequest) -> Result<Unit>`。

`ScriptExecutionStep` 精确区分 `ScriptCompleted` 与 `ScriptSuspended`。有效
`ScriptContinuation` 只能由 runtime 签发，并同时绑定 RequestId、ActorRef generation/shard 与
module epoch；resume 和 continuation cancel 在使用或释放关联前比较完整 identity。同 RequestId
被新 Actor generation 重用时，旧 continuation 返回 `stale_reference`，不能消费新关联。

原 login/profile/Effect/Actor-cancel 入口只作为 `IScriptRuntime` 非虚短期 wrapper 保留，并统一降低
到通用 carriers；adapter 返回错误 Completed/Suspended value 时 wrapper fail closed。YanLua 只覆写
三项通用操作，业务特化实现降为私有 helper。公开/runtime/service headers 仍不暴露任何 Luax 类型，
Actor cancellation 的现有 bounded thread-neutral admission 明确保留到 LUX-706 owner queue 迁移。

## 可执行证据

YanGameServer 提交包含以下直接证据：

- `tests/unit/script_runtime_port_tests.cpp`：三项通用路由、不可伪造 continuation、两种 outcome、
  两种 cancel target、wrapper lowering 与错误 carrier 拒绝；
- `tests/integration/lua_rpc_await_tests.cpp`：真实 suspend/resume/cancel、跨 generation stale
  continuation、超长 terminal detail 不消费关联与 owner 约束；
- `tests/conformance/luax_adapter_interface_contract_test.cmake`：虚方法集合、YanLua 私有边界、
  完整 continuation correlation 与 public Luax isolation；
- installed consumer：只从安装后的 YanGame public API 验证 continuation 与 outcome/cancel shape。

Windows/MSVC dependency-free 全量 CTest 96 项零失败，其中 6 项外部 MySQL/TLS/DBProxy 测试按配置
跳过；Windows/MSVC 与 WSL/Linux GCC 的真实 YanLua focused gate 均为 5/5 通过，覆盖
`yangame-script-runtime-port`、`yangame-lua-rpc-await`、治理、接口和 short-types 合同。

LUX-702 随后只增加了不进入 production composition 的私有 `yangame-script-luax` target 与
inert `LuaxRuntime` 骨架，并只消费安装/导出的 `Luax::Runtime`、`Luax::Host`、`Luax::Bundle`
公共目标；下一步 LUX-703 才能统一 binding registry。
