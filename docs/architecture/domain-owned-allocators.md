---
status: current
verified_against: include/luax/bind/Function.hpp; include/luax/bind/ValueCodec.hpp; src/runtime/lua_allocator.hpp; src/runtime/execution_policy.hpp; src/common/lua_types.hpp; src/common/owned_types.hpp; src/core/gc_object.hpp; src/core/gc_string.cpp; src/core/string_pool.hpp; src/core/userdata.cpp; src/core/function.hpp; src/core/function.cpp; src/gc/garbage_collector.hpp; src/gc/garbage_collector.cpp; src/vm/vm_call.cpp; src/vm/state/global_state.cpp; src/vm/state/lua_state.hpp; src/vm/state/execution_state.cpp; src/luax/runtime.cpp; src/compiler/lexer/lexer.cpp; src/compiler/parser/parser.cpp; src/compiler/codegen/codegen_context.hpp; src/debug/; tests/internal/luax_domain_owned_allocator_contract.cpp; tests/internal/luax_gc_allocation_transaction_contract.cpp; tests/contract/luax_allocation_inventory.json; docs/architecture/retired-debugger-workspace.md
last_checked: 2026-10-19
applies_to: LUX-402 closure, domain-owned aliases, Compiler closure, realloc ownership, and GC allocation transactions
---

# 域感知默认所有权与 Compiler 分配闭环

## 结论

内部 `OwnedStr`、`OwnedVec`、`OwnedHashMap`、`OwnedHashSet`、`OwnedMap`、`OwnedSet` 和 `makePtr` 在
`src/common/owned_types.hpp` 中定义，捕获当前 `LuaAllocator` 快照；公共短名 `Str/Vec/HashMap/HashSet/Map/Set`
统一由 `<luax/Types.hpp>` 定义并保留标准分配器。`LUX-402` 在产品 façade 的 create/compile/load/write/find/register/call
入口建立可嵌套 scope。Compiler 的清单默认/未绑定构造已从 242 个降为 0；Runtime 从 267 个降为 38 个。active Debug 的显式
格式化绕行已经归零；未进入产品图的旧 debugger workspace 随后退役，使 Debugger 总债务由 52 降为 0。BIND-103
新增 13 个 `std::string` 与 2 个 `std::vector` 公开 codec/ReturnSink 命中，BIND-104 又新增 2 个 typed-call
临时 `std::vector` 命中后，Host 总数为 67；这些命中仍由 `BIND-200/LUX-406` 负责，未改变 LUX-402 的 Runtime
hard-limit 关闭结论。

`LUX-402` 现按 hard-limit 退出标准关闭，而不是按清单数字归零。剩余 64 个 Runtime-domain 语法命中被 fail-closed
清单精确分为：8 个 allocator adapter 定义、12 个有数量上限且失败可回滚的 Host/control-plane 元数据、1 个显式
对称配对的未配置标准库实现元数据，以及 43 个公开 `Error`/`OwnedValue`/Host callback 边界；最后一类明确转交
`LUX-406` 做 byte/work/retention 计费。受支持的 VM、GC、Compiler、typed stdlib 和内部 Host bridge 临时存储没有
未分类的默认 heap 旁路。Host 捕获、公开值、诊断、future Continuation/Effect，以及 OS/标准库不可见分配不属于
这一结论。

## 所有权模型

- `ScopedLuaAllocator` 只在 owner thread 发布当前 allocator；嵌套 Compiler scope 退出后恢复 Runtime scope。
- `LuaSnapshotStdAllocator<T>` 在构造时复制 resource 与 domain。容器离开创建 scope、移动或延迟销毁后，仍向
  原始 resource 归还。
- Proto、Table 和 VM 连续暂存使用的 `LuaReallocVector<T>` 同样按值保存创建时的 allocator 快照；扩容只通过
  `LuaAllocator::reallocate` 执行 allocate-copy-deallocate 事务，不再借用裸 allocator 指针或回退到
  `std::realloc/free`；缺少配置和活动 scope 时分配 fail closed，不会悄悄逃逸到 C heap。
- 每次 allocation 保存私有 header：原始上游地址、精确字节数、alignment 和 allocator 快照。deallocate 不信任
  标准容器传回的元素数量，始终按原块合同归还，避免实现相关 capacity/size 差异破坏精确 ledger。
- 基础 owned alias 在没有活动 scope 的非产品/测试代码中回退到 `new_delete_resource`；realloc vector 则
  fail closed。因此“使用域感知所有权类型”和“产品执行时确实存在正确 scope”是两个必须同时满足的条件。
- allocator-owned 多态对象由 `makeLuaOwnedAs<Base, Concrete>` 保存真实 base-subobject 偏移与具体析构函数；
  删除时先恢复 allocation 起点，再析构 Concrete 并由原 allocator 释放，不假定单继承或零偏移布局。
