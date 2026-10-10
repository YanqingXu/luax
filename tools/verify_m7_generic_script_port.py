#!/usr/bin/env python3
"""验证跨仓库 LUX-701 通用脚本端口证据。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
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
        "| M7 YanGameServer adapter | 部分验证 |",
        "e2066a3901cc49cc4e3af44a871f8e067a2ac7f2",
        "`LUX-706`",
        "历史声明",
    ):
        require(plan, token, "execution plan")

    for token in (
        "阶段提交",
        "c58d17657ecddf36e70cea1eced5af30dd1266bd",
        "e2066a3901cc49cc4e3af44a871f8e067a2ac7f2",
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
        "当前 `c58d176` 实现基线已选择 Luax-only production composition",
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
        "LUX-701 historical generic-port evidence contract passed; current plan keeps the "
        "remote production adapter open"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
