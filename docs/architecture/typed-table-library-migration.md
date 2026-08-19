---
status: current
verified_against: src/stdlib/table_library.hpp; src/stdlib/table_library.cpp; src/stdlib/native_call.hpp; src/stdlib/native_call.cpp; src/stdlib/standard_library.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m3_typed_stdlib_contract.py
last_checked: 2026-08-19
applies_to: LUX-301 table-library migration
---

# Typed table 标准库迁移

`LUX-301` 已把 strict profile 的完整 table 产品面迁入 `src/stdlib/table_library.cpp`。11 个入口 `insert/remove/concat/sort/foreach/foreachi/maxn/getn/pack/unpack/move` 全部通过 `void(NativeCallFrame&)` 安装。旧兼容差分 target 与源码已由 `LUX-305`/`LUX-306` 删除；当前行为由 typed contract 锁定。`Lua51CompatV1` 暂不发布产品 table 表。

这 11 项包含 Lua 5.1 核心与兼容入口，也包含现有 YanLua 已采用的 `pack/unpack/move`。它们都属于确定性的 value/table 操作，不需要文件、动态模块、进程、调试或异步 capability，因此没有像 base 或 `string.dump` 那样的 strict omission。

## 精确索引与序列语义

所有位置、范围、长度、`pack.n` 与 `getn` 结果都使用 exact integer；strict 路径拒绝 fractional number 和隐式数字字符串。`insert/remove/unpack/move` 的范围运算先以无符号差值检查完整 int64 边界，再执行循环，避免 signed overflow。`move` 正确处理同表重叠方向、跨表复制、完整 64 位目标键和目标尾部溢出。

`concat` 直接格式化完整 64 位 integer，并接受 string、integer 和 number 元素/分隔符；它不接受 boolean、table 或隐式对象文本。输出同时受 `maxStringBytes`、`maxOutputBytes` 与 native-work 预算约束。`maxn` 使用 VM 的精确 mixed numeric 比较并返回原始最大 numeric key，因此不会先把大 integer 缩窄为 binary64。

`pack` 通过 `NativeResultBuilder::addTable` 先把新表发布到 VM result root，再填充元素和 exact integer `n` 字段。`unpack` 在发布任何值之前验证完整结果数量并预扣 work，随后由 result builder 逐项发布；aggregate table 仍不穿过公开 Host scalar result 边界。

## 排序、回调与 GC root

产品排序先把 `1..#table` 复制到 runtime-allocator-backed value buffer，再用 `NativeValueRootScope` 把整个工作快照放入 VM root window。这样，自定义 comparator 或 `__lt` 在回调中清空源表、分配对象或触发 GC 时，尚未比较/写回的 table、string、function、userdata 和 thread 值仍然存活。比较器通过同步 `protectedCall` 执行，默认比较通过 frame 的 value-only `lessThan` 服务执行；callback 看不到 `LuaState`、栈索引或 GC 容器。

排序使用有界稳定归并实现，同时受 `maxSortElements`、`maxSortComparisons` 和 native-work 预算约束。自定义比较器先验证 `comp(x,x)` 为 false；每次 true 结果还验证反向比较不同时为 true，常见 hostile comparator 会以稳定错误失败。提取和最终写回的 work 在 mutation 前预扣，因此 comparator、比较上限或 work 失败不会发布部分排序。

`foreach/foreachi` 在首次 callback 前建立 allocator-backed、GC-rooted 快照。这是对 legacy “遍历中修改表未定义”边界的 strict 安全化：回调删除当前/后续元素不会使 native 迭代器持有悬空 key/value，且本次调用观察固定快照。回调返回的首个非 nil 值在 root window 收缩时被移到正常结果区继续保活。

当前 `insert/remove/move` 与排序写回仍依赖 `Table::set` 的底层分配事务；若 allocator 在多步 mutation 的中间失败，完整强回滚保证仍归 M4/LUX-400 的 allocator/transaction 工作。本批已保证所有可预知的 policy/work/comparator 失败发生在 mutation 前，不能据此提前宣称整个 runtime heap hard-limit Gate 已关闭。

## 模块隔离与 LUX-301 边界

每个 strict module 获得独立 table 库表；`LUX-405` 已将它和其他生产标准库冻结为 readonly，并让 module environment 只接受已验证的显式函数 export。删除 `table.sort` 现在返回 runtime error；完整边界见 [safe module environment](safe-module-environments-and-buffers.md)。

table 完成后，strict profile 中所有已批准的同步 value 标准库均已迁入 typed frame，共 124 个 per-module callback；因此 `LUX-301` 的产品范围已完成，`LUX-302` 也已独立关闭 typed source/binary I/O。coroutine/package/debug/io/os 不是漏迁的普通 value 库：它们分别需要 continuation、动态模块、observer 或 capability owner，继续属于后续 M4/M6 设计，而不是扩大 `LUX-301` 后机械搬运。

## 可执行证据

- 静态合同锁定 11 个精确注册名、strict 安装、typed table result、allocator-backed buffer、root scope、less-than 与 sort limit 服务，并拒绝 callback 区域中的 `LuaState`、栈 API 和整数返回数量协议。
- 产品运行合同覆盖全部入口、exact 大键、重叠/跨表 move、concat、pack/unpack、默认/自定义/`__lt` 排序、hostile comparator、回调 mutation 下的 GC-root 快照、错误分类、资源上限、compat omission 和跨 module 隔离。
- 同进程 differential 用同一脚本比较 Luax typed 产品与 YanLua C ABI oracle 的 15 个可比 scalar 结果；strict exact-index、snapshot mutation 与错误适配由产品合同单独锁定。
- installed consumer 通过 `find_package(Luax)` 实际执行 `table.sort` 与 `table.concat`；Windows、WSL/GCC、UBSan 与 Linux ASan 共同守护 typed/legacy 双路径和 GC root 生命周期。
