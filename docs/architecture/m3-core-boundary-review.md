---
status: current
verified_against: include/luax/Value.hpp; include/luax/Module.hpp; include/luax/Host.hpp; include/luax/ByteIo.hpp; include/luax/Execution.hpp; include/luax/Memory.hpp; include/luax/Error.hpp; src/luax/runtime.cpp; src/runtime/binary_chunk.cpp; src/runtime/execution_policy.hpp; src/runtime/lua_allocator.hpp; src/stdlib/native_call.hpp; src/stdlib/native_call.cpp; src/stdlib/base_library.cpp; src/stdlib/integer_library.cpp; src/stdlib/bit32_library.cpp; src/stdlib/math_library.cpp; src/stdlib/string_library.cpp; src/stdlib/table_library.cpp; src/core/function.hpp; src/vm/state/lua_state.hpp; src/vm/state/global_state.hpp; src/vm/runtime_diagnostics.hpp; src/vm/runtime_diagnostics.cpp; src/vm/vm.cpp; src/vm/vm_call.cpp; examples/luax_embedding.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_typed_bit32_stdlib_contract.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tests/contract/luax_typed_byte_io_contract.cpp; tests/contract/luax_execution_control_contract.cpp; tests/contract/luax_memory_resource_contract.cpp; tools/verify_m1_facade_contract.py; tools/verify_m3_typed_stdlib_contract.py; tools/verify_m3_typed_byte_io_contract.py; tools/verify_m3_execution_control_contract.py; tools/verify_m3_memory_resource_contract.py; tools/verify_m3_no_c_abi_contract.py; tools/verify_m3_internal_trampoline_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py; tests/packaging/verify_package.cmake; tests/packaging/pure_c_consumer/CMakeLists.txt
last_checked: 2026-08-19
applies_to: completed M3 core boundary through the LUX-307 zero-C-ABI gate
---

# M3 核心边界架构复审

## 结论

第 12 个计划 PR 之后的复审结论最初为 **Accepted with follow-ups**；`LUX-301`–`LUX-307` 已逐项关闭这些 follow-up，M3 当前结论为 **Accepted/closed**。`Value`、代际 handle、typed Host/native frame、结构化错误和零 C ABI Gate 已形成连续产品证据。

复审后的产品垂直切片 `bit32`、17 函数 strict base、完整 math、strict string 和完整 table 均通过同一边界；`LUX-302`–`LUX-304` 又完成 typed byte-I/O、execution control 与 memory resource。`LUX-305/306` 删除可消费 C API、内部 callback/trampoline 和栈式注册图，`LUX-307` 以仓库/public/install/符号/纯 C 负向总 Gate 关闭回流路径。coroutine、package、debug、io、os 仍牵涉 continuation、动态模块、调试观察者或 capability，不得仅按栈操作一比一翻译，必须由 M4/M6 对应 owner 收口。

第 12 个 PR 当时只关闭“是否可以继续迁移”的复审门禁；最终关闭证据见 [仓库级零 C ABI Gate](zero-c-abi-gate.md)。

## 已冻结的核心不变量

