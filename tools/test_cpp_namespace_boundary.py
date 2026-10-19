"""Regression tests for old and current private namespace boundary checks."""

import re
import unittest

from cpp_namespace_boundary import INTERNAL_NAMESPACE_PATTERN, LEGACY_CORE_NAMESPACE_PATTERN
import verify_bind_component_contract as bind
import verify_luax_installed_sdk as installed
import verify_m1_facade_contract as facade
import verify_m3_no_c_abi_contract as no_c_abi


class CoreNamespaceBoundaryTests(unittest.TestCase):
    def test_all_public_surface_gates_reject_core_and_legacy_namespaces(self) -> None:
        patterns = (
            bind.FORBIDDEN_BIND_PATTERNS["YanLua internal namespace"],
            installed.FORBIDDEN_HEADER_PATTERNS.keys(),
            facade.FORBIDDEN_PUBLIC_PATTERNS.keys(),
            no_c_abi.FORBIDDEN_PUBLIC_PATTERNS["YanLua internal namespace"],
        )
        for text in ("Lua::Value", "Lua /* legacy */ :: Value", "namespace Lua {}",
                     "luax::core::Value", "::luax :: core :: Value",
                     "luax /* implementation */ :: core::Value",
                     "namespace luax::core {}", "namespace luax { namespace core {} }"):
            for candidate in patterns:
                with self.subTest(text=text, candidate=candidate):
                    alternatives = (candidate,) if isinstance(candidate, str) else candidate
                    self.assertTrue(any(re.search(pattern, text) for pattern in alternatives))

    def test_public_namespace_and_cmake_targets_remain_allowed(self) -> None:
        for text in ("luax::Runtime", "namespace luax {}", "Luax::Common", "Luax::VM"):
            with self.subTest(text=text):
                self.assertIsNone(re.search(INTERNAL_NAMESPACE_PATTERN, text))

    def test_repository_code_gate_disallows_only_the_legacy_namespace(self) -> None:
        self.assertRegex("namespace Lua {}", LEGACY_CORE_NAMESPACE_PATTERN)
        self.assertRegex("Lua::Value", LEGACY_CORE_NAMESPACE_PATTERN)
        self.assertNotRegex("namespace luax::core {}", LEGACY_CORE_NAMESPACE_PATTERN)


if __name__ == "__main__":
    unittest.main()
