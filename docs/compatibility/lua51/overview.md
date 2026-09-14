---
status: current
verified_against: include/luax/Language.hpp; include/luax/Runtime.hpp; src/runtime/language_profile.hpp; src/compiler/; src/vm/; src/stdlib/; docs/compatibility/cost-model-v1.json; docs/compatibility/runtime-v1.json; tests/contract/luax_language_semantics_contract.cpp; tests/contract/luax_runtime_facade.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tests/lua/official/; tests/compatibility/lua51-official-sources.json; tools/check_lua51_official_sources.ps1; tools/verify_cost_model_identity.py
last_checked: 2026-08-23
applies_to: Lua51CompatV1 language semantics after the Lua C ABI removal
---

# Lua 5.1 兼容性边界

## 产品定义与状态词

`Lua51CompatV1` 是版本化语言 profile，不是 Lua 5.1 C API/ABI。Luax 保留脚本主体的 lexer、parser、
闭包、vararg/multiret、控制流、table/metatable 和数值语义；宿主只通过 C++23 façade 使用它。

本目录只使用以下五个 conformance 状态：

| 状态 | 含义 |
|---|---|
| `Adopt` | 对声明的脚本语义保持 Lua 5.1 可观察行为，并有直接可执行合同。 |
| `Adapt` | 保留使用意图，但因 typed value、错误或沙箱边界而有已记录差异。 |
| `Reject` | 永久不属于 Luax 产品边界，负向门禁必须阻止重新引入。 |
| `Defer` | 0.1 不声明支持；未来只能通过新测试与兼容评审转为其他状态。 |
| `Extension` | Luax 专有能力，只在指定 profile/版本下启用，兼容 profile 必须拒绝。 |

“基本支持”“大致兼容”和“接近 Lua 5.1”不是合法状态。只有下表标为 `Adopt`/`Adapt` 的投影才是
`v0.1.0-rc.1` 的声明 corpus；Lua.org 全量测试集目前不是 required PASS corpus。

## Lua 5.1 conformance 表

| 语义面 | 状态 | `Lua51CompatV1` 合同 | 直接证据 |
|---|---|---|---|
| lexical scope、local/function、闭包与 upvalue | `Adopt` | 闭包跨调用保留捕获值；local/function 采用 5.1 词法作用域。 | `tests/contract/luax_language_semantics_contract.cpp`（`verifyLua51CoreProjection`） |
| vararg、multiple return 与赋值调整 | `Adopt` | `...`、多返回值顺序和截断/展开纳入声明投影。 | `tests/contract/luax_language_semantics_contract.cpp` |
| `if`/`while`/`repeat`/numeric `for`/generic `for` | `Adopt` | 声明测试覆盖分支、短路、三类循环和显式 iterator。 | `tests/contract/luax_language_semantics_contract.cpp` |
| table constructor、序列/命名字段、索引与长度 | `Adopt` | table 核心语义属于声明投影；标准 `table` library 另行定级。 | `tests/contract/luax_language_semantics_contract.cpp` |
| string、boolean、nil 与连接/短路 | `Adopt` | 核心值和表达式行为属于声明投影。 | `tests/contract/luax_language_semantics_contract.cpp` |
| number literal、算术与 numeric loop | `Adapt` | profile 保持 binary64 `number` 路径；超出精确整数范围按 double 舍入，不承诺 bit-exact ID。 | `tests/contract/luax_runtime_facade.cpp` |
| metatable/metamethod 全表面 | `Defer` | VM 具备受测内部能力，但兼容 profile 没有声明可用的 `setmetatable` base surface，因此 0.1 不作完整兼容声明。 | `tests/contract/luax_language_semantics_contract.cpp`（strict-profile 局部证据） |
| base/math/string/table library | `Defer` | `Lua51CompatV1` 明确不安装产品 typed libraries；不能把 strict-profile library 当成 5.1 兼容证据。 | `tests/contract/luax_typed_base_core_contract.cpp`; `tests/contract/luax_typed_math_stdlib_contract.cpp`; `tests/contract/luax_typed_string_stdlib_contract.cpp`; `tests/contract/luax_typed_table_stdlib_contract.cpp` |
| coroutine library 与 yield/resume API | `Defer` | 0.1 的公共异步合同是 C++ `ExecutionStep`/Continuation，不声明 Lua 5.1 coroutine library 兼容。 | `tests/contract/luax_structured_continuation_contract.cpp`（产品边界，不是 5.1 conformance） |
| `io`/`os`/`package`/完整 `debug` library | `Defer` | 不在兼容 profile 中安装；外部能力必须经 typed Host capability/Await/Effect。 | `tests/contract/luax_typed_base_core_contract.cpp`（global omission） |
| Lua 5.1 binary chunk 与 `luac` wire compatibility | `Reject` | production 只接受经验证且 profile-bound 的 LUX3/LUXB；Lua binary chunk fail closed。 | `tests/internal/luax_bytecode_format_contract.cpp`; `tests/internal/luax_production_bundle_contract.cpp` |
| Lua C API/ABI、`lua_State`、TestC、native C module | `Reject` | 不安装头/符号/loader，不提供兼容层。 | `tools/verify_m3_no_c_abi_contract.py`; `tests/contract/test_luax_product_symbols.py` |
| strict exact `integer`、`TaggedScalar`、`//`/`__idiv` | `Extension` | 只属于 `YanGameStrictV1`；compat profile 对 `//` 返回 syntax error，integer library 不存在。 | `tests/contract/luax_runtime_facade.cpp`; `tests/contract/luax_typed_integer_stdlib_contract.cpp` |
| strict implicit-global rejection、readonly typed stdlib、deterministic RNG | `Extension` | 只属于 `YanGameStrictV1` 的 game-server policy，不冒充 Lua 5.1 行为。 | `tests/contract/luax_typed_base_core_contract.cpp`; `tests/contract/luax_typed_math_stdlib_contract.cpp` |

