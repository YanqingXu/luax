#!/usr/bin/env python3

from __future__ import annotations

import unittest

import verify_ctest_registration as verifier


class CTestRegistrationTests(unittest.TestCase):
    def setUp(self) -> None:
        self.options = dict.fromkeys(verifier.OPTION_NAMES, True)
        self.names = verifier.CORE_TESTS | verifier.P7_TESTS

    def payload(self, names: set[str] | frozenset[str] | None = None) -> dict:
        return {"tests": [{"name": name} for name in sorted(self.names if names is None else names)]}

    def test_accepts_required_names_and_unrelated_extra_tests(self) -> None:
        self.assertEqual(
            self.names,
            verifier.verify_registration(self.payload(self.names | {"extra_contract"}), self.options),
        )

    def test_rejects_each_missing_p7_even_when_total_test_count_is_unchanged(self) -> None:
        for name in verifier.P7_TESTS:
            with self.subTest(name=name), self.assertRaisesRegex(verifier.RegistrationError, name):
                verifier.verify_registration(self.payload(self.names - {name} | {"extra_contract"}), self.options)

    def test_rejects_each_missing_core_anchor(self) -> None:
        for name in verifier.CORE_TESTS:
            with self.subTest(name=name), self.assertRaisesRegex(verifier.RegistrationError, name):
                verifier.verify_registration(self.payload(self.names - {name}), self.options)

    def test_rejects_no_tests_for_enabled_default_configuration(self) -> None:
        with self.assertRaisesRegex(verifier.RegistrationError, "missing required CTest names"):
            verifier.verify_registration(self.payload(set()), self.options)

    def test_tools_disabled_requires_core_but_no_p7(self) -> None:
        self.options["LUA_CPP_BUILD_TOOLS"] = False
        self.assertEqual(
            verifier.CORE_TESTS,
            verifier.verify_registration(self.payload(verifier.CORE_TESTS), self.options),
        )
        with self.assertRaisesRegex(verifier.RegistrationError, "tools are disabled"):
            verifier.verify_registration(self.payload(), self.options)

    def test_either_testing_option_disabled_requires_empty_registration(self) -> None:
        for option in ("BUILD_TESTING", "LUA_CPP_BUILD_TESTS"):
            with self.subTest(option=option):
                options = self.options | {option: False}
                self.assertEqual(set(), verifier.verify_registration(self.payload(set()), options))
                with self.assertRaisesRegex(verifier.RegistrationError, "testing is disabled"):
                    verifier.verify_registration(self.payload(), options)

    def test_ci_cannot_pass_by_disabling_testing(self) -> None:
        for option in ("BUILD_TESTING", "LUA_CPP_BUILD_TESTS"):
            with self.subTest(option=option), self.assertRaisesRegex(verifier.RegistrationError, "CI requires"):
                verifier.verify_registration(
                    self.payload(set()), self.options | {option: False}, require_testing=True
                )
        self.assertEqual(
            self.names, verifier.verify_registration(self.payload(), self.options, require_testing=True)
        )

    def test_rejects_disabled_required_tests(self) -> None:
        for name in self.names:
            with self.subTest(name=name):
                payload = self.payload()
                next(entry for entry in payload["tests"] if entry["name"] == name)["properties"] = [
                    {"name": "DISABLED", "value": True}
                ]
                with self.assertRaisesRegex(verifier.RegistrationError, name):
                    verifier.verify_registration(payload, self.options)

    def test_rejects_malformed_discovery_and_duplicate_names(self) -> None:
        for payload in (None, {}, {"tests": None}, {"tests": [{}]}, {"tests": [{"name": 42}]}):
            with self.subTest(payload=payload), self.assertRaises(verifier.RegistrationError):
                verifier.verify_registration(payload, self.options)
        payload = self.payload()
        payload["tests"].append(payload["tests"][0])
        with self.assertRaisesRegex(verifier.RegistrationError, "duplicate CTest name"):
            verifier.verify_registration(payload, self.options)

    def test_rejects_malformed_properties(self) -> None:
        for properties in (None, {}, [None]):
            with self.subTest(properties=properties), self.assertRaisesRegex(verifier.RegistrationError, "invalid properties"):
                payload = self.payload()
                payload["tests"][0]["properties"] = properties
                verifier.verify_registration(payload, self.options)

    def test_reads_all_three_actual_cache_options(self) -> None:
        cache = "\n".join(
            ["// comment", "# comment", "UNRELATED:STRING=a=b"]
            + [f"{name}:BOOL=ON" for name in verifier.OPTION_NAMES]
        )
        self.assertEqual(self.options, verifier.read_options(cache))

    def test_reads_cmake_false_constants(self) -> None:
        for value in ("", "0", "OFF", "no", "False", "N", "IGNORE", "NOTFOUND", "path-NOTFOUND"):
            with self.subTest(value=value):
                cache = "\n".join(f"{name}:BOOL={value}" for name in verifier.OPTION_NAMES)
                self.assertEqual(dict.fromkeys(verifier.OPTION_NAMES, False), verifier.read_options(cache))

    def test_rejects_missing_or_duplicate_cache_option(self) -> None:
        for missing in verifier.OPTION_NAMES:
            cache = "\n".join(f"{name}:BOOL=ON" for name in verifier.OPTION_NAMES if name != missing)
            with self.subTest(missing=missing), self.assertRaisesRegex(verifier.RegistrationError, missing):
                verifier.read_options(cache)
        cache = "\n".join(f"{name}:BOOL=ON" for name in verifier.OPTION_NAMES)
        with self.assertRaisesRegex(verifier.RegistrationError, "duplicate CMake cache option"):
            verifier.read_options(cache + "\nBUILD_TESTING:BOOL=OFF")


if __name__ == "__main__":
    unittest.main()
