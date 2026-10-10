---
status: current
verified_against: include/luax/Language.hpp; include/luax/Runtime.hpp; src/runtime/language_version.hpp; src/compiler/; src/vm/; src/stdlib/; src/runtime/binary_chunk.cpp; src/runtime/bytecode_verifier.cpp; tests/contract/luax_language_semantics_contract.cpp; tests/contract/luax_typed_byte_io_contract.cpp
last_checked: 2026-10-10
applies_to: the single Luax language and compiled artifact version checks
---

# Luax 语言语义

Luax 是独立语言。它保留常见 Lua 语法、词法作用域、闭包、变参和多返回值、table 与元表机制，
不承诺与官方 Lua 的任何版本在语言、标准库、C ABI 或字节码上兼容。
源码编译、内部 parser、VM、公共 Runtime 和命令行工具使用同一套规则，没有语言模式选择入口。

## 值与表达式

- `nil`、boolean、string、function、table 和 userdata 保留常见 Lua 使用方式；只有 `nil` 和 `false` 为假。
- 十进制和十六进制整数形字面量保留为精确的 signed 64-bit `integer`；含小数点或指数的字面量为 binary64 `number`。
  `-9223372036854775808` 可精确表达；正 `2^63` 与更大整数字面量沿 number 路径解析，可能舍入。
  需要精确值时使用 integer 类型，完整 unsigned 64-bit 领域 ID 使用 TaggedScalar。
- 整数 `+`、`-`、`*`、`//`、`%` 和一元负号检查溢出；`/` 返回 number。混合运算仅接受无精度损失的转换。
  整数与 number 的比较和 table key 归一化保持精确；详见 [数值规则](integer-runtime-semantics.md)。
- 字符串不隐式参与算术或 numeric-for；需要转换时显式调用 `tonumber` 或整数库。
- `//` 与 `__idiv` 是语言自身的一部分；string 和 table 的 `#` 返回 integer。
- 短路表达式返回操作数；变参和最后一个调用表达式按上下文展开或截断。赋值先捕获目标，再求值右侧并写回。
- `TaggedScalar` 保存宿主类型标签与原始 64-bit bits，不隐式参与算术；它不是普通 integer 的替代物。

## 函数、table 与模块

闭包捕获词法变量，并在多次调用之间保留其变化。支持 local function、方法定义和调用、递归、
if/elseif/else、while、repeat、numeric-for、generic-for 和 break。table 支持序列与命名字段、任意合法 key、
原始访问、迭代和元表；`__index`、`__newindex`、算术、比较、连接和调用等元方法由 VM 执行。
nil 与 NaN 不作为 table key；数值 key 的边界详见数值规范。

每个模块拥有独立环境。普通赋值必须指向局部变量、upvalue 或 table 字段；隐式创建或修改全局名字是编译错误。
顶层 `function name(...) ... end` 可以导出函数；嵌套函数应使用 local function 或显式 table 字段。
已安装的标准库表只读，标准库和宿主绑定受到保护；普通用户 table 与闭包捕获值仍可修改。
沙箱控制可用能力和库的安装权限，不改变语言语义。

所有模块按沙箱权限安装同一套 typed 标准库。外部时间和日志服务由宿主注入；没有注入时报告 capability error。
脚本不获得 io/os/package、源码加载、环境替换、动态 C 模块或 string.dump 等绕过模块边界的入口。
公共结构化异步使用 Host Await/ExecutionStep/Continuation；当前不发布脚本 coroutine 库。

## 编译产物身份与迁移

`luax::currentLanguageVersion = 1` 是唯一支持的语言版本，它是制品校验元数据，不是 RuntimeConfig 选项。
Proto 默认携带该版本，所有嵌套 Proto 必须同样受支持；编译发布、字节码 verifier、writer 和 VM 入口均验证它。
没有未指定版本的执行旁路。语义变更必须评估语言版本及 Runtime identity，并增加行为回归。

`LUX3` / version `3` 的 header 保持 20 bytes，第 16–19 字节为 little-endian `u32` Luax language version。
布局中的 `0x51` 仅记录指令布局来源，不表示 Lua 兼容承诺。`LUXB` encoding `1`, compatibility `1`
的九组 identity 中，language.version 同样必须为 `1`，并验证签名、hash、epoch 与内嵌 payload。
历史语言 ID、未知版本以及旧 chunk 格式均拒绝；迁移时重新编译源码并重新签署 Bundle，没有自动转换。

