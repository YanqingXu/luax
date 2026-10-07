---
status: current
verified_against: docs/compiler/codegen-responsibility-map.md; src/common/lua_error.hpp; src/compiler/codegen/codegen.hpp; src/compiler/codegen/codegen.cpp; src/compiler/codegen/codegen_binding.cpp; src/compiler/codegen/name_binder.hpp; src/compiler/codegen/name_binder.cpp; src/compiler/codegen/codegen_ops.hpp; src/compiler/codegen/function_compiler.hpp; src/compiler/codegen/function_compiler.cpp; src/compiler/codegen/expression_emitter.hpp; src/compiler/codegen/expression_emitter.cpp; src/compiler/codegen/statement_emitter.hpp; src/compiler/codegen/statement_emitter.cpp; src/compiler/codegen/codegen_stmt.cpp; src/compiler/codegen/codegen_types.hpp; src/compiler/codegen/codegen_context.hpp; src/compiler/codegen/codegen_state.hpp; src/compiler/codegen/jump_patcher.hpp; src/compiler/codegen/jump_patcher.cpp; src/compiler/codegen/scope_manager.hpp; src/compiler/codegen/scope_manager.cpp; src/compiler/codegen/bytecode_builder.hpp; src/compiler/register_allocator.hpp; tests/unit/compiler/test_codegen_result_types.cpp; tests/unit/compiler/test_codegen_state.cpp; tests/unit/compiler/test_codegen_characterization.cpp; tests/unit/compiler/test_jump_patcher.cpp; tests/unit/compiler/test_scope_manager.cpp; tests/unit/compiler/test_expression_emitter.cpp; tests/unit/compiler/test_statement_emitter.cpp; tests/unit/compiler/test_symbol_binding.cpp; src/compiler/; tests/unit/compiler/; tests/lua/bytecode/; tests/lua/control_flow/
last_checked: 2026-07-11
applies_to: current AST-to-Proto bytecode generator
---

# Lua 字节码生成设计说明

本文描述产品代码中的字节码生成主线。编译器使用显式的 `SymbolRef`、`ValueResult`、`CondResult`、`LValueRef` 和 `CallResultInfo` 建模不同 lowering 通道。

## 1. 当前主线

当前编译链可以概括为：

```text
source
  -> Lexer / Parser
  -> AST
  -> SymbolRef
  -> ValueResult / CondResult / LValueRef / CallResultInfo
  -> Proto
  -> VM execution
```

核心文件：

| 文件 | 当前职责 |
|---|---|
| `src/compiler/parser/parser.hpp` + `src/compiler/parser/parser*.cpp` | 将 token 流解析为 AST；实现按语句、表达式、函数、表构造等边界拆分 |
| `src/compiler/codegen/codegen.hpp` + `src/compiler/codegen/codegen*.cpp` | 编译总控，生成顶层/子函数 `Proto`；binding / expression / statement / jump lowering 已由专门 helper 承载 |
| `src/compiler/codegen/name_binder.hpp/.cpp` | 名字解析和 `SymbolRef` 到右值 / 左值通道的转换 |
| `src/compiler/codegen/jump_patcher.hpp/.cpp` | `CodeGenerator` 的 jump-list、pending jump 和 PC offset 回填边界 |
| `src/compiler/codegen/scope_manager.hpp/.cpp` | `CodeGenerator` 的 local / block / upvalue 作用域生命周期边界 |
| `src/compiler/codegen/expression_emitter.hpp/.cpp` | `CodeGenerator` 的 ValueResult / CondResult / CallResultInfo / LValueRef 表达式 lowering 边界 |
| `src/compiler/codegen/statement_emitter.hpp/.cpp` | `CodeGenerator` 的 statement / block lowering 边界 |
| `src/compiler/codegen/codegen_types.hpp` | 编译管线结果类型：`SymbolRef`、`ValueResult`、`CondResult`、`LValueRef`、`CallResultInfo` |
| `src/compiler/codegen/codegen_context.hpp` | 局部变量、upvalue、block 与跳转上下文 |
| `src/compiler/codegen/codegen_state.hpp` | `CodeGenerator` 分片共享的当前 `Proto`、PC、行号、寄存器、上下文和 bytecode builder |
| `src/compiler/codegen/codegen_ops.hpp` | 分片共享的低层发射 / 指令参数回填 / 行号与寄存器 guard |
| `src/compiler/codegen/function_compiler.hpp/.cpp` | 子函数 `Proto` 编译、closure upvalue 发射和 debug metadata 附加 |
| `src/compiler/codegen/bytecode_builder.hpp` | 当前 `Proto` 的指令、行号、常量、子原型和局部调试信息写入边界 |
| `src/compiler/register_allocator.hpp` | 临时寄存器分配、回收与 `maxStackSize` 维护 |
| `src/bytecode/opcode.hpp/.cpp` | Compiler/VM 共享、由 `Luax::Bytecode` 拥有的 Lua 5.1 风格指令 ABI |
| `src/core/function.hpp/.cpp` | `Proto`、`Function`、closure 与 upvalue 容器 |

