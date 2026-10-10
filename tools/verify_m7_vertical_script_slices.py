#!/usr/bin/env python3
"""验证不可变的跨仓库 LUX-705 纵向切片证据。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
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
        f"https://github.com/YanqingXu/luax/commit/{luax_commit}",
        f"https://github.com/YanqingXu/YanGameServer/commit/{yangame_commit}",
        "HostNamespace",
        "19 项强 ID registry",
        "0xfedcba9876543210",
        "login/profile/RPC await/level Effect",
        "ModuleBundle/Replay",
        "104/104",
        "100/100",
        "当前 `c58d176` 实现基线已经选择 compiler-free Luax Runtime/Isolate",
        "LUX-707",
        "成功 exact-SHA 制品与治理门禁",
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
        "LUX-705 historical vertical-slice evidence contract passed; current plan keeps "
        "the remote await/Effect/Replay production chain unverified"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
