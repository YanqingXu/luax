#!/usr/bin/env python3
"""Verify PR-12 no-C-ABI evidence remains complete and explicitly owned."""

from __future__ import annotations

import argparse
import json
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    targets = {
        "common": "luax_common",
        "ast": "luax_ast",
        "bytecode": "luax_bytecode",
        "vm": "luax_vm",
        "compiler": "luax_compiler",
        "host": "luax_host",
        "runtime": "luax_runtime",
        "cli": "luax_cli",
        "embedding": "luax_cpp_embedding_example",
    }
    for artifact, target in targets.items():
        require(f"--artifact {artifact}=$<TARGET_FILE:{target}>" in cmake,
                f"build-tree product symbol scan omits {artifact!r}")
    require("--debt-manifest ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/luax_product_symbol_debt.json" in cmake,
            "build-tree product symbol scan has no exact debt manifest")
    for package_argument in (
        "-DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}",
        "-DLUAX_SYMBOL_TOOL=${_luax_symbol_tool}",
        "-DLUAX_SYMBOL_FORMAT=${_luax_symbol_format}",
        "-DLUAX_SYMBOL_DEBT_MANIFEST=",
    ):
        require(package_argument in cmake,
                f"installed SDK test omits symbol contract input {package_argument!r}")

    package_test = (root / "tests" / "packaging" / "verify_package.cmake").read_text(encoding="utf-8")
    require("verify_luax_installed_sdk.py" in package_test,
            "package test does not rescan the installed Luax SDK")
    installed_verifier = (root / "tools" / "verify_luax_installed_sdk.py").read_text(encoding="utf-8")
    for component in ("common", "ast", "bytecode", "vm", "compiler", "host", "runtime"):
        require(f'"{component}"' in installed_verifier,
                f"installed SDK verifier omits component {component!r}")
    for boundary in ("EXPECTED_HEADERS", "LuaxTargets.cmake", "LuaCpp::", "Artifact(\"cli\""):
        require(boundary in installed_verifier,
                f"installed SDK verifier omits boundary {boundary!r}")

    debt_path = root / "tests" / "contract" / "luax_product_symbol_debt.json"
    debt = json.loads(debt_path.read_text(encoding="utf-8"))
    require(debt.get("schema_version") == 1, "C ABI debt ledger schema is not pinned")
    entries = debt.get("artifacts")
    require(isinstance(entries, dict) and set(entries) == {"vm", "cli", "embedding"},
            "C ABI debt ledger must contain only the reviewed PR-12 artifacts")
    for artifact, entry in entries.items():
        require(str(entry.get("owner", "")).startswith("LUX-"),
                f"C ABI debt for {artifact!r} has no roadmap owner")
        require(set(entry.get("formats", {})) == {"dumpbin", "nm"},
                f"C ABI debt for {artifact!r} is not explicit for both tool formats")

    example = (root / "examples" / "luax_embedding.cpp").read_text(encoding="utf-8")
    for evidence in ("registerHostFunction", "HostFunction", "integer.add", "OwnedValue::integer"):
        require(evidence in example, f"typed embedding example omits {evidence!r}")

    print("Luax PR-12 no-C-ABI contract passed: build, example, and installed evidence are complete.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
