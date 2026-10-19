#!/usr/bin/env python3
"""Check required test names in the actual CTest configuration, before execution."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import subprocess
import sys


CORE_TESTS = frozenset(
    {
        "luax_refactor_units",
        "luax_language_semantics_contract",
        "cmake_package_consumer",
    }
)
P7_TESTS = frozenset(
    {
        "luax_reference_multiawait_contract",
        "luax_reference_v1_lint_contract",
        "luax_reference_v2_lint_contract",
    }
)
OPTION_NAMES = ("BUILD_TESTING", "LUA_CPP_BUILD_TESTS", "LUA_CPP_BUILD_TOOLS")


class RegistrationError(ValueError):
    """The configured test set does not match the enabled product features."""


def read_options(cache_text: str) -> dict[str, bool]:
    options: dict[str, bool] = {}
    for line in cache_text.splitlines():
        if not line or line.startswith(("//", "#")) or "=" not in line:
            continue
        key, value = line.split("=", 1)
        name = key.split(":", 1)[0]
        if name not in OPTION_NAMES:
            continue
        if name in options:
            raise RegistrationError(f"duplicate CMake cache option: {name}")
        normalized = value.upper()
        options[name] = normalized not in {
            "", "0", "OFF", "NO", "FALSE", "N", "IGNORE", "NOTFOUND"
        } and not normalized.endswith("-NOTFOUND")
    missing = set(OPTION_NAMES) - options.keys()
    if missing:
        raise RegistrationError(f"missing CMake cache options: {', '.join(sorted(missing))}")
    return options


def verify_registration(
    payload: object, options: dict[str, bool], *, require_testing: bool = False
) -> set[str]:
    tests = payload.get("tests") if isinstance(payload, dict) else None
    if not isinstance(tests, list):
        raise RegistrationError("CTest discovery JSON has no tests array")
    registered: dict[str, dict] = {}
    for entry in tests:
        if not isinstance(entry, dict) or not isinstance(entry.get("name"), str):
            raise RegistrationError("CTest discovery contains an invalid test entry")
        name = entry["name"]
        if name in registered:
            raise RegistrationError(f"duplicate CTest name: {name}")
        registered[name] = entry

    if not (options["BUILD_TESTING"] and options["LUA_CPP_BUILD_TESTS"]):
        if require_testing:
            raise RegistrationError("CI requires BUILD_TESTING and LUA_CPP_BUILD_TESTS to be enabled")
        if registered:
            raise RegistrationError("tests are registered while product testing is disabled")
        return set()

    required = CORE_TESTS | P7_TESTS if options["LUA_CPP_BUILD_TOOLS"] else CORE_TESTS
    missing = required - registered.keys()
    if missing:
        raise RegistrationError(f"missing required CTest names: {', '.join(sorted(missing))}")
    if not options["LUA_CPP_BUILD_TOOLS"] and P7_TESTS & registered.keys():
        raise RegistrationError("P7 reference tests are registered while tools are disabled")
    for name in sorted(required):
        properties = registered[name].get("properties", [])
        if not isinstance(properties, list) or any(not isinstance(prop, dict) for prop in properties):
            raise RegistrationError(f"CTest has invalid properties: {name}")
        for prop in properties:
            if prop.get("name") == "DISABLED" and prop.get("value"):
                raise RegistrationError(f"required CTest is disabled: {name}")
    return set(required)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--config", default="", help="CTest build configuration")
    parser.add_argument("--ctest", default="ctest", help="CTest executable")
    parser.add_argument("--require-testing", action="store_true", help="fail if product testing is disabled")
    args = parser.parse_args()
    try:
        options = read_options((args.build_dir / "CMakeCache.txt").read_text(encoding="utf-8"))
        command = [args.ctest, "--test-dir", str(args.build_dir), "--show-only=json-v1"]
        if args.config:
            command.extend(["--build-config", args.config])
        result = subprocess.run(command, check=True, capture_output=True, text=True)
        required = verify_registration(json.loads(result.stdout), options, require_testing=args.require_testing)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"CTest registration verification failed: {error}", file=sys.stderr)
        return 1
    print(f"CTest registration verified: {len(required)} required tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
