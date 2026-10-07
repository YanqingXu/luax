---
status: current
verified_against: src/stdlib/base_library.hpp; src/stdlib/base_library.cpp; src/stdlib/native_call.hpp; src/stdlib/native_call.cpp; src/stdlib/standard_library.cpp; src/vm/runtime_diagnostics.hpp; src/vm/runtime_diagnostics.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m3_typed_stdlib_contract.py
last_checked: 2026-08-19
applies_to: LUX-301 base-library migration
---

# Typed base 标准库迁移矩阵

## 本轮结论

base 不是一个可以按旧栈 API 机械搬运的原子库。YanLua `BaseLibModule` 当前有 27 个入口，分别涉及纯值操作、迭代器 closure、受保护嵌套调用、源码/文件加载、环境变更、GC 控制和进程输出。`YanGameStrictV1` 已完成其中 17 个确定性产品入口，其余 10 个入口均有明确的拒绝或 capability owner；因此 `LUX-301 base` strict profile 在本矩阵下已 **完成**，不是对 YanLua 全量 API 的照搬。

`YanGameStrictV1` module 现在自动获得以下 module-local 全局函数：

```text
type          tonumber       assert
setmetatable  getmetatable   next
pairs         ipairs         rawget
rawset        rawequal       select
unpack        tostring       error
pcall         xpcall
```

同时发布指向本 module 环境的 `_G` 和明确的 `_VERSION`。`Lua51CompatV1` 产品 façade 暂不自动发布 base；旧兼容单体和差分 oracle 已由 `LUX-305`/`LUX-306` 删除，不能再作为产品行为依据。

## 完整函数矩阵

| 函数 | strict 产品状态 | 决策与关闭条件 |
|---|---|---|
| `type` | 已迁移 | `integer` 与 `tagged_scalar` 保留独立类型名；字符串通过 result builder 驻留并立即 root。 |
| `tonumber` | 已迁移 | strict 显式解析；整数文本保持 `int64_t`，小数/指数文本保持 number，base 只接受 2–36。 |
| `assert` | 已迁移 | 成功时保留全部参数；失败时用 `RuntimeError(Value)` 保留显式错误对象。 |
| `setmetatable`、`getmetatable` | 已迁移 | 表写屏障和 `__metatable` 保护均保留；frame 只提供 value-only 元表查询。 |
| `next`、`pairs`、`ipairs` | 已迁移 | typed iterator closure 由 result builder 创建、绑定当前 module 环境并立即 root；strict 索引为 integer。 |
| `rawget`、`rawset`、`rawequal` | 已迁移 | 无栈索引；nil/NaN key 与不同 tag 的 `TaggedScalar` 比较 fail closed。 |
| `select`、`unpack` | 已迁移 | 离散索引与计数为 integer；结果数受 runtime `maxReturnValues` 约束并计入 native work。 |
| `tostring` | 已迁移 | 字符串保持 identity，integer/number/TaggedScalar 使用确定性格式；对象 fallback 只返回类型名，不泄露进程地址。`__tostring` 经 typed protected call 执行、必须返回字符串，原始错误对象会继续传播。 |
| `error` | 已迁移 | `level=0` 保持原始字符串，正 level 由 VM diagnostics 添加 `chunk:line`；非字符串错误对象保持 identity，不因诊断格式化而降级。 |
| `pcall`、`xpcall` | 已迁移 | 支持 nil/多返回值、嵌套调用、`__call`、原始错误对象和 handler transformation/failure；`xpcall` 保留 Lua 5.1 不转发额外参数的语义。 |
| `print` | strict 不直接发布 | 任意带外 I/O 违反 strict 目标；只有未来 capability/effect 输出接口可重新引入受控等价物。 |
| `newproxy` | strict 拒绝 | Lua 5.1 userdata 兼容工厂需要 mutable environment；保留在兼容 oracle，不进入 strict 产品面。 |
| `load`、`loadstring` | strict 默认拒绝 | `LUX-302` 已提供可信 Host `SourceProvider` 与 verified bytecode loader，但不向脚本发布；脚本入口仍归 `RuntimeCompilation`/`BinaryChunks` capability 与 M5 Bundle，默认不得发布。 |
| `loadfile`、`dofile` | strict 默认拒绝 | typed Host provider 不授予文件访问；脚本文件加载仍归 M4 `Filesystem` capability，游戏服务配置默认禁用。 |
| `gcinfo` | strict 不发布 | 暴露非确定性实现内存观察；未来只能由 M4 有界资源指标替代。 |
| `collectgarbage` | strict 默认拒绝 | 归 M4 `GCControl` capability；不得从无权限脚本控制 collector。 |
| `getfenv`、`setfenv` | strict 拒绝 | 可变函数/线程环境破坏 module 隔离和未来 readonly env；只保留兼容迁移路径。 |

