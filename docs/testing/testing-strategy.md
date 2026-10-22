---
status: current
verified_against: CMakeLists.txt; tests/contract/; tests/internal/luax_hierarchical_memory_contract.cpp; tests/contract/luax_allocation_inventory.json; tests/contract/compile_fail/; tests/packaging/; tests/fuzz/; tests/lua/official/; tests/compatibility/lua51-official-sources.json; tools/verify_m3_no_c_abi_contract.py; tools/verify_m4_allocation_domains.py; tools/verify_m4_hierarchical_memory_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py; tools/verify_ctest_registration.py; .github/workflows/ci.yml; .github/workflows/nightly.yml
last_checked: 2026-10-22
applies_to: active Luax C++23 product, package, language, sanitizer and fuzz evidence
---

# 测试策略

## 当前 required 证据

| 层级 | 责任 | 当前 owner |
|---|---|---|
| 架构静态合同 | 产品图、公开边界、typed callback、零 C ABI、allocation domain/精确债务清单、六层账本与执行不变量 | `tools/verify_m*.py` |
| 运行合同 | façade、精确值、Host、typed stdlib、byte-I/O、执行、内存与语言主体语义 | `tests/contract/*.cpp` |
| 配置期负向编译 | 伪造 handle、raw callback/provider/sink/observer/allocator 必须失败 | `tests/contract/compile_fail/` |
| 安装消费 | 安装后的 C++23 consumer 必须构建运行；纯 C consumer 必须在真实 public header 编译处失败 | `tests/packaging/` |
| 符号 | build tree 和 installed SDK 的全部组件/CLI/example 必须没有 `lua_*`/`luaL_*`/`luau_*` 全局符号 | `verify_luax_product_symbols.py` |
| Fuzz | parser、undump、bytecode verifier 与 stdlib 参数边界 | `tests/fuzz/` |

配置期负向探针只编译并归档，不链接 Runtime；未定义符号不能作为 API 拒绝的证据。
同一工具链先编译一个合法 SDK 用法作为正向对照，配置图记录探针的编译阶段与结果。

源码归属门禁读取 CMake File API 的实际编译分组。CMake 3.20–3.26 在全新 build tree 中
需要执行两次配置以生成查询回复；3.27+ 可以在首次配置中完成查询。缺失证据会使门禁失败。

CTest 在任何测试注册条件之前初始化。CI 在首次配置完成后、构建前调用
`tools/verify_ctest_registration.py --build-dir <build> --require-testing`，通过实际 CTest JSON
逐名检查核心测试；启用 tools 时还必须注册 `luax_reference_multiawait_contract`、
`luax_reference_v1_lint_contract` 和 `luax_reference_v2_lint_contract`。缺失、重复或禁用的必需测试
均失败，不能用测试总数或重复配置后的结果代替首次注册证据。多配置生成器还应传入 `--config`。
独立调用校验器时，显式关闭 `BUILD_TESTING` 或 `LUA_CPP_BUILD_TESTS` 应得到空清单；CI 的
`--require-testing` 会拒绝这种关闭状态。CI 的 CTest 执行也通过 `--no-tests=error` 拒绝空选集。

PR 与主分支 push 的 CI 仅忽略 `README.md`，不忽略 `docs/` 或 `docs_cn/`：平台基线、兼容性身份等
JSON 是构建输入，部分 Markdown 也受机器合同校验，文档目录内的变更必须进入 CI。

所有 active runtime contract 和 embedding example 只包含 `<luax/...>`，不包含私有源码头。内部 VM
单元材料不能替代 public Runtime 合同，也不计作安装后的可消费证据。

`luax_allocation_inventory.json` 不是 allocator bypass allowlist；任意精确计数漂移都要求重新生成并审阅，
随后由 `LUX-402/406` 逐项减少，不能通过排除新文件或新模式来让 Gate 变绿。

## Lua 5.1 语言材料

`tests/lua/official/` 保留 Lua.org 测试包的 language-only 投影及 SHA-256 清单。LUX-307 删除
TestC、C helper 和动态 C module fixtures；`luax_language_semantics_contract` 通过公开 C++ façade
直接锁定闭包、vararg/multiret、循环、table、metatable 及已迁移标准库组合。

官方完整 Lua 脚本目前是 pinned reference corpus，不是 required PASS。后续若恢复完整 official runner，
必须通过 `Luax::Runtime` 驱动并对不适用的 C API/TestC 部分建立显式 projection，不能恢复旧解释器。

## 跨平台与动态验证

当前验证范围仅为本机 Windows x64 与 WSL2 Ubuntu 24.04 x64。所有 workflow 的计算作业、
聚合和发布辅助作业均使用 self-hosted runner；macOS/ARM64 不执行，也不作为 required 证据。
工具链、短 CI/长测队列与复现命令见 [本机 CI](local-ci.md)。

每个行为或边界改动至少运行 Windows/MSVC 与 Linux/GCC Release。内存、生命周期或 parser/bytecode
改动还运行 Clang ASan、UBSan 和相关 fuzz targets。TSan、长时间 fuzz、Luax C++ façade soak 和
typed benchmark 属于持续 CI/M10；当前缺失不能用旧 C API soak/benchmark 代替。

Clang 的编译器版本与 C++ 标准库应分别记录；Clang + libstdc++ 的通过结果不能覆盖 CI 的
Clang 18 + libc++ 18。JSON/调试器的十进制浮点转换回归覆盖舍入边界、次正规数、上溢、下溢、
负零以及宿主 locale/舍入模式；纯 C 安装消费探针必须命中稳定的 `LUAX_REQUIRES_CPP` 诊断。

Windows 服务 runner 通过 `tools/prepare_windows_ci.ps1` 发现 Visual Studio 自带的 CMake 和
系统安装的 Python，并将工具目录写入后续步骤的 `GITHUB_PATH`，不依赖交互用户的 PATH。
脚本仅在当前 job 内信任 checkout 的精确 `GITHUB_WORKSPACE`，避免服务账户与目录 owner 不同阻止 CMake 读取 Git SHA。
需要代理的 Windows 自托管 runner 可配置仓库 Actions variable `LUAX_WINDOWS_PROXY`；CI 仅向
使用该 runner 的受信任 Windows 作业传入代理。外部 fork PR 不在本机执行，也没有托管 runner 回退；
维护者审阅后可将变更放入同仓分支验证。Linux 作业不继承 Windows 回环代理地址，
其代理与 WSL 保活由部署机器的服务配置负责。

## 失败判定

- 静态扫描、负向编译、安装、符号和运行合同都是 required，不能用 allowlist 或 XFAIL 绕过。
- 删除测试只在其能力已经退役或由更强的 typed 合同接管时成立，并同步更新权威文档。
- 没有运行的材料只能叫 reference/fixture，不能写成通过证据。
- sanitizer、fuzz、package 或平台检查缺失时必须明确报告，不能解释为成功。
