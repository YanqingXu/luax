#!/usr/bin/env python3
"""验证 LUX-503 确定性编译器及仅依赖 VM 的字节码工具边界。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
from pathlib import Path

from configured_target_graph import read_target_graph
from m5_target_graph import verify_deterministic_tools


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    require(path.is_file(), f"missing LUX-503 evidence: {relative}")
    return path.read_text(encoding="utf-8", errors="replace")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--target-graph", type=Path, required=True,
                        help="CMake-generated luax-facade-targets-<config>.json")
    args = parser.parse_args()
    root = args.root.resolve()

    cmake = read(root, "CMakeLists.txt")
    verify_deterministic_tools(root, read_target_graph(args.target_graph))
    for token in ("luax_deterministic_bytecode_tools_contract", "sanitizer-contract"):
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
    require("| M0–M6 Luax Core | 已验证 |" in plan,
            "plan does not preserve the verified Core milestone")

    print("Luax LUX-503 architecture contract passed: deterministic tools preserve the VM/compiler boundary.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
