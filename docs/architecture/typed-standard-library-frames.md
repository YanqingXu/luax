---
status: current
verified_against: src/stdlib/native_function.hpp; src/stdlib/native_call.hpp; src/stdlib/native_call.cpp; src/stdlib/base_library.cpp; src/stdlib/integer_library.cpp; src/stdlib/bit32_library.cpp; src/stdlib/math_library.cpp; src/stdlib/string_library.cpp; src/stdlib/table_library.cpp; src/stdlib/standard_library.cpp; src/core/function.hpp; src/vm/state/global_state.hpp; src/vm/runtime_diagnostics.hpp; src/vm/runtime_diagnostics.cpp; src/vm/vm_call.cpp; src/luax/runtime.cpp; examples/luax_embedding.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_base_core_differential.cpp; tests/contract/luax_typed_integer_stdlib_contract.cpp; tests/contract/luax_typed_bit32_stdlib_contract.cpp; tests/contract/luax_bit32_differential.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_math_differential.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_string_differential.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tests/contract/luax_table_differential.cpp; tools/verify_m3_typed_stdlib_contract.py; tools/verify_m3_no_c_abi_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py; tests/packaging/consumer/luax_main.cpp
last_checked: 2026-08-19
applies_to: LUX-301 typed standard-library vertical slice
---

# Typed 标准库调用帧

`LUX-301` 已把完整 `integer`、`bit32`、17 函数 strict base、完整 math、strict string 和完整 table 迁入 Luax 产品路径。产品 native callback 的冻结签名是：

```cpp
void(NativeCallFrame&)
```

回调不接收 `LuaState`，不读取正负栈索引，也不以 `return 1` 一类整数表达结果数量。`NativeCallFrame` 提供 `NativeArgumentReader`、`NativeResultBuilder`、显式 native-work 计量，以及字符串/typed closure/upvalue/index/result-limit/metatable、同步 protected-call、pattern/output/sort limit、allocator-backed transient buffer 与 scoped value roots 等 value-only 服务；它不提供栈、I/O、加载、GC 控制或环境替换。它是 VM 内部标准库边界，不是公开 Host SDK；外部宿主仍使用 [Typed HostFunction](typed-host-function.md)。

## 调用与所有权

```text
script CALL
   │
   ▼
Function::NativeFunction
   │
   ▼
NativeCallFrame
   ├─ NativeArgumentReader ──► allocator-backed read-only Value snapshot
   ├─ NativeResultBuilder  ──► VM result roots + internal result count
   ├─ value-only services  ──► string / table / closure / roots / comparison / policy limits
   └─ consumeNativeWork()  ──► ExecutionPolicy ledger
   │
   ▼
VM postcall / caller result window
```

VM 建立 native call frame 时，参数原值仍位于活动调用栈中并作为 GC roots 存活；读取器再用 runtime allocator 建立只读快照，因此回调看不到可变栈窗口。结果构建器每次发布 `Value` 时立即写入 VM 结果区，使 GC 指针在后续分配发生前已经被栈 root 保护。回调返回后，只有 VM 读取构建器的结果数量并执行 `postcall`。

该合同当前只允许同步调用。回调不能保存 frame/reader/builder，不能 yield，也不拥有异步 continuation；这些能力属于 M6。回调抛出的 `RuntimeError` 沿现有保护边界保留结构化 fault kind，分配失败和部分结果由调用保护层回滚。

## 产品安装模型

`Isolate::compile` 为每个 module 创建独立环境后调用产品标准库安装器。`YanGameStrictV1` 给该环境安装 17 个 strict base 全局、独立 `integer`/`bit32`/`math`/`string`/`table` 表和共 124 个 typed native 函数；`Lua51CompatV1` 暂不自动发布这些产品标准库。函数 closure 的环境指向所属 module，表和 closure 在注册期间临时 root，提交后由 module 环境对象图保活。

每个 strict module 拥有不同的 base globals、`integer`、`bit32`、`math`、`string` 与 `table` 表；一个 module 删除或替换函数不会影响另一个 module。原始字符串方法使用 isolate-owned、受保护的 canonical 方法表，避免任一 module 的公开表修改污染原始值；math 随机状态则有意由 isolate/context 的 `GlobalState` 持有，因此同一 isolate 中的 module 共享随机流。M4 才会把生产标准库表和环境冻结为只读，因此当前“隔离”不应被扩大解释成“不可变”。

## Integer 迁移范围

