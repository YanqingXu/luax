#!/usr/bin/env python3
"""Verify the LUX-605 continuation stress/race exit contract."""

from __future__ import annotations

import argparse
from pathlib import Path


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-605 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"LUX-605 contract failed: {context} contains forbidden {token!r}")


def method(text: str, signature: str, next_signature: str) -> str:
    start = text.index(signature)
    end = text.index(next_signature, start)
    return text[start:end]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    runtime = (root / "src/luax/runtime.cpp").read_text(encoding="utf-8")
    contract = (root / "tests/contract/luax_continuation_race_contract.cpp").read_text(encoding="utf-8")
    consumer = (root / "tests/packaging/consumer/luax_main.cpp").read_text(encoding="utf-8")
    adr = (root / "docs/adr/0006-structured-async-continuations.md").read_text(encoding="utf-8")
    architecture = (root / "docs/architecture/continuation-race-stress-evidence.md").read_text(encoding="utf-8")
    plan = (root / "plan.md").read_text(encoding="utf-8")
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    ci = (root / ".github/workflows/ci.yml").read_text(encoding="utf-8")

    resume = method(runtime, "Result<ExecutionStep> Isolate::resume(", "Status Isolate::cancel(")
    cancel = method(runtime, "Status Isolate::cancel(ContinuationHandle continuation, Error terminal)",
                    "Result<CallResult> Isolate::call(")
    close = method(runtime, "Status Isolate::close()", "\n\n} // namespace luax")
    for body, label in ((resume, "resume"), (cancel, "cancel"), (close, "close")):
        owner = body.index("std::this_thread::get_id() != control_->owner")
        lock = body.index("std::scoped_lock lock(control_->mutex)")
        if owner >= lock:
            raise SystemExit(f"LUX-605 contract failed: {label} touches shared Runtime state before owner rejection")
    for token in (
        "recordTerminalLossIfMatches(",
        "releaseContinuation(ContinuationTerminalKind::shutdown)",
        "continuation.reset()",
        "std::optional<ContinuationState> continuation",
    ):
        require(runtime, token, "single-owner terminal cleanup")
    if runtime.count("continuation.reset()") != 1:
        raise SystemExit("LUX-605 contract failed: continuation cleanup has more than one reset publication point")

    for token in (
        "generationRounds = 512",
        "cancellationWorkers = 8",
        "cancellationRounds = 64",
        "cancellationRequestsPerWorker = 512",
        "closeWorkers = 4",
        "closeRounds = 64",
        "lateCancellationRequests = 256",
        "std::barrier start",
        "stale generation resume pressure",
        "duplicate resume pressure",
        "foreign completion threads remain producer-only under pressure",
        "cancellation storm has one cancelled winner and release per pending continuation",
        "owner close wins with a pending continuation",
        "new Isolate generation rejects prior continuation",
        "late completion after close is stale",
        "close-with-pending returns all Isolate storage to the upstream baseline",
        "close-with-pending stress releases all upstream storage exactly once",
    ):
        require(contract, token, "bounded dynamic stress evidence")
    for forbidden in ("sleep_for(", "sleep_until(", "detach()"):
        reject(contract, forbidden, "deterministic stress contract")

    for token in (
        "installed_suspend",
        "await_probe",
        "std::get_if<luax::ExecutionSuspended>",
        "isolate->resume(installedSuspension->continuation",
        "isolate->cancel(installedCancelPending->continuation)",
        "installedContinuationMetrics->continuation.continuationReleases != 2",
    ):
        require(consumer, token, "installed structured-continuation execution")
    for token in (
        "double completion",
        "cancel/timeout/shutdown races",
        "late reply",
        "module retirement",
        "owner-thread resume",
        "repeated cancellation storms",
    ):
        require(adr, token, "Accepted ADR verification matrix")
    for token in (
        "LUX-605",
        "512",
        "8",
        "64",
        "close-with-pending",
        "late completion",
        "stale generation",
        "owner violation",
        "cancel storm",
        "one terminal winner",
        "one frame release",
        "TSan",
        "M6 exit gate",
        "M10",
    ):
        require(architecture, token, "documented stress boundary")
    require(plan, "`LUX-605`（已完成）", "implementation plan evidence")
    require(plan, "M6 通用异步与结构化 Continuation | 已关闭", "M6 exit status")
    require(plan, "`BIND-401`（已完成）", "completed Bind async return codec")
    require(plan, "`BIND-402`（已完成）", "completed Bind async callable lowering")
    require(plan, "`BIND-403`（已完成）", "completed detached Bind completion boundary")
    require(plan, "`integration: converge generic script runtime port`（LUX-701）", "post-Bind queue")
    for token in (
        "luax_m6_continuation_race_contract",
        "luax_continuation_race_contract",
        "lux-605",
        "race",
        "sanitizer-contract",
        "TIMEOUT 60",
    ):
        require(cmake, token, "registered LUX-605 gates")
    for token in ("sanitizer: [address, undefined, thread]", "TSAN_OPTIONS: halt_on_error=1"):
        require(ci, token, "ASan/UBSan/TSan CI matrix")

    print("LUX-605 continuation stress/race contract passed; M6 exit gate is closed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
