---
status: current
verified_against: src/tools/tool_support.hpp; src/tools/tool_support.cpp; src/tools/luax_api_gen_main.cpp; src/tools/luax_lint_main.cpp; tests/contract/verify_luax_host_api_tools.py; tests/contract/fixtures/host_api.luaxapi; CMakeLists.txt
last_checked: 2026-08-20
---

# Host API tooling 与 strict lint

LUX-1000/1001 以一个有界、版本化的 Host API schema 同时驱动声明、编辑器补全、Markdown API
文档和 capability lint。它不复制 `Luax::Host` 注册表，也不宣称实现完整 Luau 类型推导；宿主的
构建流水线应从自己的 canonical binding descriptor 生成 schema，再把下列两个离线工具用于脚本
开发与 CI。

## Schema 1

首行固定为 `luax-host-api<TAB>1`。其余非注释行恰有六个 tab 分隔字段：

```text
function<TAB>qualified.name<TAB>Capability|none<TAB>sync|async<TAB>signature<TAB>summary
constant<TAB>qualified.name<TAB>Capability|none<TAB>type<TAB>value<TAB>summary
```

输入上限 1 MiB、256 个 entry、单字段 512 bytes；名称必须是点分 identifier，capability 必须是
identifier 或 `none`，名称不可重复。解析后按名称排序，因此输出不受源文件路径或声明顺序影响。

## `luax-api-gen`

```text
luax-api-gen --format declarations|completions|markdown -o OUTPUT SCHEMA
```

三种输出分别是版本化 Host declaration 文本、JSON completion items 和 Markdown 表。所有输出使用
create-new 语义，拒绝覆盖；JSON 与 Markdown 特殊字符由工具转义。三个产物来自同一 schema，避免
声明、补全、文档与权限名称漂移。

## `luax-lint`

```text
luax-lint --api SCHEMA --capability Network --capability Effect SOURCE
```

lint 先通过 `DevelopmentRuntime` 的 `YanGameStrictV1` compiler 取得真实语法/strict-global 诊断，
再在移除字符串与注释的 token 面执行以下 fail-closed 规则：

| Code | Rule |
|---|---|
| `LX1000` | compiler syntax/strict-profile diagnostic |
| `LX1001` | implicit global assignment/function |
| `LX1002` | `io`/`os`/`package`/`debug` forbidden API |
| `LX1003` | random、wall clock 等非确定性源 |
| `LX1004` | async Host call 结果未显式赋值或 return |
| `LX1005` | 名称以 `Id`/`_id` 结尾的 opaque ID 参与算术 |
| `LX1006` | 调用 schema 中未授予 capability 的 Host function |

这是声明驱动的快速静态门禁，不做 flow-sensitive 类型推导。opaque ID 的运行时真实性仍由
`TaggedScalar` codec 保证，Effect 的运行时授权仍由 capability/runtime policy 保证；lint 是更早的
开发反馈，不取代执行边界。

## 证据

`luax_host_api_tooling_contract` 重复生成三类产物并逐字节比较，验证排序、JSON、create-new 和 malformed
fail-closed；同一测试覆盖合法脚本、六类 lint 违规及 compiler syntax error。两个工具同时进入安装、
版本探针、release archive、SBOM 和 build/install symbol gate。
