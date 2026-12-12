---
status: current
verified_against: docs/release/platform-baseline.json; CMakeLists.txt; cmake/LuaCppPlatformBaseline.cmake; .github/workflows/ci.yml; .github/workflows/release.yml; tools/verify_platform_baseline.py; tools/package_release.ps1; tests/packaging/consumer/
last_checked: 2026-12-12
applies_to: v0.1.0-rc.1 source builds, static SDK packages, and installed C++ consumers
---

# 0.1.x 平台支持

Luax 源码要求 CMake 3.20+、C++23 和 64 位目标。当前发布的是静态 C++ SDK，不承诺跨编译器、
跨标准库或跨工具链的稳定二进制 ABI。

| RID | 最低运行环境 | 固定构建环境 | 运行库合同 |
|---|---|---|---|
| `windows-x64` | Windows 10 22H2 x64（10.0.19045） | 本机 `luax-windows`、Visual Studio 18 2026、MSVC 19.51.x | 动态 Universal CRT 与 MSVC v145；CLI 不得导入 Debug CRT |
| `linux-x64` | WSL2 Ubuntu 24.04 LTS x64、glibc 2.39 | 本机 `luax-linux`、Ninja、GCC 14.x | 动态 glibc/libstdc++；最高 `GLIBC_2.39`、`GLIBCXX_3.4.33`、`CXXABI_1.3.15` |

`v0.1.0-rc.1` 的正式发布 RID 只有 `windows-x64` 与 `linux-x64`。日常 CI 使用 GitHub 托管的
`windows-2025` 和 `ubuntu-24.04`。Ubuntu 作业覆盖 GCC 14、Clang 18/libc++、sanitizer、
coverage 与 Clang 19 的短、长 fuzz。24 小时长稳测试、发布构建及复验仍使用自托管环境。
托管镜像的测试结果不扩大上表的发布范围，发布 Linux SDK 使用 GCC 14。
`macos-arm64`、Linux ARM64、Windows x86、Linux x86、musl、macOS x64、MinGW 和其他发行版不执行，
不在当前验证和 package contract 中。此前 macOS/ARM64 的结果仅作历史记录。
WSL2 结果不宣称验证了其他 Linux 内核或原生部署环境。调度、工具准备和本地复现见
[CI 与本地复现](../testing/local-ci.md)。

## SDK consumer

- Developer SDK 含 C++ `include/luax` 头、`LuaxConfig` 和 10 个导出组件：
  `Common`、`Ast`、`Bytecode`、`Bundle`、`VM`、`Compiler`、`Host`、`Runtime`、
  `DevelopmentRuntime`、`Bind`；
- consumer 必须启用 C++23，并使用与 package RID 相容的编译器和标准库；
- 不提供纯 C consumer、Lua C ABI、动态 native module 或 shared runtime target；
- 官方 package consumer 在全新目录中禁用 registry/default lookup，并验证没有回退到源码树、
  旧构建缓存或其他已安装 package。

## 机器验证

`LUA_CPP_RELEASE_RID` 和 `LUA_CPP_RELEASE_RUNNER` 启用严格候选包 baseline。CMake 生成平台
evidence，随后使用实际构建的 `luax` CLI 检查动态运行库依赖：

```bash
python3 tools/verify_platform_baseline.py \
  --policy docs/release/platform-baseline.json \
  --evidence build/release/lua-cpp-platform-evidence.json \
  --expected-rid <rid> \
  --runtime-binary <built-luax-cli>
```

Windows 使用 `dumpbin` 或 `llvm-readobj`；WSL2 使用 `readelf`。策略、evidence、工具链、CPU/位宽、
运行库或 WSL2 内核身份任一不一致都会失败关闭。
