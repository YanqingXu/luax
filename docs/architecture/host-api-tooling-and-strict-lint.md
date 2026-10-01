---
status: current
verified_against: include/luax/HostApiCatalog.hpp; src/luax/host_api_catalog.cpp; src/tools/catalog_schema.cpp; src/tools/ast_lint.cpp; src/tools/luax_api_gen_main.cpp; src/tools/luax_lint_main.cpp; CMakeLists.txt
last_checked: 2026-10-01
---

# Host API tooling 与 strict lint

`HostApiCatalog` 从实际的 HostFunction、HostNamespace 常量及 HostClass descriptor 取得语义，导出
有界、版本化 schema，驱动 capability、兼容 hash、声明、补全、文档和 mock 模板。Bind 使用者把同一
factory 返回的 descriptor 交给 catalog，再把 HostFunction 交给 Runtime；额外填写的仅是参数名称和说明。
此 API 链接 `Luax::Host`，不需要编译器或 Runtime 实例。参考用法见
[common.hpp](../../examples/game_reference/common.hpp)。

## Schema 2 与兼容身份

`catalog.encode()` 产生 [LXT v1](transfer-value-codec.md) 编码的 structured schema：

```text
format: luax.host-api
version: 2
types: [TypeTag, name, bit width]
capabilities: [single-bit uint64 mask, name]
entries: [descriptor, documentation parameter names, summary]
```

Function descriptor 保留 name、capability、base native work、compatibility identity、每个 overload 的
argument/result shapes、nullable、TypeTag 和 sync/async mode。常量保留 scalar value 的种类及位模式；
class 保留 type、capability、compatibility identity 和全部 member kind、getter/method/factory/setter
descriptor。property setter 使用 Runtime 的内部 `#set` binding 名，作为 class member metadata 和 mock
handler key；不会被声明为额外的脚本 `.set` 方法。Factory/method 单独导出可调用 entry，字段/property
作为 class 的成员描述生成开发产物。owner shard/module epoch 是实例路由信息，不进入 API 兼容身份。

Catalog 最多 256 entries、256 typed scalar types、64 capabilities、每函数 64 overloads、每签名各 64
arguments/results；schema 编码/工具输入最多 1 MiB、32768 nodes，单文档字段最多 512 bytes。
未知 capability mask、重复或非法名称和非法 shapes 拒绝。catalog snapshot 是显式宿主工作，需由宿主
限制创建、存储和队列容量，不自动计入 VM native-work。

`compatibilityBytes()` 对 entries/types/capabilities 和 overloads 排序，输出排除参数名称、文档和路径的
规范语义 bytes；`bundleDigest(bytes)` 可直接填 `BundleCompatibility::hostApi.hash`。
`capabilityBytes()` 只包含规范 capability registry，可生成 capability hash。`luax-api-gen --format identity`
对 v2 生成相同的 SHA-256；改变签名、mode、TypeTag、native work、capability 或语义 identity 会影响 hash。
文档修改不改变兼容身份。示例 asset builder 和生产 host 共用 factory，避免独立维护注册和 schema。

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
luax-api-gen --format declarations|completions|markdown|mock|identity -o OUTPUT SCHEMA
```

输出分别为 Host declaration 文本、JSON completion items、Markdown 表、C++ callback mock scaffold
和 compatibility digest。所有输出使用 create-new 语义，拒绝覆盖；构建目标仅删除并重建自己明确命名
的生成文件。mock 默认返回 `invalid_state`，调用方填入行为后再注册，它不绕过签名、类型和授权校验。
Schema 1 的三类既有输出继续保留，identity 使用独立 legacy 语义域。

## `luax-lint`

```text
luax-lint --api SCHEMA --capability Network --capability Effect SOURCE
```

lint 直接调用已有 `YanGameStrictV1` parser 并遍历 AST，处理真实词法作用域、局部绑定、简单 alias、
表达式及多返回值；字符串和注释不参与调用检测。顶层命名函数仍是产品配置允许的显式模块导出。

| Code | Rule |
|---|---|
| `LX1000` | parser syntax/profile diagnostic |
| `LX1001` | implicit global assignment / `_G` mutation |
| `LX1002` | `io`/`os`/`package` 与受禁 `debug` API；允许 `debug.info/traceback` |
| `LX1003` | 未显式 seed 的 `math.random` 或已知带外 wall clock/random |
| `LX1004` | 可推导为 async 且有返回值的 Host call 丢弃结果；async void 可作调用语句 |
| `LX1005` | 可推导的 typed domain ID 参与算术；v1 保留名称启发规则 |
| `LX1006` | 调用 schema 中未授予 capability 的 Host function |
| `LX1007` | 可推导的 Host 参数种类、领域 TypeTag、arity 或领域比较不匹配 |

类型来自 scalar literal、catalog 返回值、局部赋值、多返回值、明确匹配的 Host 参数约束及简单函数
返回值；分支分歧退回 Dynamic。动态 table、间接高阶调用、复杂控制流和完整跨函数类型约束不在本轮
覆盖范围。Unknown/Dynamic 不被误当作确定类型；Runtime 保留最终类型与 capability 校验。
`random.new/clone/integer`、注入的 `time`、只读 `debug` 和七个扩展库均可被 parser/AST 正确识别。

## 开发演示与待验证项

`luax_reference_demo` 生成 schema 与五类产物；下列命令展示合法脚本及预期失败诊断：

```bash
build-fast/luax-lint --api build-fast/reference-assets/host-api.luaxapi --capability Repository --capability Effect --capability Timer examples/game_reference/reward_v1.lua
build-fast/luax-lint --api build-fast/reference-assets/host-api.luaxapi examples/game_reference/lint_bad.lua
build-fast/luax-lint --api build-fast/reference-assets/host-api.luaxapi examples/standard_libraries.lua
```

既有 `luax_host_api_tooling_contract` 保留 schema v1 历史合同。新增 schema v2、AST 推导、class metadata、
mock、hash 漂移与 malformed 全矩阵的正式验证后置；两个现有工具仍沿用安装和打包入口。
