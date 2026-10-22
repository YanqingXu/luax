# 本机 CI

当前执行范围仅为同一台机器的 Windows x64 和 WSL2 Ubuntu 24.04 x64。
GitHub Actions 负责事件、状态、日志与 artifact；所有计算作业均由本机 runner 执行。
`tools/verify_local_ci.py` 校验四个 workflow 的路由、矩阵、fork 策略和聚合依赖，
`platform-baseline.json` 与平台 validator 校验正式包的实际构建和运行库基线。

## Runner 与队列

| 标签 | 环境 / 服务 runner | 用途 |
|---|---|---|
| `self-hosted, Windows, X64, luax-windows` | Windows 10 22H2 / `win-dev-luax-20260824` | MSVC Debug/Release、分配失败、包与消费验证 |
| `self-hosted, Linux, X64, luax-linux` | WSL2 Ubuntu 24.04 / `wsl-luax-ci-20261022` | GCC/Clang、sanitizer、coverage、lint、短 fuzz、聚合与发布辅助 |
| `self-hosted, Linux, X64, luax-endurance` | 同一 WSL / `wsl-luax-d-20260824` | 长 fuzz 与 24 小时 soak |

两个 WSL runner 分别安装于 `/opt/github-actions-runners/luax-ci` 与
`/opt/github-actions-runners/luax`，由 `github-runner` 用户的独立 systemd 服务运行，
各自持有注册身份和 `_work`。不得给 endurance runner 添加 `luax-linux` 标签，反之亦然。
checkout 保留默认清理行为，矩阵作业不能复用上一编译器的 build cache。
每个 runner 同时只接一个 job，构建固定 `--parallel 2`。

队列隔离不等于硬件隔离：Windows、短 CI、长测仍共享 CPU、内存和磁盘。
性能基线采集期间应停止接收其他构建负载并确认机器空闲；不把并发构建下的结果用于性能回退结论。
主机必须保持唤醒，WSL distro 与三个 runner 服务必须在线；Actions 不会自动回退到托管机器。
检查 runner 在线状态：`gh api repos/YanqingXu/luax/actions/runners`。

## 工具链与触发

Windows 使用 VS 2026 / MSVC 19.51、动态 UCRT/v145；`prepare_windows_ci.ps1` 为服务账户
发现 CMake/Python，并只信任当前 checkout。Linux 使用 GCC 14、Clang 18/libc++ 18、
Clang 19/libFuzzer、LLVM coverage、clang-format/clang-tidy、CMake/Ninja、Python 3.10+、pwsh 和 gh。
`bash tools/prepare_linux_ci.sh` 只检查预先安装的工具，不在 job 中升级系统。
Windows 的可选仓库变量 `LUAX_WINDOWS_PROXY` 仅传给 Windows job；WSL 代理由服务启动脚本管理。

普通 CI 保留七组、14 个矩阵作业：Windows 2、Linux 编译器 4、sanitizer 3、分配失败 2、
fuzz 1、coverage 1、lint 1。main push 额外生成 `required-equivalent-ci` 聚合证据。
同仓 PR 与 main/master push 自动触发，也可手动运行 `CI`；外部 fork PR 全部跳过，
须先审阅并纳入同仓分支才能在开发机运行。手动 CI 的成功结果不替代正式发布所需的 main-push 聚合证据。

`nightly.yml` 保留每周一北京时间 02:31 的计划与手动触发；默认运行六目标各 600 秒 fuzz 和
24 小时 soak。RC 观察期要求连续证据时，需要另行按观察门禁要求安排触发，周频默认值不能满足
“至少三次、相邻间隔不超过 26 小时”的观察条件。迁移配置与短测试不表示已完成 24/72 小时长稳、
跨仓集成、签名授权或正式发布。`release.yml` 与 `rc-observation.yml` 的辅助作业也只在本机执行。

## 本地复现

在 Windows 仓库根目录执行：

```powershell
./tools/prepare_windows_ci.ps1
cmake -S . -B build/local-windows -G "Visual Studio 18 2026" -A x64
cmake --build build/local-windows --config Release --parallel 2
ctest --test-dir build/local-windows -C Release --no-tests=error --output-on-failure --timeout 900
```

在 WSL 仓库根目录执行；每种编译器/构建模式使用独立目录：

```bash
bash tools/prepare_linux_ci.sh
CC=gcc-14 CXX=g++-14 cmake -S . -B build/local-gcc -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/local-gcc --parallel 2
ctest --test-dir build/local-gcc --no-tests=error --output-on-failure --timeout 900
(
  export CC=clang-18 CXX=clang++-18 CXXFLAGS=-stdlib=libc++
  cmake -S . -B build/local-clang -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build build/local-clang --parallel 2
  ctest --test-dir build/local-clang --no-tests=error --output-on-failure --timeout 900
)
python3 tools/verify_local_ci.py
```

Clang 的 `CXXFLAGS` 必须覆盖配置、构建与测试整个过程，确保 CTest 内部新建的安装消费工程
也选择 libc++，避免与主构建使用不同的 C++ 标准库。

完整 sanitizer、coverage、lint、安装消费与 fuzz 命令以 `.github/workflows/ci.yml` 为准。
正式包必须设置对应 `LUA_CPP_RELEASE_RID` / `LUA_CPP_RELEASE_RUNNER` 以启用严格基线校验；
支持范围见 [平台合同](../release/platform-support.md)。
