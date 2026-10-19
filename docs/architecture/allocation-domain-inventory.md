---
status: current
verified_against: include/luax/Types.hpp; include/luax/Async.hpp; include/luax/bind/AsyncCompletion.hpp; include/luax/bind/Function.hpp; include/luax/bind/ValueCodec.hpp; src/runtime/allocation_domain.hpp; src/runtime/lua_allocator.hpp; src/runtime/execution_policy.hpp; src/runtime/runtime_services.hpp; src/common/lua_types.hpp; src/common/owned_types.hpp; src/core/gc_object.hpp; src/core/gc_string.cpp; src/core/string_pool.hpp; src/core/userdata.cpp; src/core/function.cpp; src/gc/garbage_collector.hpp; src/gc/garbage_collector.cpp; src/vm/vm_call.cpp; src/vm/state/global_state.cpp; src/vm/state/lua_state.hpp; src/vm/state/execution_state.cpp; src/compiler/parser/parser.cpp; src/compiler/codegen/codegen_state.hpp; src/compiler/codegen/codegen.cpp; src/luax/runtime.cpp; src/debug/ring_trace_sink.hpp; tests/internal/luax_domain_owned_allocator_contract.cpp; tests/internal/luax_gc_allocation_transaction_contract.cpp; tests/contract/luax_allocation_inventory.json; tools/verify_m4_allocation_domains.py; docs/architecture/retired-debugger-workspace.md; CMakeLists.txt
last_checked: 2026-10-19
applies_to: LUX-400 inventory, LUX-402 physical ownership, LUX-406 Host logical metering, LUX-601/602 continuation ownership, and BIND-403 completion packets
---

# Allocation domain 与全路径分配清单

## 结论

`LUX-400` 已建立 Runtime、Compiler、Debugger 三个内部 allocation domain，并把 Host 明确标记为外部所有权
边界。`tests/contract/luax_allocation_inventory.json` 对 `include/luax/` 与 `src/` 中已知的默认/未绑定分配构造及
domain-aware 构造做逐文件精确计数；`luax_m4_allocation_domain_contract` 在任一构造增加、删除或跨文件移动时
fail closed，要求评审者重新生成并审阅差异。

`LUX-402` 第一阶段现已引入 scope-aware owned aliases，并把 Compiler 的默认/未绑定计数降为 0；随后关闭
active Debug 的显式格式化绕行；退役的 `Upvalue/Userdata` 自分配工厂也已删除。未进入产品图的旧 debugger workspace
及其死 feature switch 随后正式退役；产品 `LuaReallocVector` 也已保存 allocator 快照并删除 C heap 回退。GC 对象块、
长字符串外部载荷、userdata payload 与 Runtime-owned HostFunction holder 又统一为 allocator 快照所有权。随后删除
默认 `makeUnique` 工厂，并把根/子线程 `LuaState` 与 isolated `EngineContext` 对象块统一到 allocation header。Proto/
StringPool hash storage、typed Host bridge 的两组内部参数暂存，以及 cancellation state/request control block 随后
也改为 allocator 快照所有；不可达的 MSVC proxy 全局注册表也已删除。未使用的内部 `Func = std::function` 别名最后被
删除；公开 `<luax/Types.hpp>` 新增的 `Func` 属于 Host 所有权。BIND-103 的 `ValueCodec.hpp`、BIND-104 的 typed `callAs` 和 BIND-200 的 descriptor shape storage 均保留为
Host-owned 默认容器；它们由 Result 错误诊断、字符串 detachment、`ReturnSink`、public call orchestration 或注册期
descriptor 产生。LUX-406 现以稳定 logical units 在受支持 crossing/转换前计费，不把这些外部所有权伪装成 Runtime
physical allocation。BIND-403 的 producer limit snapshot、detached packet values 和 bounded failure fields 同样是
Host-owned，并在任何 payload copy 前受 result/TransferValue/error limits 约束。当前精确总数为 Runtime 64、Compiler 0、Debugger 0、Host 393；Runtime 的 64 个命中又被精确分为 8 个
allocator adapter 定义、12 个有数量上限的 Host/control-plane 元数据、1 个显式配对的实现元数据和 43 个转交
`LUX-406` 负责且已关闭的 Host boundary 值。设计与动态失败证据见
[域感知默认所有权](domain-owned-allocators.md)。`LUX-402` 已按 hard-limit 退出标准关闭。

The inventory is not an allowlist。清单中的默认/未绑定条目全部是显式债务，不因被记录而得到豁免；它也不把
标准库、操作系统或第三方实现内部不可见的分配冒充为已穷尽。因此本切片关闭的是“建立域身份并盘点源码中可见
分配构造”，不是 M4 的全路径或分层 hard heap limit。

## 所有权边界

