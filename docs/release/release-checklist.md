---
status: current
verified_against: CMakeLists.txt; include/luax/Version.hpp; .github/workflows/ci.yml; .github/workflows/nightly.yml; .github/workflows/release.yml; .github/workflows/rc-observation.yml; tools/check_release_readiness.ps1; tools/package_release.ps1; tools/validate_release_artifacts.py; tools/verify_release_package_consumer.py; tools/verify_yangame_integration_evidence.py; tools/verify_yangame_performance_evidence.py; tools/verify_yangame_endurance_evidence.py; tools/verify_rc_observation_evidence.py
last_checked: 2026-08-23
applies_to: 0.1.x core preview candidates
---

# Luax 0.1.x 发布清单

## 候选源码

- tag、候选 SHA、CMake `project()` 与 `include/luax/Version.hpp` 的版本一致；
- worktree 干净，候选提交在受保护 `main` 历史中；
- `check_release_readiness.ps1` 的版本、必需文件和 no-C-ABI contract 全部通过；
- CMake 工程只启用 CXX，不存在 `lua_core`、`LuaCpp::*`、shared C export target 或 C API
  consumer；
- release notes 明确说明 core preview 范围和未完成项，不含占位符、候选 SHA 或 Actions URL。

## Exact-SHA 自动证据

- Windows Debug/Release、Linux GCC/Clang Debug/Release、ASan/UBSan/TSan、ARM64 portability、
  allocator/memory-resource contract、lint 与安装消费全部成功；
- Linux x64 required matrix 固定 `ubuntu-24.04`，GCC job 必须显式使用 `gcc-14/g++-14`；GCC 14
  与 Clang 18 的 Release job 都必须安装到新 prefix，再以禁用 package registry/default lookup 的
  consumer 编译、链接并运行四个 installed-package 合同；
- `component-coverage` artifact 属于候选 CI run，包含原始 LLVM export、固定阈值、组件摘要、
  metadata 与 HTML；
- workflow_dispatch 和 schedule 两个 endurance run 都包含 `long-fuzz-evidence` 与
  `runtime-soak-evidence`；
- `undump`、`bytecode_verifier`、`parser`、`stdlib_numeric_arguments`、`gc_lifecycle`、`bundle_loader` 六个纯 C++ fuzz target
  各至少执行 600 秒，metadata、机器日志、corpus 与权威 step 时间一致；
- `luax_runtime_benchmark` schema-1 JSON 必须绑定候选 SHA，保留 raw sample 与 compiler/VM/
  Host/GC 分层的 p50/p95/p99、吞吐、有限 heap hard limit、堆/分配/Host/GC 计数；YanGame
  真实 TCP→script→reply JSON 必须同时绑定 YanGameServer 和 Luax 候选 SHA；
- `YANGAME_PERFORMANCE_RUN_ID` 指向同一 Linux runner 上 5 组交替 base/head 的唯一 artifact；
  release gate 必须重新下载 20 个 raw report，逐个验证 digest，并独立重算 language throughput
  10%、Host p99 15%、TCP→script→reply p99 10% 三个最大回退门限；
- `luax_runtime_soak` 的候选 24 小时 JSON 必须绑定候选 SHA、达到请求时长、满足全部
  Runtime/Isolate/module/call/cancellation/分配恒等式并以零 live bytes 结束；一秒 CTest smoke
  不计长稳证据；
- integration RC 的 72 小时证据由 YanGameServer 真实 TCP/热更/Effect/Replay 故障矩阵产生，
  必须同时绑定 Luax、YanGameServer 与 game-net-core SHA，不能冒充 Luax core soak；
- `YANGAME_ENDURANCE_RUN_ID` 指向受保护 YanGameServer `main` 上成功的唯一 72 小时 workflow；
  release gate 必须独立复核 259,200 秒权威 step 时长、十分钟 checkpoint 覆盖、heap 64 KiB
  稳定窗口、continuation/coroutine/generation 零滞留、shutdown 全归零，以及前后四项故障矩阵；
- release workflow 必须用 `YANGAME_INTEGRATION_SHA`、`YANGAME_INTEGRATION_RUN_ID` 和只读
  `YANGAME_INTEGRATION_EVIDENCE_TOKEN` 重新下载指定 YanGameServer run 的唯一 artifact；该 run
  必须是受保护 `main` 上成功的 `workflow_dispatch`，并且同 run 的 `Production signing
  authorization` 作业通过 `release` environment 审批；artifact ZIP、JUnit、scan JSON、签名资产
  evidence、service tar 以及 tar 内每个文件的 SHA-256 必须逐层一致；
- `signing-asset-evidence.json` 必须把 YanGameServer/Luax exact SHA、RC 版本、审批人与独立复核人、
  有时限的审计记录以及最终 service tar 中的公钥、signed Bundle、capability manifest 字节绑定在
  一起；仓库内 Integration fixture 的公钥或 Bundle 指纹必须失败关闭；
- 规范化结果 `yangame-integration-evidence.json`、`yangame-performance-evidence.json`、
  `yangame-endurance-evidence.json` 与 core `release-evidence.json` 一起进入 RC assets 和全局
  `SHA256SUMS`；PR merge ref、未保护分支、
  过期/歧义 artifact 或缺失变量均失败关闭；
