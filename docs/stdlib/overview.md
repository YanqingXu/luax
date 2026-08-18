---
status: current
verified_against: src/stdlib/; src/luax/runtime.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_typed_integer_stdlib_contract.cpp; tests/contract/luax_typed_bit32_stdlib_contract.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tools/verify_m3_typed_stdlib_contract.py
last_checked: 2026-08-19
---

# 标准库总览

Luax 产品标准库只位于 `src/stdlib`。入口接收 `NativeCallFrame&`，通过 typed argument reader 和
result builder 工作，不读取公开状态指针、栈索引或整数返回值计数。安装器按 module-local
environment 和版本化 language profile 发布函数。

当前 strict profile 提供：

- 17 个 base 全局；
- 完整 `integer` 与 `bit32`；
- 当前设计范围内完整的 `math`、`string`、`table` 表；
- 共 124 个 typed native callback。

运行合同分别锁定参数边界、exact integer、错误分类、module 隔离、work budget 与核心组合语义。
安装 consumer 通过公开 `Luax::Runtime` 复验同一能力。

LUX-306 已删除旧 `src/lib` 栈式实现、catalog/registrar 和 TestC。这个删除不会自动产生缺失
能力：coroutine、package、debug、io、os 仍分别等待 continuation、typed module/capability、
observer/debug service 或 I/O capability 设计。它们不能以旧式同步 callback 恢复。

逐库设计与偏差见本目录的 library reference，以及
[typed standard-library frames](../architecture/typed-standard-library-frames.md)。
