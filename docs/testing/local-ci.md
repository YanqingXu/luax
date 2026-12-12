# CI 与本地复现

## 执行环境

日常提交与同仓 PR 的检查均由 GitHub 托管执行机完成。开发电脑关机不会阻塞这些作业。
`tools/verify_local_ci.py` 检查工作流路由、矩阵、fork 限制和聚合依赖。

| 执行机 | 作业 |
|---|---|
| GitHub 托管 `windows-2025` | MSBuild x64 Debug/Release、Windows 分配失败测试 |
| GitHub 托管 `ubuntu-24.04` | GCC/Clang、sanitizer、分配失败、覆盖率、lint、短与长 fuzz、主分支汇总 |
| 自托管 `luax-endurance` | WSL2 上连续 24 小时长稳测试 |
| 自托管 `luax-windows`、`luax-linux` | 正式发布、包消费验证和 RC 观察，平台约束见[发布基线](../release/platform-support.md) |

## 工具链与触发

Windows 托管镜像使用 CMake 默认的 Visual Studio 生成器和 `-A x64`。
只有自托管 Windows 发布作业读取 `LUAX_WINDOWS_PROXY`。Linux 托管镜像运行
`tools/prepare_hosted_linux_ci.sh`，按作业安装 GCC 14、Clang 18/libc++ 18 或 Clang 19/libFuzzer。
自托管 WSL2 作业只用 `tools/prepare_linux_ci.sh` 检查已安装的工具。

普通 CI 保留七组、14 个矩阵作业。外部 fork 的变更需经审阅后放入同仓分支验证。
`main` 推送额外生成 `required-equivalent-ci` 证据。手动触发的 CI 不产生该聚合证据。

`nightly.yml` 每周一北京时间 02:31 定时触发，也可手动触发。默认依次运行六个目标各 600 秒的
fuzz 和同一提交的 24 小时长稳测试。单独验证云端 fuzz 可执行
`gh workflow run nightly.yml --ref main -f run_runtime_soak=false`。
该模式不产生长稳证据。正式候选需要完整的手动和定时运行记录。
RC 观察期还要求至少三次成功记录且相邻间隔不超过 26 小时，需另行安排触发。

## 自托管队列

运行长稳测试时，保持主机唤醒并确保 `wsl-luax-d-20260824` 在线。
发布和 RC 观察需要相应的 `win-dev-luax-20260824` 或 `wsl-luax-ci-20261022` 在线。
可用 `gh api repos/YanqingXu/luax/actions/runners` 检查状态。

两个 WSL runner 分别安装于 `/opt/github-actions-runners/luax-ci` 与
`/opt/github-actions-runners/luax`，由 `github-runner` 用户的独立 systemd 服务运行。
两者各自保存注册身份和 `_work`，不得互换标签。采集性能基线时应先确认主机空闲。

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