| 边界 | 复审结论 | 继续迁移时不可破坏的规则 |
|---|---|---|
| Public Value | 稳定 | scalar 参数使用 borrowed `ValueView`，结果使用 detached `OwnedValue`；不暴露 GC 指针、栈索引或内部 `Value`。`integer` 与 `TaggedScalar` 身份继续 bit-exact。 |
| Handle | 稳定 | `ModuleHandle`/`FunctionHandle` 只能由 façade 创建；runtime identity、isolate identity、generation 和 owner thread 必须同时验证，unload/close 后旧句柄 fail closed。 |
| Host callback | 稳定 | 签名保持 `HostFunction(HostCallContext&, span<ValueView>) -> Result<HostStep>`；同步、不可重入、有预算、结构化失败，宿主不得保存 borrowed view。 |
| Standard-library callback | 稳定 | 内部签名保持 `void(NativeCallFrame&)`；reader 只读快照、builder 立即把结果写入 GC root、返回值数量不由整数返回码表达。 |
| Source/binary I/O | 稳定 | Host input/output 使用 move-only provider/sink 与 borrowed byte span；每片在下次 callback 前快照，callback 不可重入；字节码必须匹配 profile、资源上限并通过 verifier。后继 LUX3 冻结了 wire format，但仍不冒充签名 Bundle。 |
| Execution control | 稳定 | 顶层 `call` 使用独立 typed limits/observer 窗口；observer 只接收 borrowed typed snapshot、不可重入；仅弱生命周期 cancellation handle 可跨线程。停止通过 `Result/ErrorCode/StopReason` 返回，不存在 panic 旁路。 |
| Memory resource | 稳定 | Host 只提供 owned C++ `MemoryResource`；每个 Isolate 独立计量已路由的 VM/compiler bytes，hard limit 不得被临时突破，snapshot owner-thread only。完整进程/分层硬上限仍由 M4 关闭。 |
| Error | 稳定 | 公开失败继续通过 `Result/ErrorCode/ErrorPhase`；VM fault 在 façade 边界映射，不能用 panic、longjmp、裸字符串或栈顶哨兵替代。 |

aggregate value、retained value 和异步 continuation 会扩展这些合同，但不改变当前同步 scalar 标准库迁移所依赖的所有权方向。若后续工作要求 callback 保存 frame/view、跨线程恢复 VM、公开内部 GC 对象或绕过代际验证，必须重新打开本复审，而不是在单个库里添加例外。

## PR 12 边界证据

```text
source/public headers
        │ exact header set + forbidden-pattern scan
        ▼
build-tree components ── dumpbin / llvm-nm -g -C ──► absolute zero
        │
        ├─ final luax CLI
        └─ typed embedding example
        │
        ▼
installed include/luax + LuaxTargets + 7 static components + installed CLI
        │
        ├─ C++23 consumer: build + run
        └─ pure C consumer: public header compile must fail
```

- public headers、CLI 源码、embedding 源码只使用 Luax C++ façade；示例实际穿过 typed Host callback 和 typed `integer` 标准库，而不是只证明能链接。
- 构建树扫描覆盖 `Common/Ast/Bytecode/VM/Compiler/Host/Runtime` 七个归档、CLI 和 embedding 可执行文件；BIND-101 后又把 header-only Bind consumer 纳入同一符号 Gate。安装测试重新发现 public/Bind header、八个 CMake target、七个已安装归档和 CLI 后再次扫描。
- `LUX-307` 已删除 symbol debt manifest 和 verifier 的 allowlist 入口；任何 Lua/Luau C-shaped global symbol 直接失败。
- 仓库静态扫描同时锁定 CXX-only product graph、唯一纯 C 负向 fixture、public Runtime consumers 和退役 test/tool 图不存在。

`LUX-303` 已关闭产品 raw debug-hook follow-up；LUX-306 又删除内部 raw hook、panic 和对应布局 reserve。产品 typed execution control 的完整边界见 [typed-execution-control.md](typed-execution-control.md)。

`LUX-304` 已关闭产品 allocator callback 配置 follow-up；Host 只配置 owned C++ `MemoryResource`。LUX-306 又删除内部 allocator callback/userdata alternative。产品 VM/compiler ledger 的范围与 M4 未计费项见 [typed-memory-resource.md](typed-memory-resource.md)。

## 后续逐库验收模板

每个标准库 PR 必须同时满足：

1. 产品实现完整迁入 `src/stdlib`，callback 只接收 `NativeCallFrame`，且 strict/compat profile 发布行为明确。
2. 静态合同锁定函数集合、源码 owner 和禁用的 stack/C API token。
3. 运行合同覆盖全部函数、边界值、错误分类、module 隔离和 work budget。
4. YanLua/官方 Lua/Luau 中可比较的语义必须有 differential 或明确的 adopt/adapt/reject/defer 记录。
5. Windows、Linux/GCC、sanitizer、安装消费和本文件定义的构建/安装符号扫描全部通过。

只有连续的逐库证据保持上述不变量，才继续到下一库；发现 frame 生命周期、GC rooting、错误映射或 profile 安装模型需要改变时，立即停止批量迁移并重新复审。
