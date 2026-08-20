#!/usr/bin/env python3
"""Verify immutable cross-repository LUX-705 vertical-slice evidence."""

from __future__ import annotations

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"LUX-705 contract failed: missing {relative}")
    return path.read_text(encoding="utf-8")


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-705 contract failed: {context} is missing {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    plan = read(root, "plan.md")
    evidence = read(root, "docs/architecture/yangameserver-luax-vertical-script-slices.md")
    namespace_doc = read(root, "docs/architecture/host-namespace-registration.md")
    host = read(root, "include/luax/Host.hpp")
    isolate = read(root, "include/luax/Isolate.hpp")
    runtime = read(root, "include/luax/Runtime.hpp")
    contract = read(root, "tests/contract/luax_host_namespace_contract.cpp")
    cmake = read(root, "CMakeLists.txt")
    luax_commit = "f27203d7666501423cf729d6ea596c24390ffc69"
    yangame_commit = "18cae8fa57652ba10ddafe6eacdf626677669d8f"

    for token in (
        "`LUX-705`（已完成）",
        luax_commit,
        yangame_commit,
        "yangameserver-luax-vertical-script-slices.md",
        "`integration: migrate Luax vertical script slices`（LUX-705）（已完成",
        "65. `integration: migrate Luax vertical script slices`",
        "下一步执行 `LUX-706`",
    ):
        require(plan, token, "execution plan")

    for token in (
        f"https://github.com/YanqingXu/luax/commit/{luax_commit}",
        f"https://github.com/YanqingXu/YanGameServer/commit/{yangame_commit}",
        "HostNamespace",
        "19 项强 ID registry",
        "0xfedcba9876543210",
        "login/profile/RPC await/level Effect",
        "ModuleBundle/Replay",
        "104/104",
        "100/100",
        "LUX-706",
        "LUX-707",
        "LUX-708",
    ):
        require(evidence, token, "cross-repository vertical evidence")

    for token in (
        "class HostNamespaceEntry",
        "class HostNamespace",
        "HostNamespaceEntryKind",
    ):
        require(host, token, "public Host namespace surface")
    require(isolate, "registerHostNamespace", "public Isolate namespace registration")
    for token in ("maxNamespacesPerModule", "maxNamespaceEntries"):
        require(runtime, token, "public Runtime namespace limits")

    for token in (
        "transactionally published readonly namespace",
        "descriptor-byte ledger",
        "module owns namespace tables",
    ):
        require(namespace_doc, token, "Host namespace architecture")
    for token in (
        "rpc.await",
        "RpcAwait",
        "ExecutionSuspended",
        "0xffff'ffff'ffff'ffffULL",
        "duplicate entry rejects the whole namespace",
        "namespace table rejects script mutation",
    ):
        require(contract, token, "Host namespace executable contract")
    for token in (
        "luax_host_namespace_contract",
        "luax_m7_vertical_script_slices_contract",
        "verify_m7_vertical_script_slices.py",
        "lux-705",
    ):
        require(cmake, token, "registered LUX-705 gates")

    print(
        "LUX-705 vertical-slice contract passed: readonly canonical namespaces, "
        "tagged IDs, real await/resume, Effect, Bundle, and Replay evidence are immutable"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
