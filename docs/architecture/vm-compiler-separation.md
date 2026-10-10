---
status: current
verified_against: CMakeLists.txt; cmake/LuaxFacadeTargetGraph.cmake; cmake/tests/RuntimeContracts.cmake; src/bytecode/opcode.hpp; src/bytecode/opcode.cpp; src/vm/; src/runtime/bytecode_verifier.cpp; src/debug/trace_types.hpp; tests/internal/luax_vm_compiler_separation_contract.cpp; tools/verify_m5_vm_compiler_separation.py; tools/compiled_source_model.py; upstream/porting-ledger.md
last_checked: 2026-10-09
applies_to: LUX-501 Luax::VM physical independence from lexer/parser/AST/compiler
---

# Luax::VM 与 Compiler 物理分离

## 结论

`LUX-501` 已使 `Luax::VM` 的源码集合、直接 include、目标链接闭包和真实可执行消费不依赖 lexer/parser/AST/codegen 或 `Luax::Compiler`。原先位于 `src/compiler/opcode.hpp/.cpp` 的共享指令 ABI 已迁到 `src/bytecode/opcode.hpp/.cpp`，由独立 `Luax::Bytecode` target 拥有；Compiler 只发射该 ABI，VM/verifier/trace 只消费该 ABI。

当前依赖方向为：

```text
Luax::Common ───────────────┐
Luax::Host ─────────────────┤
Luax::Bytecode ─────────────┼──► Luax::VM
Luax::Ast ──────────────────┐
Luax::Bytecode ─────────────┼──► Luax::Compiler ──► Luax::VM
```

`Luax::VM` 不存在指回 `Luax::Compiler` 或 `Luax::Ast` 的边。Compiler 依赖 VM 是当前 codegen/Proto/GC 构造模型的开发期单向依赖，不会反向进入 VM-only executable。

## 物理 owner

| Owner | 内容 | 禁止内容 |
|---|---|---|
| `Luax::Bytecode` | opcode enum、32-bit instruction fields、RK 编码、metadata 与名称 | lexer、parser、AST、codegen、VM handler |
| `Luax::VM` | core object/GC、loader/verifier、stdlib、trace、dispatch 与 handler | `src/compiler/` source；`compiler/`、`lexer/`、`parser/`、`ast/` include；Compiler/Ast/Runtime archive |
| `Luax::Compiler` | lexer、parser、AST consumption、codegen | 成为 VM 的反向依赖 |

`src/bytecode/opcode.hpp` 是内部 ABI，不因此成为 Host public header。LUX3 的公开 format identity 仍由 `include/luax/ByteIo.hpp` 提供；instruction implementation details 不穿透 C++ Host façade。

## 可执行闭包证据

`luax_vm_compiler_separation_contract` 的 CMake link 行只声明 `Luax::VM`。测试手工建立一个 strict-profile Proto，经 `BytecodeVerifier` 后执行 `LOADK/RETURN`，并验证 `2^53+1` integer 精确返回；源文件不包含 lexer/parser/AST/codegen/compiler header。

该 target 在每个平台生成 linker map。静态架构 Gate 同时检查：

- 配置后目标图中的 VM 源码集合不含 compiler/AST/lexer/parser/codegen source；
- VM-owned production roots 不含 compiler-owned include；
- 通过公开别名解析的 VM 直接依赖与传递闭包不含 Compiler/Ast/Runtime，允许的产品依赖只有 Common、Bytecode、Host；
- linker map 实际拉入 `luax_vm` 与 `luax_bytecode`，且没有 `luax_compiler`、`luax_ast` 或 `luax_runtime` archive；Host 仍是 VM 的允许直接依赖，但静态链接器在该用例未引用 Host symbol 时可不拉入其 archive；
- 旧 `src/compiler/opcode.hpp/.cpp` 不再存在。

目标图由 CMake 对当前配置求值并导出，不依赖源码清单变量名、单行声明或根脚本中的排版。
门禁只把实际编译的源文件作为 owner 证据，并沿对象库输入追踪依赖；未归属的对象输入会被拒绝。
这与配置后的链接依赖和最终 linker map 一起证明组件边界。

## 后续形成的生产边界

`LUX-506` 已在本项 VM 单向依赖基础上完成 [production Bundle Runtime](production-bundle-runtime.md)：
`Luax::Runtime` 只依赖 VM/Host/Bundle 并拒绝 source/raw LUX3，`Luax::DevelopmentRuntime` 才显式保留
Compiler。`LUX-501` 的证据仍只证明 VM owner 自身无反向依赖，生产 signature/compatibility gate 由
`LUX-506` 的独立合同负责。

`LUX-502` 已在不引入 parser/compiler oracle 的前提下完成[有界结构与总工作量合同](bounded-bytecode-verifier.md)。
`LUX-503` 又在该边界上交付[确定性的 `luaxc` 与 VM-only `luax-bytecode`](deterministic-bytecode-tools.md)，
`LUX-504/505` 已完成 [Bundle manifest](bundle-compatibility-manifest.md) 与[签名工具](signed-bundle-tools.md)；
`LUX-507` 已对 production Bundle/LUX3 loader 完成 corpus、mutation、fuzz 与资源强化，且新 fuzzer 仍只链接 Runtime/VM/Host/Bundle。
