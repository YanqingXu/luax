---
status: current
verified_against: CMakeLists.txt; cmake/LuaxFacadeTargetGraph.cmake; tools/m5_target_graph.py; tools/test_verify_m5_target_graph.py; src/tools/luaxc_main.cpp; src/tools/luax_bytecode_main.cpp; src/common/sha256.cpp; tests/contract/verify_luax_bytecode_tools.py
last_checked: 2026-10-07
applies_to: LUX-503 deterministic LUX3 compiler and inspection tools
---

# 确定性 LUX3 工具

## 结论

`LUX-503` 交付两个已安装工具：`luaxc` 把可信源码编译为冻结的 LUX3，`luax-bytecode` 在不链接
Compiler、AST 或 Runtime 的 VM-only 闭包中校验、摘要和反汇编 LUX3。两者使用同一 clean-room SHA-256
实现计算精确文件 bytes 的小写 digest。相同 source bytes、language profile、显式 chunk name 和 Luax 版本产生
相同 bytes 与 digest；动态合同还在不同输入路径、输出路径和工作目录间重复该结论。

这不是已签名 Bundle 或生产 source policy。`LUX-504` 已在[独立 Bundle 组件](bundle-compatibility-manifest.md)
冻结外层 compatibility manifest、key id 与 signature 布局；密码学 build/sign/verify 和 production fail-closed gate
仍分别属于 `LUX-505`/`LUX-506`。

## `luaxc`

```text
luaxc [--profile strict|lua51] [--chunk-name name] -o output.lux input.lua
```

- 默认 profile 是 `YanGameStrictV1`；`lua51` 是显式配置。
- 默认序列化 source identity 固定为 `=(luaxc)`，不会泄漏输入文件路径或 CWD。调用者只有显式给出
  `--chunk-name` 才会改变这项编译配置。
- 源码上限为 1 MiB，沿 public `Runtime::create`、`Isolate::compile` 和 `writeBytecode` 路径编译；writer 与
  Runtime loader 共用既有 LUX3/verifier 合同。
- output 以操作系统的 create-new 语义创建。现有文件返回 exit `73` 且不被覆盖；语法/代码生成失败返回
  `65` 且不发布部分 artifact；输入失败返回 `66`。
- 成功输出唯一一行 `sha256:<64 lowercase hex>  <output>`。

默认 chunk identity 是可复现性的必要条件：若默认采用输入路径，同一源码在 CI workspace、开发机和 release
目录中会得到不同 debug source bytes。显式 `--chunk-name` 仍属于配置，所以名称不同导致 digest 不同是预期行为。

## `luax-bytecode`

```text
luax-bytecode [--verify-only | --digest-only | --disassemble] input.lux
```

默认模式先检查 20-byte LUX3 header/profile，再以该 profile 调用 bounded reader 和
`BytecodeVerifier::verify`，最后输出 canonical `key=value` 摘要。摘要包含 format/profile/SHA-256/bytes、Proto、
instruction/pseudo word、constant/debug、depth 与 stack totals。`--verify-only` 输出一行验证结果；
`--digest-only` 只计算原始 bytes，不声明结构有效；`--disassemble` 在摘要后按 Proto pre-order 输出常量与 opcode。
number 以 IEEE binary64 bits、string/buffer 以 hex bytes 表示，不输出 pointer 或 locale-dependent 文本。
`SETLIST` extension word 与 `CLOSURE` capture word 标为 data，不伪装成可执行 opcode。

该 executable 声明链接只有 tool support 与 `Luax::VM`；Gate 读取当前配置生成的 target graph，遍历普通链接与
interface 链接的完整闭包，禁止 Compiler、AST 和 Runtime 回流，也检查闭包中是否直接编译这些组件的源文件。
因此它同时是 `LUX-501` 分离边界的真实工具消费者。

## 确定性与证据

`luax_deterministic_bytecode_tools_contract` 覆盖：

- 相同 bytes/profile/default chunk identity 在不同文件名和 CWD 下 byte-for-byte 相等；
- tool digest 与 Python `hashlib.sha256` 相等，且共享实现通过 `abc` 标准向量；
- profile 或显式 chunk name 改变会改变 artifact；
- existing output、invalid source 和 truncated chunk fail closed；
- summary、verify-only、digest-only 与 disassembly 多次运行稳定；
- 安装包包含并可启动 `luax`、`luaxc`、`luax-bytecode` 与 `luax-bundle` 四个 CLI。

`luax_m5_deterministic_bytecode_tools_architecture_contract` 再锁定 target link 方向、固定默认 identity、共享
SHA-256、reader/verifier 调用、CTest 和计划推进。`LUX-504/505` 已在这些确定性 payload 之上定义 LUXB v1
manifest，并完成 build/inspect/offline sign/public-key verify；下一步 `LUX-506` 接入 production Runtime。

目标使用 `Luax::CompilerTool`、`Luax::BytecodeTool` 和 `Luax::ToolSupport` 标识角色；Gate 检查实际 executable
类型、输出名称、入口源文件和组件依赖，不依赖 CMake 命令的换行或所在文件。独立运行架构 Gate 时必须传入
`--target-graph <build>/luax-facade-targets-<config>.json`。`luax_m5_target_graph_verifier_unit_contract` 用真实的
CMake 配置 fixture 覆盖追加 Compiler 链接、间接 interface/imported 链接、alias 与条件表达式，并确认多行声明、
include/subdirectory 拆分及当前配置未启用的链接不会误报。

除已审阅的系统线程链接项外，每个传递依赖都必须能解析到图中的 target；缺失记录不会被当作无害系统库跳过。
子目录内的非 GLOBAL imported target 及其 alias 对根目录 exporter 不可见时，Gate 会拒绝并提示将其声明为
`IMPORTED GLOBAL`，以便检查实际依赖。
