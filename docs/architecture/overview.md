---
status: current
verified_against: CMakeLists.txt; include/luax/; src/luax/; src/common/; src/core/; src/bytecode/; src/compiler/; src/vm/; src/gc/; src/stdlib/; src/runtime/; tests/contract/; tests/internal/luax_vm_compiler_separation_contract.cpp; tests/packaging/
last_checked: 2026-10-19
applies_to: current high-level architecture and source layout
---

# 架构总览

Luax 是 C++23 脚本语言与运行时。公开宿主只接触 `include/luax` 的 Runtime、Isolate、handle、
typed Host、execution 和 memory 类型；内部流水线为：

```text
source / verified LUX3
  → Lexer / Parser / AST
  → CodeGenerator / Proto
  → Script Function
  → VM dispatch
  → detached public results / structured suspension
  → owner-thread resume or cancel
```

内存观测使用 Process → Service → Shard → Generation → Module → Invocation 六层 scope，并以
Runtime/Compiler/Debugger/Host category 正交分区；`Isolate::metricsSnapshot()` 同时发布 GC 的 object-level
mark/sweep/finalizer 工作量，见 [resource category 与 GC work 指标](resource-category-and-gc-metrics.md)。

执行控制由单一内部 safepoint authority 汇总 instruction、native work、自动 GC assist、deadline/cancellation 与
coalesced debug signal；公开 observer 只在 owner thread 收到 typed 事件，见
[统一 execution safepoint](unified-execution-safepoints.md)。

Host callback 可显式返回 completed 或 suspended；VM 保存真实调用帧并由代际 `ContinuationHandle` 在 owner
thread 恢复或撤销，见 [结构化 suspension 与 continuation 主链](structured-continuation-suspension.md)。
挂起原因由中立 `AwaitRequest` 表达；foreign completion 只能把 pointer-free `TransferValue` 投递到 owner queue，
由 owner 校验并物化进 VM，见 [中立 AwaitRequest 与跨线程 TransferValue](async-await-transfer-boundary.md)。
complete/cancel/timeout/shutdown/generation retirement 由 owner-turn 单赢家终态统一仲裁，见
[Continuation 单赢家终态仲裁](continuation-terminal-arbitration.md)。
同一 logical invocation 的 instruction/native/heap/retained/Host 预算跨每次挂起继承，resume 不补充剩余额度，见
[Continuation 跨 turn 预算继承](continuation-budget-inheritance.md)。
late/duplicate/stale、owner violation、cancel storm 与 close-with-pending 的有界压力及 TSan 证据见
[Continuation 压力与竞态证据](continuation-race-stress-evidence.md)。
Bind 对显式批准的 C++ async return 只生成同一 Host suspension，见
[Bind 结构化异步返回](bind-structured-async-returns.md)；完成线程以
[Bind detached 异步完成包](bind-detached-async-completions.md) 只投递有界数据。

## 命名空间

公开 C++ 接口位于 `luax`；编译器、VM、GC 和运行时内部类型统一位于 `luax::core`。
`luax::detail` 保留公开接口的实现辅助类型。CMake 导出目标继续使用 `Luax::` 前缀。

