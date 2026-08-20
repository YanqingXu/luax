# M10 endurance and fault evidence

`luax-runtime-soak` is the current C++23-façade endurance runner. One iteration creates a Runtime
and Isolate, compiles and initializes active/candidate modules, drives GC churn, unloads the
candidate, wins a cross-thread cancellation at an owner safepoint, closes the Isolate, shuts down
the Runtime, and requires upstream live bytes plus allocation/deallocation drift to return to zero.

The runner defaults to the 24-hour candidate duration. A release-candidate campaign uses 72 hours:

```powershell
cmake --build build --config Release --target luax_runtime_soak
.\build\Release\luax-runtime-soak.exe --duration-seconds 86400 --json luax-soak-24h.json
.\build\Release\luax-runtime-soak.exe --duration-seconds 259200 --json luax-soak-72h.json
```

Output uses create-new semantics so a stale evidence file cannot be overwritten. Schema 1 records
the exact compiled source revision, requested and observed duration, lifecycle/call/cancellation/GC
counters, allocation balance, maximum peak bytes, and final live bytes. A release gate accepts the
file only when its revision equals the candidate SHA, observed duration reaches the requested
duration, every per-iteration counter identity holds, allocations equal deallocations, and final
live bytes are zero.

## Evidence levels

- The CTest contract runs a one-second smoke. It proves the executable, schema, create-new
  behavior, lifecycle invariants, and failure exits; it is not endurance evidence.
- Local M10 stabilization on 2026-08-20 completed the full 107-test Linux suite separately under
  Clang 19.1.1 ASan, UBSan, and TSan. It also ran all six fuzz targets for 30 seconds each with
  ASan+UBSan and found no crash, timeout, or sanitizer finding. Generated corpus entries were
  quarantined under the ignored build tree, the six reviewed source seeds were restored, and CI
  now copies every source corpus before fuzzing. These are useful pre-commit observations, not
  release evidence and not substitutes for exact-SHA CI artifacts.
- Candidate qualification requires the exact committed SHA, fixed toolchain/runner metadata, six
  fuzz targets for at least 600 seconds each, and a 24-hour soak.
- Integration RC qualification additionally requires a 72-hour soak plus the YanGameServer
  cancellation, hot-reload, disconnect, real TCP, and multi-process fault matrices.

No shorter run may be relabeled as a 24/72-hour campaign. Interrupted, machine-suspended,
cross-SHA, overwritten, counter-drifted, sanitizer-failing, or missing-log evidence fails closed.
