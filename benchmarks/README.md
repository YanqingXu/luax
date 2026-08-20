# Benchmark 状态

LUX-307 已删除依赖退役 C API、内部 debugger 和旧 callback allocator 的 benchmark executable。
LUX-1002 现在以 `luax_runtime_benchmark` 恢复只走公开 C++23 façade 的可运行 Luax 性能证据。

该 executable 通过 `Luax::DevelopmentRuntime` 的公开 `Runtime`/`Isolate`/`HostFunction`/metrics
API 覆盖 compiler、integer VM、typed Host 和 GC table churn。每层输出 raw sample、nearest-rank
p50/p95/p99、吞吐，以及 generation peak/live heap、allocation、Host/GC work 计数和 exact source
revision。`luax_runtime_benchmark_contract` 独立重算分位数和工作量，并验证 create-new evidence。

Actor 与 network 分布由 YanGameServer 的 `yangame-m0-baseline` 提供；历史 YanLua topology 数字只作为
固定 `87c15e69ceb94eb74e28226ccbefb7e196635711` 的迁移比较，不重新把 YanLua/C ABI 拉回本仓库。

示例：

```powershell
cmake --build build --config Release --target luax_runtime_benchmark
.\build\Release\luax_runtime_benchmark.exe --samples 31 --iterations 10000 --json luax-runtime.json
```
