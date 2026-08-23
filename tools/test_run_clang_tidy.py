#!/usr/bin/env python3

from __future__ import annotations

import unittest
from pathlib import Path

import run_clang_tidy


class RunClangTidyTests(unittest.TestCase):
    def test_parses_and_merges_changed_line_ranges(self) -> None:
        diff = """\
@@ -2,2 +2,3 @@
@@ -10 +11,2 @@
@@ -20,3 +22,0 @@
@@ -30 +30 @@
@@ -31 +31 @@
"""
        self.assertEqual(run_clang_tidy.parse_hunk_ranges(diff), [[2, 4], [11, 12], [30, 31]])

    def test_owned_cpp_excludes_vendored_sources(self) -> None:
        self.assertTrue(run_clang_tidy.is_owned_cpp(Path("include/luax/Host.hpp")))
        self.assertTrue(run_clang_tidy.is_owned_cpp(Path("tests/contract/probe.cpp")))
        self.assertFalse(run_clang_tidy.is_owned_cpp(Path("src/third_party/probe.cpp")))
        self.assertFalse(run_clang_tidy.is_owned_cpp(Path("docs/probe.cpp")))


if __name__ == "__main__":
    unittest.main()
