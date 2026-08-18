#!/usr/bin/env python3
"""Unit contract for the Luax zero-C-ABI product symbol scanner."""

from __future__ import annotations

import argparse
import sys
import unittest
from pathlib import Path


def load_scanner(root: Path):
    sys.path.insert(0, str(root / "tools"))
    import verify_luax_product_symbols as scanner  # pylint: disable=import-outside-toplevel
    return scanner


class SymbolScannerContract(unittest.TestCase):
    scanner = None

    def test_token_boundaries_cover_c_names_without_rejecting_cpp_names(self) -> None:
        observed = self.scanner.find_forbidden_tokens(
            "lua_State lua_Debug lua_cpp_module_abi_version luau_codegen "
            "LuaState Lua::LuaState value_lua_State"
        )
        self.assertEqual(
            observed,
            {"lua_State", "lua_Debug", "lua_cpp_module_abi_version", "luau_codegen"},
        )

    def test_artifact_syntax_is_named_and_strict(self) -> None:
        artifact = self.scanner.parse_artifact("runtime=relative/library.a")
        self.assertEqual(artifact.name, "runtime")
        with self.assertRaises(RuntimeError):
            self.scanner.parse_artifact("missing-name")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    args, remaining = parser.parse_known_args()
    SymbolScannerContract.scanner = load_scanner(args.root.resolve())
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(SymbolScannerContract)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    return 0 if result.wasSuccessful() and not remaining else 1


if __name__ == "__main__":
    raise SystemExit(main())
