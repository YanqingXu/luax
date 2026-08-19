---
status: current
verified_against: src/bytecode/opcode.hpp; src/bytecode/opcode.cpp; src/vm/vm.cpp; src/vm/vm_ops.cpp; src/vm/vm_call.cpp; src/vm/vm_table.cpp; src/vm/vm_frame.cpp; src/vm/vm_loop.cpp; src/vm/; src/vm/vm_handlers/; tests/unit/vm/test_vm_dispatch.cpp; tests/unit/compiler/test_call_pipeline.cpp; tests/contract/luax_language_semantics_contract.cpp
last_checked: 2026-08-18
applies_to: current Lua 5.1-style VM opcode set plus appended Luax extensions
---

# VM 指令集

VM 使用 Lua 5.1 风格的寄存器字节码。指令 ABI 在独立 `src/bytecode/opcode.hpp` 中编码，由 Compiler 发射并由 VM 分发循环和 `src/vm/` 下的辅助文件执行。

`NUM_OPCODES` 当前为 39：保留 38 条 Lua 5.1 操作码的既有编号，并在末尾追加 Luax `IDIV`。

## 编码

| 编码 | 含义 |
|---|---|
| iABC | 操作码 + A + B + C |
| iABx | 操作码 + A + Bx |
| iAsBx | 操作码 + A + 有符号 Bx |

`RK` 操作数可指向寄存器或常量表槽位。`BITRK` 标记常量；`ISK()` 和 `INDEXK()` 解码值。

## 操作码分组

| 分组 | 操作码 |
|---|---|
| 数据移动 | `MOVE`、`LOADK`、`LOADBOOL`、`LOADNIL` |
| 变量读取 | `GETUPVAL`、`GETGLOBAL`、`GETTABLE` |
| 变量写入 | `SETGLOBAL`、`SETUPVAL`、`SETTABLE` |
| 表构建 | `NEWTABLE`、`SELF`、`SETLIST` |
| 算术/一元 | `ADD`、`SUB`、`MUL`、`DIV`、`MOD`、`POW`、`IDIV`、`UNM`、`NOT`、`LEN` |
| 字符串 | `CONCAT` |
| 分支 | `JMP`、`EQ`、`LT`、`LE`、`TEST`、`TESTSET` |
| 调用 | `CALL`、`TAILCALL`、`RETURN` |
| 循环 | `FORLOOP`、`FORPREP`、`TFORLOOP` |
| 闭包/上值 | `CLOSE`、`CLOSURE` |
| 变长参数 | `VARARG` |

## 语义摘要

| 操作码 | 简要行为 |
|---|---|
| `MOVE` | `R(A) := R(B)` |
| `LOADK` | `R(A) := K(Bx)` |
| `LOADBOOL` | `R(A) := bool(B)`；若 `C != 0` 则跳过下一条指令 |
| `LOADNIL` | 将 `R(A)` 到 `R(B)` 置为 nil |
| `GETUPVAL` | 将上值 `B` 加载到 `R(A)` |
| `GETGLOBAL` | 将全局变量 `K(Bx)` 加载到 `R(A)` |
| `GETTABLE` | 将 `R(B)[RK(C)]` 加载到 `R(A)` |
| `SETGLOBAL` | 将 `R(A)` 存储到全局变量 `K(Bx)` |
| `SETUPVAL` | 将 `R(A)` 存储到上值 `B` |
| `SETTABLE` | 将 `RK(C)` 存储到 `R(A)[RK(B)]` |
| `NEWTABLE` | 在 `R(A)` 中创建表 |
| `SELF` | 准备方法调用接收者和方法函数 |
| `ADD`..`POW` | 对 `RK(B)` 和 `RK(C)` 执行算术运算，在适用时使用元方法回退 |
| `IDIV` | Luax `//` floor division；integer 路径保留精确类型并支持 `__idiv` |
| `UNM`、`LEN` | 一元取负和长度，在适用时支持元方法 |
| `NOT` | Lua 真值取反 |
| `CONCAT` | 拼接寄存器 `R(B)` 到 `R(C)` |
| `JMP` | 将有符号偏移 `sBx` 加到 PC |
| `EQ`、`LT`、`LE` | 条件比较和跳过 |
| `TEST`、`TESTSET` | 用于条件和短路表达式的真值测试 |
| `CALL` | 调用 `R(A)` 中的函数，使用编码的 arg/result 计数 |
| `TAILCALL` | 尾调用 `R(A)` 中的函数并在可能时复用当前帧 |
| `RETURN` | 从帧返回固定或开放值 |
| `FORPREP`、`FORLOOP` | 数值 for 循环设置和迭代 |
| `TFORLOOP` | 泛型 for 循环迭代器调用 |
| `SETLIST` | 批量写入数组字段到表 |
| `CLOSE` | 关闭 `R(A)` 及以上位置的 open upvalue |
| `CLOSURE` | 从子 proto `Bx` 创建闭包并捕获上值 |
| `VARARG` | 将变长参数值加载到寄存器 |

## 阅读指引

- 编码辅助：`src/bytecode/opcode.hpp`
- 主分发：`src/vm/vm.cpp`
- 位布局与 RK 编码：[Compiler 指令格式](../compiler/bytecode/instruction-format.md)
- 数据移动：`src/vm/vm_handlers/vm_handlers_data.cpp`
- 全局与 upvalue：`src/vm/vm_handlers/vm_handlers_global_upvalue.cpp`
- table 与 `SETLIST`：`src/vm/vm_handlers/vm_handlers_table.cpp`
- 算术与元方法：`src/vm/vm_handlers/vm_handlers_arith.cpp`
- 一元与拼接：`src/vm/vm_handlers/vm_handlers_unary.cpp`
- 分支与比较：`src/vm/vm_handlers/vm_handlers_branch.cpp`
- 调用、返回与 vararg：`src/vm/vm_handlers/vm_handlers_call.cpp`
- 数值与泛型循环：`src/vm/vm_handlers/vm_handlers_loop.cpp`
- 闭包与 upvalue 关闭：`src/vm/vm_handlers/vm_handlers_closure.cpp`

这张映射是 opcode 语义到实现责任区的稳定入口。验证以
`tests/unit/vm/test_vm_dispatch.cpp` 的 handler 行为、compiler call-pipeline 测试和
`tests/contract/luax_language_semantics_contract.cpp` 的公开执行路径为准；所有这些证据都由 CMake/CTest
直接注册，避免维护脱离构建图的手写覆盖矩阵。
