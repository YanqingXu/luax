# YanGameServer Luax 首批纵向脚本切片证据

> 证据状态（2026-08-24）：本页记录的阶段提交已位于当前已验证 YanGameServer 实现基线
> [`c58d176`](https://github.com/YanqingXu/YanGameServer/commit/c58d17657ecddf36e70cea1eced5af30dd1266bd)
> 的 `main` 历史。更早的
> [`e2066a3`](https://github.com/YanqingXu/YanGameServer/commit/e2066a3901cc49cc4e3af44a871f8e067a2ac7f2)
> 是历史恢复基线，不是当前远端起点。本页只证明 LUX-705 纵向切片阶段，不能替代
> [发布清单](../release/release-checklist.md) 要求的成功 exact-SHA 制品与治理门禁，也不能单独关闭 M7。

## 精确提交与边界

LUX-705 由两个不可变提交组成：Luax
[`f27203d7666501423cf729d6ea596c24390ffc69`](https://github.com/YanqingXu/luax/commit/f27203d7666501423cf729d6ea596c24390ffc69)
增加有界、只读、事务发布的 `HostNamespace`；YanGameServer
[`18cae8fa57652ba10ddafe6eacdf626677669d8f`](https://github.com/YanqingXu/YanGameServer/commit/18cae8fa57652ba10ddafe6eacdf626677669d8f)
完成 login/profile/RPC await/level Effect 与 ModuleBundle/Replay 的首批真实 Luax 测试纵向。

在 LUX-705 阶段这还不是 production cutover；当时 production adapter 仍 compiler-free、
default-off，且不创建 Runtime/Isolate，DevelopmentRuntime 与源码编译只链接进测试
executable。当前 `c58d176` 实现基线已经选择 compiler-free Luax Runtime/Isolate、签名 Bundle
与 ExecutionCell owner queue；最终 exact-SHA 证据、package 晋级和 YanLua test-only wiring 删除
仍未完成。

## Host 名称与精确领域值

`HostNamespace` 解决 canonical dotted 名称无法以普通字段语法访问的问题：`db.load_player`、
`rpc.await`、`ctx.reply`、`game.*` 和 `Message.*` 均通过只读表发布，HostFunction descriptor 继续持有
完整 joined name。顶层 canonical `await` 仍走 `registerHostFunction`，没有被重命名或别名化。
namespace count/entry count/descriptor bytes 均有限；重复、签名、tag、容量和分配失败在单一发布点
之前拒绝，module unload 回收 table/function root 与 descriptor charge。

YanGame `LuaxPolicyMapping` 安装与 M2 顺序一致的 19 项强 ID registry。`PlayerId` 的 TypeTag 为
`{0x5947000c, 1}`、bit width 为 64；测试值 `0xfedcba9876543210` 从 login input、db Host result、
RpcAwait payload、TransferValue completion、Effect、Replay result 全程保持 bit-exact，从不经过 double。

## 纵向行为

YanGameServer `tests/integration/luax_vertical_script_slices_tests.cpp` 注册全部 11 项 canonical binding，
并执行：

- login handler 调用 `db.load_player`，返回 tagged PlayerId、LoginResponse、name 与 level；
- profile handler 调用 `rpc.await`，产生中立请求和真实 `ExecutionSuspended`，随后 owner 测试线程恢复
  同一 VM frame；
- level handler 给出 40→42 决策，宿主收敛为两个有界单级 Effect；
- Effect 与同一 epoch、Host API 1.2 的 ModuleBundle compatibility 一起进入 Cell Replay record，
  stable hash 非零。

注册型 `game.on*` 仍按 canonical operation 一一注册为 inert HostFunction；迁移脚本改为 module-local
直接 handler，不发明可跨调用保留的 borrowed script-function value。

## 验证矩阵

- Luax Windows/MSVC 与 WSL/Linux GCC：新增 namespace 合同及 HostFunction、Bind class、sandbox、
  runtime façade、Host meter 相邻合同均为 6/6；
- YanGameServer installed Luax opt-in：Windows/MSVC 与 WSL/Linux GCC 全量各 104/104；
- YanGameServer Windows default-off fallback：100/100；
- 真实 YanLua Windows 非 install-consumer 回归：102/102；该 build 的 install consumer 仍受既有
  GameNetCore 0.2 package 与当前 0.3 请求不匹配阻断，属于 LUX-707 package promotion 范围，而非
  本切片行为失败。

外部 MySQL、TLS 和 multiprocess fixture 按既有环境条件跳过。所有本切片及相邻已运行合同通过。
