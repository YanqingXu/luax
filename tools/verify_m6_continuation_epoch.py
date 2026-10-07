#!/usr/bin/env python3
"""Verify the LUX-601 atomic continuation ownership contract."""

from __future__ import annotations

import argparse
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-601 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"LUX-601 contract failed: {context} still contains {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    execution = (root / "include/luax/Execution.hpp").read_text(encoding="utf-8")
    policy = (root / "src/runtime/execution_policy.hpp").read_text(encoding="utf-8")
    runtime = read_runtime_facade(root)
    contract = (root / "tests/contract/luax_structured_continuation_contract.cpp").read_text(encoding="utf-8")
    architecture = (root / "docs/architecture/structured-continuation-suspension.md").read_text(encoding="utf-8")
    inventory = (root / "docs/architecture/allocation-domain-inventory.md").read_text(encoding="utf-8")
    plan = (root / "plan.md").read_text(encoding="utf-8")

    for token in ("moduleSlot_", "moduleGeneration_", "continuationGeneration_"):
        require(execution, token, "module-epoch continuation handle")
    for token in ("struct ExecutionContinuationControl", "configureContinuation(",
                  "continuationControl()", "cancellationState_ = control.cancellationState"):
        require(policy, token, "deadline and cancellation control identity")
    for token in ("class ContinuationFrameRoot", "struct ContinuationState", "frameRoot",
                  "moduleMemory", "invocationMemory", "ExecutionContinuationControl control",
                  "std::optional<ContinuationState> continuation"):
        require(runtime, token, "single continuation owner")
    # Original module/invocation attribution is proven by the executable
    # ownership and budget contracts, independently of the entry helper shape.
    for token in ("continuation->moduleSlot == module.moduleSlot_",
                  "releaseContinuation("):
        require(runtime, token, "epoch attribution and terminal cleanup")
    for token in ("unrelated module unload", "cross-yield value roots",
                  "original module ledger attribution", "original cancellation identity",
                  "suspended continuation deadline"):
        require(contract, token, "dynamic ownership evidence")
    for token in ("LUX-601", "atomic", "module epoch", "deadline", "cancellation"):
        require(architecture, token, "documented LUX-601 ownership")
    require(inventory, "ContinuationState", "allocation-domain inventory")
    require(plan, "| M0–M6 Luax Core | 已验证 |", "current Core milestone evidence")

    for token in ("bool continuationPending =", "continuationRetainedBytes"):
        reject(runtime, token, "parallel continuation ownership")
    if "Thread::resume" in runtime:
        raise SystemExit("LUX-601 contract failed: continuation path wraps Lua Thread::resume")

    print("LUX-601 continuation epoch ownership contract passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
