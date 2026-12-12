# M10 endurance and fault evidence

`luax_runtime_soak` is the current C++23-façade endurance runner. One iteration creates a Runtime
and Isolate, compiles and initializes active/candidate modules, drives GC churn, unloads the
candidate, wins a cross-thread cancellation at an owner safepoint, closes the Isolate, shuts down
the Runtime, and requires upstream live bytes plus allocation/deallocation drift to return to zero.

The Nightly endurance workflow runs all six fuzz targets on GitHub-hosted `ubuntu-24.04`.
Once fuzzing passes, the dedicated `self-hosted/linux/x64/luax-endurance` runner checks out
the same commit for one continuous 24-hour soak. A manual run with `run_runtime_soak=false`
produces fuzz results only. To reproduce the soak locally, run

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

The runner measures both `steady_clock` and `system_clock`. It completes only when
both elapsed durations reach the requested duration. Either clock moving backwards,
or their cumulative difference exceeding five seconds, fails the campaign immediately.
The JSON retains the actual steady-clock duration; it is never capped or replaced by
the shorter clock. Start, minute-heartbeat, completion and clock-failure diagnostics
record both elapsed durations, their signed difference, and the current Unix timestamp.
Nightly uploads `runtime-soak-diagnostics-<attempt>` on success as well as failure,
separately from the unchanged two-file `runtime-soak-evidence` archive.

This detects clock disagreement before spending a full day on unusable evidence. It
does not replace the independent GitHub step-duration check: the step must still cover
at least the declared duration, and the reported duration may not exceed that step by
more than the existing 30-second tolerance. A clock failure requires investigation of
the host, WSL and runner time sources before a fresh campaign; waiting longer or
relaxing the release threshold cannot validate an inconsistent run.

## WSL clock prerequisites

WSL shares the host-aligned clock across its distributions. An additional NTP client
that adjusts this clock can compete with WSL synchronization. Canonical recommends
disabling `systemd-timesyncd.service` on Ubuntu 24.04 and earlier when using the default
Hyper-V synchronization; see [Ubuntu on WSL time synchronization](https://ubuntu.com/wsl/docs/stable/explanation/time-sync/).
Apply this only as runner maintenance, after checking active workloads and recording
the original service state; CI jobs must not change machine time services.

```bash
sudo systemctl disable --now systemd-timesyncd.service
```

If the recorded original state was enabled and active, restore it with
`sudo systemctl enable --now systemd-timesyncd.service`. Check any other distribution
before starting it: it can introduce another clock-adjusting client into the shared VM.
After a change, allow the existing clock correction to settle, then compare
`CLOCK_MONOTONIC`, `CLOCK_REALTIME` and `CLOCK_MONOTONIC_RAW`, and inspect the WSL system
distribution's `chronyc tracking` output. Absence of wall-clock jumps alone does not
prove that the monotonic rate has recovered. A short probe is a prerequisite for a
fresh exact-SHA campaign, not a replacement for the required 24/72-hour evidence.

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
