#!/usr/bin/env python3
"""Verify the LUX-604 cross-turn continuation budget contract."""

from __future__ import annotations

import argparse
from pathlib import Path


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-604 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"LUX-604 contract failed: {context} contains forbidden {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    policy = (root / "src/runtime/execution_policy.hpp").read_text(encoding="utf-8")
    runtime = (root / "src/luax/runtime.cpp").read_text(encoding="utf-8")
    contract = (root / "tests/contract/luax_continuation_budget_contract.cpp").read_text(encoding="utf-8")
    consumer = (root / "tests/packaging/consumer/luax_main.cpp").read_text(encoding="utf-8")
    architecture = (root / "docs/architecture/continuation-budget-inheritance.md").read_text(encoding="utf-8")
    plan = (root / "plan.md").read_text(encoding="utf-8")
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")

    for token in (
        "struct ExecutionContinuationBudget",
        "initialInstructions",
        "remainingInstructions",
        "consumedInstructions",
        "initialNativeWork",
        "remainingNativeWork",
        "consumedNativeWork",
        "consumedGcWork",
        "reachedSafepoints",
        "nativeWorkSafepoints",
        "gcAssistSafepoints",
        "debugInterruptSafepoints",
        "observerNotifications",
        "finalizerBudgetPerDrain",
        "configureContinuation(const ExecutionContinuationControl& control)",
        "remainingInstructions_ = control.budget.remainingInstructions",
        "remainingNativeWork_ = control.budget.remainingNativeWork",
        "finalizerBudgetPerDrain_ = control.budget.finalizerBudgetPerDrain",
        "ExecutionContinuationBudget{",
    ):
        require(policy, token, "exact execution-budget checkpoint")
    reject(policy, "configureContinuation(const Limits& turnLimits", "turn-local continuation refill API")

    for token in (
        "HostBoundarySnapshot hostBoundary",
        "HostBoundarySnapshot& inheritedBudget",
        "snapshot_(inherited)",
        "HostBoundarySnapshot* liveBudget_",
        "void publishBudget() noexcept",
        "continuation->hostBoundary",
        "continuation->control = policy.continuationControl()",
        "pending->moduleMemory, pending->invocationMemory",
    ):
        require(runtime, token, "single continuation budget owner")
    if runtime.count("continuation->control = policy.continuationControl()") != 1:
        raise SystemExit("LUX-604 contract failed: a re-suspension must publish exactly one execution checkpoint")
    resume_start = runtime.index("Result<ExecutionStep> resumeFunction(")
    resume_end = runtime.index("\n}\n\n} // namespace", resume_start)
    resume = runtime[resume_start:resume_end]
    finish = resume.index("policyScope.finish();", resume.index("resumePCall("))
    checkpoint = resume.index("continuation->control = policy.continuationControl()")
    refresh = resume.index("refreshContinuationTurn(")
    if not (finish < checkpoint < refresh):
        raise SystemExit(
            "LUX-604 contract failed: execution budget checkpoint must follow turn finish and precede re-suspension publication"
        )
    require(resume, "config.hostBoundary, continuation->hostBoundary", "inherited Host budget on resume")

    for token in (
        "resume inherits and exhausts the original instruction limit",
        "instruction snapshot remains cumulative after resume",
        "resume inherits and exhausts original native-work limit",
        "Host ledger is cumulative while current-await retained bytes stay turn-local",
        "Host rejection count also survives resume retries",
        "second await inherits and exhausts cumulative Host retained budget",
        "resume consumes the original invocation heap headroom",
        "hardLimitRejections > 0",
    ):
        require(contract, token, "dynamic cross-turn budget evidence")
    for token in (
        "std::is_trivially_copyable_v<luax::ExecutionSnapshot>",
        "std::is_trivially_copyable_v<luax::HostBoundarySnapshot>",
        "std::is_trivially_copyable_v<luax::MemoryLedgerSnapshot>",
    ):
        require(consumer, token, "installed budget snapshot surface")
    for token in (
        "LUX-604",
        "instruction",
        "native",
        "heap",
        "retained",
        "HostBoundarySnapshot",
        "resume does not refill",
        "current await",
        "cumulative",
        "LUX-605",
    ):
        require(architecture, token, "documented continuation budget semantics")
    require(plan, "`LUX-604`（已完成）", "implementation plan evidence")
    require(plan, "`LUX-605`（已完成）", "completed continuation-race successor")
    require(plan, "`BIND-401`（已完成）", "completed Bind async return codec")
    require(plan, "`BIND-402`（已完成）", "completed Bind async callable lowering")
    require(plan, "`BIND-403`（已完成）", "completed detached Bind completion boundary")
    require(plan, "`integration: converge generic script runtime port`（LUX-701）",
            "queue advancement beyond the Bind workflow")
    for token in (
        "luax_m6_continuation_budget_contract",
        "luax_continuation_budget_contract",
        "lux-604",
        "sanitizer-contract",
    ):
        require(cmake, token, "registered LUX-604 gates")

    print("LUX-604 continuation budget inheritance contract passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