- GC 对象块统一使用 `LuaSnapshotStdAllocator<T>` 的私有 header；`GCObject` 按值保存创建时的 allocator，释放时先
  复制该快照、执行 concrete 析构，再按 header 记录的原始地址/字节/alignment 归还。collector 的 allocator 后续
  改绑也不能把旧块错误地交给新 resource。
- 长字符串外部载荷和 userdata 字节缓冲区同样保存 allocator 快照，不再通过裸 `operator new/delete` 分叉；
  `Function` 拥有的 `HostFunction` 对象块使用 `LuaOwnedPtr` 计入 Runtime。callback 自身的 Host 捕获、复制与结果
  分配仍属于 `LUX-406`，本切片不把它们冒充为 Runtime 已计费。
- 内部对象直接使用 `LuaOwnedPtr<T>`，不再定义与公共 `luax::UPtr<T>` 同名的别名；默认 `makeUnique` 工厂已删除。根 `LuaState`、子线程状态和 isolated
  `EngineContext` 对象块统一通过 `makeLuaOwned`，不再在 default unique、手写 allocator block 与 borrowed
  allocator 销毁分支之间切换。raw state handle 也只能由同一 allocation header 恢复 concrete 析构和原始 owner。
- Proto 常量去重表与 StringPool 索引表使用可定制 hash 的 `OwnedHashMap`，构造时复制 allocator；allocator 后续改绑
  不会改变已存在 node/bucket 的释放资源。脚本进入 typed Host callback 前的 `OwnedValue` 与 `ValueView` 两组暂存
  也显式捕获当前 Runtime allocator，并由当前 module/invocation ledger 计费；公开 Host 值的自身存储不在此范围。
- `ExecutionPolicy` 的 atomic cancellation state/control block 与公开 `CancellationHandle` 背后的 Runtime-owned
  request/control block 都通过 `allocate_shared` 捕获 Isolate allocator。Isolate 关闭会使弱句柄立即失效；Host 在
  foreign thread 最后释放迟到句柄时，延迟 control block 仍向原 generation resource 精确归还。
- `LuaStdAllocator` 已删除不可达的 MSVC `_Container_proxy` 进程级指针注册表。Debug STL proxy 只是实现元数据，
  不是脚本 payload；borrowed/snapshot 两种 adapter 现都通过同一显式 `operator new/delete` 对称配对，不受 allocator
  改绑或 fail-on-N 影响。实际容器 payload 仍进入 Lua resource，不能借此旁路预算。
- HostFunction 注册以环境表写入作为唯一发布点。若 table node 分配失败，已创建并 rooted 的 `Function` 与其
  Runtime-owned callback holder 会立即从 collector 摘除并按创建 resource 销毁，而不是只移除 root、等待未来 GC。
- `findFunction` 对 Host 传入名称只查询已有 StringPool key；不存在的名称直接返回 `symbol_not_found`，不会通过
  `intern` 把任意 miss 变成跨调用存活的 Runtime 字符串或 hash node。后续同名注册仍负责显式 intern 并正常可见。

## 失败与状态合同

`luax_domain_owned_allocator_contract` 动态锁定以下行为：

1. Runtime → Compiler 嵌套 scope 和恢复；
2. 默认字符串、顺序/哈希容器和 shared control block 捕获正确 domain；
3. scope 结束后对象仍有效且字节仍由原 resource 计费；
4. vector growth 的上游 `bad_alloc` 保留旧 size、capacity、内容与 live bytes；
5. 无 scope 的 realloc vector 分配 fail closed；有 scope 时捕获 Runtime domain，扩容失败保留原指针、size、
   capacity、内容与 live bytes，移除故障后可重试；
6. deallocate 的错误 size hint 不会改变原块精确归还；
7. 多继承 interface view 精确析构 concrete allocation；
8. 最后一个 owner（包括移出 scope 的 realloc vector）销毁后 live bytes 与 allocation/deallocation 次数归零；
9. Proto/StringPool hash storage 在 allocator 改绑后仍向原 resource 归还；
10. Host bridge 成功探针枚举受保护调用与两组参数快照的实际分配点，第 N 点失败不会发布 callback，invocation
    live bytes 回到 0，移除故障后同一调用可立即重试；
11. cancellation state 构造失败不发布共享存储，重试后 allocator 改绑不改变延迟 weak control block 的释放 owner；
12. cancellation request 分配失败不发布公开句柄，解除故障后可重试；Isolate 关闭使保留句柄失效，foreign thread
    最后释放句柄后 Runtime live bytes 与 allocation/deallocation 次数归零；
