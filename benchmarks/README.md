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
