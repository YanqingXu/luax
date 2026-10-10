#!/usr/bin/env python3
"""验证跨仓库 LUX-703 规范绑定注册表证据。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"LUX-703 contract failed: missing {relative}")
    return path.read_text(encoding="utf-8")


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-703 contract failed: {context} is missing {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    plan = read(root, "plan.md")
    evidence = read(root, "docs/architecture/yangameserver-luax-binding-registry.md")
    cmake = read(root, "CMakeLists.txt")
    function_header = read(root, "include/luax/bind/Function.hpp")
    runtime = read_runtime_facade(root, read)
    contract = read(root, "tests/contract/luax_bind_function_contract.cpp")
    yangame_commit = "2499ee16a5e6645b7f82b6d352f3b389b1fb17be"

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
        "ScriptHostBindingOperation",
        "ScriptHostApiDescriptor",
        "LuaxBindingRegistry",
        "luax::bind::function(FunctionOptions, callable)",
        "7 个 function",
        "4 个 constant",
        "11 个 nominal mock case",
        "30 个 maximum/oversized fuzz case",
        "capability lookup",
        "compatibility hash",
        "structured_async",
        "registerHostFunction",
        "100/100",
        "98/98",
        "101/101",
        "LUX-704",
    ):
        require(evidence, token, "cross-repository binding-registry evidence")

    for token in (
        "struct FunctionOptions",
        "std::string name",
        "std::uint64_t capability = 0",
        "std::uint64_t baseNativeWork = 1",
        "FunctionOptions options",
    ):
        require(function_header, token, "public typed Bind descriptor options")

    for token in (
        "!descriptor.name.empty() && descriptor.name != name",
        "descriptor.baseNativeWork == 0",
        "Host descriptor name or base native work is invalid",
    ):
        require(runtime, token, "pre-publication Host registration guard")

    for token in (
        "verifyCanonicalDescriptorOptions",
        "canonical descriptor name mismatch is rejected before publication",
        "zero base native work is rejected before publication",
    ):
        require(contract, token, "typed Bind executable contract")

    for token in (
        "luax_m7_binding_registry_contract",
        "verify_m7_binding_registry.py",
        "lux-703",
        "architecture-contract",
    ):
        require(cmake, token, "registered LUX-703 gate")

    print(
        "LUX-703 historical binding-registry evidence contract passed; current plan keeps "
        "production composition unverified"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
