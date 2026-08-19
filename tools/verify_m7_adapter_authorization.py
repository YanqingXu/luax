#!/usr/bin/env python3
"""Verify the cross-repository LUX-700 adapter authorization evidence."""

from __future__ import annotations

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"LUX-700 contract failed: missing {relative}")
    return path.read_text(encoding="utf-8")


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-700 contract failed: {context} is missing {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    plan = read(root, "plan.md")
    evidence = read(root, "docs/architecture/yangameserver-luax-adapter-authorization.md")
    cmake = read(root, "CMakeLists.txt")

    yangame_commit = "213944d047ef92f93cda287bc2f790330cb08a7f"
    luax_commit = "9f060b244244124a1a2a477cb4bf8b61eeac1c85"

    for token in (
        "M7 YanGameServer Luax 适配器与 Host 单一真相源 | 进行中",
        "`LUX-700`（已完成）",
        yangame_commit,
        "`LUX-701`（已完成）",
        "`integration: unify script binding registry`（LUX-703）",
        "60. `integration: authorize YanGameServer Luax adapter`",
    ):
        require(plan, token, "execution plan")

    for token in (
        f"https://github.com/YanqingXu/YanGameServer/commit/{yangame_commit}",
        luax_commit,
        "明确不是 release tag",
        "现有 `IScriptRuntime`",
        "production CMake",
        "milestone_luax_runtime_integration.intent.md",
        "0027-luax-runtime-adapter-migration.md",
        "luax_runtime_adapter_rules.md",
        "luax_integration_governance_test.cmake",
        "luax_adapter_interface_contract_test.cmake",
        "ScriptDispatchRequest",
        "ScriptResumeRequest",
        "ScriptCancelRequest",
        "ScriptExecutionStep",
        "ExecutionCell",
        "bounded、owned、",
        "pointer-free packet",
        "Luax 不依赖 YanGameServer 或 game-net-core",
        "Luax 不拥有 application queue",
        "Windows/MSVC",
        "WSL/Linux",
        "LUX-701 已按授权修改 `IScriptRuntime`",
    ):
        require(evidence, token, "cross-repository authorization evidence")

    for token in (
        "luax_m7_adapter_authorization_contract",
        "verify_m7_adapter_authorization.py",
        "lux-700",
        "architecture-contract",
    ):
        require(cmake, token, "registered LUX-700 gate")

    print(
        "LUX-700 adapter authorization contract passed: YanGameServer accepted the exact-SHA "
        "generic owner boundary before any script-port or production dependency change"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
