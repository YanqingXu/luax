#!/usr/bin/env python3
"""Verify that LUX-306 removed the internal Lua C callback graph."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    source_files = sorted(
        path for path in (root / "src").rglob("*")
        if path.is_file() and path.suffix in {".c", ".cc", ".cpp", ".h", ".hpp"}
    )
    require(source_files, "no Luax source files found")

    forbidden_patterns = {
        "raw Lua state type": r"\blua_State\b",
        "raw Lua debug type": r"\blua_Debug\b",
        "Lua C callback type": r"\b(?:lua_CFunction|ApiCFunction|CFunction)\b",
        "Lua C opener": r"\bluaopen_[A-Za-z0-9_]*\b",
        "legacy ABI feature switch": r"\bLUA_CPP_LEGACY_C_ABI\b",
        "legacy callback method": r"\b(?:callCFunction|getCFunction|getApiCFunction|isCFunction)\b",
        "legacy callback storage": r"\b(?:legacyCallbackStorage_|legacyApiDebugHookStorage_|legacyPanicStorage_|debuggerStorage_)\b",
    }
    for path in source_files:
        text = path.read_text(encoding="utf-8")
        for label, pattern in forbidden_patterns.items():
            require(re.search(pattern, text) is None,
                    f"{path.relative_to(root)} retains {label}")

    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    require("LUA_CPP_LEGACY_C_ABI" not in cmake,
            "CMake retains the deleted legacy ABI build mode")

    function = (root / "src/core/function.hpp").read_text(encoding="utf-8")
    function_source = (root / "src/core/function.cpp").read_text(encoding="utf-8")
    vm_call = (root / "src/vm/vm_call.cpp").read_text(encoding="utf-8")
    for token in ("enum class Kind", "Script", "Host", "Native", "isNativeCallable"):
        require(token in function, f"Function typed alternative is missing: {token}")
    require("Kind::Host" in function_source and "Kind::Native" in function_source and
            "Kind::Script" in function_source,
            "Function constructors do not select exact typed alternatives")
    require("isHostFunction" in vm_call and "isNativeFunction" in vm_call and
            "callNativeFunction" in vm_call,
            "VM dispatch does not use the typed Host/native paths")
    require("disabled legacy callback" not in vm_call,
            "VM dispatch retains a legacy callback fallback")

    retired_directories = ("src/lib", "src/app", "src/repl")
    for relative in retired_directories:
        path = root / relative
        require(not path.exists() or not any(path.rglob("*")),
                f"retired C-callback source graph remains: {relative}")

    retired = (
        "src/main.cpp",
        "src/repl.cpp",
        "src/repl.hpp",
        "src/bytecode/bytecode_main.cpp",
        "src/bytecode/bytecode_printer.cpp",
        "src/bytecode/bytecode_printer.hpp",
        "lua.slnx",
        "lua.vcxproj",
        "lua_app.vcxproj",
        "lua_bytecode.vcxproj",
        "lua_test.vcxproj",
        "tests/unit/api/test_lua_c_api.cpp",
        "tests/unit/stdlib/test_packagelib.cpp",
        "tests/unit/vm/test_runtime_services.cpp",
    )
    for relative in retired:
        require(not (root / relative).exists(),
                f"retired C-callback build graph remains: {relative}")

    print("Luax LUX-306 contract passed: internal functions and hooks have no Lua C callback trampoline.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
