---
status: current
verified_against: src/stdlib/base_library.hpp; src/stdlib/base_library.cpp; src/stdlib/native_call.hpp; src/stdlib/native_call.cpp; src/stdlib/standard_library.cpp; src/lib/baselib.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_base_core_differential.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m3_typed_stdlib_contract.py
last_checked: 2026-08-18
applies_to: LUX-301 base-library migration
---

# Typed base 标准库迁移矩阵

## 本轮结论

base 不是一个可以按旧栈 API 机械搬运的原子库。YanLua `BaseLibModule` 当前有 27 个入口，分别涉及纯值操作、迭代器 closure、受保护嵌套调用、源码/文件加载、环境变更、GC 控制和进程输出。本轮完成其中 13 个确定性核心入口，`LUX-301 base` 仍为 **进行中**。

`YanGameStrictV1` module 现在自动获得以下 module-local 全局函数：

```text
type          tonumber       assert
setmetatable  getmetatable   next
pairs         ipairs         rawget
rawset        rawequal       select
unpack
```

同时发布指向本 module 环境的 `_G` 和明确的 `_VERSION`。`Lua51CompatV1` 产品 façade 暂不自动发布 base；兼容单体继续由 `src/lib/baselib.cpp` 提供完整 Lua 5.1 行为，作为迁移 oracle，而不是产品 owner。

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
| `tostring` | 待 base 服务批次 | `__tostring` 需要受保护 typed nested-call 服务，不能绕回 `LuaState::pcall`。 |
| `error` | 待 base 服务批次 | 需要 value error 与源码位置的 typed diagnostics 服务；不能只抛裸字符串而丢失 level 语义。 |
| `pcall`、`xpcall` | 待 base 服务批次 | 需要受保护嵌套执行、错误对象和 handler-failure 的统一 frame 结果合同。 |
| `print` | strict 不直接发布 | 任意带外 I/O 违反 strict 目标；只有未来 capability/effect 输出接口可重新引入受控等价物。 |
| `newproxy` | strict 拒绝 | Lua 5.1 userdata 兼容工厂需要 mutable environment；保留在兼容 oracle，不进入 strict 产品面。 |
| `load`、`loadstring` | strict 默认拒绝 | 归 `LUX-302` source provider/Bundle 与 `RuntimeCompilation`、`BinaryChunks` capability；当前不得发布。 |
| `loadfile`、`dofile` | strict 默认拒绝 | 归 `LUX-302`/M4 文件 source provider 与 `Filesystem` capability；游戏服务配置默认禁用。 |
| `gcinfo` | strict 不发布 | 暴露非确定性实现内存观察；未来只能由 M4 有界资源指标替代。 |
| `collectgarbage` | strict 默认拒绝 | 归 M4 `GCControl` capability；不得从无权限脚本控制 collector。 |
| `getfenv`、`setfenv` | strict 拒绝 | 可变函数/线程环境破坏 module 隔离和未来 readonly env；只保留兼容迁移路径。 |

这张表是精确发布清单。静态合同要求 13 个已迁移项一个不少，也拒绝 14 个 deferred/rejected 项出现在产品注册数组中。

## Frame 的最小扩展

核心边界未重新打开。callback 签名仍是 `void(NativeCallFrame&)`，也没有暴露 `LuaState`、栈索引、string pool、allocator 或 GC 对象指针。新增能力只有：

- `NativeResultBuilder::addString`：驻留字符串并立即发布到 VM root；
- `NativeResultBuilder::addNativeFunction`：创建 typed closure、继承当前 module 环境并在提交期间 root；
- `NativeCallFrame::resultLimit`：读取返回数量硬上限；
- `NativeCallFrame::internString` 与 `metatable`：只在内部 `Value` 域中完成字段键和有效元表查询。

这些能力保持同步、不可保存、不可 yield。它们足以覆盖确定性核心，但刻意不提供嵌套调用、源码加载、文件访问、输出、GC 控制或环境替换。

## 可执行证据

- 静态合同精确检查 13 个函数、strict-only 安装、typed frame 服务和源码 target ownership，并禁止旧 `LuaState`/push/result-count 协议及未授权函数注册。
- 产品运行合同覆盖全部 13 个入口、精确 integer/number 转换、元表保护、两个 iterator、nil 保留、错误分类、`_G/_VERSION`、compat omission 和跨 module 隔离。
- 同进程 differential 用同一脚本比较 typed 产品路径与 YanLua C ABI oracle 的可比较 scalar 结果；strict integer 结果只在数值相等层归一化，类型差异仍由产品合同单独锁定。
- installed consumer 从 `find_package(Luax)` 后实际调用 `type` 与 `tonumber`，防止 base 只在源码树测试中可用。

下一批必须先设计 protected nested-call/diagnostics 服务，完成 `tostring/error/pcall/xpcall`；只有该批证据关闭后，才重新判断 base 是否可以结束并进入 math。
