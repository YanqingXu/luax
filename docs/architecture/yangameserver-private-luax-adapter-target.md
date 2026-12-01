# YanGameServer 私有 Luax adapter target 证据

> 证据状态（2026-08-24）：本页记录的阶段提交已位于当前已验证 YanGameServer 实现基线
> [`c58d176`](https://github.com/YanqingXu/YanGameServer/commit/c58d17657ecddf36e70cea1eced5af30dd1266bd)
> 的 `main` 历史。更早的
> [`e2066a3`](https://github.com/YanqingXu/YanGameServer/commit/e2066a3901cc49cc4e3af44a871f8e067a2ac7f2)
> 是历史恢复基线，不是当前远端起点。本页只证明 LUX-702 私有 target 阶段，不能替代
> [发布清单](../release/release-checklist.md) 要求的成功 exact-SHA 制品与治理门禁，也不能单独关闭 M7。

## 决议与精确提交

LUX-702 已在 YanGameServer 主线提交
[`e234a0d9ed69ddde877c7df4bba6b0ddb39c3173`](https://github.com/YanqingXu/YanGameServer/commit/e234a0d9ed69ddde877c7df4bba6b0ddb39c3173)
完成。跨平台验证消费由 Luax 提交
`aef7096d44d777684b5e652734d760ca94f5895f` 构建并安装的 0.1 public SDK；这只是开发期编译
证据，不是 LUX-707 production package pin 或发布晋级。

## 私有构建边界

在 LUX-702 阶段，`YANGAME_BUILD_LUAX_ADAPTER` 默认为 `OFF`。只有显式启用时，YanGameServer 才执行
`find_package(Luax 0.1 CONFIG REQUIRED)`，并要求 `Luax::Runtime`、`Luax::Host`、
`Luax::Bundle` 三个 public imported targets。源码图不 FetchContent Luax，不消费
`Luax::Compiler`、`Luax::Ast`、`Luax::DevelopmentRuntime` 或私有 VM/GC 头。

该阶段开启后只创建 source-build-private `yangame-script-luax` 和别名 `YanGame::script_luax`。
它不通过 YanGame install/export 或 package config 传播，不进入 third-party/release manifest，
也没有 app/service/production runtime 链接或选择它；现有 YanLua pin 与生产组合保持不变。

## 惰性实现与隔离

`src/adapters/luax/LuaxRuntime.hpp` 只包含 YanGame port 并以 PImpl 隔离实现，不出现 Luax
header/type。仅 `.cpp` 包含 public `luax/Runtime.hpp`、`luax/Host.hpp`、`luax/Bundle.hpp`，
并确认链接的是 production Runtime mode。LUX-702 的 PImpl 只保留 null Runtime/invalid Isolate
槽位，不创建 Runtime、Isolate、module、binding、continuation、queue 或执行 owner。

所有尚未实现的 capability/module/dispatch/resume/cancel 操作都返回有界
`service_unavailable`；zero-state shutdown 成功。该骨架不声称 VM 执行、策略/指标映射、Host
注册、Bundle 加载、垂直行为或 runtime equivalence。

## 可执行证据

YanGameServer 提交包含：

- `tests/conformance/luax_private_adapter_target_test.cmake`：default-off package gate、public
  target/header allowlist、PImpl、禁止 compiler/internal dependency，以及 install/manifest/app
  隔离；
- `tests/unit/luax_runtime_skeleton_tests.cpp`：构造/析构、稳定 Host API/state policy、zero VM
  metrics、有界 unavailable 结果与空 shutdown；
- `tests/conformance/public_adapter_isolation_test.cmake` 和 Luax integration governance：公开
  类型无泄漏，Luax 名称只允许出现在 LUX-702 私有边界。

Windows/MSVC 与 WSL/Linux GCC 的 installed-SDK 构建均成功，九项 LUX-702/interface/
governance/isolation 聚焦测试各为 9/9。Windows default-off 全量 CTest 为 97/97；现有真实
YanLua Windows 与 WSL 套件各为 100/100。由此证明该 slice 只建立未来适配器的编译边界，
没有改变生产、安装或现有运行时行为。

下一步 LUX-703 只能统一 `ScriptHostApiDescriptor + callback` 与
`Luax::Bind::FunctionDescriptor` 的 descriptor/registry 真相源；仍不得提前接入生产组合。