`src/compiler/ast.hpp/.cpp` 保留在 compiler 根目录，因为 AST 是 parser 输出、codegen 输入的共享模型。opcode ABI 已由 `LUX-501` 迁到 `src/bytecode/opcode.hpp/.cpp`，使 codegen 依赖独立 Bytecode owner，而 VM 不再包含 compiler 路径。

更细的拆分边界见 `docs/compiler/codegen-responsibility-map.md`。该文档记录 `CodeGenerator` 职责地图和 characterization 测试护栏。

## 2. 生成结果：Proto

`Proto` 是字节码生成的最终产物。它承载：

- 指令序列。
- 常量表。
- 子函数原型。
- upvalue 名称与捕获信息。
- 局部变量调试信息。
- 源码行号信息。
- `maxStackSize`、参数个数、vararg 标记等执行元数据。

换句话说，`CodeGenerator::tryGenerate()` / `CodeGenerator::generate()` 的目标不是“直接执行 AST”，而是把 AST 规整成 VM 可执行的函数原型。

`tryGenerate()` 是当前的显式错误返回入口，返回 `std::expected<Proto*, CodegenError>`。旧的 `generate()` 仍保留 `Proto*` public API，内部通过 `tryGenerate()` 生成；失败时继续抛出 `CodegenError`，用于兼容已有调用点。

## 3. 当前结果类型

### SymbolRef

`SymbolRef` 是名字绑定结果，负责把 `NameExpr` 解析成三类位置：

- `Local`：当前函数栈帧中的局部寄存器。
- `Upvalue`：外层函数捕获的变量。
- `Global`：全局表中的名字，当前实现通过字符串常量索引记录。

典型路径：

```text
NameExpr("x")
  -> resolve("x")
  -> SymbolRef::Local / Upvalue / Global
```

这样读路径和写路径可以共享同一套绑定逻辑，再分别转成 `ValueResult` 或 `LValueRef`。

### ValueResult

`ValueResult` 描述“右值”。它的目标是延迟决定值是否必须落到寄存器中：

- 字面量可以先保留为 immediate 或常量表索引。
- 已在寄存器中的值可直接复用。
- 全局读取、表索引、函数调用等可以记录为待物化结果。
- 多返回值通过独立标记表达，不再和普通单值混在一起。

`ValueResult` 现在是纯 `std::variant` payload：
`None`、`Immediate`、`ConstantRef`、`RegisterRef`、`PendingLoad`、`Relocatable`、`MultiRet` 和 `PendingJump`。`ValueResultVisitor` / `ValueResult::visit()` 是读取 payload 的主入口；`ExpressionEmitter` 的物化、RK/register 转换、多返回值收敛、truthiness 和 owned-register 查询均按 payload visitor 分发。旧的 `kind` / `reg` / `constIndex` mirror、`legacyFields()` 快照桥和 drift probe 已删除；当前结构由 compiler contracts 和运行语义测试直接覆盖。

常见转换：

```text
emitValue(expr)
  -> ValueResult
  -> valueToRK() / valueToAnyReg() / materializeValue()
```

### CondResult

