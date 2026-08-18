---
status: current
verified_against: src/compiler/lexer/lexer.cpp; src/compiler/parser/parser.cpp; src/compiler/parser/parser_primary.cpp; src/compiler/codegen/expression_emitter.cpp; src/compiler/codegen/statement_emitter.cpp; src/compiler/codegen/codegen_stmt.cpp; src/vm/vm.cpp; src/vm/vm_handlers.cpp; src/stdlib/base_library.cpp; src/compiler/; src/vm/; src/runtime/; src/core/; src/gc/; tests/contract/luax_typed_base_core_contract.cpp
last_checked: 2026-08-19
applies_to: end-to-end execution path for print("hello")
---

# Hello World End-to-End

这篇 walkthrough 追踪最小脚本：

```lua
print("hello")
```

它的路径是：源码字符进入 Lexer，Parser 生成调用表达式 AST，CodeGenerator 写入字节码，VM 通过默认 `SwitchDispatch` 执行 `GETGLOBAL` / `LOADK` / `CALL`，最后 `CALL` 进入基础库的 `luaB_print`，把字符串写到 `stdout`。

## 观察基线

以只包含上述源码的 chunk 为输入，应用入口产生一行输出，反汇编入口产生一个顶层 Proto。这里保留稳定的技术结果，不维护临时文件和命令行操作步骤。

`lua_app` 的最终输出只有一行：

```text
hello
```

`lua_bytecode` 会输出这段 Proto：

```text
Proto
  source: <temporary file>
  linedefined: 0
  lastlinedefined: 0
  numparams: 0
  is_vararg: true
  maxStackSize: 3
  upvalues (0): (none)
instructions (5)
0000 | line 1 | GETGLOBAL | A=0 Bx=0 ; K[0] = string "print"
0001 | line 1 | MOVE | A=1 B=0 C=0
0002 | line 1 | LOADK | A=2 Bx=1 ; K[1] = string "hello"
0003 | line 1 | CALL | A=1 B=2 C=1
0004 | line 0 | RETURN | A=0 B=1 C=0
constants (2)
  K[0] = string "print"
  K[1] = string "hello"
```

后面的解释都围绕这 5 条指令展开。

## 1. Lexer：字符变成 Token

入口在 `Lexer::nextToken()`，它负责处理 peek 缓存并调用 `scanToken()` 取下一个词法单元，见 `src/compiler/lexer/lexer.cpp` 和 `src/compiler/lexer/lexer.cpp`。

`print("hello")` 被拆成这些 token：

| 源码片段 | Token 含义 | 相关实现 |
|---|---|---|
| `print` | identifier / name | `Lexer::identifier()`，`src/compiler/lexer/lexer.cpp` |
| `(` | 单字符操作符 | `Lexer::scanToken()`，`src/compiler/lexer/lexer.cpp` |
| `"hello"` | string literal | `Lexer::string()`，`src/compiler/lexer/lexer.cpp` |
| `)` | 单字符操作符 | `Lexer::scanToken()`，`src/compiler/lexer/lexer.cpp` |
| EOF | 输入结束 | `Lexer::scanToken()`，`src/compiler/lexer/lexer.cpp` |

这里还没有“函数调用”的概念。Lexer 只负责告诉后续阶段：有一个名字、一个左括号、一个字符串、一个右括号。

## 2. Parser：Token 变成 AST

`Parser::parse()` 从 `src/compiler/parser/parser.cpp` 开始循环读取语句。这个例子不是 `local`、`return` 或控制流语句，所以会进入表达式语句路径 `Parser::parseExprStmt()`，见 `src/compiler/parser/parser_stmt.cpp`。

表达式内部的关键点在 `Parser::parsePrimaryExpr()` 和 `Parser::parsePostfixExpr()`：

- `print` 先被解析成 `NameExpr`，见 `src/compiler/parser/parser_primary.cpp`。
- 后缀解析遇到 `(`，把前面的 `NameExpr` 作为被调用对象，构造 `CallExpr`，见 `src/compiler/parser/parser_primary.cpp`。
- `"hello"` 被解析成 `StringExpr` 并放入 `CallExpr::args`，见 `src/compiler/parser/parser_primary.cpp` 和 `src/compiler/parser/parser_primary.cpp`。
- 语句层确认表达式确实是 `CallExpr`，把它包装成 `CallStmt`，见 `src/compiler/parser/parser_stmt.cpp`。

简化后的 AST 形状是：

```text
Chunk
  CallStmt
    CallExpr
      func: NameExpr("print")
      args:
        StringExpr("hello")
```

AST 节点定义在 `src/compiler/ast.hpp`，其中 `StringExpr` 位于 `src/compiler/ast.hpp`，`CallExpr` 位于 `src/compiler/ast.hpp`。

## 3. CodeGen：AST 变成 Proto

`CodeGenerator::generate()` 创建当前 Proto，编译 chunk 中的语句，并在末尾补一条空返回，入口见 `src/compiler/codegen/codegen.cpp` 和 `src/compiler/codegen/codegen.cpp`。

