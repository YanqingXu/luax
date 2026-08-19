---
status: current
verified_against: src/runtime/bytecode_verifier.hpp; src/runtime/bytecode_verifier.cpp; src/runtime/chunk_reader_limits.hpp; src/luax/runtime.cpp; tests/internal/luax_bounded_bytecode_verifier_contract.cpp; tests/fuzz/fuzz_bytecode_verifier.cpp; tools/verify_m5_bounded_bytecode_verifier.py; CMakeLists.txt
last_checked: 2026-08-20
applies_to: LUX-502 bounded structural verification before VM execution
---

# 有界 bytecode verifier

`LUX-502` 把 LUX3 解码后的 Proto 树视为不可信结构。`BytecodeVerifier` 仍属于 `Luax::VM`，只消费独立 Bytecode ABI 与 Core Proto，不调用 lexer、parser、AST 或 compiler 作为 oracle。Runtime 只有在 reader 与 verifier 都成功后才发布可执行 module；失败统一进入 bytecode rejection，不进入 VM dispatch。

这不是签名 Bundle 或生产 source gate。外层 manifest、签名、compatibility identity 与生产去 Compiler 已分别由 `LUX-504`–`LUX-506` 完成；`LUX-507` 又以 production-only loader、重新签名的 mutation corpus 和公开 work 配置强化该边界。

## 十类执行前不变量

| 类别 | 拒绝条件 |
|---|---|
| Opcode | 未知 opcode；非 canonical `LOADBOOL`/`TAILCALL` 字段；缺失或溢出的 `SETLIST` 扩展字；非法 `CLOSURE` pseudo opcode。 |
| Register | A/B、连续 register range、RK register 与 closure capture 超出声明的 `maxStackSize`。 |
| Constant | LOADK/global/RK index 越界；global name 不是 string；常量不是 nil/bool/number/integer/string/内建 buffer。 |
| Upvalue | GET/SETUPVAL、closure parent capture 或 child Proto index 越界；upvalue pseudo 数量不足。 |
| Jump | target 越界或进入 pseudo data；test/TFORLOOP 后没有 JMP；skip 指令越过 code。 |
| Proto | profile 未知或树内不一致；空 code；null child；总 Proto 数或嵌套深度超限。循环引用也会在有限深度内拒绝。 |
| Stack | stack 为零、参数数超过 stack，或声明槽位超过 `maxStackSlots`。默认上限为 Lua 指令 A 字段可表达的 255。 |
| Return/result | 固定 CALL/RETURN/SETLIST range 越界；开放参数/结果 consumer 前没有紧邻的 `CALL C=0` 或 `VARARG B=0` producer；开放 RETURN 额外允许编译器尾调用序列中的紧邻 TAILCALL。 |
| Debug | lineinfo 数量不为 0/code count、负行号、非法函数行范围、null/乱序/越界 local、null/过量 upvalue name。debug entry 总数独立受限。 |
| Total work | Proto、instruction、constant、debug 的分类上限之外，所有验证步骤还共享一个 overflow-safe `maxVerificationWork`。任何额外扫描也必须从同一预算扣除。 |

Verifier 先标记 `SETLIST` 扩展字与 `CLOSURE` capture 字，再验证所有真实指令，因此 jump 不能把数据字重新解释成 opcode。开放结果只认可相邻 producer，避免恶意 B=0/C=0 把 VM 栈顶隐式扩展到无来源区域。

## 稳定工作量模型

一个工作单位对应一次有界结构访问。基础成本为：

```text
Proto entries
+ constants
+ line entries + local entries + upvalue-name entries
+ 2 * instruction words
+ child edges
+ open-result checks
+ strict-export/pseudo auxiliary scans
```

instruction word 在 pseudo 标记 pass 和 opcode 验证 pass 各计一次；即使第二遍发现它是 data word也仍计费。closure/SETLIST pseudo 检查、开放结果 producer 检查、strict export 向后扫描与 child traversal 另行计费。所有加法先检查 `value > limit` 与 `total > limit - value`，不会以整数回绕绕过门禁。

默认总预算为 4,100,000，覆盖默认 1,000,000 instruction、1,000,000 constant、1,000,000 debug entry、10,000 Proto 的基础扫描并为辅助检查保留余量；达到预算立即 fail closed。fuzzer 使用更小的 64 Ki 工作预算，使 mutation 不会通过构造高辅助成本输入拖长单次执行。

## Reader 与 verifier 的边界

`ChunkReaderLimits` 与 verifier limits 使用同一 Proto depth/count、instruction、constant、debug、stack 与 total-work 配置，Runtime 显式逐字段传播，避免 reader/verifier 默认值漂移。reader 在构造树时先约束输入 byte 数、字符串/buffer payload 和各结构 count；verifier 再对已构造对象执行交叉引用、控制流、类型、元数据和总工作量校验。

因此 LUX-502 保证 verifier 自身不进行无界递归或扫描，但不把“reader 已有限制”夸大为恶意输入在验证前零分配。`LUX-507` 随后证明认证前只收集有界 input，不创建 module ledger；认证后 reader 分配仍由 module hard limit 约束，详见 [loader hardening](bundle-loader-hardening.md)。

## 可执行证据

- `luax_bounded_bytecode_verifier_contract` 只链接 `Luax::VM`，逐个接受全部合法 opcode，并对上述十类边界做正反测试；单 RETURN Proto 精确以 3 个工作单位接受，以 2 个单位拒绝。
- `luax_m5_bounded_bytecode_verifier_architecture_contract` 检查限制声明、Runtime 传播、10 类动态证据、fuzzer 小预算、文档、provenance 与计划状态。
- 现有 Runtime、语言、官方兼容与 bytecode format 全量测试证明更严格 verifier 不拒绝编译器产生的合法 LUX3；Windows 与 Linux sanitizer 合同执行同一动态 target。
- `fuzz_bytecode_verifier` 保持对 reader/Proto mutation 的快速 smoke；`LUX-507` 新增 `fuzz_bundle_loader`，让任意、重新签名 payload 与 compatibility mutation 穿过真实 production gate。
