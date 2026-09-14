#!/usr/bin/env python3

from __future__ import annotations

import pathlib
import tempfile
import unittest

import verify_lua51_conformance as verifier


class Lua51ConformanceVerifierTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.temp.name)
        self.document = self.root / "docs/compatibility/lua51/overview.md"
        self.write_fixture()

    def tearDown(self) -> None:
        self.temp.cleanup()

    def write(self, relative: str, text: str) -> None:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def write_fixture(self) -> None:
        self.write(
            "include/luax/Language.hpp",
            "lua51 = 0x0001'0001U; strict = 0x0002'0001U;\n",
        )
        self.write(
            "include/luax/ByteIo.hpp",
            'lux3 = 3; bytecodeFormatMarker = "LUX3";\n',
        )
        evidence = "tests/contract/evidence.cpp"
        self.write(evidence, "int main() {}\n")
        rows = []
        statuses = ["Adopt", "Adapt", "Reject", "Defer", "Extension"]
        for index in range(12):
            status = statuses[index % len(statuses)]
            rows.append(f"| area-{index} | `{status}` | explicit behavior | `{evidence}` |")
        text = "\n".join(
            [
                verifier.TABLE_HEADER,
                "|---|---|---|---|",
                *rows,
                "",
                "0x00010001 0x00020001 `LUX3` / version `3`",
                "`LUXB` encoding `1`, compatibility `1` `CostModelV1` ",
                "10db39ea399f5ee45d0b2038fccf24af58a3db25befa6eaff7d1ac548b342745 ",
                "`RuntimeV1` ca3f5185c8563d10a25ec08b4b3fdf838bc7e764cfc774b5f09d09babe8dde30",
                "`CostModelV2` docs/compatibility/cost-model-v2.json",
                "`StandardLibraryV2` docs/compatibility/standard-library-v2.json",
                "`RuntimeV2` docs/compatibility/runtime-v2.json",
                "基本支持、大致兼容和接近 Lua 5.1 都不是合法状态。",
            ]
        )
        self.write("docs/compatibility/lua51/overview.md", text)

    def assert_rejected(self, expected: str) -> None:
        with self.assertRaisesRegex(verifier.VerificationError, expected):
            verifier.verify_table(self.root, self.document)

    def test_accepts_complete_table(self) -> None:
        verifier.verify_table(self.root, self.document)

    def test_rejects_unknown_status(self) -> None:
        text = self.document.read_text(encoding="utf-8").replace("`Adopt`", "`Mostly`")
        self.document.write_text(text, encoding="utf-8")
        self.assert_rejected("status set mismatch")

    def test_rejects_missing_evidence(self) -> None:
        text = self.document.read_text(encoding="utf-8").replace(
            "tests/contract/evidence.cpp", "tests/contract/missing.cpp", 1
        )
        self.document.write_text(text, encoding="utf-8")
        self.assert_rejected("missing evidence")

    def test_rejects_adopt_without_executable_contract(self) -> None:
        self.write("docs/evidence.hpp", "#pragma once\n")
        text = self.document.read_text(encoding="utf-8").replace(
            "`tests/contract/evidence.cpp`", "`docs/evidence.hpp`", 1
        )
        self.document.write_text(text, encoding="utf-8")
        self.assert_rejected("lacks a direct executable contract")

    def test_rejects_missing_cost_model_identity(self) -> None:
        text = self.document.read_text(encoding="utf-8").replace(
            "`CostModelV1`", "cost model missing"
        )
        self.document.write_text(text, encoding="utf-8")
        self.assert_rejected("CostModelV1")

    def test_rejects_missing_current_runtime_identity(self) -> None:
        text = self.document.read_text(encoding="utf-8").replace("`RuntimeV2`", "runtime missing")
        self.document.write_text(text, encoding="utf-8")
        self.assert_rejected("RuntimeV2")


if __name__ == "__main__":
    unittest.main()
