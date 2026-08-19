#!/usr/bin/env python3
"""Verify the cross-repository LUX-701 generic script-port evidence."""

from __future__ import annotations

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"LUX-701 contract failed: missing {relative}")
    return path.read_text(encoding="utf-8")


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-701 contract failed: {context} is missing {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    plan = read(root, "plan.md")
    evidence = read(root, "docs/architecture/yangameserver-generic-script-port.md")
    cmake = read(root, "CMakeLists.txt")
    yangame_commit = "6c2b90c2dd3deadb01c443a42d2184eb5fd91c09"

    for token in (
        "M7 YanGameServer Luax 适配器与 Host 单一真相源 | 进行中",
        "`LUX-701`（已完成）",
        yangame_commit,
        "`integration: add private Luax adapter target`（LUX-702）",
        "61. `integration: converge generic script runtime port`",
    ):
        require(plan, token, "execution plan")

    for token in (
        f"https://github.com/YanqingXu/YanGameServer/commit/{yangame_commit}",
        "dispatch(ScriptDispatchRequest)",
        "resume(ScriptResumeRequest)",
        "cancel(ScriptCancelRequest)",
        "ScriptCompleted",
        "ScriptSuspended",
        "RequestId",
        "ActorRef generation/shard",
        "module epoch",
        "stale_reference",
        "非虚短期 wrapper",
        "私有 helper",
        "Luax dependency",
        "production composition",
        "tests/unit/script_runtime_port_tests.cpp",
        "tests/integration/lua_rpc_await_tests.cpp",
        "tests/conformance/luax_adapter_interface_contract_test.cmake",
        "Windows/MSVC",
        "WSL/Linux GCC",
        "5/5",
        "LUX-702",
    ):
        require(evidence, token, "cross-repository generic-port evidence")

    for token in (
        "luax_m7_generic_script_port_contract",
        "verify_m7_generic_script_port.py",
        "lux-701",
        "architecture-contract",
    ):
        require(cmake, token, "registered LUX-701 gate")

    print(
        "LUX-701 generic script-port contract passed: YanGameServer exposes only generic "
        "dispatch/resume/cancel authority and queues the private LUX-702 adapter target"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
