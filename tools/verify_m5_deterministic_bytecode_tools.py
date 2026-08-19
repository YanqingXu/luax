#!/usr/bin/env python3
"""Verify the LUX-503 deterministic compiler and VM-only bytecode tool boundary."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-503 evidence: {relative}")
    return path.read_text(encoding="utf-8", errors="replace")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    cmake = read(root, "CMakeLists.txt")
    require("add_executable(luax_compiler_tool src/tools/luaxc_main.cpp)" in cmake,
            "luaxc target is missing")
    require("target_link_libraries(luax_compiler_tool PRIVATE luax_tool_support Luax::DevelopmentRuntime)" in cmake,
            "luaxc does not use the explicit development Runtime compilation path")
    bytecode_link = re.search(r"target_link_libraries\(luax_bytecode_tool ([^)]+)\)", cmake)
    require(bytecode_link is not None and "Luax::VM" in bytecode_link.group(1),
            "luax-bytecode is not a VM consumer")
    require(all(forbidden not in bytecode_link.group(1) for forbidden in ("Compiler", "Runtime", "Ast")),
            "luax-bytecode pulls source compilation into its declared link boundary")
    for token in ("luax_deterministic_bytecode_tools_contract", "sanitizer-contract",
                  "luax_compiler_tool luax_bytecode_tool"):
        require(token in cmake, f"CMake evidence is missing: {token}")

    compiler = read(root, "src/tools/luaxc_main.cpp")
    for token in ('defaultChunkName = "=(luaxc)"', "--profile", "--chunk-name", "writeNewFile",
                  "sha256Hex", "writeBytecode"):
        require(token in compiler, f"luaxc deterministic contract is missing: {token}")
    bytecode = read(root, "src/tools/luax_bytecode_main.cpp")
    for token in ("inspectBinaryChunkLanguageProfile", "readBinaryChunk", "BytecodeVerifier::verify",
                  "--digest-only", "--verify-only", "--disassemble", "pseudo_words"):
        require(token in bytecode, f"luax-bytecode contract is missing: {token}")
    sha = read(root, "src/common/sha256.cpp")
    support = read(root, "src/tools/tool_support.cpp")
    require("roundConstants" in sha and "std::rotr" in sha and "sha256Hex" in support,
            "shared SHA-256 implementation is incomplete")

    dynamic = read(root, "tests/contract/verify_luax_bytecode_tools.py")
    for token in ("hashlib.sha256", "working directory", "existing output file", "abc test vector",
                  "disassembly changed", "expected=65", "expected=73"):
        require(token in dynamic, f"dynamic deterministic evidence is missing: {token}")

    architecture = read(root, "docs/architecture/deterministic-bytecode-tools.md")
    for token in ("LUX-503", "`=(luaxc)`", "SHA-256", "VM-only", "LUX-504", "不是已签名 Bundle"):
        require(token in architecture, f"architecture record is missing: {token}")
    plan = read(root, "plan.md")
    require("`LUX-503`（已完成）" in plan and "`LUX-504`（已完成）" in plan,
            "plan no longer preserves the completed LUX-503/LUX-504 sequence")

    print("Luax LUX-503 architecture contract passed: deterministic tools preserve the VM/compiler boundary.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
