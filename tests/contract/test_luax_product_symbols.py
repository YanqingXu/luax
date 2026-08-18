#!/usr/bin/env python3
"""Unit contract for the Luax product symbol scanner's exact-debt rules."""

from __future__ import annotations

import argparse
import json
import sys
import tempfile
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

    def test_manifest_selects_exact_platform_debt(self) -> None:
        document = {
            "schema_version": 1,
            "artifacts": {
                "vm": {
                    "owner": "LUX-test",
                    "formats": {"dumpbin": ["lua_State"], "nm": ["lua_state"]},
                }
            },
        }
        with tempfile.TemporaryDirectory() as temporary:
            manifest = Path(temporary) / "debt.json"
            manifest.write_text(json.dumps(document), encoding="utf-8")
            self.assertEqual(
                self.scanner.load_expected_debt(manifest, "dumpbin"),
                {"vm": {"lua_State"}},
            )
            self.assertEqual(
                self.scanner.load_expected_debt(manifest, "nm"),
                {"vm": {"lua_state"}},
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
