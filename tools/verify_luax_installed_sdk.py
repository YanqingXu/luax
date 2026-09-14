#!/usr/bin/env python3
"""Verify the installed Luax-only SDK boundary and its component artifacts."""

from __future__ import annotations

import argparse
import re
from pathlib import Path

from verify_luax_product_symbols import Artifact, verify_artifacts


EXPECTED_HEADERS = {
    "Async.hpp",
    "ByteIo.hpp",
    "Bundle.hpp",
    "Error.hpp",
    "Execution.hpp",
    "Host.hpp",
    "Isolate.hpp",
    "Language.hpp",
    "Memory.hpp",
    "Metrics.hpp",
    "Module.hpp",
    "MoveOnlyFunction.hpp",
    "Runtime.hpp",
    "StandardServices.hpp",
    "DevelopmentServices.hpp",
    "Value.hpp",
    "Version.hpp",
    "luax.hpp",
}
EXPECTED_BIND_HEADERS = {
    "AsyncCompletion.hpp",
    "AsyncReturn.hpp",
    "Bind.hpp",
    "Class.hpp",
    "Function.hpp",
    "FunctionTraits.hpp",
    "Overload.hpp",
    "ReturnCodec.hpp",
    "ValueCodec.hpp",
}
COMPONENTS = (
    "common", "ast", "bytecode", "bundle", "vm", "compiler", "host", "runtime",
    "development_runtime",
)
EXPECTED_TARGETS = {
    "Luax::Common",
    "Luax::Ast",
    "Luax::Bytecode",
    "Luax::Bundle",
    "Luax::VM",
    "Luax::Compiler",
    "Luax::Host",
    "Luax::Runtime",
    "Luax::DevelopmentRuntime",
    "Luax::Bind",
}
FORBIDDEN_HEADER_PATTERNS = {
    r"\blua_State\b": "raw VM state",
    r"\blua_CFunction\b": "C callback ABI",
    r"\blua_(?:Reader|Writer|Hook|Alloc)\b": "raw callback ABI",
    r"\bLUA_API\b": "C export macro",
    r"\b(?:lua|luaL|luau|luaopen)_[A-Za-z0-9_]+\b": "Lua-style C symbol",
    r"extern\s+\"C\"": "C linkage",
    r"\bLua::": "YanLua internal namespace",
    r"#[ \t]*include[ \t]*[<\"](?:api|common|compiler|core|gc|runtime|vm)/": "internal header",
    r"#[ \t]*include[ \t]*[<\"](?:sol|sol2)/": "sol2 header",
    r"\bsol::": "sol2 namespace",
}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def find_component_library(library_dir: Path, component: str) -> Path:
    matches = [
        candidate for candidate in (
            library_dir / f"luax_{component}.lib",
            library_dir / f"libluax_{component}.a",
        )
        if candidate.is_file()
    ]
    require(len(matches) == 1,
            f"installed Luax component {component!r} must have exactly one static artifact; "
            f"found={[str(path) for path in matches]}")
    return matches[0]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", type=Path, required=True)
    parser.add_argument("--tool", type=Path, required=True)
    parser.add_argument("--format", choices=("dumpbin", "nm"), required=True)
    args = parser.parse_args()

    prefix = args.prefix.resolve()
    for removed in (
        "include/lua.h",
        "include/lauxlib.h",
        "include/lualib.h",
        "include/lua_runtime.h",
        "lib/cmake/LuaCpp",
        "lib/lua_core.lib",
        "lib/liblua_core.a",
    ):
        require(not (prefix / removed).exists(),
                f"installed SDK retains deleted C compatibility artifact: {removed}")
    require(not list(prefix.rglob("*.h")),
            "installed Luax SDK must not contain a C header")
    require(not list(prefix.rglob("*.c")),
            "installed Luax SDK must not contain a C source")
    include_dir = prefix / "include" / "luax"
    require(include_dir.is_dir(), f"installed Luax include directory is missing: {include_dir}")
    installed_headers = {path.name for path in include_dir.iterdir() if path.is_file()}
    require(installed_headers == EXPECTED_HEADERS,
            f"installed public header set mismatch; missing={sorted(EXPECTED_HEADERS - installed_headers)}, "
            f"extra={sorted(installed_headers - EXPECTED_HEADERS)}")
    installed_directories = {
        path.relative_to(include_dir).as_posix()
        for path in include_dir.rglob("*") if path.is_dir()
    }
    require(installed_directories == {"bind"},
            f"installed include/luax directory set mismatch: {sorted(installed_directories)}")
    bind_dir = include_dir / "bind"
    installed_bind_headers = {path.name for path in bind_dir.iterdir() if path.is_file()}
    require(installed_bind_headers == EXPECTED_BIND_HEADERS,
            f"installed Bind header set mismatch; missing={sorted(EXPECTED_BIND_HEADERS - installed_bind_headers)}, "
            f"extra={sorted(installed_bind_headers - EXPECTED_BIND_HEADERS)}")
    for header in sorted(include_dir.rglob("*.hpp")):
        text = header.read_text(encoding="utf-8")
        for pattern, label in FORBIDDEN_HEADER_PATTERNS.items():
            require(re.search(pattern, text) is None,
                    f"{header} exposes forbidden {label}: {pattern}")

    cmake_dir = prefix / "lib" / "cmake" / "Luax"
    required_cmake = {"LuaxConfig.cmake", "LuaxConfigVersion.cmake", "LuaxTargets.cmake"}
    installed_cmake = {path.name for path in cmake_dir.glob("*.cmake")}
    require(required_cmake <= installed_cmake,
            f"installed Luax package metadata is incomplete: {sorted(required_cmake - installed_cmake)}")
    require(any(name.lower().startswith("luaxtargets-") for name in installed_cmake),
            "installed Luax package has no configuration-specific targets file")
    metadata = "\n".join(
        path.read_text(encoding="utf-8", errors="replace") for path in sorted(cmake_dir.glob("*.cmake"))
    )
    for forbidden in ("LuaCpp::", "lua_core", "LuaCppConfig.cmake", "sol2", "sol::"):
        require(forbidden not in metadata,
                f"installed Luax CMake metadata references transitional dependency {forbidden!r}")
    require("cxx_std_23" in metadata,
            "installed Luax targets do not require the C++23 language boundary")
    installed_targets = set(re.findall(r"add_library\((Luax::[A-Za-z0-9_]+)", metadata))
    require(installed_targets == EXPECTED_TARGETS,
            f"installed Luax target set mismatch; missing={sorted(EXPECTED_TARGETS - installed_targets)}, "
            f"extra={sorted(installed_targets - EXPECTED_TARGETS)}")
    require(re.search(r"add_library\(Luax::Bind INTERFACE IMPORTED\)", metadata) is not None,
            "installed Luax package has no Luax::Bind INTERFACE target")
    require(re.search(
        r"set_target_properties\(Luax::Bind PROPERTIES[\s\S]*?"
        r"INTERFACE_LINK_LIBRARIES \"Luax::Host\"[\s\S]*?\n\)",
        metadata,
    ) is not None, "installed Luax::Bind target is not Host-only")
    runtime_metadata = "\n".join(re.findall(
        r"set_target_properties\(Luax::Runtime PROPERTIES[\s\S]*?\n\s*\)", metadata
    ))
    require(runtime_metadata, "installed Luax::Runtime metadata is missing")
    for forbidden in ("Luax::Compiler", "Luax::Ast", "Luax::DevelopmentRuntime"):
        require(forbidden not in runtime_metadata,
                f"installed production Runtime references forbidden target {forbidden}")
    development_metadata = "\n".join(re.findall(
        r"set_target_properties\(Luax::DevelopmentRuntime PROPERTIES[\s\S]*?\n\s*\)", metadata
    ))
    require(development_metadata and "Luax::Compiler" in development_metadata,
            "installed DevelopmentRuntime does not retain its explicit Compiler dependency")

    library_dir = prefix / "lib"
    artifacts = [Artifact(component, find_component_library(library_dir, component))
                 for component in COMPONENTS]
    installed_cli = prefix / "bin" / ("luax.exe" if args.format == "dumpbin" else "luax")
    if installed_cli.is_file():
        artifacts.append(Artifact("cli", installed_cli))
    executable_suffix = ".exe" if args.format == "dumpbin" else ""
    for name, component in (
        ("luaxc", "compiler-tool"),
        ("luax-bytecode", "bytecode-tool"),
        ("luax-bundle", "bundle-tool"),
        ("luax-api-gen", "api-gen-tool"),
        ("luax-lint", "lint-tool"),
    ):
        installed_tool = prefix / "bin" / f"{name}{executable_suffix}"
        if installed_tool.is_file():
            artifacts.append(Artifact(component, installed_tool))
    reports = verify_artifacts(
        artifacts,
        args.tool,
        args.format,
    )

    print("Installed Luax SDK contract passed:")
    for report in reports:
        print(f"  - {report}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
