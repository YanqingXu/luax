#!/usr/bin/env python3
"""验证 LUX-501 Bytecode -> VM 与 Compiler -> VM 的单向依赖边界。"""

from __future__ import annotations

import argparse
import re
from pathlib import Path

from configured_contracts import ConfiguredContracts, add_configuration_arguments


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(path: Path, label: str) -> str:
    require(path.is_file(), f"missing LUX-501 {label}: {path}")
    return path.read_text(encoding="utf-8", errors="replace")


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def verify_target_graph(contracts: ConfiguredContracts) -> None:
    graph, root = contracts.graph, contracts.root
    vm = graph.resolve("Luax::VM")
    bytecode = graph.resolve("Luax::Bytecode")
    compiler = graph.resolve("Luax::Compiler")
    require((root / "src/bytecode/opcode.cpp").resolve() in graph.sources(bytecode),
            "Luax::Bytecode does not physically own the opcode implementation")
    for source in graph.sources(bytecode):
        require(not source.is_relative_to(root / "src/compiler"),
                "Luax::Bytecode compiles compiler-owned sources")
    require({graph.resolve(role) for role in ("Luax::Common", "Luax::Bytecode", "Luax::Host")} <= graph.links(vm),
            "Luax::VM direct link closure must retain Common, Bytecode, and Host")
    require({graph.resolve(role) for role in ("Luax::Common", "Luax::Ast", "Luax::Bytecode", "Luax::VM")} <=
            graph.links(compiler), "Compiler no longer consumes Bytecode/VM in the intended one-way direction")
    forbidden = {graph.resolve(role) for role in
                 ("Luax::Compiler", "Luax::Ast", "Luax::Runtime", "Luax::DevelopmentRuntime")}
    closure = graph.dependencies(vm)
    require(not closure & forbidden, "Luax::VM links backward into Compiler, Ast, or Runtime")
    for source in graph.sources(vm):
        require(not any(token in source.as_posix().lower() for token in ("lexer", "parser", "codegen")),
                f"Luax::VM source set includes a forbidden compiler implementation: {source}")
    for target in closure & graph.targets.keys():
        for source in graph.sources(target):
            require(not any(source.is_relative_to(root / directory) for directory in ("src/compiler", "src/ast")),
                    f"Luax::VM production closure compiles a forbidden source: {source}")
    contracts.native("luax_vm_compiler_separation_contract",
                     "tests/internal/luax_vm_compiler_separation_contract.cpp", ("Luax::VM",),
                     ("lux-501", "compiler-separation"))
    require(not graph.dependencies("luax_vm_compiler_separation_contract") & forbidden,
            "dynamic separation contract has a forbidden transitive dependency")
    contracts.python("luax_m5_vm_compiler_separation_architecture_contract",
                     "tools/verify_m5_vm_compiler_separation.py", ("lux-501", "compiler-separation"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--link-map", type=Path, required=True)
    add_configuration_arguments(parser)
    args = parser.parse_args()
    root = args.root.resolve()

    contracts = ConfiguredContracts.from_arguments(root, args)
    verify_target_graph(contracts)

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
    link_map = read(args.link_map.resolve(), "VM-only linker map").lower()
    for role in ("VM", "Bytecode"):
        archive = contracts.target_file(f"Luax::{role}").stem.lower()
        require(archive in link_map, f"VM-only linker map omits configured {role} archive: {archive}")
    for role in ("Compiler", "Ast", "Runtime", "DevelopmentRuntime"):
        archive = contracts.target_file(f"Luax::{role}").stem.lower()
        require(archive not in link_map, f"VM-only executable pulled forbidden archive: {archive}")

    architecture = read(root / "docs/architecture/vm-compiler-separation.md", "architecture record")
    require_tokens(architecture, (
        "LUX-501", "src/bytecode/opcode.hpp", "Luax::VM", "Luax::Compiler", "lexer/parser/AST/codegen",
        "linker map", "后续形成的生产边界", "LUX-506",
    ), "LUX-501 architecture")
    ledger = read(root / "upstream/porting-ledger.md", "provenance ledger")
    require_tokens(ledger, ("`src/bytecode/opcode.hpp`, `src/bytecode/opcode.cpp`", "LUX-501"),
                   "opcode provenance")
    plan = read(root / "plan.md", "execution plan")
    require("| M0–M6 Luax Core | 已验证 |" in plan,
            "plan does not preserve the verified Core milestone")

    print("Luax LUX-501 contract passed: VM executes through Luax::VM without Compiler, AST, or Runtime archives.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
