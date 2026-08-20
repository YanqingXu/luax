# M10 exact-SHA performance baseline

Date: 2026-08-20
Luax source: `29c5771caf06ed1485874842f556ea9ad35c88c2`
YanGameServer source: `093be1c2a800eb96961397585dbaddfe08393013`
Installed Luax package: `05a3e6e53bb0cd066263329fd65f28fca2ee6f64` (`v0.1.0-rc.1`)

This baseline separates Luax compiler/VM/Host/GC costs from YanGameServer Actor/network costs. The
numbers are observations from one Windows x64 Release runner, not cross-machine SLOs. Future
comparisons must use the same workload, sample count, toolchain class, and exact source revision.

## Luax public-façade baseline

`luax_runtime_benchmark` was built with MSVC 19.51 from the exact Luax source above and run with
31 samples and 10,000 iterations per sample. Its schema-1 JSON reported:

| Distribution | p50 | p95 | p99 | Unit |
|---|---:|---:|---:|---|
| Compiler compile | 140,800 | 159,800 | 165,800 | ns/compile |
| VM integer loop | 89.73 | 93.57 | 94.21 | ns/operation |
| Typed Host call | 1,154.06 | 1,227.63 | 1,443.68 | ns/call |
| GC table churn | 1,303.49 | 1,348.15 | 1,428.49 | ns/allocation |

The p50 throughputs were 11,144,544.75 VM operations/s, 866,506.07 Host calls/s, and 767,171.21
GC allocations/s. The observed generation peak/live heap was 599,479/412,640 bytes. The run
completed 1,250,330 successful allocations, 310,000 Host calls, 1,023 GC cycles, and 2,517,668 GC
work units.

The exact-SHA one-second lifecycle smoke completed 1,064 iterations. It created and closed 1,064
Runtime/Isolate lifecycles, loaded/unloaded 2,128 modules, completed 2,128 calls, observed 1,064
cancellations and GC cycles, balanced 1,704,528 allocations with 1,704,528 deallocations, and
finished with zero live bytes. This is executable/schema/invariant evidence only; it is not the
required 24-hour or 72-hour endurance campaign.

## YanGameServer service baseline

The exact YanGameServer baseline is retained in
`docs/operations/luax-performance-baseline.md` at YanGameServer commit
`1d30146ea426b8444fcfdcaf2d30ac82fc74b209`. Its schema-1 evidence was built from source
`093be1c2a800eb96961397585dbaddfe08393013` against the exact installed Luax RC above:

| Layer | Observed result |
|---|---:|
| Login p50/p95/p99 | 51.1 / 57.9 / 79.8 us |
| Login throughput | 20,845.146 operations/s |
| Peak RSS | 5,788 KiB |
| Luax startup | 908.1 us; 952 KiB RSS delta |
| Luax invoke p50/p95/p99 | 2.3 / 2.3 / 2.4 us |
| Actor/network bridge p50/p95/p99/max | 2.9 / 3.0 / 3.1 / 26.8 us |

The service run completed its fixed Host, boundary, copy, allocation and native-work counters with
zero rejects. These values close the reproducible baseline task; optimization adoption remains
deferred until comparative profiling identifies a measured hotspot.
