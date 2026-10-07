---
status: current
verified_against: src/stdlib/native_function.hpp; src/stdlib/native_call.hpp; src/stdlib/native_call.cpp; src/stdlib/base_library.cpp; src/stdlib/integer_library.cpp; src/stdlib/bit32_library.cpp; src/stdlib/math_library.cpp; src/stdlib/string_library.cpp; src/stdlib/table_library.cpp; src/stdlib/standard_library.cpp; src/core/function.hpp; src/vm/state/global_state.hpp; src/vm/runtime_diagnostics.hpp; src/vm/runtime_diagnostics.cpp; src/vm/vm_call.cpp; src/luax/runtime.cpp; examples/luax_embedding.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_typed_integer_stdlib_contract.cpp; tests/contract/luax_typed_bit32_stdlib_contract.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tools/verify_m3_typed_stdlib_contract.py; tools/verify_m3_no_c_abi_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py; tests/packaging/consumer/luax_main.cpp
last_checked: 2026-08-19
applies_to: LUX-301 typed standard-library vertical slice
---

# Typed 标准库调用帧

后续独立扩展已增加 `debug/time/log/utf8/json/codec/random`，以及受 GC 保护的临时复合值、
有界诊断和经模块授权的时钟/日志服务。新增接口、测试与 v2 身份见
[标准库扩展契约](standard-library-v2.md)。本页保留原 typed frame 迁移背景。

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

`Isolate::compile` 为每个 module 创建独立环境后调用产品标准库安装器。`YanGameStrictV1` 给该环境安装 17 个 strict base 全局及独立 `integer`/`bit32`/`math`/`string`/`table` 表；`LUX-405` 又增加 typed `buffer` 表。`Lua51CompatV1` 暂不自动发布这些产品标准库。函数 closure 的环境指向所属 module，表和 closure 在注册期间临时 root，提交后由 module 环境对象图保活。

`standard_library.cpp` 的单一描述表维护库的安装顺序、sandbox permission key 和安装入口；base 是直接写入环境的例外。`library_install.hpp` 统一管理临时 root 和 native function/upvalue 注册。命名库先完成私有表构造，再冻结并一次性发布环境绑定；构造失败保留原绑定，临时对象在 root 释放后可被 GC 回收。integer/math 常量、JSON null sentinel 与闭包，以及 string 别名和 canonical 方法表仍由各库的初始化步骤负责。产品安装器还冻结禁用库名下已有的表，保留既有 sandbox 保护行为。

每个 strict module 拥有不同的 base globals 和 library 表。`LUX-405` 已把 library 表冻结为 readonly，把 base/Host key 设为 protected，并让 safe environment 只接受 verifier 认可的显式函数 export；删除或替换 library 函数现在 fail closed。原始字符串方法使用 isolate-owned、受保护的 canonical 方法表；math 随机状态仍有意由 isolate/context 的 `GlobalState` 持有，因此同一 isolate 中的 module 共享随机流。完整合同见 [safe module environment](safe-module-environments-and-buffers.md)。

## Integer 迁移范围

产品实现覆盖 `create/fromstring/tonumber`、checked 有符号算术、截断/向下取整除法与余数、无符号解释、选择和比较、64 位 bit/shift/rotate/field/zero-count/byteswap，以及 `minsigned/maxsigned`。所有 integer 运算继续复用 M2 的 UB-free numeric helpers；`fromstring` 按输入长度消费 native-work。

`LUX-305` 已删除兼容单体和 C API 差分 executable；`LUX-306` 又删除 `src/lib` 退役源码以及产品 `Function` 的旧 callback alternative/中立布局槽。coroutine/package/debug/io/os 仍等待各自 typed owner，并未因删除旧实现而被宣称完成。

`bit32` 产品实现完整覆盖 15 个 32 位逻辑、移位、旋转、位域、零计数与 byte-swap 函数。输入只接受 integer alternative，先截取低 32 位；结果始终作为 `[0, 2^32-1]` 的 integer 发布。负移位反转方向、超宽移位、符号扩展和全宽 mask 都避免 signed/width-sized shift UB。

strict base 的完整 27 项评估、17 项产品面和 10 项 omission owner 见 [typed base 迁移矩阵](typed-base-library-migration.md)。完整 math 的 29 函数、两个常量、精确数值规则和 isolate-owned RNG 见 [typed math 迁移](typed-math-library-migration.md)。strict string 的 13 函数、typed iterator/pattern/resource 规则和 `dump` omission 见 [typed string 迁移](typed-string-library-migration.md)。完整 table 的 11 函数、exact index、rooted sort/callback snapshot 与 mutation 边界见 [typed table 迁移](typed-table-library-migration.md)。至此 `LUX-301` 产品范围已关闭。

PR 12 后的 [核心边界架构复审](m3-core-boundary-review.md) 已接受这套同步 frame、GC rooting、错误传播和 module 安装模型。base 的 protected-call/diagnostics、math 的最小 RNG、string 的 closure/upvalue/index/policy 以及 table 的 buffer/root/comparison/sort-limit 服务继续保持 callback 无栈协议。`LUX-302`–`LUX-305` 随后完成 byte-I/O、execution、memory 与兼容图删除；下一主线进入 `LUX-306`。涉及 continuation 或 capability 的入口不套用机械转换。

## 可执行证据

- 静态契约验证 frame/reader/builder、`Function` alternative、双路径对象布局 reserve、VM dispatch、产品源码所有权、strict profile 安装和 integer、bit32、base、math、string 的精确注册集合，并拒绝 callback 区域中的 `LuaState`、push API 和整数返回数量。
- 运行契约调用全部函数和两个常量，验证 integer/number/boolean 结果、overflow/precision-loss/division-by-zero 分类、类型与范围错误、compat profile omission 和跨 module 表隔离。
- `bit32` 运行契约覆盖全部 15 个函数、empty-fold identity、32 位截断、负/超宽移位、全宽位域、类型/范围错误、compat omission 和跨 module 隔离。
- base 运行合同覆盖 17 个函数、module globals、protected-call 回滚、错误对象/源码位置和隔离；精确的 10 项 omission 清单阻止能力越权。
- math 运行合同覆盖 29 个函数、两个常量、全宽 RNG、错误分类、compat omission 和隔离。
- string 运行合同覆盖 13 个函数、binary/pattern/replacement/iterator/format、预算、protected methods、compat omission 和隔离。
- table 运行合同覆盖 11 个函数、exact index、concat/pack/unpack/move、rooted sort/callback mutation、预算、compat omission 和隔离。
- `luax_gc_allocation_transaction_contract` 对 bit32/math/string/json 安装逐点注入分配失败，验证原绑定、临时 root 清理、重试、GC 后闭包存活和释放；同时验证标准库权限筛选及 base 环境例外。

迁移期 differential 与 YanLua oracle 的结果已经固化进上述 typed contracts；旧 oracle 和差分 executable 由 `LUX-305`/`LUX-306` 删除。
- 安装消费测试通过 `find_package(Luax)` 的 `Luax::Runtime` 调用 base `type/tonumber`、`integer.add`、`bit32.bnot`、`math.max/sqrt`、`string.upper/format` 与 `table.sort/concat`，防止只在源码树内可用的伪迁移。
- typed embedding 示例同时穿过 Host callback 与 `integer.add`；构建树和 installed SDK 的组件扫描不带 allowlist，任何新的 C ABI-shaped symbol 直接失败。
