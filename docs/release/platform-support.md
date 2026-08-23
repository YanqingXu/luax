---
status: current
verified_against: docs/release/platform-baseline.json; CMakeLists.txt; cmake/LuaCppPlatformBaseline.cmake; .github/workflows/ci.yml; .github/workflows/release.yml; tools/verify_platform_baseline.py; tools/package_release.ps1; tests/packaging/consumer/
last_checked: 2026-08-23
applies_to: v0.1.0-rc.1 source builds, static SDK packages, and installed C++ consumers
---

# 0.1.x 平台支持

Luax 源码要求 CMake 3.20+、C++23 和 64 位目标。当前发布的是静态 C++ SDK，不承诺跨编译器、
跨标准库或跨工具链的稳定二进制 ABI。

| RID | 最低运行环境 | 固定构建环境 | 运行库合同 |
|---|---|---|---|
| `windows-x64` | Windows Server 2022 x64 | `windows-2022`、Visual Studio 17 2022、MSVC 19.40–19.x | 动态 Universal CRT 与 MSVC v143；CLI 不得导入 Debug CRT |
| `linux-x64` | Ubuntu 24.04 LTS x64、glibc 2.39 | `ubuntu-24.04`、Ninja、GCC 14.x | 动态 glibc/libstdc++；最高 `GLIBC_2.39`、`GLIBCXX_3.4.33`、`CXXABI_1.3.15` |
| `macos-arm64`（Core CI-only） | macOS 14.0 ARM64 | `macos-15` ARM64、Ninja、AppleClang 16.x–17.x | `CMAKE_OSX_DEPLOYMENT_TARGET=14.0`，仅系统 libc++/libSystem；不是 0.1 Integration RC 正式 RID |

`v0.1.0-rc.1` 的正式发布 RID 只有 `windows-x64` 与 `linux-x64`。`macos-arm64`、Linux ARM64 与
Clang/libc++ 只形成 Core portability evidence，不自动形成 YanGameServer Integration RC 支持声明。
Windows x86、Linux x86、musl、macOS x64、MinGW 和其他发行版不在 0.1.x package contract 中。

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

Windows 使用 `dumpbin` 或 `llvm-readobj`；Linux 使用 `readelf`；macOS 使用 `otool`。策略、
evidence、工具链、CPU/位宽、运行库和 deployment target 任一不一致都会失败关闭。
