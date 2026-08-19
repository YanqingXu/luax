#!/usr/bin/env python3
"""Verify the LUX-501 one-way Bytecode -> VM and Compiler -> VM dependency boundary."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(path: Path, label: str) -> str:
    require(path.is_file(), f"missing LUX-501 {label}: {path}")
    return path.read_text(encoding="utf-8", errors="replace")


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def cmake_set(cmake: str, name: str) -> str:
    match = re.search(rf"set\(\s*{re.escape(name)}\s+(.*?)\n\)", cmake, re.DOTALL)
    require(match is not None, f"CMake source set is missing: {name}")
    return match.group(1)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--link-map", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    cmake = read(root / "CMakeLists.txt", "CMake graph")
    bytecode_sources = cmake_set(cmake, "LUAX_BYTECODE_SOURCES")
    vm_sources = cmake_set(cmake, "LUAX_VM_SOURCES")
    require("src/bytecode/opcode.cpp" in bytecode_sources and "src/compiler/" not in bytecode_sources,
            "Luax::Bytecode does not physically own the opcode implementation")
    for forbidden in ("src/compiler/", "src/ast/", "lexer", "parser", "codegen"):
        require(forbidden not in vm_sources.lower(), f"Luax::VM source set includes forbidden owner: {forbidden}")

    vm_links = "\n".join(re.findall(r"target_link_libraries\(\s*luax_vm\s+(.*?)\)", cmake, re.DOTALL))
    require_tokens(vm_links, ("luax_common", "luax_bytecode", "luax_host"), "Luax::VM direct link closure")
    for forbidden in ("luax_compiler", "luax_ast", "luax_runtime"):
        require(forbidden not in vm_links, f"Luax::VM links backward to {forbidden}")
    require("target_link_libraries(luax_compiler PRIVATE luax_common luax_ast luax_bytecode luax_vm)" in cmake,
            "Compiler no longer consumes Bytecode/VM in the intended one-way direction")

    old_header = root / "src/compiler/opcode.hpp"
    old_source = root / "src/compiler/opcode.cpp"
    require(not old_header.exists() and not old_source.exists(), "compiler still physically owns an opcode file")
    opcode = read(root / "src/bytecode/opcode.hpp", "bytecode opcode header")
    require_tokens(opcode, ("enum class OpCode", "CREATE_ABC", "opcodeMetadata", "isValidOpcode"),
                   "bytecode-owned opcode ABI")

    forbidden_include = re.compile(
        r'^\s*#\s*include\s*[<"](?:\.\./)*(?:compiler|lexer|parser|ast)/', re.MULTILINE)
    production_roots = ("bytecode", "core", "gc", "vm", "debug", "runtime", "stdlib")
    for directory in production_roots:
        for path in (root / "src" / directory).rglob("*"):
            if path.suffix not in {".cpp", ".hpp"}:
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            require(forbidden_include.search(text) is None,
                    f"VM-owned production closure includes a compiler-owned header: {path.relative_to(root)}")

    dynamic_contract = read(root / "tests/internal/luax_vm_compiler_separation_contract.cpp", "dynamic contract")
    require_tokens(dynamic_contract, (
        '#include "bytecode/opcode.hpp"', "BytecodeVerifier::verify", "VM::execute",
        "exact result without lexer/parser/AST/compiler",
    ), "VM-only execution evidence")
    contract_links = re.findall(
        r"target_link_libraries\(\s*luax_vm_compiler_separation_contract\s+(.*?)\)", cmake, re.DOTALL)
    require(len(contract_links) == 1 and "PRIVATE Luax::VM" in contract_links[0],
            "dynamic separation contract does not link exclusively through Luax::VM")
    for forbidden in ("Compiler", "Ast", "Runtime"):
        require(f"Luax::{forbidden}" not in contract_links[0],
                f"dynamic separation contract links forbidden Luax::{forbidden}")

    link_map = read(args.link_map.resolve(), "VM-only linker map").lower()
    require_tokens(link_map, ("luax_vm", "luax_bytecode"), "VM-only linker map")
    for forbidden in ("luax_compiler", "luax_ast", "luax_runtime"):
        require(forbidden not in link_map, f"VM-only executable pulled forbidden archive: {forbidden}")

    architecture = read(root / "docs/architecture/vm-compiler-separation.md", "architecture record")
    require_tokens(architecture, (
        "LUX-501", "src/bytecode/opcode.hpp", "Luax::VM", "Luax::Compiler", "lexer/parser/AST/codegen",
        "linker map", "不是生产 Runtime 去编译器声明", "LUX-506",
    ), "LUX-501 architecture")
    ledger = read(root / "upstream/porting-ledger.md", "provenance ledger")
    require_tokens(ledger, ("`src/bytecode/opcode.hpp`, `src/bytecode/opcode.cpp`", "LUX-501"),
                   "opcode provenance")
    plan = read(root / "plan.md", "execution plan")
    require("`LUX-501`（已完成）" in plan and "`LUX-502`（已完成）" in plan,
            "plan no longer preserves the completed LUX-501/LUX-502 sequence")
    require_tokens(cmake, (
        "luax_vm_compiler_separation_contract", "luax_m5_vm_compiler_separation_architecture_contract",
        "verify_m5_vm_compiler_separation.py", "lux-501", "compiler-separation",
    ), "CTest LUX-501 registration")

    print("Luax LUX-501 contract passed: VM executes through Luax::VM without Compiler, AST, or Runtime archives.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