当前 `RuntimeV2` 由 `CostModelV2` 与 `StandardLibraryV2` 组合，分别记录在
`docs/compatibility/cost-model-v2.json`、`docs/compatibility/standard-library-v2.json` 和
`docs/compatibility/runtime-v2.json`。已评审的实现变化通过 `tools/verify_cost_model_identity.py --refresh-v2`
显式刷新快照，普通验证不写文件。

冻结的历史 `CostModelV1` SHA-256 为 `10db39ea399f5ee45d0b2038fccf24af58a3db25befa6eaff7d1ac548b342745`；
历史 `RuntimeV1` SHA-256 为 `ca3f5185c8563d10a25ec08b4b3fdf838bc7e764cfc774b5f09d09babe8dde30`。
这两份归档保留原始证据，不是可选择的执行语义。

## 可执行覆盖

状态描述 Luax 自身的支持范围：`Supported` 有可执行合同，`Rejected` 明确禁止，`Deferred` 尚未发布。
Lua.org 测试源码仅作机制和迁移参考，保留来源与许可证；不以全量通过官方测试定义本语言。

| 语义面 | 状态 | Luax 合同 | 直接证据 |
|---|---|---|---|
| 词法作用域、闭包和 upvalue | `Supported` | 捕获变量跨调用保持修改。 | `tests/contract/luax_language_semantics_contract.cpp` |
| 变参、多返回值与赋值 | `Supported` | 上下文展开、截断与赋值顺序。 | `tests/contract/luax_language_semantics_contract.cpp` |
| 分支、短路和循环 | `Supported` | 普通控制流与显式 generic iterator。 | `tests/contract/luax_language_semantics_contract.cpp` |
| table、索引与长度 | `Supported` | 序列、字段、合法 key 和整数长度。 | `tests/contract/luax_language_semantics_contract.cpp` |
| 元表与元方法 | `Supported` | 闭包和普通 table 可组合元方法。 | `tests/contract/luax_language_semantics_contract.cpp`; `tests/unit/vm/test_vm_operand_errors.cpp` |
| 精确整数与混合运算 | `Supported` | 检查溢出、精度损失与精确比较。 | `tests/contract/luax_m2_boundary_matrix.cpp` |
| 字符串数值转换 | `Supported` | 显式转换；算术和 for 拒绝隐式转换。 | `tests/contract/luax_typed_base_core_contract.cpp`; `tests/contract/luax_language_semantics_contract.cpp` |
| 整除与领域值 | `Supported` | //、__idiv 与独立 TaggedScalar 边界。 | `tests/contract/luax_m2_boundary_matrix.cpp` |
| base/math/string/table | `Supported` | 每模块 typed 库和保护绑定。 | `tests/contract/luax_typed_base_core_contract.cpp`; `tests/contract/luax_typed_math_stdlib_contract.cpp`; `tests/contract/luax_typed_string_stdlib_contract.cpp`; `tests/contract/luax_typed_table_stdlib_contract.cpp` |
| 模块安全 | `Supported` | 顶层函数导出，拒绝隐式全局写入。 | `tests/contract/luax_sandbox_buffer_contract.cpp` |
| 宿主异步 | `Supported` | 结构化 Await、ExecutionStep 和 Continuation。 | `tests/contract/luax_structured_continuation_contract.cpp` |
| 脚本 coroutine 库 | `Deferred` | 尚无公开脚本 coroutine API。 | `tests/contract/luax_typed_base_core_contract.cpp` |
| io/os/package 和源码加载 | `Rejected` | 外部能力通过 typed Host 入口提供。 | `tests/contract/luax_typed_base_core_contract.cpp` |
| 官方 Lua C ABI 与动态 C 模块 | `Rejected` | 不安装旧头文件、符号或 loader。 | `tools/verify_m3_no_c_abi_contract.py`; `tests/contract/test_luax_product_symbols.py` |
| 官方字节码与历史语言 ID | `Rejected` | 只接受当前版本的 Luax 产物。 | `tests/contract/luax_typed_byte_io_contract.cpp`; `tests/internal/luax_production_bundle_contract.cpp` |
