#!/usr/bin/env python3
"""Verify the first Luax C++ façade remains stack-free and product-scoped."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


EXPECTED_HEADERS = {
    "Error.hpp",
    "Execution.hpp",
    "Isolate.hpp",
    "Module.hpp",
    "Runtime.hpp",
    "Value.hpp",
    "luax.hpp",
}

FORBIDDEN_PUBLIC_PATTERNS = {
    r"\blua_State\b": "raw VM state",
    r"\blua_CFunction\b": "C callback ABI",
    r"\bLUA_API\b": "C export macro",
    r"\b(?:lua|luaL|luau|luaopen)_[A-Za-z0-9_]+\b": "Lua-style C symbol",
    r"extern\s+\"C\"": "C linkage",
    r"\bLua::": "YanLua internal namespace",
    r"#[ \t]*include[ \t]*[<\"](?:api|common|compiler|core|gc|runtime|vm)/": "internal header",
    r"\bvoid\s*\*": "untyped pointer",
}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()

    root = args.root.resolve()
    include_dir = root / "include" / "luax"
    require(include_dir.is_dir(), "include/luax is missing")

    headers = {path.name for path in include_dir.glob("*.hpp")}
    require(headers == EXPECTED_HEADERS,
            f"public header set mismatch; missing={sorted(EXPECTED_HEADERS - headers)}, "
            f"extra={sorted(headers - EXPECTED_HEADERS)}")

    for header in sorted(include_dir.glob("*.hpp")):
        text = header.read_text(encoding="utf-8")
        for pattern, label in FORBIDDEN_PUBLIC_PATTERNS.items():
            require(re.search(pattern, text) is None,
                    f"{header.relative_to(root)} exposes forbidden {label}: {pattern}")

    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    require("add_library(luax_runtime STATIC src/luax/runtime.cpp)" in cmake,
            "Luax runtime must be a distinct static product target")
    require("add_library(Luax::Runtime ALIAS luax_runtime)" in cmake,
            "Luax::Runtime build-tree target is missing")
    require(re.search(r"target_link_libraries\(luax_runtime\s+PRIVATE\s+lua_core\)", cmake) is not None,
            "the YanLua baseline must remain a private implementation dependency")
    require("EXPORT LuaxTargets" in cmake and "cmake/Luax" in cmake,
            "installed Luax CMake package is missing")

    runtime_source = (root / "src" / "luax" / "runtime.cpp").read_text(encoding="utf-8")
    for symbol in ("Runtime::create", "Runtime::createIsolate", "Isolate::compile",
                   "Isolate::findFunction", "Isolate::call", "Isolate::unload",
                   "Isolate::close"):
        require(symbol in runtime_source, f"runtime façade operation is missing: {symbol}")
    require(all(field in runtime_source for field in
                ("runtimeIdentity_", "moduleGeneration_", "functionGeneration_")),
            "runtime identity and handle generation validation are missing")
    require("wrong_thread" in runtime_source and "stale_handle" in runtime_source,
            "owner-thread and stale-handle errors are missing")

    example = (root / "examples" / "luax_embedding.cpp").read_text(encoding="utf-8")
    require("<luax/Runtime.hpp>" in example, "C++ embedding example does not consume the public façade")
    for pattern in FORBIDDEN_PUBLIC_PATTERNS:
        require(re.search(pattern, example) is None,
                f"C++ embedding example crosses the public boundary: {pattern}")
    for operation in ("Runtime::create", "createIsolate", "compile", "findFunction", "call",
                      "shutdown"):
        require(operation in example, f"C++ embedding example omits {operation}")

    for fixture in ("unsafe_handle.cpp", "unsafe_function_handle.cpp"):
        compile_fail = root / "tests" / "contract" / "compile_fail" / fixture
        require(compile_fail.is_file(), f"raw-handle compile-fail fixture is missing: {fixture}")

    cli = root / "src" / "luax" / "cli_main.cpp"
    require(cli.is_file(), "public Luax CLI source is missing")
    cli_text = cli.read_text(encoding="utf-8")
    require("<luax/Runtime.hpp>" in cli_text, "Luax CLI does not consume the public façade")
    for pattern in FORBIDDEN_PUBLIC_PATTERNS:
        require(re.search(pattern, cli_text) is None,
                f"Luax CLI crosses the public boundary: {pattern}")
    require("add_executable(luax_cli src/luax/cli_main.cpp)" in cmake,
            "Luax CLI target is missing")
    require(re.search(r"target_link_libraries\(luax_cli\s+PRIVATE\s+Luax::Runtime\)", cmake)
            is not None, "Luax CLI must link only to the public Runtime target")
    require(re.search(r"target_link_libraries\(luax_cli[^\)]*lua_core", cmake) is None,
            "Luax CLI directly links the transitional implementation")
    package_consumer = root / "tests" / "packaging" / "consumer" / "luax_main.cpp"
    require(package_consumer.is_file(), "installed Luax consumer is missing")
    consumer_text = package_consumer.read_text(encoding="utf-8")
    require("<luax/Runtime.hpp>" in consumer_text, "installed consumer does not use the Luax SDK")
    require(re.search(r"#[ \t]*include[ \t]*[<\"](?:lua|lauxlib|lualib|lua_runtime)\.h", consumer_text)
            is None, "installed Luax consumer includes a transitional C header")

    print("Luax M1 facade contract passed: public headers are typed, stack-free, and installable.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