`CondResult` 描述条件表达式，核心是两条跳转链：

- `trueList`：条件为真时需要回填的跳转。
- `falseList`：条件为假时需要回填的跳转。

它用于 `if`、`while`、`repeat-until`、逻辑短路和比较表达式布尔物化。这样条件生成可以保留控制流形态，而不是过早把所有条件都变成布尔常量。

### LValueRef

`LValueRef` 描述“可写位置”：

- 局部变量槽位。
- upvalue 槽位。
- 全局变量名。
- 表索引位置。

赋值流程应先解析左值位置，再把右值物化或展开到目标位置：

```text
emitLValue(target)
emitValue(value)
emitStore(target, value)
```

`AssignmentPlan` 保存跨求值阶段稳定的目标位置和右值。索引目标的表必须在求键之前保存，
表和键随后也不能随闭包修改局部变量而变化；元方法、后续左值以及写回操作都可能执行用户代码。
多个右值必须先物化，包括后面仍有需要求值但丢弃结果的表达式时。写回保持从右到左的顺序，
重复目标也遵守该规则。仅单目标、单个字面量或局部变量读取的立即赋值允许借用原寄存器；
`isPassiveValue()` 对其他表达式采取保守判断。

行为回归由 `luax_language_semantics_contract` 覆盖索引/算术/写回元方法、左值中的调用、
多余右值、重复目标和多返回值组合。

赋值、局部声明和 generic-for 的固定数量结果共用 `ExpressionEmitter::emitFixedValues()`：
按顺序求值全部表达式，固定中间结果，按需展开末尾 call/vararg，并执行多余表达式后丢弃结果。
`FixedValueList` 用连续寄存器窗口表示结果，缺少的位置由 `valueAt()` 表示为 nil；局部声明和
generic-for 通过 `emitFixedValuesToRegisters()` 一次补齐 nil。只有单次立即写回可以保留一个
未物化操作数。局部变量名称在全部初始化表达式完成后才声明，避免改变遮蔽和闭包绑定语义。
return、调用参数和表构造器仍保留各自的开放多返回值语义。

### CallResultInfo

`CallResultInfo` 描述函数调用和 vararg 的结果位置：

- 调用基址 `baseReg`。
- 发出调用指令的位置 `instructionPc`。
- 是否处于开放多返回值模式。

它用于保持 Lua 的多返回值规则：普通表达式收敛为单值，列表最后一个调用/vararg 可以展开，括号会强制单值收敛。

## 4. 寄存器模型

当前 VM 是寄存器机。生成器必须维护几个约定：

- 活跃局部变量占据低位寄存器。
- 临时表达式从 `RegisterAllocator::current()` 开始申请。
- 语句结束后通常把空闲寄存器恢复到活跃局部变量之后。
- 调用表达式要求函数、self、参数和返回值区域在连续寄存器中。
- `Proto::maxStackSize` 必须覆盖当前函数执行期间可能用到的最高寄存器。

建议从 `RegisterAllocator` 的方法读起：`alloc()`、`freeReg()`、`resetToLocals()`、`restore()`、`ensureAtLeast()`。

## 5. 名字、值、条件、左值的分层

当前实现最重要的可读性边界是“同一个 AST 表达式在不同语境下会走不同通道”：

| 语境 | 入口 | 结果类型 |
|---|---|---|
| 读取表达式值 | `emitValue()` | `ValueResult` |
| 条件判断 | `emitCondResult()` / `emitCondResultTrue()` | `CondResult` |
| 赋值目标 | `emitLValue()` | `LValueRef` |
| 函数调用/vararg | `emitCallExpr()` / `emitVarargExpr()` | `CallResultInfo` |
| 名字解析 | `resolve()` | `SymbolRef` |

这也是后续继续收口 `CodeGenerator` 的自然边界：`NameBinder`、value/condition/lvalue lowering、call lowering、statement lowering 和 function-level compilation 已经独立。`BytecodeBuilder` 已经存在，当前角色是约束对 `Proto` 的直接写入。

## 6. 语句生成概览