这张表是精确发布清单。静态合同要求 17 个 strict 产品项一个不少，也拒绝 10 个 deferred/rejected 项出现在产品注册数组中。后续 capability 项即使实现，也必须经过 profile/capability 复审，不能静默扩大默认全局面。

## Frame 的最小扩展

核心边界未重新打开。callback 签名仍是 `void(NativeCallFrame&)`，也没有暴露 `LuaState`、栈索引、string pool、allocator 或 GC 对象指针。完整 base 所需的 frame 能力为：

- `NativeResultBuilder::addString`：驻留字符串并立即发布到 VM root；
- `NativeResultBuilder::addNativeFunction`：创建 typed closure、继承当前 module 环境并在提交期间 root；
- `NativeCallFrame::resultLimit`：读取返回数量硬上限；
- `NativeCallFrame::internString` 与 `metatable`：只在内部 `Value` 域中完成字段键和有效元表查询。
- `NativeCallFrame::protectedCall`：以 callable、value span、可选 handler 与可选固定结果数描述同步嵌套执行；stack checkpoint、`MULTRET` 和 handler index 只存在于实现内部；
- `NativeProtectedCallResult`：保存成功状态和值序列，并在临时 VM stack 清理前为 collectable 结果获取独立的 GC root，在该结果对象析构后自动解除；
- `NativeCallFrame::raiseError`：保留 value error，并通过共享 VM diagnostics 实现 source level。

这些能力保持同步、不可保存、不可 yield。protected call 虽由 VM 内部复用 `LuaState::pcall` 的异常回滚实现，但 callback 看不到或操作其栈协议。frame 仍刻意不提供源码加载、文件访问、输出、GC 控制或环境替换。

`NativeTemporaryValue`、protected-call 结果和库安装守卫共享内部可移动的 `GcRoot`。同一对象的多个作用域各自持有引用，因此后创建的别名可以在同一次同步调用中比原作用域活得更久；移动只转移这一引用。collector 必须比所有 token 活得更久。根集合仍按对象去重，既有 `addRoot/removeRoot` 则保留幂等手动标记的含义，不会解除仍被作用域持有的根。注册时的增量标记屏障若分配失败，由同一注册操作回滚根引用；部分构造的结果由 token 析构统一释放。

`tostring` 的对象 fallback 是对 Lua 5.1 的有意适配：YanLua oracle 会输出地址，而 strict profile 只输出 `table`、`function`、`userdata`、`thread` 或 `lightuserdata`。这避免将 ASLR、allocator 和进程布局写入日志、快照或 replay。需要稳定业务标识的对象必须提供确定性的 `__tostring`。

## 可执行证据

- 静态合同精确检查 17 个函数、strict-only 安装、protected-call/diagnostics 服务和源码 target ownership，并禁止 callback 使用旧 `LuaState`/push/result-count 协议及未授权函数注册。
- 产品运行合同覆盖全部 17 个入口，以及嵌套/失败回滚、callable table、错误对象 identity、handler failure、source level 0/1/2、pointer-free `tostring`、`_G/_VERSION`、compat omission 和跨 module 隔离。
- 同进程 differential 用同一脚本比较 typed 产品路径与 YanLua C ABI oracle 的可比较 scalar、`tostring`、`error`、`pcall`、`xpcall` 结果；strict integer 类型和对象无地址 fallback 由产品合同单独锁定。
- installed consumer 从 `find_package(Luax)` 后实际调用 `type`、`tonumber`、`tostring` 与 `pcall`，防止 base 只在源码树测试中可用。

base 的默认 strict 产品面现已关闭，math、string 与 table 批次也已完成；`LUX-301` 产品范围据此关闭。本表中 capability-owned 的 10 项不构成 base strict profile 的未完成项。