- integration verifier 只能在 tar member 与 production scan 完全一致后导出
  `yangame-game-service.tar.gz`；该独立 service asset 的 size/SHA-256 必须与
  `yangame-integration-evidence.json` 中的 archive descriptor 一致，并在发布后重新下载逐字节复核；
- core `release-evidence.json` v3 必须索引同一 Luax/YanGameServer/game-net-core SHA、三个远端 run ID，
  以及 integration/performance/endurance/service 四个文件的 size/SHA-256；最终发布目录中的实际文件
  必须再次与该索引和全局 `SHA256SUMS` 三方一致；
- 旧 C API benchmark、native-module soak、production worker、跨 SHA 或 dirty-worktree 结果
  不得冒充当前 Luax 证据。

## 远端治理证据

- release workflow 使用认证 GitHub API 读取默认分支、候选可达性、branch protection 和完整
  repository ruleset；API 返回 403/404、字段缺失或结构异常时失败关闭；
- `main` 必须要求非空 required checks、strict up-to-date、PR、管理员同样受规则约束，并禁止
  force-push 和删除；目标版本 tag 的创建与删除必须由无 bypass actor 的 active ruleset 限制；
- `governance-evidence.json` 必须包含 API 返回的默认分支 SHA、required check 名称、八项控制、
  branch protection URL 和 ruleset URL，并与候选仓库、SHA 和 tag 精确绑定；
- 发布只接受 `protected-ruleset` 决策。历史 `time-limited-waiver` 即使能通过旧 attestation
  解析，也不能授权 RC tag 或发布；
- 当前私有仓库套餐若无法读取/启用所需规则，状态保持“未验证”，不得改由人工布尔变量关闭。

## 平台与安装包

- 正式发布 package workflow 只构建 `windows-x64` 与 `linux-x64`；`macos-arm64` 只在 Core
  portability CI 上构建和测试，不得进入 RC Release assets；
- 平台 validator 检查实际 `luax` CLI 的运行库依赖、glibc/libstdc++/CXXABI 上限或 macOS
  deployment target；
- 0.1.x developer-SDK ZIP 必须包含 `include/luax` 精确 public header 集、10 个导出
  `Luax::*` targets、`LuaxConfig.cmake`、CLI/offline/API/lint 工具、LICENSE、notices、release
  docs 与内嵌 SBOM；
- developer SDK 包含 Compiler/Ast/DevelopmentRuntime 是预览范围；M10/v1.0 生产 service-runtime
  artifact 必须另行验证物理不含这些组件和源码编译工具，不能用 compiler-free target
  closure 替代 artifact 检查；
- ZIP 不得包含 `lua.h`、`lauxlib.h`、`lualib.h`、`lua_runtime.h`、`LuaCppConfig`、
  `lua_core` 或 `lua_public_api`；
- 外部 SBOM 与包内 `share/luax/sbom.spdx.json` 字节一致；manifest、archive、SBOM 和
  `SHA256SUMS` 的 version/RID/SHA/文件名/摘要精确互相绑定；
- isolated consumer 将源码复制到仓库外，清理 CMake prefix/project hooks，关闭 package
  registry/default lookup，并核对 `LUAX_PACKAGE_ROOT` 与 `Luax_DIR` 精确指向解压包；
- consumer 只发现 `installed_luax_consumer`，使用 C++23 `Luax::Runtime` 编译、链接和运行。

## 发布

- 只有远端治理快照全部通过且带批准 attestation 的 annotated tag push 可以发布；manual
  dispatch 只生成候选，但同样不能绕过远端治理前置门禁；
- 每个 RID 的四个 canonical asset 先独立复验，再生成全局 checksum index；
- GitHub Release body 由已验证的 tracked narrative、exact-SHA evidence 和实际 checksum 动态
  合成，不回写候选提交；
- 发布后重新下载全部资产并执行同一 artifact validator 与 isolated Luax consumer；
- 任一缺失、过期、跨 SHA、字段多余、符号回归、C ABI 文件出现或 consumer fallback 都失败关闭。

## 三天观察

- `RC three-day observation evidence` 只能在受保护 `release` environment 中手动运行，且必须从
  annotated tag 重新解析候选 SHA、重新下载 GitHub Release、复核全局 checksum，并逐字节比较已发布
  integration/service evidence；
- 观察窗口至少 259,200 秒；窗口内必须有同一三仓 SHA 的新 72 小时 YanGameServer endurance、
  新 relative-performance run，以及至少三个成功 Luax nightly，任意相邻覆盖间隔不得超过 26 小时；
- 受保护的 `LUA_RC_OBSERVATION_ATTESTATION` 必须由不同的审批人与复核人绑定窗口、零 P0/P1、
  零安全边界回归、零 silent corruption、窗口内 rollback drill 及指标记录 URL；
- verifier 必须复核 heap 起止稳定、shutdown 归零、所有性能指标通过、Release 资产集合/大小未改变，
  然后只发布独立 `rc-observation-evidence-<tag>-<sha>` workflow artifact；不得修改或移动 RC tag，
  也不得把该观察结果自动解释为 `v1.0.0` 发布授权。
