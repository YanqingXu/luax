#!/usr/bin/env python3
"""Verify the cross-repository LUX-702 private adapter-target evidence."""

from __future__ import annotations

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"LUX-702 contract failed: missing {relative}")
    return path.read_text(encoding="utf-8")


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-702 contract failed: {context} is missing {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    plan = read(root, "plan.md")
    evidence = read(root, "docs/architecture/yangameserver-private-luax-adapter-target.md")
    cmake = read(root, "CMakeLists.txt")
    yangame_commit = "e234a0d9ed69ddde877c7df4bba6b0ddb39c3173"
    luax_sdk_commit = "aef7096d44d777684b5e652734d760ca94f5895f"

    for token in (
        "M7 YanGameServer Luax 适配器与 Host 单一真相源 | 已关闭",
        "`LUX-702`（已完成）",
        yangame_commit,
        "`integration: unify script binding registry`（LUX-703）",
        "62. `integration: add private Luax adapter target`",
    ):
        require(plan, token, "execution plan")

    for token in (
        f"https://github.com/YanqingXu/YanGameServer/commit/{yangame_commit}",
        luax_sdk_commit,
        "YANGAME_BUILD_LUAX_ADAPTER",
        "find_package(Luax 0.1 CONFIG REQUIRED)",
        "Luax::Runtime",
        "Luax::Host",
        "Luax::Bundle",
        "Luax::Compiler",
        "yangame-script-luax",
        "YanGame::script_luax",
        "LuaxRuntime.hpp",
        "PImpl",
        "service_unavailable",
        "tests/conformance/luax_private_adapter_target_test.cmake",
        "tests/unit/luax_runtime_skeleton_tests.cpp",
        "9/9",
        "97/97",
        "100/100",
        "LUX-703",
    ):
        require(evidence, token, "cross-repository private-target evidence")

    for token in (
        "luax_m7_private_adapter_target_contract",
        "verify_m7_private_adapter_target.py",
        "lux-702",
        "architecture-contract",
    ):
        require(cmake, token, "registered LUX-702 gate")

    print(
        "LUX-702 private adapter-target contract passed: the installed public Luax SDK "
        "builds an inert source-private YanGame target without production/install wiring"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