| 边界 | 当前身份与资源 | 后续关闭者 |
|---|---|---|
| Runtime | `AllocationDomain::Runtime`；进入六层 `HierarchicalMemoryResource` | `LUX-402` |
| Compiler | `AllocationDomain::Compiler`；parser 与 CompilationBudget 显式携带该身份并进入六层账本 | `LUX-402` |
| Debugger | `AllocationDomain::Debugger`；allocator-aware ring trace 携带该身份并可进入六层账本 | `LUX-402` |
| Host | 调用者拥有的公开值、callback、source/sink、descriptor 与 detached 结果；受支持 crossing 使用 logical meter，不伪装为内部域 | `LUX-406` 已关闭 |

域身份随 `LuaAllocator` 快照传播；`LUX-401` 已在同一物理 resource 上建立 process/service/shard/generation/
module/invocation 分层 ledger、soft/hard limit 与 emergency reserve。域与层级是两个正交维度；`LUX-403` 才会
把 Runtime/Compiler/Debugger 身份细分为可发布的 memory category 和指标。

## 已路由的存储

- `IsolateState` 对象块、module slot vector 和每个 module 的 function slot vector 已进入 Runtime 域；创建失败
  由现有 façade memory error 边界归一化，销毁仍由同一 allocator snapshot 精确归还。
- parser 的 allocator-aware token/AST 节点与 codegen 的 `CompilationBudget` 对象及 shared control block 已显式
  进入 Compiler 域。
- `RingTraceSink` 的有界 event vector 已显式进入 Debugger 域。
- 既有根 State、VM、GC、allocator-aware compiler/stdlib 存储继续使用同一 typed resource；运行合同验证六层
  ledger 与实际上游 resource 的 live bytes 一致、失败后可重试及 close 后归零。
- `src/common/owned_types.hpp` 中的 `OwnedStr/OwnedVec/OwnedHashMap/OwnedHashSet/OwnedMap/OwnedSet/makePtr`
  已捕获 owner-thread 当前 allocator 快照；产品 façade 在创建 Isolate 以及
  compile/load/write/find/register/call 操作中建立 Runtime 或 Compiler scope。
  公开短名 `luax::Str/Vec/HashMap/HashSet/Map/Set` 使用标准分配器，属于 Host；内部不再定义同名容器别名。
- Lexer/Parser 实现与恢复对象、CodeGen block ownership 已改为 allocator-owned object；Compiler 清单债务归零。
- VM trace event/capture/sink 进入 Debugger scope，active JSON/Value 序列化不再使用默认 format/to-string 临时值。
- GC 对象只能通过所属 collector 的产品工厂发布；退役的 `Upvalue/Userdata` 裸指针自分配工厂已从源码和历史测试
  调用点删除。fail-on-N 合同枚举 rooted userdata 的对象块、载荷和 root 队列分配，并覆盖 finalizer 入队及 drain
  copy 失败后的状态保持、重试和上下文关闭归零。
- Proto、Table 与 VM 连续暂存的 `LuaReallocVector` 已从借用 `LuaAllocator*` 改为保存原 resource/domain 快照；
  扩容不再回退 C heap，失败保持旧块和逻辑状态，移除故障后可重试，延迟销毁仍向原 resource 归还。
- GC 对象块、长字符串外部载荷和 userdata payload 统一使用带精确 header 的 allocator 快照；对象析构前复制 owner，
  因而 allocator 改绑不能把旧块交给错误 resource。HostFunction 的 Runtime-owned holder 也进入同一路径；callback
  捕获和公开 Host 值仍由 `LUX-406` 负责。
- 内部对象直接使用 `LuaOwnedPtr`；公开 `luax::UPtr` 使用标准默认删除器。默认 `makeUnique` 工厂及 LuaState 的手写 object block/borrowed allocator 销毁
  分支已经删除。fail-on-N 合同逐点覆盖根状态对象/双栈/全局表/root 和子线程对象/双栈，失败后 main-thread、GC
  计数与 live bytes 回到基线并可立即重试。
- Proto 常量去重表和 StringPool 索引表通过 `OwnedHashMap` 保存 allocator 快照；typed Host bridge 的 `OwnedValue` 与
  `ValueView` 参数暂存也进入 Runtime/invocation 账本。成功探针驱动的 fail-on-N 合同证明任一点失败都不进入
  callback、invocation live bytes 归零且解除故障后可重试；公开 Host 值与 callback 自身仍属于 `LUX-406`。
- execution cancellation state 与公开句柄背后的 Runtime request/control block 进入 Isolate generation resource；
  构造失败不发布状态或句柄，allocator 改绑与 Isolate 关闭不改变原 owner，foreign thread 最后释放后账本归零。