13. Windows/MSVC 与其他平台都构造、增长并销毁未配置 compatibility vector；MSVC Debug 下配置化
    borrowed/snapshot 容器的 proxy 元数据也不进入 Runtime resource，allocator 改绑不会把 proxy 释放到错误 owner；
14. HostFunction 从对象块、callback holder 到环境 table node 的每个分配点失败都不发布 binding，并立即归还尚未
    发布的 Runtime 块；解除故障后可用同一名称重试；
15. 连续 64 次查询从未 intern 的导出名均返回 `symbol_not_found`，上游 allocation attempts 与 live bytes 保持
    不变；随后注册并查询同名 HostFunction 成功。

active VM trace 在 capture/event/sink 调用前切换到 Debugger scope；其数值、TaggedScalar、JSON escape 和 JSONL
拼装不再产生 `std::format/std::to_string` 临时对象。合同额外验证 Debugger 域快照、稳定 JSONL、序列化 OOM
无残留计费及同一操作可重试。

`luax_gc_allocation_transaction_contract` 先运行一次成功探针得到某项操作在当前实现中的实际分配点数，再在全新
上下文中逐一注入第 N 次失败。rooted userdata 的对象块、payload 与 root vector 任一失败都会恢复 object/root/
pending 数量、托管内存和 debt，并释放所有尚未提交的上游块；rooted HostFunction 也逐点覆盖 GC 对象块、
Runtime-owned holder 与 root vector。移除故障后两类操作都可立即重试。另一个合同在 userdata 存活时把 collector
allocator 改绑到第二个 resource，证明对象和 payload 仍只归还创建它们的第一个 resource。finalizer 调度保证 pending
队列发布前不会置 `FINALIZED`，每个失败点都能重试且不会重复入队；drain 的临时复制失败不会进入回调或永久置位
重入守卫，下一次收集只执行一次回调。每个 fixture 关闭后，上游 live bytes 和 allocation/deallocation 次数归零。

同一合同还枚举根 `LuaState` 的对象块、值栈、调用栈、全局表和 GC root 发布，以及子线程的对象块与双栈初始化。
任一失败都返回空 state，清除抢先发布的 main-thread，恢复 GC 对象/root/账本与 live bytes；移除故障后可在同一
`EngineContext` 立即重试。成功状态显式销毁后，global table 也可回收到基线，fixture 关闭时无遗留块。

`Upvalue::createOpen/createClosed` 与 `Userdata::createFullOwned/createFull/create<T>` 是产品图外的裸所有权旁路，现已
删除；历史测试同步改用 `GarbageCollector::create<T>`。对象从构造、注册到 root 发布统一经过 collector 的回滚守卫。
allocator-less 兼容构造仍显式落到 `LuaSnapshotStdAllocator` 的 `new_delete_resource` 分支；它保持精确配对与延迟
销毁安全，但不属于支持 hard-limit 声明的产品路径。产品 `EngineContext` 传入六层 resource，因此对象、长字符串、
userdata payload 和 HostFunction holder 全部由同一配置化资源支撑。

Parser/Lexer 的实现对象、恢复策略和输入流，以及 CodeGen 的 block ownership 已改为 `LuaOwnedPtr`。Compiler
操作始终位于 Compiler scope 内，因此 AST 的 `OwnedStr/OwnedVec/OwnedHashMap/OwnedHashSet` payload 和相关临时值使用同一六层
`HierarchicalMemoryResource`，但保留 `AllocationDomain::Compiler` 身份。

## 清单、退出标准与安全边界

`tools/verify_m4_allocation_domains.py` 同时验证 alias、scope、产品接线、动态契约注册、逐文件 JSON 清单和 Runtime
默认命中的责任分类。新增或移动的 Runtime 命中如果没有明确责任会直接失败；分类本身不豁免动态证据，也不是
allocation allowlist。清单仍是源码可见构造盘点，不声称覆盖标准库实现内部隐藏分配。

当前可以声明 `LUX-402` 对受支持 Runtime hard-limit 路径关闭：Compiler 的源码可见默认分配债务归零、active Debug
显式格式化绕行归零、基础内部 alias、GC
对象/载荷、LuaState 对象及核心 hash storage 能保存原始 owner、产品 realloc 容器已按快照所有且扩容失败保持旧状态，
Host bridge 的两组内部参数暂存及 cancellation 共享状态/内部 request 进入相应 Runtime 账本，旧 debugger workspace
已退役、Debugger 默认债务归零；已覆盖的 GC publication/finalizer/state/Host bridge 失败点和 Isolate 创建失败均保持
逻辑状态、可重试并在关闭后归零。当前不能声明 Runtime 清单数字归零、Host 已计费、所有 public/第三方操作均覆盖
隐藏分配，或完整 M4/M10 故障注入矩阵已完成。
