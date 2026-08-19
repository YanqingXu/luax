#!/usr/bin/env python3
"""Verify the LUX-603 owner-turn continuation terminal arbitration contract."""

from __future__ import annotations

import argparse
from pathlib import Path


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-603 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"LUX-603 contract failed: {context} contains forbidden {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    errors = (root / "include/luax/Error.hpp").read_text(encoding="utf-8")
    isolate = (root / "include/luax/Isolate.hpp").read_text(encoding="utf-8")
    metrics = (root / "include/luax/Metrics.hpp").read_text(encoding="utf-8")
    runtime = (root / "src/luax/runtime.cpp").read_text(encoding="utf-8")
    contract = (root / "tests/contract/luax_continuation_terminal_contract.cpp").read_text(encoding="utf-8")
    consumer = (root / "tests/packaging/consumer/luax_main.cpp").read_text(encoding="utf-8")
    architecture = (root / "docs/architecture/continuation-terminal-arbitration.md").read_text(encoding="utf-8")
    plan = (root / "plan.md").read_text(encoding="utf-8")
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")

    for token in ("StopReason::shutdown", "StopReason::generation_retired"):
        require(runtime, token, "stable terminal reason mapping")
    for token in ("shutdown", "generation_retired"):
        require(errors, token, "public stop reasons")
    require(isolate, "cancel(ContinuationHandle continuation, Error terminal)",
            "explicit terminal cancellation API")
    for token in (
        "enum class ContinuationTerminalKind", "completed", "cancelled", "timed_out", "shutdown",
        "generation_retired", "failed", "struct ContinuationMetricsSnapshot", "terminalWins",
        "terminalLosses", "continuationReleases", "lastWinner", "ContinuationMetricsSnapshot continuation",
    ):
        require(metrics, token, "allocation-free public continuation metrics")

    for token in (
        "class ContinuationTerminalState", "tryWin(ContinuationTerminalKind kind)", "beginNextTurn(",
        "claimContinuation(", "refreshContinuationTurn(", "recordTerminalLossIfMatches(",
        "releaseContinuation(ContinuationTerminalKind::shutdown)",
        "releaseContinuation(ContinuationTerminalKind::generation_retired)",
        "continuationTerminalKind(const Error& terminal)",
    ):
        require(runtime, token, "single owner-turn terminal state machine")
    reject(runtime, "discardContinuation", "parallel continuation cleanup path")
    if runtime.count("continuation.reset()") != 1:
        raise SystemExit("LUX-603 contract failed: continuation frame must have exactly one reset publication point")

    resume_start = runtime.index("Result<ExecutionStep> resumeFunction(")
    resume_end = runtime.index("\n}\n\n} // namespace", resume_start)
    resume = runtime[resume_start:resume_end]
    polls = []
    offset = 0
    while True:
        found = resume.find("policy.pollStop()", offset)
        if found < 0:
            break
        polls.append(found)
        offset = found + 1
    if len(polls) != 2:
        raise SystemExit("LUX-603 contract failed: owner resume must sample terminal signals exactly twice")
    validation = resume.index("validateTransferValues(values")
    materialization = resume.index("pushTransferValue(isolate, value)")
    claim = resume.index("claimContinuation(ContinuationTerminalKind::completed)")
    if not (polls[0] < validation < materialization < polls[1] < claim):
        raise SystemExit(
            "LUX-603 contract failed: signal sampling must bracket completion validation/materialization before claim"
        )

    for token in (
        "pending continuation metrics", "validation failure is not a terminal candidate",
        "duplicate completion loses", "losers cannot release the frame twice",
        "old-generation completion loses", "generation retirement wins",
        "late reply after generation retirement loses", "foreign cancellation beats completion materialization",
        "owner cancellation winner metrics", "timeout winner metrics", "shutdown releases the continuation frame",
    ):
        require(contract, token, "dynamic terminal-race evidence")
    for token in ("InstalledTerminalCancel", "initialMetrics->continuation.activeContinuations",
                  "ContinuationTerminalKind::none"):
        require(consumer, token, "installed public continuation surface")
    for token in (
        "owner-thread", "one terminal winner", "one frame release", "generation_retired", "tombstone",
        "exactly-once", "LUX-604", "LUX-605",
    ):
        require(architecture, token, "documented arbitration boundary")
    require(plan, "`LUX-603`（已完成）", "implementation plan evidence")
    require(plan, "`LUX-604`（已完成）", "completed continuation-budget successor")
    require(plan, "`LUX-605`（已完成）", "completed continuation-race successor")
    require(plan, "`BIND-401`（已完成）", "completed Bind async return codec")
    require(plan, "`BIND-402`（已完成）", "completed Bind async callable lowering")
    require(plan, "`BIND-403`（已完成）", "completed detached Bind completion boundary")
    require(plan, "`integration: authorize YanGameServer Luax adapter`（LUX-700）",
            "queue advancement beyond the Bind workflow")
    for token in ("luax_m6_continuation_terminal_contract", "luax_continuation_terminal_contract",
                  "lux-603", "sanitizer-contract"):
        require(cmake, token, "registered LUX-603 gates")

    print("LUX-603 continuation terminal arbitration contract passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
