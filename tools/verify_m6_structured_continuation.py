#!/usr/bin/env python3
"""Verify the LUX-600 structured-continuation architecture contract."""

from __future__ import annotations

import argparse
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-600 contract failed: {context} is missing {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    host = (root / "include/luax/Host.hpp").read_text(encoding="utf-8")
    execution = (root / "include/luax/Execution.hpp").read_text(encoding="utf-8")
    isolate = (root / "include/luax/Isolate.hpp").read_text(encoding="utf-8")
    vm_call = (root / "src/vm/vm_call.cpp").read_text(encoding="utf-8")
    vm_entry = (root / "src/vm/vm_entry.cpp").read_text(encoding="utf-8")
    runtime = read_runtime_facade(root)
    architecture = (root / "docs/architecture/structured-continuation-suspension.md").read_text(encoding="utf-8")
    plan = (root / "plan.md").read_text(encoding="utf-8")

    for token in ("struct HostReturn", "struct HostSuspend", "HostStepKind::suspended", "retainedBytes"):
        require(host, token, "explicit Host suspension surface")
    for token in ("class ContinuationHandle", "struct ExecutionCompleted", "struct ExecutionSuspended",
                  "using ExecutionStep = std::variant"):
        require(execution, token, "public execution-step surface")
    for token in ("dispatch(", "resume(ContinuationHandle", "cancel(ContinuationHandle"):
        require(isolate, token, "Isolate continuation API")
    for token in ("setStatus(ThreadStatus::Yield)", "meter->suspend", "getHostCallDepth() != 1",
                  "getThread() != nullptr"):
        require(vm_call, token, "VM Host suspension transition")
    for token in ("resumeSuspendedCall", "getSavedNexeccalls", "detail::postcall",
                  "abortSuspendedCall"):
        require(vm_entry, token, "VM continuation restoration")
    for token in ("continuationPending()", "nextContinuationGeneration", "std::this_thread::get_id() != control_->owner",
                  "Luax continuation handle is stale"):
        require(runtime, token, "owner-thread continuation lifecycle")

    forbidden = "Thread::resume"
    if forbidden in runtime or forbidden in vm_entry:
        raise SystemExit("LUX-600 contract failed: public continuation path wraps Lua Thread::resume")
    for token in ("LUX-601", "LUX-602", "LUX-603", "LUX-604", "LUX-605"):
        require(architecture, token, "explicit LUX-600 deferral boundary")
    require(plan, "| M0–M6 Luax Core | 已验证 |", "current Core milestone evidence")

    print("LUX-600 structured-continuation architecture contract passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
