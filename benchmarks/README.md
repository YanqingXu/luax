# Benchmark 状态

LUX-307 已删除依赖退役 C API、内部 debugger 和旧 callback allocator 的 benchmark executable。
LUX-1002 现在以 `luax_runtime_benchmark` 恢复只走公开 C++23 façade 的可运行 Luax 性能证据。

该 executable 通过 `Luax::DevelopmentRuntime` 的公开 `Runtime`/`Isolate`/`HostFunction`/metrics
API 覆盖 compiler、integer VM、typed Host 和 GC table churn。每层输出 raw sample、nearest-rank
p50/p95/p99、吞吐，以及 generation peak/live heap、allocation、Host/GC work 计数和 exact source
revision。基准使用 64 MiB generation hard limit，并同时输出 hard limit/rejection 计数；
`luax_runtime_benchmark_contract` 独立重算分位数、工作量和硬上限关系，并验证 create-new evidence。

Actor/network 的当前证据来自 YanGameServer 真实 Luax TCP benchmark，不再使用
`yangame-m0-baseline`。Integration RC workflow 在同一 Linux runner 上执行 5 组交替 base/head，
以 10% language throughput、15% Host p99、10% TCP→script→reply p99 为相对门限；历史 YanLua
topology 数字只作迁移记录，不重新把 YanLua/C ABI 拉回生产链。

示例：

```powershell
cmake --build build --config Release --target luax_runtime_benchmark
.\build\Release\luax_runtime_benchmark.exe --samples 31 --iterations 10000 --json luax-runtime.json
```

## Luax Core 五组对照

`tools/run_runtime_performance.py` 从本地 Git 对象库克隆两个干净的固定提交，用相同 Linux C++
编译器、Ninja Release 配置和两路构建生成 benchmark。基线与候选的 benchmark 源码必须相同，
完整 SHA、编译器、构建选项、可执行文件摘要和采集脚本副本进入证据目录。

采样应在其他长测和构建完成后运行。收集器先要求 Windows/WSL（或原生 Linux）连续空闲
60 秒，再对两个版本各预热一次。正式执行五组 `base/head → head/base → base/head →
head/base → base/head`，每次运行前再次检查空闲，所有 benchmark 固定到同一个可用 Linux
逻辑 CPU。WSL 的虚拟 CPU affinity 不等于物理核心隔离。
WSL 的空闲检查覆盖两次轮询之间的所有 Windows 主机样本。样本缺失、CPU 负载超标或出现构建进程时，重新计算连续空闲时长。

WSL 采样先在 Windows 终端运行主机负载监测；采样结束后可用 Ctrl+C 停止该监测：

```powershell
py -3 tools/monitor_performance_host.py --output build/performance-host.json
```

在 WSL 终端将 `BASE_FULL_SHA`、`HEAD_FULL_SHA` 替换为两个可访问的完整提交 SHA：

```bash
python3 tools/run_runtime_performance.py \
  --repository /mnt/g/github/luax \
  --base BASE_FULL_SHA --head HEAD_FULL_SHA \
  --work-dir /tmp/luax-core-performance \
  --output /mnt/g/github/luax/build/core-performance/evidence \
  --compiler g++-14 \
  --host-monitor /mnt/g/github/luax/build/performance-host.json
```

工作目录、证据目录及其 ZIP 必须是新路径，工具不会覆盖既有结果。原生 Linux 可省略
`--host-monitor`；WSL 必须提供仍在更新的 Windows 监测文件。采样期间发现其他构建、fuzz、
soak、benchmark 进程、过期监测数据，或扣除 benchmark 子进程 CPU 时间后背景负载超过
2%，会保留诊断并将本次采集标记为无效，不自动重试或选取较快结果。

默认每次运行 31 个样本、每个样本 10,000 次迭代。比较器独立重算四层的 nearest-rank
p50/p95/p99、原报告吞吐、Host/GC 工作量、64 MiB 内存硬上限和输入摘要。VM 性能门使用
每次原始耗时中位数的倒数；Host 性能门使用每次 p99。五组各自计算回退比例，取其中位数，
最大允许回退分别为 10% 与 15%。编译器及 GC 延迟保留观察结果，不额外引入发布阈值。

输出包括十份正式原始 JSON、两份预热报告、负载记录、构建日志、`run.json`、
`comparison.json`、`report.md`、`SHA256SUMS`、同级 ZIP 和 ZIP 摘要收据。`collection-status.json`
记录本次进度。有效但超出性能门的结果标记为 `regressed`，仍完整归档；进程退出码为 2。
复核时请保留完整证据目录。复核命令检查 `SHA256SUMS`、预热报告、空闲记录、构建来源和其余采集文件，再从原始报告重算对照结果。

```bash
python3 tools/compare_runtime_performance.py \
  --evidence-dir build/core-performance/evidence --verify-existing
```

这份本机报告只覆盖 Luax Core；完整 Integration RC 仍需同 SHA 的 YanGameServer TCP 链路、
远端 workflow 制品及发布时重新下载校验。