公共短类型只在 `<luax/Types.hpp>` 的 `luax` 中定义；`luax::core` 通过父命名空间查找直接使用
`i64`、`StrView`、`Opt`、`Str`、`Vec` 等名称。内部计费容器在 `src/common/owned_types.hpp` 中
使用 `OwnedStr`、`OwnedVec`、`OwnedHashMap`、`OwnedHashSet`、`OwnedMap`、`OwnedSet`，对象所有权直接使用
`LuaOwnedPtr`，保留快照分配器和定制删除器语义。`src/common/lua_types.hpp` 只定义运行时类型和前向声明，
并包含拥有型头。见 [公共短类型](../runtime/luax-cpp-facade.md#公共短类型)。

## 源码 owner

| 层 | 路径 | 当前职责 |
|---|---|---|
| Public SDK | `include/luax/` | C++23 façade 与稳定错误/配置/值合同 |
| Façade | `src/luax/` | Runtime/Isolate 编排、typed Host 实现、CLI |
| Frontend | `src/compiler/lexer/`, `parser/`, `ast.*` | 源码到 AST |
| Bytecode ABI | `src/bytecode/opcode.hpp/.cpp` | Compiler 发射、VM 消费的独立指令编码与元数据 |
| Codegen | `src/compiler/codegen/` | AST 到 profiled Proto |
| Core | `src/core/` | Value、Table、Function、Proto、GC 对象 |
| VM state/dispatch | `src/vm/state/`, `src/vm/` | 帧、栈、调用、指令与 safepoint |
| GC | `src/gc/` | mark/sweep/weak/finalize、barrier 与 managed size |
| Standard library | `src/stdlib/` | `NativeCallFrame` typed callback 与 profile installer |
| Runtime internals | `src/runtime/` | execution/resource policy、frozen LUX3、有界 verifier、services、PMR 适配 |
| Diagnostics | `src/debug/` | JSON trace 与只读值序列化 |
| Input | `src/io/` | 文件/缓冲输入基础设施 |

未进入产品图的旧 `src/debugger` 工作区、条件 feature switch 和专用测试材料已由 LUX-402 退役；产品仍保留
`src/debug/` typed trace/serializer，但不发布交互式 debugger。未来实现必须基于统一 safepoint 和有界 Debugger
domain 重新进入产品图，见 [退役 debugger 工作区](retired-debugger-workspace.md)。旧 C API、`src/lib` 栈式标准库、
解释器/REPL/bytecode 工具和手写 Visual Studio 图已由 LUX-305/306 删除。

## Function 与调用边界

内部 `Function` 只有 `Script/Host/Native` 三种精确表示。Script 持有 `Proto`；Host 持有
move-only public callback；Native 只接收 VM-owned `NativeCallFrame&`。公开 API 不暴露内部状态、
栈索引、GC 指针或 Proto。

## 构建目标

CMake 是唯一构建图，项目只启用 CXX。安装包导出
`Luax::Common/Ast/Bytecode/VM/Compiler/Host/Runtime/DevelopmentRuntime`、header-only `Luax::Bind`、`include/luax` 和可选 CLI。`LUX-501`
已使 `Luax::VM` 的源码/include/link 闭包不依赖 Compiler/AST，见 [VM 与 Compiler 物理分离](vm-compiler-separation.md)。
`LUX-506` 又把生产 `Luax::Runtime` 去编译器化，源码编译只由显式 `Luax::DevelopmentRuntime` 提供。

测试以 `tests/contract` 的公开/跨层合同、安装后 package consumer、符号扫描、sanitizer 和六个
产品 fuzz boundary 为当前 gate。`luax_refactor_units` 编译 `tests/unit` 中明确登记的重构回归子集；
其余早期 YanLua 内部测试材料不属于当前构建目标，不能用来证明已删除能力仍受支持。

## 阅读入口

- [Luax product targets](luax-product-targets.md)
- [Execution pipeline](execution-pipeline/overview.md)
- [Internal trampoline removal](internal-trampoline-removal.md)
- [Standard library](../stdlib/overview.md)
- [Runtime memory contract](../runtime/memory-contract.md)
- [Resource category and GC work metrics](resource-category-and-gc-metrics.md)
- [Unified execution safepoints](unified-execution-safepoints.md)
- [Structured continuation suspension](structured-continuation-suspension.md)
- [Neutral AwaitRequest and TransferValue](async-await-transfer-boundary.md)
- [Continuation terminal arbitration](continuation-terminal-arbitration.md)
- [Continuation budget inheritance](continuation-budget-inheritance.md)
- [Continuation race stress evidence](continuation-race-stress-evidence.md)
- [Bind structured asynchronous returns](bind-structured-async-returns.md)
- [Bind detached asynchronous completions](bind-detached-async-completions.md)
- [Bounded bytecode verifier](bounded-bytecode-verifier.md)
- [Production Bundle loader hardening](bundle-loader-hardening.md)
