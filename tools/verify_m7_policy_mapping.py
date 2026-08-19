#!/usr/bin/env python3
"""Verify the immutable cross-repository LUX-704 policy-mapping evidence."""

from __future__ import annotations

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"LUX-704 contract failed: missing {relative}")
    return path.read_text(encoding="utf-8")


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-704 contract failed: {context} is missing {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    plan = read(root, "plan.md")
    evidence = read(root, "docs/architecture/yangameserver-luax-policy-mapping.md")
    cmake = read(root, "CMakeLists.txt")
    runtime = read(root, "include/luax/Runtime.hpp")
    execution = read(root, "include/luax/Execution.hpp")
    metrics = read(root, "include/luax/Metrics.hpp")
    yangame_commit = "661f671ee652f428cb9b2ba3d61f963cb5cd5ea8"

    for token in (
        "M7 YanGameServer Luax 适配器与 Host 单一真相源 | 进行中",
        "`LUX-704`（已完成）",
        yangame_commit,
        "yangameserver-luax-policy-mapping.md",
        "`integration: map script policy and runtime capacity`（LUX-704）",
        "64. `integration: map script policy and runtime capacity`",
        "下一步执行 `LUX-705`",
    ):
        require(plan, token, "execution plan")

    for token in (
        f"https://github.com/YanqingXu/YanGameServer/commit/{yangame_commit}",
        "ScriptStatePolicy",
        "ScriptBridgeBudget",
        "LuaxPolicyMapping",
        "RuntimeConfig.maxIsolates",
        "1 steady / 2 reload-burst",
        "32 MiB",
        "16 MiB",
        "8 MiB",
        "4 MiB",
        "ExecutionOptions",
        "IsolateMetricsSnapshot",
        "queue_full",
        "resource_limit",
        "bundlePolicy",
        "tests/unit/luax_policy_mapping_tests.cpp",
        "tests/conformance/luax_policy_mapping_contract_test.cmake",
        "102/102",
        "99/99",
        "LUX-705",
    ):
        require(evidence, token, "cross-repository policy-mapping evidence")

    for token in (
        "struct RuntimeConfig",
        "std::optional<ProductionBundlePolicy> bundlePolicy",
        "std::size_t maxIsolates = 64",
        "HostBoundaryLimits hostBoundary",
        "AwaitRequestLimits awaitRequests",
        "MemoryLimits memory",
    ):
        require(runtime, token, "public Runtime configuration surface")

    for token in (
        "struct ExecutionLimits",
        "instructionBudget",
        "nativeWorkBudget",
        "finalizerBudgetPerDrain",
        "steady_clock::time_point deadline",
        "struct ExecutionOptions",
    ):
        require(execution, token, "public per-turn execution surface")

    for token in (
        "struct IsolateMetricsSnapshot",
        "MemorySnapshot memory",
        "GcWorkSnapshot gc",
        "HostBoundaryMetricsSnapshot host",
        "ContinuationMetricsSnapshot continuation",
    ):
        require(metrics, token, "allocation-free public metrics surface")

    for token in (
        "luax_m7_policy_mapping_contract",
        "verify_m7_policy_mapping.py",
        "lux-704",
        "architecture-contract",
    ):
        require(cmake, token, "registered LUX-704 gate")

    print(
        "LUX-704 policy-mapping contract passed: immutable YanGame evidence maps "
        "finite State/bridge budgets, capacity, and metrics without production composition"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