## 当前 V2 identity

当前产品采用 `RuntimeV2`（`BundleCompatibility.runtime.version = 2`），由
`CostModelV2` 和 `StandardLibraryV2` 的 canonical JSON SHA-256 组合而成。
机器可读描述分别为 `docs/compatibility/cost-model-v2.json`、
`docs/compatibility/standard-library-v2.json` 和 `docs/compatibility/runtime-v2.json`。
七个新增库 utf8/json/codec/random/time/log/debug 属于 strict profile 的产品扩展，
不改变上表关于兼容 profile 不安装产品标准库的声明。

LUXB wire 仍为九个 identity、488 字节 manifest、encoding 1；更新的是现有 runtime identity，
无需新增 wire 字段。V1 Runtime 的 Bundle 不能加载到要求 V2 的产品 Runtime。
源与库语义清单变化由 `tools/verify_cost_model_identity.py` 验证。审查完成后可显式运行
`python tools/verify_cost_model_identity.py --root . --refresh-v2 --print-json` 更新 V2 快照；
普通验证不写文件。该命令不能更新 V1 归档。最终 Runtime SHA-256 以机器可读描述的
canonical JSON 为准，不在本文复制另一份容易过期的当前 hash。

## 历史 V1 identity 与冻结的 wire/profile

| 合同 | 0.1 identity | 失败策略 | 证据 |
|---|---:|---|---|
| `Lua51CompatV1` | `0x00010001` | unknown/mismatched profile 在 Runtime、LUX3 或 Bundle load 前拒绝。 | `include/luax/Language.hpp`; `tests/contract/luax_runtime_facade.cpp` |
| `YanGameStrictV1` | `0x00020001` | 同上；strict bytecode 不能进入 compat Isolate。 | `include/luax/Language.hpp`; `tests/internal/luax_bytecode_format_contract.cpp` |
| Bytecode | `LUX3` / version `3` | magic、version、feature、profile 或边界不匹配时 fail closed。 | `include/luax/ByteIo.hpp`; `tests/internal/luax_bytecode_format_contract.cpp` |
| Bundle manifest | `LUXB` encoding `1`, compatibility `1` | 九个 version+hash identity、epoch、digest、key/signature 任一缺失或不匹配均拒绝。 | `include/luax/Bundle.hpp`; `tests/contract/luax_bundle_manifest_contract.cpp` |
| Compiler/Host API/Capability/State/Effect | compatibility version `1` + SHA-256 identity | 版本与 hash 同时匹配；不存在缺省兼容或 best-effort fallback。 | `include/luax/Bundle.hpp`; `tests/internal/luax_production_bundle_contract.cpp` |
| `CostModelV1` | version `1`, SHA-256 `10db39ea399f5ee45d0b2038fccf24af58a3db25befa6eaff7d1ac548b342745` | instruction、native-work、Host/Bind 和 stdlib/VM 计费语义或冻结源清单漂移时自动门禁失败。 | `docs/compatibility/cost-model-v1.json`; `tools/verify_cost_model_identity.py` |
| `RuntimeV1` | version `1`, SHA-256 `ca3f5185c8563d10a25ec08b4b3fdf838bc7e764cfc774b5f09d09babe8dde30` | canonical Runtime 描述嵌入 exact `CostModelV1` hash；Bundle 继续使用既有 `runtime` identity，未知或缺失组合按 runtime mismatch fail closed。 | `docs/compatibility/runtime-v1.json`; `tools/test_verify_cost_model_identity.py` |

历史 V1 的 Bundle wire 保持九个 identity：独立 `CostModelV1` hash 被 canonical
`RuntimeV1` 描述组合，组合描述的 SHA-256 就是 `BundleCompatibility.runtime.hash`。因此计费变化会改变
已有 Runtime identity 并触发既有 Bundle compatibility 拒绝。上述两份 V1 JSON 保留为冻结证据，
验证其 canonical hash，不再将当前 V2 源码与历史 V1 源快照比较。

不兼容且不会恢复的表面包括：

- `lua_State` 栈、伪索引、`lua_push*`/`lua_to*`/protected-call ABI；
- TestC、`luaopen_*`、动态 C module、C debug hook 和 allocator callback；
- 依赖完整兼容标准库的 io/os/package/debug 行为；这些能力必须由 typed capability owner 重新设计。

## 当前可执行证据与 corpus 边界

`luax_language_semantics_contract` 现在分别运行 `Lua51CompatV1` core projection 与
`YanGameStrictV1` 产品语义。前者覆盖闭包、vararg/multiret、短路、控制流、显式 generic iterator、
table 与 string core；后者继续覆盖 typed stdlib、metatable、pattern 与 math composition。各 typed
stdlib contract 锁定 strict 产品面以及 `Lua51CompatV1` 的明确 omission。

Lua.org `lua5.1-tests` 以 language-only 投影保存在 `tests/lua/official/`，清单锁定 25 个 Lua/README
文件。LUX-307 已删除其中的 C helper/native module fixtures。该 corpus 当前是迁移参考，不得被描述
为全量 required PASS；建立新的 typed official runner 前，兼容性声明以直接运行合同覆盖范围为准。

## 变更规则

任何兼容语义变化都必须：

1. 说明属于 `Adopt`、`Adapt`、`Reject`、`Defer` 还是 `Extension`；
2. 在公开 Runtime contract 中增加可观察回归；
3. 若影响 bytecode/profile，升级稳定 ID 或由 verifier fail closed；
4. 不以重新引入 C ABI、旧解释器或栈式标准库作为实现捷径。
