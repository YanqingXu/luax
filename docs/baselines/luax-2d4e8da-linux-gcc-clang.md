# Luax M0 Linux and fuzz baseline

Status: Recorded

Measured: 2026-08-18

Source commit: `2d4e8dae09ca3df38c42fb959cc806f7408b8474`

## Environment

- WSL2 Linux 6.18.33.2, Ubuntu 24.04 x86_64.
- CMake 3.28.3 and Ninja 1.11.1.
- Functional Release baseline: GCC/G++ 13.3.0, C++23, default static library, shared C API disabled.
- Fuzz baseline: Clang/Clang++ 19.1.1, RelWithDebInfo, libFuzzer + AddressSanitizer + UndefinedBehaviorSanitizer.
- Git's WSL view used `core.autocrlf=true` to match the clean Windows checkout; both build provenance files report `source_git_status: exact` and the full source commit above.

GCC baseline command shape:

```bash
CC=gcc CXX=g++ cmake -S . -B build/linux-m0-gcc -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DLUA_CPP_BUILD_SHARED=OFF \
  -DLUA_CPP_BUILD_BENCHMARKS=ON \
  -DLUA_CPP_BUILD_FUZZERS=OFF \
  -DLUA_CPP_BUILD_DEBUGGER=ON \
  -DLUA_CPP_BUILD_TESTS=ON \
  -DLUA_CPP_BUILD_TOOLS=ON
cmake --build build/linux-m0-gcc --parallel 6
ctest --test-dir build/linux-m0-gcc --output-on-failure --parallel 6
```

The build completed all 210 Ninja steps. All 41 registered Linux tests passed in 5.31 seconds. Linux omits seven PowerShell-only Windows contracts by policy; it retained API/differential, package consumption, unit, official Lua smoke/testc, benchmark, soak, examples, production worker and the Luax M0 architecture contract.

## Linux performance snapshot

| Metric | Median/result |
|---|---:|
| parse + compile | 13.544242 MiB/s |
| VM throughput | 65,727,481 instructions/s |
| C++ to Lua boundary | 168.892 ns/call |
| Lua to C++ boundary | 192.714 ns/call |
| coroutine resume/yield | 291.754 ns/round trip |
| table operations | 11,591,930 operations/s |
| closure/upvalue lifecycle | 1,841,605 closures/s |
| allocation throughput | 830.992098 MiB/s |
| GC pause p50 / p95 / p99 / max | 0.216 / 0.325 / 0.650 / 87.208 microseconds |
| allocator live after close | 0 bytes |

Debugger-disabled median was 60.147 ns/iteration, attached-without-breakpoint 59.471 ns/iteration, and the attached overhead ratio 0.988761 passed the 1.05 budget.

| Artifact | Size | SHA-256 |
|---|---:|---|
| `liblua_core.a` | 7,273,802 bytes | `8b97a114ce278d73aec9559be49f147864b385f64ada5ab70cf864a27bcd4c52` |
| `lua_test` | 7,400,096 bytes | `25f2687527a444053faa5614845c84058d30441bfb25068b8040f0044dee9281` |
| `lua_runtime_bench` | 2,235,784 bytes | `b8e60b452eeae61aaf1144e39b7bba5896f1ac6099fcfb1203c2e68e846bc91f` |

## Sanitizer fuzz smoke

Six instrumented targets built successfully: bytecode verifier, debugger expression, parser, remote protocol, standard-library numeric arguments and bytecode undump. Each ran 100 mutations from a copied seed corpus with a five-second per-input timeout.

```text
6 targets x 100 runs = 600 total runs
ASan findings         = 0
UBSan findings        = 0
timeouts/crashes      = 0
saved crash artifacts = 0
```

The corpus and artifacts lived under the ignored build directory, so the source fixtures were not mutated.

## Qualification boundary

This closes the M0 functional Linux and fuzz-smoke gate. It is not the canonical release qualification: the published Linux baseline requires a native Ubuntu 24.04 runner with GCC 14, and long fuzz/ASan/UBSan/TSan/soak campaigns remain M10 work.