产品实现覆盖 `create/fromstring/tonumber`、checked 有符号算术、截断/向下取整除法与余数、无符号解释、选择和比较、64 位 bit/shift/rotate/field/zero-count/byteswap，以及 `minsigned/maxsigned`。所有 integer 运算继续复用 M2 的 UB-free numeric helpers；`fromstring` 按输入长度消费 native-work。

兼容单体仍从 `src/lib/intlib.cpp` 构建旧 `LuaState* -> i32` 实现，供 YanLua 行为与 C API 差分使用。这是有意的双路径迁移状态，不是重复的产品 owner。由于差分探针会在同一进程链接产品与兼容静态库，宏关闭旧 callback 类型时，产品 `Function` 暂以两个不可调用的 `uintptr_t` 槽保持对象布局一致；它们不进入产品 dispatch，并在 `LUX-306` 删除双路径后一起移除。

`bit32` 产品实现完整覆盖 15 个 32 位逻辑、移位、旋转、位域、零计数与 byte-swap 函数。输入只接受 integer alternative，先截取低 32 位；结果始终作为 `[0, 2^32-1]` 的 integer 发布。负移位反转方向、超宽移位、符号扩展和全宽 mask 都避免 signed/width-sized shift UB。

strict base 的完整 27 项评估、17 项产品面和 10 项 omission owner 见 [typed base 迁移矩阵](typed-base-library-migration.md)。完整 math 的 29 函数、两个常量、精确数值规则和 isolate-owned RNG 见 [typed math 迁移](typed-math-library-migration.md)。strict string 的 13 函数、typed iterator/pattern/resource 规则和 `dump` omission 见 [typed string 迁移](typed-string-library-migration.md)。完整 table 的 11 函数、exact index、rooted sort/callback snapshot 与 mutation 边界见 [typed table 迁移](typed-table-library-migration.md)。至此 `LUX-301` 产品范围已关闭。

PR 12 后的 [核心边界架构复审](m3-core-boundary-review.md) 已接受这套同步 frame、GC rooting、错误传播和 module 安装模型。base 的 protected-call/diagnostics、math 的最小 RNG、string 的 closure/upvalue/index/policy 以及 table 的 buffer/root/comparison/sort-limit 服务继续保持 callback 无栈协议。`LUX-302` typed source/binary I/O、`LUX-303` typed execution control 与 `LUX-304` typed memory resource 随后也已完成；下一主线进入 `LUX-305`。涉及 continuation 或 capability 的入口不套用机械转换。

## 可执行证据

- 静态契约验证 frame/reader/builder、`Function` alternative、双路径对象布局 reserve、VM dispatch、产品源码所有权、strict profile 安装和 integer、bit32、base、math、string 的精确注册集合，并拒绝 callback 区域中的 `LuaState`、push API 和整数返回数量。
- 运行契约调用全部函数和两个常量，验证 integer/number/boolean 结果、overflow/precision-loss/division-by-zero 分类、类型与范围错误、compat profile omission 和跨 module 表隔离。
- `bit32` 运行契约覆盖全部 15 个函数、empty-fold identity、32 位截断、负/超宽移位、全宽位域、类型/范围错误、compat omission 和跨 module 隔离；同进程 differential 把全部函数逐项与 YanLua strict oracle 比较。
- base 运行合同覆盖 17 个函数、module globals、protected-call 回滚、错误对象/源码位置和隔离；同进程 differential 对可比较结果使用 YanLua oracle，精确的 10 项 omission 清单阻止能力越权。
- math 运行合同覆盖 29 个函数、两个常量、全宽 RNG、错误分类、compat omission 和隔离；33 结果 differential 与 YanLua oracle 比较可比语义。
- string 运行合同覆盖 13 个函数、binary/pattern/replacement/iterator/format、预算、protected methods、compat omission 和隔离；26 结果 differential 与 YanLua oracle 比较可比语义。
- table 运行合同覆盖 11 个函数、exact index、concat/pack/unpack/move、rooted sort/callback mutation、预算、compat omission 和隔离；15 结果 differential 与 YanLua oracle 比较可比语义。
- 安装消费测试通过 `find_package(Luax)` 的 `Luax::Runtime` 调用 base `type/tonumber`、`integer.add`、`bit32.bnot`、`math.max/sqrt`、`string.upper/format` 与 `table.sort/concat`，防止只在源码树内可用的伪迁移。
- typed embedding 示例同时穿过 Host callback 与 `integer.add`；构建树和 installed SDK 的组件扫描用精确 debt ledger 阻止新的 C ABI 痕迹扩散。
