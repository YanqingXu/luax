# M10 performance evidence status

Status: relative-gate tooling implemented locally; the candidate still requires a verified remote
exact-SHA comparison artifact. Local Core collection is described in the [benchmark guide](../../benchmarks/README.md#luax-core-五组对照).

The previously recorded YanGameServer SHAs `093be1c2a800eb96961397585dbaddfe08393013`
and `1d30146ea426b8444fcfdcaf2d30ac82fc74b209` are not accessible from the current remote.
Their Windows measurements and one-second lifecycle run are historical observations only. They do
not close LUX-1002, M10, an endurance gate, or a release SLO.

## Integration RC policy

`v0.1.0-rc.1` compares accessible base/head Luax and YanGameServer revisions on one Ubuntu 24.04
runner. Five paired runs alternate base/head order and retain all raw reports. The independent
release verifier accepts only these limits:

| Metric | Direction | Maximum regression |
|---|---:|---:|
| Luax language VM throughput | higher is better | 10% |
| Luax typed Host-call p99 | lower is better | 15% |
| YanGameServer TCP → script → reply p99 | lower is better | 10% |

Every Luax benchmark configures a finite 64 MiB generation hard limit and reports the limit,
peak, live bytes and rejection count. Peak bytes may never exceed the hard limit. This absolute
resource invariant remains in force even though absolute production latency/throughput SLOs are
deferred until the three-day RC observation period.

## Evidence chain

- `benchmarks/luax_runtime_benchmark.cpp` emits raw compiler/VM/Host/GC distributions, exact Luax
  revision and finite heap-limit evidence.
- `tools/run_runtime_performance.py` builds two clean fixed revisions and collects five alternating
  local Core pairs after idle qualification; `tools/compare_runtime_performance.py` independently
  recomputes raw distributions, counters, CPU observations and the two Core regression gates. This
  local evidence does not replace the cross-repository workflow artifact below.
- YanGameServer `tests/integration/tcp_gate_tests.cpp --performance-json` emits raw samples from a
  real loopback TCP/framing/session/Gateway/Actor/ExecutionCell/signed-Luax/response path and binds
  the candidate's exact game-net-core package pin in addition to YanGameServer and Luax.
- YanGameServer `.github/workflows/luax-integration-performance.yml` builds accessible base/head
  pairs and runs five alternating pairs on the same machine.
- YanGameServer `scripts/ci/compare_integration_rc_performance.py` performs the first recomputation.
- `tools/verify_yangame_performance_evidence.py` downloads the artifact by run ID, verifies every
  input digest and revision, independently recomputes all percentiles and regressions, and emits
  normalized `yangame-performance-evidence.json` for the release assets.

Until that artifact exists for remote candidate SHAs with required-equivalent evidence and survives release-time plus
post-publication re-download verification, M10 remains partially verified.
