---
status: current
verified_against: include/luax/Language.hpp; include/luax/Runtime.hpp; src/runtime/language_profile.hpp; src/compiler/; src/vm/; src/stdlib/; tests/contract/luax_language_semantics_contract.cpp; tests/contract/luax_runtime_facade.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tests/lua/official/; tests/compatibility/lua51-official-sources.json; tools/check_lua51_official_sources.ps1
last_checked: 2026-08-19
applies_to: Lua51CompatV1 language semantics after the Lua C ABI removal
---

# Lua 5.1 兼容性边界

## 产品定义

`Lua51CompatV1` 是版本化语言 profile，不是 Lua 5.1 C API/ABI。Luax 保留脚本主体的 lexer、parser、
闭包、vararg/multiret、控制流、table/metatable 和数值语义；宿主只通过 C++23 façade 使用它。

不兼容且不会恢复的表面包括：

- `lua_State` 栈、伪索引、`lua_push*`/`lua_to*`/protected-call ABI；
- TestC、`luaopen_*`、动态 C module、C debug hook 和 allocator callback；
- 依赖完整兼容标准库的 io/os/package/debug 行为；这些能力必须由 typed capability owner 重新设计。

## 当前可执行证据

`luax_language_semantics_contract` 只经 `Luax::Runtime` 验证闭包捕获、短路、vararg/multiret、数值与
repeat/for 循环、table iteration/sort/concat、metatable `__index`/method/`__call`、string pattern 和
math composition。各 typed stdlib contract 分别锁定 strict 产品面和 `Lua51CompatV1` omission。

Lua.org `lua5.1-tests` 以 language-only 投影保存在 `tests/lua/official/`，清单锁定 25 个 Lua/README
文件。LUX-307 已删除其中的 C helper/native module fixtures。该 corpus 当前是迁移参考，不得被描述
为全量 required PASS；建立新的 typed official runner 前，兼容性声明以直接运行合同覆盖范围为准。

## 变更规则

任何兼容语义变化都必须：

1. 说明属于 adopt、adapt、reject 还是 defer；
2. 在公开 Runtime contract 中增加可观察回归；
3. 若影响 bytecode/profile，升级稳定 ID 或由 verifier fail closed；
4. 不以重新引入 C ABI、旧解释器或栈式标准库作为实现捷径。
