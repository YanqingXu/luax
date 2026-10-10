#!/usr/bin/env python3
"""验证 LUX-502 有界字节码验证器架构及证据。"""

from __future__ import annotations

import argparse
from pathlib import Path

from runtime_facade_sources import read_runtime_facade
from configured_contracts import ConfiguredContracts, add_configuration_arguments


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(path: Path, label: str) -> str:
    require(path.is_file(), f"missing LUX-502 {label}: {path}")
    return path.read_text(encoding="utf-8", errors="replace")


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def verify_configured_contracts(contracts: ConfiguredContracts) -> None:
    require((contracts.root / "src/runtime/bytecode_verifier.cpp").resolve() in contracts.graph.sources("Luax::VM"),
            "Luax::VM does not compile its bounded bytecode verifier")
    contracts.native("luax_bounded_bytecode_verifier_contract",
                     "tests/internal/luax_bounded_bytecode_verifier_contract.cpp", ("Luax::VM",),
                     ("lux-502", "sanitizer-contract"))
    contracts.python("luax_m5_bounded_bytecode_verifier_architecture_contract",
                     "tools/verify_m5_bounded_bytecode_verifier.py", ("lux-502",))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    add_configuration_arguments(parser)
    args = parser.parse_args()
    root = args.root.resolve()

    header = read(root / "src/runtime/bytecode_verifier.hpp", "limit declaration")
    require_tokens(header, (
        "maxProtoDepth", "maxProtoCount", "maxInstructionCount", "maxConstantCount",
        "maxDebugEntries", "maxStackSlots", "maxVerificationWork",
    ), "verifier limits")

    verifier = read(root / "src/runtime/bytecode_verifier.cpp", "implementation")
    require_tokens(verifier, (
        "consumeWork", "verification work limit exceeded", "unknown opcode", "register out of range",
        "constant index out of range", "global name constant is not a string", "upvalue index out of range",
        "control-flow target enters pseudo data", "Proto nesting limit exceeded", "function stack slot limit exceeded",
        "open result consumer has no adjacent producer", "invalid local-variable metadata",
        "invalid upvalue-name metadata", "switch (opcode)", "dataWords", "addWithin",
    ), "bounded verifier implementation")
    require(verifier.count("consumeWork()") >= 8,
            "verifier work accounting does not cover all structural passes")

    reader = read(root / "src/runtime/chunk_reader_limits.hpp", "reader limits")
    require_tokens(reader, ("maxStackSlots", "maxVerificationWork"), "reader/verifier shared limits")
    runtime = read_runtime_facade(root)
    require_tokens(runtime, (
        "verifierLimits.maxStackSlots = readerLimits.maxStackSlots",
        "verifierLimits.maxVerificationWork = readerLimits.maxVerificationWork",
        "BytecodeVerifier::verify",
    ), "Runtime verifier limit propagation")

    dynamic = read(root / "tests/internal/luax_bounded_bytecode_verifier_contract.cpp", "dynamic contract")
    require_tokens(dynamic, (
        "verifyEveryOpcode", "verifyOpcodeRegistersAndConstants", "verifyUpvaluesAndControlFlow",
        "verifyProtoAndStackBounds", "verifyReturnsAndOpenResults", "verifyDebugSections",
        "verifyAggregateAndWorkBounds", "maxVerificationWork = 3", "maxVerificationWork = 2",
        "open result consumer has no adjacent producer", "NUM_OPCODES",
    ), "ten-category executable evidence")

    fuzz = read(root / "tests/fuzz/fuzz_bytecode_verifier.cpp", "fuzzer")
    require_tokens(fuzz, ("maxStackSlots", "maxVerificationWork = 64 * 1024"), "bounded verifier fuzzer")

    verify_configured_contracts(ConfiguredContracts.from_arguments(root, args))

    architecture = read(root / "docs/architecture/bounded-bytecode-verifier.md", "architecture record")
    require_tokens(architecture, (
        "LUX-502", "十类执行前不变量", "4,100,000", "overflow-safe", "LUX-507",
        "不是签名 Bundle", "只链接 `Luax::VM`",
    ), "LUX-502 architecture")
    ledger = read(root / "upstream/porting-ledger.md", "provenance ledger")
    require_tokens(ledger, ("`src/runtime/bytecode_verifier.hpp`, `src/runtime/bytecode_verifier.cpp`", "LUX-502"),
                   "verifier provenance")
    plan = read(root / "plan.md", "execution plan")
    require("| M0–M6 Luax Core | 已验证 |" in plan,
            "plan does not preserve the verified Core milestone")

    print("Luax LUX-502 contract passed: bytecode structure and total verification work are bounded.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