对于语句级调用，`StatementEmitter::emitStmt(const CallStmt&)` 会复用 `emitCallExpr()`，然后把期望返回值改成 0 个，见 `src/compiler/codegen/statement_emitter.cpp`。这就是字节码里 `CALL A=1 B=2 C=1` 的原因：Lua 5.1 指令格式中 `C=1` 表示调用语句丢弃返回值。

`emitCallExpr()` 的几个关键动作在 `src/compiler/codegen/expression_emitter.cpp` 开始：

1. `print` 是全局名，`materializeValue()` 会生成 `GETGLOBAL`，见 `src/compiler/codegen/expression_emitter.cpp`。
2. 调用需要函数和参数位于连续寄存器。因为 `print` 先落在 `R0`，而调用基址选择为 `R1`，所以生成 `MOVE R1 R0`，对应 `src/compiler/codegen/expression_emitter.cpp` 之后的调用基址调整。
3. `"hello"` 是字符串常量，`StringExpr` 的访问器在 `src/compiler/codegen/expression_emitter.cpp`，最终用 `LOADK` 放入参数寄存器。
4. `CALL` 由 `codeABC(OpCode::CALL, base, bArg, 2)` 生成，随后语句层把 C 改为 1，见 `src/compiler/codegen/expression_emitter.cpp`。
5. chunk 末尾补 `RETURN A=0 B=1`，见 `src/compiler/codegen/codegen.cpp`。

寄存器视角如下：

```text
R0 = _ENV["print"]      -- GETGLOBAL
R1 = R0                 -- MOVE，让调用基址从 R1 开始
R2 = "hello"            -- LOADK
CALL R1, 1 arg, 0 ret   -- C=1 表示丢弃返回值
RETURN                  -- chunk 结束
```

## 4. VM Dispatch：逐条解释字节码

运行时入口最终会调用 `VM::executeProto(RuntimeServices&, LuaState*, Proto*, i32)`。这个函数先构造 `VMContext`，再选择 `RuntimeServices::dispatchStrategy` 或默认 `defaultDispatchStrategy()`，见 `src/vm/vm.cpp`。

默认策略是 `SwitchDispatch`。它恢复当前 `CallInfo`、`base`、`pc`，进入主循环，然后每条指令解码出 `op`、`A/B/C/Bx/sBx`，见 `src/vm/vm.cpp`。

这个例子经过的调度分支是：

| PC | 指令 | VM 行为 | 相关实现 |
|---|---|---|---|
| 0 | `GETGLOBAL R0 K0` | 从函数环境或全局表读取 `print`，放入 `R0`；当前由 handler 表处理 | `src/vm/vm.cpp`, `src/vm/vm_handlers.cpp` |
| 1 | `MOVE R1 R0` | 把函数值移动到调用基址；当前由 handler 表处理 | `src/vm/vm.cpp`, `src/vm/vm_handlers.cpp` |
| 2 | `LOADK R2 K1` | 把常量 `"hello"` 放入 `R2`；当前由 handler 表处理 | `src/vm/vm.cpp`, `src/vm/vm_handlers.cpp` |
| 3 | `CALL R1 2 1` | 调用 `R1` 中的函数，传入 1 个参数，不保留返回值；当前由 handler 表处理 | `src/vm/vm.cpp`, `src/vm/vm_handlers.cpp` |
| 4 | `RETURN R0 1` | chunk 返回，结束最外层执行；当前由 handler 表处理 | `src/vm/vm.cpp`, `src/vm/vm_handlers.cpp` |

其中 `GETGLOBAL` / `MOVE` / `LOADK` 等 opcode 已经有 `vm_handlers` 命令表入口，`GETGLOBAL` handler 内部通过 `VM::detail::gettable()` 读取全局表；表注册点见 `src/vm/vm_handlers.cpp`。调用族也进入同一张 handler 表。默认执行策略仍是 `SwitchDispatch`，也可以通过 `RuntimeServices::dispatchStrategy` 选择 table dispatch。`CALL` handler 通过 `VM::detail::precall()` 区分 Script 与 typed Host/native callable；typed callable 通过 Host boundary 或 `NativeCallFrame` 整理参数/结果，Script/yield/最外层返回则通过 `HandlerStatus` 交还控制流。

## 5. 标准库：`print` 写入 stdout

strict base 的 `print` 位于 `src/stdlib/base_library.cpp`，由 typed profile installer 安装到当前
module environment。它通过 typed argument reader 读取参数并写入 `RuntimeOutputSink`：

- 多个参数之间写入 tab。
- 每个参数通过 `std::fputs(..., stdout)` 输出。
- 最后写入换行并 `std::fflush(stdout)`。
- 不向 result builder 添加值，因此 `print` 没有脚本返回值。

所以 `CALL A=1 B=2 C=1` 的完整含义是：以 `R1` 中的 `print` 为函数，传入 `R2` 的 `"hello"`，调用后丢弃返回值。最终可见副作用不是栈上的值，而是标准输出中的 `hello\n`。

## 读完后的检查点

你可以用下面三件事确认自己已经串起整条链路：

1. 能解释为什么常量表里既有 `"print"` 又有 `"hello"`。
2. 能解释为什么调用前多出一条 `MOVE R1 R0`。
3. 能解释为什么 `CALL` 的 `C=1` 对应“0 个返回值”。