- `LocalStmt`：先分配局部槽位，再生成初始化表达式；最后补 nil 或展开多返回值。
- `AssignStmt`：先收集所有左值位置，再按 Lua 多赋值规则生成右值并存储。
- `ReturnStmt`：根据最后一个表达式是否可展开决定返回值数量；单值 `return f()` 可生成 `TAILCALL`。
- `IfStmt` / `WhileStmt` / `RepeatStmt`：通过 `CondResult` 和 patch list 回填跳转。
- `ForNumStmt` / `ForInStmt`：按 Lua 5.1 寄存器布局发出循环控制指令。
- `FunctionStmt`：编译子 `Proto`，发出 `CLOSURE`，再发出 upvalue 捕获伪指令。

`block()` 逆序扫描一次，以一个名称集合累计后续读取，只为每条局部声明保存是否可省略 nil
初始化的判断，不复制每个后缀集合。对闭包与嵌套块的读取保持保守处理；repeat 体内仍强制初始化。
语义合同还要求包含 2,000 个不同名称读取的代码块在 16 MiB module 预算内完成编译。

`LocalVarScope` 分别维护完整的局部变量调试记录和未关闭声明的索引栈。名称查找、捕获检查及
作用域退出只访问索引栈，已经结束的作用域不会增加后续绑定成本。声明可先于寄存器窗口激活，
以支持 local function 的递归；关闭作用域仍在历史记录中保留原来的 startpc/endpc 和捕获标记。

## 7. 物理组件边界

`CodeGenerator` 是编译总控类，其物理边界如下：

- `name_binder.hpp/.cpp`：名字解析与 `SymbolRef` 转换。
- `codegen_binding.cpp`：保留 `CodeGenerator` public binding API 的稳定 wrapper。
- `expression_emitter.hpp/.cpp`：承载 `emitValue()`、`emitCondResult()`、`emitLValue()`、调用、vararg 和表构造。
- `statement_emitter.hpp/.cpp`：承载 `statement()`、各 `emitStmt()`、`block()` 和语句级控制流 lowering。
- `function_compiler.hpp/.cpp`：函数编译、closure upvalue 装配和 debug metadata。
- `codegen_stmt.cpp`：保留 `CodeGenerator` 内部兼容转发，避免 emitter 直接知道 `FunctionCompiler` 成员布局。
- `codegen_state.hpp`：分片共享状态。
- `codegen_ops.hpp`：共享 `codeABC` / `codeABx` / `codeAsBx` pending-jump flush、指令参数回填和 `LineGuard` / `RegisterGuard`。
- `jump_patcher.hpp/.cpp`：jump-list、`PatchList`、pending `jpc_` 和 `fixJump/getJump` 回填操作。
- `bytecode_builder.hpp`：当前 `Proto` 写入边界。

这些组件共享 `CodegenState`，但 ownership 和写入边界保持显式。任何组件迁移都必须保持 Proto 输出与 result-type 契约不变，并由 symbol/value/condition/lvalue/call/multret 测试证明。

## 8. 阅读顺序

1. `src/compiler/codegen/codegen_types.hpp`：先看五个结果类型。
2. `src/compiler/register_allocator.hpp`：理解寄存器分配。
3. `src/compiler/codegen/codegen_context.hpp`：理解局部变量、upvalue 与 block。
4. `src/compiler/codegen/codegen_state.hpp`、`src/compiler/codegen/codegen_ops.hpp` 和 `src/compiler/codegen/bytecode_builder.hpp`：理解共享状态、低层发射工具和 `Proto` 写入边界。
5. `src/compiler/codegen/codegen.hpp`：看当前总控 API。
6. `src/compiler/codegen/name_binder.cpp`、`src/compiler/codegen/expression_emitter.cpp`、`src/compiler/codegen/statement_emitter.cpp`、`src/compiler/codegen/jump_patcher.cpp`、`src/compiler/codegen/function_compiler.cpp`：按 `resolve -> emitValue/emitCond/emitLValue -> emitStmt -> jump patching -> compileFunction` 的顺序读。
7. `tests/unit/compiler/test_*pipeline.cpp`：把测试当作可执行示例。
