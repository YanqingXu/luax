---
status: current
verified_against: CMakeLists.txt; include/luax/Version.hpp; .github/workflows/ci.yml; .github/workflows/nightly.yml; .github/workflows/release.yml; tools/check_release_readiness.ps1; tools/package_release.ps1; tools/validate_release_artifacts.py; tools/verify_release_package_consumer.py
last_checked: 2026-08-19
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
- `component-coverage` artifact 属于候选 CI run，包含原始 LLVM export、固定阈值、组件摘要、
  metadata 与 HTML；
- workflow_dispatch 和 schedule 两个 nightly run 都包含 `long-fuzz-evidence`；
- `undump`、`bytecode_verifier`、`parser`、`stdlib_numeric_arguments`、`gc_lifecycle`、`bundle_loader` 六个纯 C++ fuzz target
  各至少执行 600 秒，metadata、机器日志、corpus 与权威 step 时间一致；
- 旧 C API benchmark、native-module soak 和 production worker 不得以历史 artifact 冒充当前
  Luax 证据。typed benchmark 与长 runtime soak 由 M4/M10 重新建立后才能回到 gate。

## 平台与安装包

- 只在 `windows-x64`、`linux-x64`、`macos-arm64` 固定 runner/toolchain 上构建；
- 平台 validator 检查实际 `luax` CLI 的运行库依赖、glibc/libstdc++/CXXABI 上限或 macOS
  deployment target；
- ZIP 必须包含 `include/luax` 精确 public header 集、7 个 `Luax::*` 静态组件、
  `LuaxConfig.cmake`、CLI、LICENSE、notices、release docs 与内嵌 SBOM；
- ZIP 不得包含 `lua.h`、`lauxlib.h`、`lualib.h`、`lua_runtime.h`、`LuaCppConfig`、
  `lua_core` 或 `lua_public_api`；
- 外部 SBOM 与包内 `share/luax/sbom.spdx.json` 字节一致；manifest、archive、SBOM 和
  `SHA256SUMS` 的 version/RID/SHA/文件名/摘要精确互相绑定；
- isolated consumer 将源码复制到仓库外，清理 CMake prefix/project hooks，关闭 package
  registry/default lookup，并核对 `LUAX_PACKAGE_ROOT` 与 `Luax_DIR` 精确指向解压包；
- consumer 只发现 `installed_luax_consumer`，使用 C++23 `Luax::Runtime` 编译、链接和运行。

## 发布

- 只有带批准 attestation 的 annotated tag push 可以发布；manual dispatch 只生成候选；
- 每个 RID 的四个 canonical asset 先独立复验，再生成全局 checksum index；
- GitHub Release body 由已验证的 tracked narrative、exact-SHA evidence 和实际 checksum 动态
  合成，不回写候选提交；
- 发布后重新下载全部资产并执行同一 artifact validator 与 isolated Luax consumer；
- 任一缺失、过期、跨 SHA、字段多余、符号回归、C ABI 文件出现或 consumer fallback 都失败关闭。
