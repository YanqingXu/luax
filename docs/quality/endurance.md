# M10 endurance and fault evidence

`luax_runtime_soak` is the current C++23-façade endurance runner. One iteration creates a Runtime
and Isolate, compiles and initializes active/candidate modules, drives GC churn, unloads the
candidate, wins a cross-thread cancellation at an owner safepoint, closes the Isolate, shuts down
the Runtime, and requires upstream live bytes plus allocation/deallocation drift to return to zero.

The runner defaults to the 24-hour Luax candidate duration. The release workflow runs this exact
campaign on the dedicated `self-hosted/linux/x64/luax-endurance` runner:

```powershell
cmake --build build --config Release --target luax_runtime_soak
.\build\Release\luax_runtime_soak.exe --duration-seconds 86400 --json runtime-soak.json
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
- Integration RC qualification additionally requires a distinct 72-hour YanGameServer campaign
  that binds the Luax, YanGameServer, and game-net-core SHAs and executes cancellation, hot-reload,
  disconnect, real TCP, and multi-process fault matrices. It is not a longer relabeling of the Luax
  `runtime-soak-evidence` artifact.

The YanGameServer candidate now contains that campaign's runner and remote-main exact-SHA
workflow. The candidate must also carry truthful required-equivalent evidence for the same SHA; it
does not claim to prevent direct pushes. The campaign
keeps one real TCP/Profile service alive for 259,200 seconds, records ten-minute heap,
continuation/coroutine and generation checkpoints, then requires a zero-resource shutdown. Luax
`tools/verify_yangame_endurance_evidence.py` downloads the unique exact-SHA artifact by run ID,
checks the three repository identities and every file digest, independently recomputes the report,
and rejects any failed/skipped pre/post test. Its normalized release asset is
`yangame-endurance-evidence.json`. No qualifying remote 72-hour artifact exists yet, so this is
implemented evidence plumbing rather than a completed M10 gate.

No shorter run may be relabeled as a 24/72-hour campaign. Interrupted, machine-suspended,
cross-SHA, overwritten, counter-drifted, sanitizer-failing, or missing-log evidence fails closed.
