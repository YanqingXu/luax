---
status: current
verified_against: include/; src/; tests/contract/; tests/fuzz/; tests/packaging/; CMakeLists.txt
last_checked: 2026-08-19
applies_to: stable source directory ownership map
---

# 源码目录责任地图

| 路径 | 责任 |
|---|---|
| `include/luax/` | 唯一公开 C++ SDK |
| `src/luax/` | façade、typed Host 实现和 CLI |
| `src/common/`、`src/io/` | 低层公共与输入设施 |
| `src/compiler/` | AST、lexer、parser、codegen、opcode |
| `src/core/` | VM/GC 对象模型 |
| `src/vm/` | state、dispatch、handler、call/frame/trace |
| `src/gc/` | collector 与阶段实现 |
| `src/runtime/` | 内部 policy、services、codec、PMR allocator |
| `src/stdlib/` | typed native 标准库 |
| `src/debug/` | 产品 trace/value serialization |
| `src/debugger/` | 未进入产品图的后继 debugger 工作区 |
| `tests/contract/` | 当前公开/跨层可执行合同 |
| `tests/fuzz/` | parser、verifier、typed bytecode、typed stdlib fuzz boundary |
| `tests/packaging/` | installed SDK 外部消费 |
| `tests/unit/` | 未进入当前 CMake 图的早期内部测试材料 |

```text
Public SDK → Luax façade → Compiler / VM
                         ↘ Runtime policy / typed stdlib
VM → Core objects → GC
```

CMake 是唯一物理构建 owner。新增 translation unit 必须进入一个明确的 Luax component，并由合同
验证其 public/include/link 边界；不要恢复手写 IDE 工程或兼容单体。
