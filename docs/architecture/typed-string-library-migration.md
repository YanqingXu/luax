---
status: current
verified_against: src/stdlib/string_library.hpp; src/stdlib/string_library.cpp; src/stdlib/native_call.hpp; src/stdlib/native_call.cpp; src/stdlib/standard_library.cpp; src/vm/state/global_state.hpp; src/lib/stringlib.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_string_differential.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m3_typed_stdlib_contract.py
last_checked: 2026-08-19
applies_to: LUX-301 string-library migration
---

# Typed string 标准库迁移

`LUX-301` 已把 strict profile 的 string 产品面迁入 `src/stdlib/string_library.cpp`。13 个函数 `len/sub/upper/lower/reverse/rep/byte/char/find/gsub/match/gmatch/format` 均通过 `void(NativeCallFrame&)` 安装，`gfind` 是 `gmatch` 的同一 closure 别名。旧 `src/lib/stringlib.cpp` 差分 target 已由 `LUX-305` 移出构建图；`Lua51CompatV1` 暂不发布产品 string 表。

`string.dump` 有意不进入 strict 产品面。`LUX-302` 已为可信 Host 提供 `writeBytecode(ModuleHandle, BinarySink)`，但私有 LUX2 不能满足生产只接收已验证、签名、版本化 Bundle 的长期边界；M5 仍负责 Bundle 流程，普通标准库函数不得绕过。产品合同明确验证 `string.dump == nil`，这是一项安全拒绝，不是遗漏。

## 字节串、数值与格式化规则

string 始终是带长度的字节序列，基础操作、pattern、replacement 和 format 均保留内嵌 NUL。索引采用 Lua 的 1-based/negative 规则，长度、byte、位置、捕获位置、替换次数和迭代状态都以 exact integer 发布。strict 路径不把 number 隐式当 string；整数格式说明符直接消费完整 64 位值，浮点说明符只允许 number 或可被 binary64 精确表示的 integer。

大小写转换和 pattern 字符类固定为 ASCII，不调用进程 locale 的 `ctype`。浮点文本由不带 locale 的 C++ 格式化生成，字段宽度和填充再由受 `maxStringBytes` 限制的 `StringOutput` 追加。当前临时格式字符串仍使用普通 C++ 字符串分配；把所有运行期临时分配纳入 isolate allocator/hard heap limit 属于 `LUX-400`，不能因本批次的结果长度限制而提前宣称 heap hard limit 已关闭。

## Pattern、replacement 与 iterator

产品 pattern engine 支持 capture、position capture、back-reference、字符类、集合、`^/$`、`%b`、`%f` 以及 `?/*/+/-` 重复语义，不用 `std::regex` 替代 Lua pattern。每次匹配同时受运行策略的 `maxPatternSteps` 和 200 层递归上限约束；输出还受 `maxStringBytes` 与结果数量上限约束，畸形 pattern 和越界结果以结构化 runtime fault 失败。

`gsub` 支持 string、table/callable-table 和 function replacement。table 查询通过 frame 的 value-only `index` 服务执行 `__index`；function replacement 通过同步 `protectedCall` 执行，错误对象和结果由现有精确 root 合同保活。`gmatch`/`gfind` 使用 `NativeResultBuilder::addNativeClosure` 创建带关闭 upvalue 的 typed iterator；frame 只允许按索引读取/写入当前 closure upvalue，不暴露 VM 栈、GC 对象容器或 `LuaState`。

## 方法表与隔离

每个 strict module 都获得独立、可变的 `string` 表，因此修改一个 module 的 `string.upper` 不会污染其他 module。原始字符串的 `"value":upper()` 方法查找则使用 isolate-owned 的隐藏 canonical 方法表，且字符串 metatable 通过 `__metatable = "Luax protected string methods"` 保护。这样，某个 module 修改自己的公开 string 表不会改变所有原始字符串的方法语义。

M4 才负责把生产标准库表和 module environment 冻结为只读；当前公开表可变是显式过渡状态。隐藏 canonical 表不是额外的公开能力，也不会把某个 module 的环境绑定到原始字符串的全局 metatable。

## 双路径布局兼容

string differential 会在同一进程链接 debugger-on 的 YanLua `lua_core` 与 debugger-off 的 Luax 产品运行时。该组合暴露了既有的 `GlobalState` 宏条件布局漂移：关闭 debugger 时缺少一个 `unique_ptr` 槽，导致随后 GC roots 的偏移在跨 translation-unit 内联/链接解析下不一致。产品关闭分支现保留一个经过尺寸和对齐断言的 pointer-sized 空槽，使两条过渡路径布局一致；它不启用 debugger，也不进入产品行为。

该 reserve 与 `Function` 的 legacy alternative reserve 一样由 `LUX-306` 删除：当兼容 trampoline 和同进程双路径差分退出后，仓库必须只剩一种产品对象定义。在此之前，Windows differential 与 Linux ASan 会守护这项布局合同。

## 可执行证据

- 静态合同锁定 13 个精确注册名、`gfind` identity、`dump` omission、strict 安装、closure/upvalue/index/string/pattern frame 服务，并拒绝 callback 区域中的 `LuaState`、栈 API 和整数返回数量协议。
- 产品运行合同覆盖全函数面、内嵌 NUL、负索引、方法保护、capture/frontier/balance/back-reference/position/空匹配、三种 replacement、gmatch/gfind、整数与浮点 format、错误分类、预算、compat omission 和跨 module 隔离。
- 同进程 differential 用同一脚本比较 Luax typed 产品与 YanLua C ABI oracle 的 26 个可比 scalar 结果；严格类型、ASCII 确定性、protected canonical 方法表和 `dump` omission 由产品合同单独锁定。
- 安装消费探针通过 `find_package(Luax)` 实际调用 `string.upper` 与 `string.format`；Windows、WSL/GCC、UBSan 和额外 Linux ASan 共同守护运行边界与双路径 GC 布局。

string strict 产品面已完成，后续 table 批次也已完成，`LUX-301` 产品范围据此关闭。只读化仍属于 M4；`LUX-302` 只向可信 Host 提供 typed sink，`string.dump` 继续保持关闭，生产签名 Bundle 仍由 M5 完成。
