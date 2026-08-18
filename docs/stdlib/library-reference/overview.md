---
status: current
verified_against: src/stdlib/; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_typed_integer_stdlib_contract.cpp; tests/contract/luax_typed_bit32_stdlib_contract.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp
last_checked: 2026-08-19
applies_to: current typed standard-library product boundary
---

# 标准库实现边界

所有已发布标准库入口位于 `src/stdlib`，接收 `NativeCallFrame&` 并通过 typed reader/result builder
工作。它们没有公开状态指针、栈索引或返回值计数协议。

| 模块 | 产品范围 | 实现 |
|---|---|---|
| base | strict profile 的 17 个核心全局 | `base_library.cpp` |
| integer | checked int64 算术、位模式、显式转换 | `integer_library.cpp` |
| bit32 | 32 位逻辑、移位、旋转、位域 | `bit32_library.cpp` |
| math | mixed numeric、常量、per-Isolate RNG | `math_library.cpp` |
| string | 字节串、pattern、format；拒绝 dump | `string_library.cpp` |
| table | insert/remove/sort/concat/pack/unpack/move 等 | `table_library.cpp` |

`standard_library.cpp` 按 language profile 安装到 module-local environment；`native_call.cpp` 提供
共同的参数、结果、root 和 work-budget 边界。

coroutine、package、debug、io、os 当前未发布，分别等待 continuation、typed module/capability、
observer/debug service 或 I/O capability 设计。LUX-306 已删除旧栈式实现，不能把历史行为描述为
当前产品能力。
