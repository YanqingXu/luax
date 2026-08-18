---
status: current
verified_against: src/runtime/lua_allocator.hpp; src/common/types.hpp; src/luax/runtime.cpp; src/compiler/lexer/lexer.cpp; src/compiler/parser/parser.cpp; src/compiler/codegen/codegen_context.hpp; tests/internal/luax_domain_owned_allocator_contract.cpp; tests/contract/luax_allocation_inventory.json
last_checked: 2026-08-19
applies_to: LUX-402 phase 1, domain-owned aliases and Compiler closure
---

# 域感知默认所有权与 Compiler 分配闭环

## 本阶段结论

`LUX-402` 第一阶段把内部默认 `Str`、`Vec`、`HashMap`、`HashSet` 和 `makePtr` 改为捕获当前
`LuaAllocator` 快照的所有权类型，并在产品 façade 的 create/compile/load/write/find/register/call 入口建立可嵌套
scope。Compiler 的清单默认/未绑定构造已从 242 个降为 0；Runtime 从 267 个降为 63 个。active Debug 的显式
格式化绕行已经归零，使 Debugger 总债务由 52 降为 38；Host 的 50 个仍由 `LUX-406` 负责。

这只是 `LUX-402` 的阶段闭环，不表示全任务完成。Runtime 控制元数据、GC 对象分配、typed Host bridge、active
未进入产品图的 debugger workspace 仍需迁移、重新归属或明确退役；任意 fail-on-N 与 GC 队列事务证明仍是
关闭 `LUX-402` 的必要条件。

## 所有权模型

- `ScopedLuaAllocator` 只在 owner thread 发布当前 allocator；嵌套 Compiler scope 退出后恢复 Runtime scope。
- `LuaSnapshotStdAllocator<T>` 在构造时复制 resource 与 domain。容器离开创建 scope、移动或延迟销毁后，仍向
  原始 resource 归还。
- 每次 allocation 保存私有 header：原始上游地址、精确字节数、alignment 和 allocator 快照。deallocate 不信任
  标准容器传回的元素数量，始终按原块合同归还，避免实现相关 capacity/size 差异破坏精确 ledger。
- 没有活动 scope 的非产品/测试代码回退到 `new_delete_resource`。因此“使用域感知别名”和“产品执行时确实存在
  正确 scope”是两个必须同时满足的条件。
- allocator-owned 多态对象由 `makeLuaOwnedAs<Base, Concrete>` 保存真实 base-subobject 偏移与具体析构函数；
  删除时先恢复 allocation 起点，再析构 Concrete 并由原 allocator 释放，不假定单继承或零偏移布局。

## 失败与状态合同

`luax_domain_owned_allocator_contract` 动态锁定以下行为：

1. Runtime → Compiler 嵌套 scope 和恢复；
2. 默认字符串、顺序/哈希容器和 shared control block 捕获正确 domain；
3. scope 结束后对象仍有效且字节仍由原 resource 计费；
4. vector growth 的上游 `bad_alloc` 保留旧 size、capacity、内容与 live bytes；
5. deallocate 的错误 size hint 不会改变原块精确归还；
6. 多继承 interface view 精确析构 concrete allocation；
7. 最后一个 owner 销毁后 live bytes 与 allocation/deallocation 次数归零。

active VM trace 在 capture/event/sink 调用前切换到 Debugger scope；其数值、TaggedScalar、JSON escape 和 JSONL
拼装不再产生 `std::format/std::to_string` 临时对象。合同额外验证 Debugger 域快照、稳定 JSONL、序列化 OOM
无残留计费及同一操作可重试。

Parser/Lexer 的实现对象、恢复策略和输入流，以及 CodeGen 的 block ownership 已改为 `LuaOwnedPtr`。Compiler
操作始终位于 Compiler scope 内，因此 AST 的 `Str/Vec/HashMap/HashSet` payload 和相关临时值使用同一六层
`HierarchicalMemoryResource`，但保留 `AllocationDomain::Compiler` 身份。

## 清单与安全边界

`tools/verify_m4_allocation_domains.py` 同时验证 alias、scope、产品接线、动态契约注册和逐文件 JSON 清单。清单仍是
源码可见构造盘点，不声称覆盖标准库实现内部隐藏分配。

当前可以声明 Compiler 的源码可见默认分配债务归零、active Debug 显式格式化绕行归零、基础内部 alias 能按
scope 保存原始 owner、容器扩容失败保持旧状态。当前不能声明 Runtime/Debugger workspace 已归零、Host 已计费、
所有 public 操作均覆盖隐藏分配，或任意 OOM 注入点和 GC/finalizer 队列均已证明可重试。
