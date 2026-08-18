---
status: current
verified_against: src/stdlib/math_library.hpp; src/stdlib/math_library.cpp; src/stdlib/native_call.hpp; src/stdlib/native_call.cpp; src/stdlib/standard_library.cpp; src/runtime/runtime_random.hpp; src/lib/mathlib.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_math_differential.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m3_typed_stdlib_contract.py
last_checked: 2026-08-18
applies_to: LUX-301 math-library migration
---

# Typed math 标准库迁移

`LUX-301` 已把 strict profile 的完整 math 产品面迁入 `src/stdlib/math_library.cpp`：29 个函数和 `pi`、`huge` 两个常量全部通过 `void(NativeCallFrame&)` 安装。YanLua 的 `src/lib/mathlib.cpp` 继续只作为兼容单体实现与同进程差分 oracle；它不是 Luax 产品 owner。`Lua51CompatV1` 暂不发布产品 math 表。

## 产品面与数值规则

迁移后的函数集合是：

- integer-preserving：`abs`、`floor`、`ceil`、`fmod`、`mod`、`modf`、`min`、`max`、`random`、`randomseed`；
- 固有 binary64：`sqrt`、`pow`、`sin`、`cos`、`tan`、`sinh`、`cosh`、`tanh`、`asin`、`acos`、`atan`、`atan2`、`exp`、`log`、`log10`、`ldexp`、`frexp`、`deg`、`rad`。

integer 输入在能够保留离散语义时返回 integer。`abs(INT64_MIN)`、integer 除零以及 signed division overflow 通过共享 checked numeric helpers 报告结构化错误。固有 binary64 路径只接受可被 binary64 精确表示的 integer，避免静默精度损失。`min`/`max` 使用 VM 的精确混合数值比较并返回原始获胜值；`frexp` 的指数在 strict profile 中返回 integer。strict 路径不接受隐式数字字符串。

## 随机状态所有权

`NativeCallFrame` 只暴露 `randomUnitInterval`、`randomBounded`、`nextRandomU64` 和 `seedRandom` 四个最小 value-oriented 服务，不把 `LuaState`、`GlobalState` 或可变 VM 栈交给 callback。服务转发到所在 isolate/context 的 `GlobalState::getRandom()`；实现使用 `RuntimeRandom` 的 SplitMix64 状态，不依赖进程级 C RNG。

每个 module 都获得独立的 math 表和 function closure，因此修改一张表不会污染其他 module。随机流则有意属于 isolate/context，而不是某张 module 表；同一 isolate 中的 module 共享该流，重新 seed 会影响后续消费。`math.random` 支持无参数 `[0,1)`、单上界、双边界以及完整 signed 64-bit 区间，并保持离散结果为 integer。

固定 seed 的 `RuntimeRandom` 序列与整数区间映射是 bit-exact 的。三角、指数、对数等函数仍委托目标平台的 `<cmath>`；当前差分以 Windows/MSVC 和 Linux/GCC 支持基线上的 `1e-12` 相对容差为合同，不能据此宣称不同 C++ 标准库或 libm 间的逐位回放。跨平台逐位 transcendental 语义若成为回放要求，必须由后续确定性数学实现或明确的平台锁定策略关闭。

## 可执行证据

- 静态合同锁定 29 个精确注册名、两个常量、strict 安装、RNG frame 服务，并拒绝 callback 区域中的 `LuaState`、栈 API 和整数返回数量协议。
- 产品运行合同覆盖全部函数面、integer-preserving 路径、混合精确比较、全宽随机区间、同 seed 重放、错误分类、compat omission 和跨 module 表隔离。
- 同进程 differential 用一份脚本比较 Luax typed 产品与 YanLua C ABI oracle 的 33 个数值结果；安装消费探针通过 `find_package(Luax)` 调用 `math.max` 与 `math.sqrt`。
- Windows、WSL/GCC 与 UBSan 合同共同守护实现边界；平台 libm 结果按上述容差判断。

math 产品面完成后，string 与 table 批次也已完成，`LUX-301` 产品范围据此关闭。只读标准库表属于 M4，coroutine/package/debug/io/os 继续等待其 continuation、动态模块、观察者或 capability owner 决策。
