# YanGameServer Luax binding registry 证据

> 证据状态（2026-08-24）：本页记录的阶段提交已位于当前已验证 YanGameServer 实现基线
> [`c58d176`](https://github.com/YanqingXu/YanGameServer/commit/c58d17657ecddf36e70cea1eced5af30dd1266bd)
> 的 `main` 历史。更早的
> [`e2066a3`](https://github.com/YanqingXu/YanGameServer/commit/e2066a3901cc49cc4e3af44a871f8e067a2ac7f2)
> 是历史恢复基线，不是当前远端起点。本页只证明 LUX-703 binding registry 阶段，不能替代
> [发布清单](../release/release-checklist.md) 要求的成功 exact-SHA 制品与治理门禁，也不能单独关闭 M7。

## 决议与精确提交

LUX-703 已在 YanGameServer 主线提交
[`2499ee16a5e6645b7f82b6d352f3b389b1fb17be`](https://github.com/YanqingXu/YanGameServer/commit/2499ee16a5e6645b7f82b6d352f3b389b1fb17be)
完成。该提交把 YanGame-owned `ScriptHostApiDescriptor` 策略与 Luax typed Bind callback
合并为一个私有、惰性的 `LuaxBindingRegistry`；在该阶段它不是 LUX-707 production package
pin，也没有改变 application composition 或默认运行时。当前 `c58d176` 实现基线已完成私有
Luax-only application selection。

## 单一 descriptor 真相源

YanGame 的 v1.2 Host API 为 11 个 binding 分配唯一 `ScriptHostBindingOperation`，并继续拥有
name、capability、permission、idempotency、failure、owner、suspension、lifetime、byte limit 与
`baseNativeWork` 策略。7 个 function operation 通过唯一 operation switch 选择 captureless typed
callback，再由 `luax::bind::function(FunctionOptions, callable)` 推导参数、结果和同步/结构化异步
签名；4 个 constant operation 不伪造 callback。由此不存在第二份手写 Luax 签名或转换表。

Luax public Bind 增加 `FunctionOptions`，把 canonical name、capability mask 与
`baseNativeWork` 合并进 callable-derived `HostFunctionDescriptor`，同时保留 Bind 推导的
compatibility identity。`Isolate::registerHostFunction` 在发布前拒绝 descriptor name 与发布名
不一致或 zero base native work，失败时不留下可查找函数。

registry 在任何生成物发布前验证版本、11 项完整性、operation/name 唯一性、kind、所有策略
边界与非零工作量。它从同一 joined descriptor 生成 capability lookup、7 个 Luax descriptor
summary、declaration、Markdown、确定性 compatibility hash、11 个 nominal mock case，以及覆盖
有限 argument/result 上限的 30 个 maximum/oversized fuzz case。`rpc.await` 的 owning completion
shape 由批准的 `AsyncReturnCodec` 推导为 `structured_async`，没有 borrowed completion 数据。

## 惰性边界与 YanLua 对齐

`LuaxBindingRegistry.hpp` 的可见表面只使用 YanGame 类型；Luax 类型只存在于私有 `.cpp` 和
PImpl。registry 只持有 inert `HostFunction` 值，明确不创建 `luax::Runtime`、`luax::Isolate`、
module，不调用 `registerHostFunction`，也不进入 production/install graph。畸形、重复、缺失、
未知 operation 或越界 policy 输入都在上述惰性阶段 fail closed。

现有 YanLua adapter 的 `game.on`、message constants、`player.load`、`task.immediate`、
`ctx.reply`、`rpc.await` 与 level-effect registration 字段均通过 canonical operation lookup 取得，
不再重复 binding 字符串；真实 YanLua 行为和选择保持不变。

## 可执行证据

YanGameServer 提交包含：

- `tests/unit/luax_binding_registry_tests.cpp`：验证 7 functions、4 constants、11 descriptors、
  11 nominal mocks、30 fuzz cases、structured async、确定性和 malformed fail-closed；
- `tests/conformance/luax_binding_registry_contract_test.cmake`：验证私有表面、唯一 lowering switch、
  无 Runtime composition，以及 YanLua canonical name reuse；
- `tests/unit/script_host_api_tests.cpp`：验证 operation 唯一性、lookup 与非零 `baseNativeWork`；
- Luax `luax_bind_function_contract` 与 `verify_bind_component_contract.py`：验证
  `FunctionOptions`、signature identity 保留和注册前拒绝。

使用当前 Luax public SDK 构建的 opt-in YanGame adapter 在 Windows/MSVC 与 WSL/Linux GCC
全量 CTest 各为 100/100；Windows default-off fallback 为 98/98；真实 YanLua Windows 与 WSL
全量回归各为 101/101。所有矩阵均保持 production/install 隔离。

下一步 LUX-704 只能把 `ScriptBridgeBudget` 与 `ScriptStatePolicy` 映射到 Luax 配置和指标，并
增加 steady/reload-burst Isolate 容量；不得借此跳过 LUX-705 垂直脚本验证、LUX-706 owner queue
或 LUX-707 immutable package pin。