- `ContinuationState` 以内联 `optional` 存在于 `IsolateState`，不建立默认 heap registry；它只复制已有 allocator-backed
  cancellation state 与 module/invocation ledger 的 shared ownership，并由 `ContinuationFrameRoot` 原子拥有 suspended
  VM frame 及其全部 value roots。内联 `ContinuationTerminalState` 不分配 registry；完成、取消、deadline、shutdown、
  generation retirement 和错误通过唯一 `continuation.reset()` 发布点归还这些引用，loser 只增加饱和计数。
- `TransferValue` 与四种 `AwaitRequest` 是 Host-owned detached public data；其 `std::string/vector` 不伪装成 Runtime
  physical allocation。Runtime 在 request 发布与 completion 入 VM 前按节点、深度、集合、字符串、buffer、key 和总逻辑
  字节 fail closed，并把 request 纳入 retained meter、completion 纳入 result/copy/conversion meter；VM 物化产生的实际
  table/string/buffer 继续进入原 module/invocation ledger。
- `AsyncCompletionLimits/Encoder/Packet` 的 registry snapshot、value vector 与 bounded failure strings 也属于 Host；
  encoder 在 packet copy 前同时执行 ReturnSink result preflight 和 TransferValue scalar preflight，packet 发布后 owner resume
  再执行 Runtime 权威计费。application queue 的容量与物理内存属于 M7 ExecutionCell adapter，不由 Luax 假装拥有。
- `LuaStdAllocator` 不再为 MSVC `_Container_proxy` 建立永不发布条目的进程级 `new/vector/mutex` 注册表；未配置
  implementation metadata 以显式 `operator new/delete` 对称配对，产品配置化存储仍使用传入 resource。
- HostFunction 的环境 table 写入失败会立即销毁尚未发布的 rooted Function 与 Runtime-owned callback holder；
  fail-on-N 证明无可见 binding、live bytes 回到预热基线，解除故障后同名注册成功。
- `findFunction` 的 miss 路径只执行 StringPool `find`，不再 intern 任意 Host 输入；重复 miss 零 Runtime 分配，
  后续同名 `registerHostFunction` 仍可显式发布。

## Runtime 剩余命中的责任结果

- allocator adapter 定义（8）：`OwnedStr/OwnedVec/OwnedHashMap/OwnedHashSet/OwnedMap/OwnedSet` 和 `LuaVector/LuaOwnedVector` 的原始标准容器拼写实际携带
  Luax allocator；这是 adapter 定义，不是产品 default-heap instance。
- bounded Host/control-plane（12）：process/service ledger、Runtime/control block、isolate slot registry 和每 Isolate
  hierarchical resource 元数据均有 Runtime/`maxIsolates` 数量上限，分配异常归一化；动态合同证明 Isolate 状态创建
  失败不消耗逻辑 slot，解除故障后可重试，成功重试才占用唯一 slot。
- implementation metadata（1）：MSVC Debug 的标准库 container proxy 元数据在 borrowed/snapshot adapter 中统一
  使用显式对称 `operator new/delete`；它不冒充脚本 payload、不受 allocator 改绑影响，也不保留进程级 registry。
- Host boundary（43）：Runtime/VM 文件中的 `std::string` 均形成公开 detached diagnostics/value/name 或 Host callback
  边界；`LUX-406` 已对受支持 crossing 建立 logical byte/work budget，但不把外部任意 C++ heap 宣称为 Runtime-owned。

这份责任表由 scanner 逐路径、逐 construct fail closed；任何新命中都必须先归属，不能靠扩大排除规则通过 Gate。
Host 边界由 `LUX-406` 定义复制、转换、保留和 Effect 计费语义。清单变化必须通过
`python tools/verify_m4_allocation_domains.py --root . --update` 生成，随后审阅 JSON diff。
清单文件顺序按规范化 POSIX 相对路径生成，不依赖 Windows 的大小写无关 `Path` 排序，因此同一份审阅结果可在
Windows 与 Linux Gate 中逐项相等比较。

## 安全声明

当前可以声明：`LUX-402` 覆盖的产品 Runtime/Compiler/Debugger 存储在受支持路径上由 allocator-backed 六层
hard-limit ledger 支撑；`LUX-406` 覆盖的 public/VM/Bind crossing 由单一 logical meter 约束并可观察，已覆盖的失败
publication 路径事务可重试。M6 的 continuation terminal race 与完整预算继承已分别由 `LUX-603/604` 实现，
`LUX-605` 又以 close/cancel/stale/duplicate sanitizer 压力矩阵关闭竞态证据；
`ContinuationState` 的预算 checkpoint 与 Host snapshot 均为内联值，不增加新的 allocation owner。当前不能声明：
Luax 进程全部分配受硬上限保护、任意 Host callback heap 由 Runtime 拥有、Effect 能力已实现，或 M4/M10 的全部
故障注入、fuzz 和长稳证据已经完成。
