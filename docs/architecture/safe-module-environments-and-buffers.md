---
status: current
verified_against: include/luax/Value.hpp; include/luax/Runtime.hpp; include/luax/Host.hpp; src/compiler/codegen/statement_emitter.cpp; src/runtime/bytecode_verifier.cpp; src/core/table.hpp; src/core/table.cpp; src/core/userdata.hpp; src/core/userdata.cpp; src/core/buffer.hpp; src/stdlib/buffer_library.cpp; src/stdlib/standard_library.cpp; src/vm/vm_handlers/vm_handlers_global_upvalue.cpp; src/vm/vm_call.cpp; src/luax/runtime.cpp; tests/contract/luax_sandbox_buffer_contract.cpp; tests/internal/luax_tagged_userdata_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m4_sandbox_buffer_contract.py; CMakeLists.txt
last_checked: 2026-08-19
applies_to: LUX-405 readonly standard libraries, safe module environments, capability-owned userdata, and buffers
---

# Safe module environment 与 capability-owned buffer

## 结论

`LUX-405` 把 `YanGameStrictV1` 的 module 边界从“每个 module 有一张独立但可变的全局表”收紧为
per-module safe environment。strict module 只能用顶层 `function name(...) ... end` 声明显式函数 export；普通
global assignment、嵌套 global function、通过 `_G` 写入、覆盖标准库或覆盖 Host binding 全部 fail closed。
`Lua51CompatV1` 不采用这组 strict 规则，继续承担迁移兼容语义。

strict module 的 base binding，以及独立的 `integer`、`bit32`、`math`、`string`、`table`、`buffer` 表都受保护；
六张 library table 在安装完成后成为 readonly。module 隔离仍然存在，但不再依赖“一个 module 的破坏不会污染另一个”
来获得安全性。Host 只能通过 `registerHostFunction(module, name, ...)` 向指定 module 授权，binding key 在发布前受保护，
脚本 export 不能遮蔽该 capability。

## 编译、验证和执行三层门禁

strict compiler 拒绝解析为 global symbol 的普通赋值，并拒绝函数体内的非 local 函数声明。顶层非 local 函数声明是
当前 façade 的显式 module export 语法，保留 `findFunction(module, name)` 的稳定合同。

仅靠源码检查不足以保护 `loadBytecode`。bytecode verifier 对 strict Proto 树执行额外规则：子 Proto 不得包含
`SETGLOBAL`；root `SETGLOBAL` 必须由同一寄存器中紧邻的 `CLOSURE`（允许其 upvalue pseudo words）产生，global key
必须是 string。VM 对这个已验证 opcode 调用专用 `publishModuleExport`；普通 `SETTABLE` 仍走 table mutation policy，
所以 `_G.secret = ...` 或 `_G.secret = function() ... end` 不能绕过门禁。

safe environment 区分三种写入：标准库安装发生在冻结前；Host 使用受保护的 trusted publication；已验证脚本只使用
explicit export publication。没有通用的“临时关闭沙箱”开关。

## Readonly 与 capability 边界

readonly table 在 `set/remove/setArray/setArrayRange/setMetatable` 等脚本可达变更入口统一拒绝。GC weak-entry 清理和关闭
阶段的内部维护不伪装成脚本写入。safe environment 保护安装时已有的全部 key，Host 注册再逐 key 保护；保护 key 自身
由 Runtime allocator 持有并参与 GC mark/对象大小计量。

内部 full userdata 现在可以保存稳定 `TypeTag`、64-bit capability identity、payload destructor 和 GC mark callback。
destructor 在对象回收时恰好执行一次；mark callback 只能把 capability-owned 的 GC child 纳入可达图。这个 substrate
为 `BIND-300` 的 generation/owner/module-epoch handle 做准备，但本切片没有公开任意 `T*`、`shared_ptr<T>`、payload
address 或通用 userdata 构造 API。

## Buffer 值与标准库

buffer 是保留 type tag 的 GC-owned userdata，payload 是 Runtime allocator 管理的连续字节，不共享宿主地址。
public `luax::Buffer` 是 `std::vector<std::byte>`；`OwnedValue::buffer`、Runtime call 和 HostFunction 参数/结果都采用复制
语义，并分别受 `maxArgumentBufferBytes`、`maxResultBufferBytes` 与现有 heap hard limit 约束。跨 module/Host 边界不会
产生可写别名。

strict `buffer` 表提供 `create/fromstring/tostring/len`，有符号/无符号 8/16/32 位、signed 64 位和 f32/f64 的 typed
read/write，以及 `copy/fill`。索引固定为 0-based，多字节编码固定 little-endian，所有 range 在访问前检查，实际字节工作
通过 native-work safepoint 计量。整数 API 要求真正的 `integer`，浮点 write 要求 `number`，避免隐式精度转换。

本切片没有增加 buffer literal；后继 M5 `LUX-500` 已复用同一内建身份增加 LUX3 buffer constant tag `11`，并继续拒绝 generic userdata。M4
`LUX-406` 仍拥有 Host/Bind conversion、copy、retained value 与 Effect bytes 的分层计费。当前 allocation inventory
因此继续把 public/Host buffer vector 记录为 `LUX-406` 的 Host boundary 债务，而 VM buffer payload 已进入 Runtime ledger。

## 安全声明与证据

safe environment 是语言/运行时 capability 层，不是进程隔离。strict profile 不发布 filesystem、process、native module、
runtime compilation、binary chunk 或 GC control 脚本能力；可信 Host 的开发期 `compile/loadBytecode` façade 不等同于向脚本
授予这些能力。恶意 native code、宿主 callback 和进程级资源仍需要独立的 Host 审计与 OS/container 边界。

直接合同覆盖隐式 global 编译拒绝、readonly、`_G` 绕过、module-local Host capability、Host key collision、buffer
typed/bounds/copy/limit；内部合同证明 userdata mark/destructor；installed consumer 证明 public SDK 的 buffer 可编译、加载
和执行。静态 Gate 绑定 compiler/verifier/VM/table/userdata/Host/文档/provenance/plan/CMake，Debug/Release 与 sanitizer
矩阵负责动态回归。

## Provenance

设计对照固定 Luau `6dafc0dd9909efe534c825d1b1184644e1f7a4e4` 的 readonly/safeenv、tagged userdata 与 buffer
实现和 conformance case。Luax 没有复制 Luau C API、内存布局或 bytecode：实现使用现有 C++ variant、typed native frame、
private LUX3 verifier、allocator ledger 和 public `OwnedValue`。逐文件 mode、差异与验证记录在
[upstream porting ledger](../../upstream/porting-ledger.md)。
