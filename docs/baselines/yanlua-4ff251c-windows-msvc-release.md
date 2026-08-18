# YanLua imported baseline: Windows/MSVC Release

Status: Recorded

Measured: 2026-08-18

YanLua source: `4ff251ccf45370cd7ddd8b3fe4dfcfeac6cf1a63`

Luax import merge: `ccf6dbac21049284df22c067478af513ead932ec`

## Environment

- Windows 10.0.19045 x64, Windows SDK 10.0.26100.0.
- Visual Studio 18 2026 generator, MSVC 19.51.36252.
- CMake 4.3.1-msvc1, Python 3.14.4.
- Release configuration, C++23, static `lua_core`; debugger, tests, tools and benchmarks enabled; libFuzzer targets disabled.

Configure command:

```powershell
cmake -S . -B build/baseline `
  -DLUA_CPP_BUILD_SHARED=OFF `
  -DLUA_CPP_BUILD_BENCHMARKS=ON `
  -DLUA_CPP_BUILD_FUZZERS=OFF `
  -DLUA_CPP_BUILD_DEBUGGER=ON `
  -DLUA_CPP_BUILD_TESTS=ON `
  -DLUA_CPP_BUILD_TOOLS=ON
cmake --build build/baseline --config Release --parallel
ctest --test-dir build/baseline -C Release --output-on-failure --parallel 6
```

The clean static configuration built successfully in 280.4 seconds. All 47 registered tests passed in 17.16 seconds. Coverage included the YanLua unit runner, Lua 5.1 official smoke/testc, C-API differential and contract probes, package consumption, benchmarks, soak smoke, examples and production-worker resource/fault cases.

The shared C-ABI target was then enabled solely to record the deletion baseline. Its C consumer passed in 0.07 seconds.

## Performance and memory snapshot

`lua_runtime_bench --profile ci` reported:

| Metric | Median/result |
|---|---:|
| parse + compile | 6.383513 MiB/s |
| VM throughput | 68,274,561 instructions/s |
| C++ to Lua boundary | 284.3 ns/call |
| Lua to C++ boundary | 179.675 ns/call |
| coroutine resume/yield | 340.2 ns/round trip |
| table operations | 11,482,836 operations/s |
| closure/upvalue lifecycle | 1,295,218 closures/s |
| allocation throughput | 703.783978 MiB/s |
| GC pause p50 / p95 / p99 / max | 0.3 / 0.6 / 0.7 / 1.5 microseconds |
| heap growth | -165,650.62 bytes per million frames |
| allocator live after close | 0 bytes |

The CI workload's observed process peak was 30,445,568 bytes working set (about 29.0 MiB) and 31,006,720 private bytes. This is a 2 ms polling observation, not proof of a hard heap limit. The benchmark's managed-heap checkpoint was stable: 52,800-byte baseline and final allocator live bytes, with zero live bytes after close.

`lua_debugger_bench --profile all` passed its 1.05 overhead budget: disabled 54.084 ns/iteration, attached without breakpoint 54.621 ns/iteration, line breakpoint 395.010 ns/iteration, attached ratio 1.009929.

## Artifacts and exports

| Artifact | Size | SHA-256 |
|---|---:|---|
| `lua_core.lib` | 41,524,374 bytes | `93F18E572749D411BA3AEF80A772E4C30C659DA999966AD5A11ABF49E946AF35` |
| `lua_test.exe` | 5,077,504 bytes | `85913CEB83F461A0FA21C72355E984CA9089BFD551A7CA81ABACBF85A7B843D` |
| `lua_runtime_bench.exe` | 1,209,856 bytes | `DFF62DB8EC673BF8353120481A3E9113E5368A62C13921D391E5E6F50F8245F7` |
| `lua_public_api.dll` | 1,175,552 bytes | `AA7995F79EA895B95DCF80A81A8ACB97717BBDA363EB9AD80339A686C7BE0E9C` |

`dumpbin /exports` found 143 exports, including 135 `lua_*`/`luaL_*` symbols. This is the M3 zero-C-ABI starting point, not a Luax compatibility promise.

## Known evidence gaps

- The imported benchmark binary recorded `git_sha: unknown`; build provenance correctly recorded import merge `ccf6dba`. Luax M0 closes this historical gap with a compiled exact-SHA field and an automated report contract.
- MSVC cannot build this project's Clang libFuzzer targets. The corresponding Linux build/test and Clang 19 sanitizer evidence is recorded in [the Luax Linux M0 report](luax-2d4e8da-linux-gcc-clang.md).
- The peak working-set number is observational. It does not close YanLua's documented allocator-backed hard-limit gap.
