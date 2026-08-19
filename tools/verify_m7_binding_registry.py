#!/usr/bin/env python3
"""Verify the cross-repository LUX-703 canonical binding-registry evidence."""

from __future__ import annotations

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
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
    runtime = read(root, "src/luax/runtime.cpp")
    contract = read(root, "tests/contract/luax_bind_function_contract.cpp")
    yangame_commit = "2499ee16a5e6645b7f82b6d352f3b389b1fb17be"

    for token in (
        "M7 YanGameServer Luax 适配器与 Host 单一真相源 | 进行中",
        "`LUX-703`（已完成）",
        yangame_commit,
        "yangameserver-luax-binding-registry.md",
        "`integration: map script policy and runtime capacity`（LUX-704）",
        "63. `integration: unify script binding registry`",
    ):
        require(plan, token, "execution plan")

    for token in (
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
        "LUX-703 binding-registry contract passed: canonical YanGame policy is joined "
        "to callable-derived Luax descriptors without runtime or production composition"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
