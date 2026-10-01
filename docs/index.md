---
status: current
verified_against: docs/architecture/overview.md; docs/architecture/luax-product-targets.md; docs/architecture/m3-core-boundary-review.md; docs/architecture/zero-c-abi-gate.md; docs/architecture/typed-execution-control.md; docs/architecture/typed-memory-resource.md; docs/architecture/allocation-domain-inventory.md; docs/architecture/hierarchical-memory-ledgers.md; docs/architecture/execution-pipeline/overview.md; docs/compiler/lexer.md; docs/compiler/parser.md; docs/compiler/bytecode-generation.md; docs/vm/runtime/overview.md; docs/runtime/luax-cpp-facade.md; docs/runtime/value/overview.md; docs/runtime/table/overview.md; docs/runtime/functions/overview.md; docs/runtime/memory-contract.md; docs/gc/implementation.md; docs/knowledge/source-document-map.md; docs/release/release-checklist.md; include/luax/; src/luax/; src/compiler/; src/vm/; src/core/; src/gc/; tests/lua/official/
last_checked: 2026-08-20
applies_to: technical documentation entry point
---

# Lua 解释器技术实现百科

`docs/` 只收录架构、算法、运行时语义、兼容性边界、验证方法和源码映射。每个主题保留一个权威入口；项目状态、路线图、AI 指令、命令清单和按用例拆分的短页不进入百科。

## 技术模块

| 数据流阶段 | 内容 | 权威入口 |
|---|---|---|
| Architecture | 产品目标图、M3 核心边界与零 C ABI Gate、allocation domain/债务清单、六层内存账本、统一 safepoint、分层、端到端数据流、跨模块不变量和完整 walkthrough | [Luax 产品目标图](architecture/luax-product-targets.md)、[M3 核心边界复审](architecture/m3-core-boundary-review.md)、[零 C ABI Gate](architecture/zero-c-abi-gate.md)、[Allocation domain 清单](architecture/allocation-domain-inventory.md)、[六层内存账本](architecture/hierarchical-memory-ledgers.md)、[统一 execution safepoint](architecture/unified-execution-safepoints.md)、[架构总览](architecture/overview.md)、[执行流水线](architecture/execution-pipeline/overview.md) |
| Compiler | Lexer、Parser、AST、binding、CodeGen、控制流、寄存器与字节码格式 | [Lexer](compiler/lexer.md)、[Parser](compiler/parser.md)、[字节码生成](compiler/bytecode-generation.md) |
| VM | opcode 语义、dispatch、寄存器窗口、调用/返回、native call 和 trace | [指令集](vm/instruction-set.md)、[VM Runtime](vm/runtime/overview.md)、[Trace](vm/trace-system.md) |
| Runtime | Luax C++23 宿主门面、typed Host/observer/cancellation/debug signal/memory resource、Value、Table、Metatable、Function、Closure、Upvalue 与内存合同 | [Luax C++ 门面](runtime/luax-cpp-facade.md)、[Typed HostFunction](architecture/typed-host-function.md)、[Typed execution control](architecture/typed-execution-control.md)、[统一 execution safepoint](architecture/unified-execution-safepoints.md)、[Typed memory resource](architecture/typed-memory-resource.md)、[Value](runtime/value/overview.md)、[Table](runtime/table/overview.md)、[Function](runtime/functions/overview.md)、[内存合同](runtime/memory-contract.md) |
| Quality | PR sanitizer fuzz smoke 与 scheduled 长 fuzz 分层；Luax C++ façade soak 尚待重建 | [长稳与 Fuzz 合同](quality/endurance.md) |
| Release | RC/正式版本的同 SHA 证据、仓库治理、SBOM、校验和与回滚 | [发布门禁](release/release-checklist.md)、[平台支持](release/platform-support.md) |
| GC | root/object graph、mark/sweep、barrier、weak table、finalizer 和 StringPool | [GC 总览](gc/overview.md)、[GC 实现](gc/implementation.md)、[弱表](gc/weak-table.md)、[StringPool](gc/string-pool.md) |
| Standard Library | typed 产品调用帧、精确整数、pinned Luau integer 差异与已批准的同步 value 库语义 | [Typed 标准库调用帧](architecture/typed-standard-library-frames.md)、[标准库边界](stdlib/overview.md)、[精确整数标准库语义](architecture/integer-standard-library-semantics.md)、[Luau integer case matrix](architecture/luau-integer-case-matrix.md)、[库实现边界](stdlib/library-reference/overview.md) |
| Compatibility | Lua 5.1 支持面、实现自由度、高风险差异和验证门槛 | [兼容性边界](compatibility/lua51/overview.md) |
| Diagnostics | 错误分类、阶段二分、trace、source/line 与 traceback | [诊断指南](debugging/overview.md)、[Trace](vm/trace-system.md) |
| Testing | unit、Lua behavior、official、regression 与 golden 的证据分工 | [测试策略](testing/testing-strategy.md) |
| Source Map | 源码、文档与测试责任区 | [源码映射](knowledge/source-document-map.md)、[目录地图](knowledge/source-map/directory-map.md) |

## 建议阅读顺序

业务宿主接入先读 [RuntimeV2 本地参考宿主](architecture/game-reference-host.md)，通用新增接口见
[detached binary codec](architecture/transfer-value-codec.md) 和
[Host catalog / AST lint](architecture/host-api-tooling-and-strict-lint.md)。
本地有界并发、去重和事件回放见 [参考宿主调度](architecture/reference-host-scheduling.md)。

先读 [执行流水线](architecture/execution-pipeline/overview.md)，再沿真实数据流推进：

1. **Compiler**： [Lexer](compiler/lexer.md) → [Parser](compiler/parser.md) → [字节码生成](compiler/bytecode-generation.md) → [控制流 lowering](compiler/control-flow/overview.md)
2. **VM**： [指令编码](compiler/bytecode/instruction-format.md) → [指令集](vm/instruction-set.md) → [VM Runtime](vm/runtime/overview.md)
3. **Runtime**： [Value](runtime/value/overview.md) → [Table/Metatable](runtime/table/overview.md) → [Function/Upvalue](runtime/functions/overview.md)
4. **GC**： [对象图与阶段](gc/overview.md) → [算法实现](gc/implementation.md) → [弱表](gc/weak-table.md) → [StringPool](gc/string-pool.md)

需要观察动态行为时再读 [Trace 系统](vm/trace-system.md) 和 [诊断指南](debugging/overview.md)。需要定位改动责任区时使用 [源码映射](knowledge/source-document-map.md)。

## 质量边界

- 事实必须由 `verified_against` 中仍存在的源码或测试支撑。
- 文档描述不变量和责任边界，不复制完整 API、命令帮助或测试清单。
- 同一事实只在一个主题页展开；其他页面使用链接，不维护第二份正文。
- 易变化的数量和进度只由自动化产生，不手工散落在技术页。
- C++ 示例区分 owning、root、GC edge 和 observer，不用“现代化”名义改变 Lua 对象语义。
