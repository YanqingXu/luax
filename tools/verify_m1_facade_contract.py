#!/usr/bin/env python3
"""Verify the first Luax C++ façade remains stack-free and product-scoped."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


EXPECTED_HEADERS = {
    "Async.hpp",
    "ByteIo.hpp",
    "Bundle.hpp",
    "Debugger.hpp",
    "Error.hpp",
    "Execution.hpp",
    "Host.hpp",
    "HostApiCatalog.hpp",
    "Isolate.hpp",
    "Language.hpp",
    "Memory.hpp",
    "Metrics.hpp",
    "Module.hpp",
    "MoveOnlyFunction.hpp",
    "Runtime.hpp",
    "StandardServices.hpp",
    "TransferCodec.hpp",
    "DevelopmentServices.hpp",
    "Value.hpp",
    "Version.hpp",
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
    component_kinds = {
        "Common": "STATIC",
        "Ast": "STATIC",
        "Bytecode": "STATIC",
        "Bundle": "STATIC",
        "VM": "STATIC",
        "Compiler": "STATIC",
        "Host": "STATIC",
        "Runtime": "STATIC",
    }
    for component, kind in component_kinds.items():
        target = component.lower()
        require(re.search(rf"add_library\(luax_{target}\s+{kind}\b", cmake) is not None,
                f"Luax::{component} product target is missing or has the wrong kind")
        require(f"add_library(Luax::{component} ALIAS luax_{target})" in cmake,
                f"Luax::{component} build-tree alias is missing")
    require(re.search(
        r"target_link_libraries\(luax_runtime\s+PUBLIC\s+luax_host\s+luax_bundle\s+PRIVATE\s+luax_vm\)",
        cmake,
    ) is not None, "Luax::Runtime must use the component product graph")
    host_target = re.search(r"add_library\(luax_host\s+STATIC\s+([^)]*)\)", cmake)
    require(host_target is not None and set(host_target.group(1).split()) == {
        "src/luax/host.cpp", "src/luax/transfer_codec.cpp", "src/luax/host_api_catalog.cpp",
    }, "Luax::Host must own its typed Host, transfer codec, and catalog translation units")
    product_targets = "(?:common|ast|bytecode|bundle|vm|compiler|host|runtime)"
    require(re.search(
        rf"target_link_libraries\(luax_{product_targets}\b[^\)]*\blua_core\b",
        cmake,
    ) is None, "a Luax product target links the transitional lua_core monolith")
    require("EXPORT LuaxTargets" in cmake and "cmake/Luax" in cmake,
            "installed Luax CMake package is missing")

    package_config = (root / "cmake" / "LuaxConfig.cmake.in").read_text(encoding="utf-8")
    require("LuaCppConfig.cmake" not in package_config and "LuaCpp::" not in package_config,
            "the installed Luax package still loads the transitional LuaCpp package")
    for removed in ("src/api/lapi.cpp", "src/api/lauxlib.cpp", "set(LUA_LEGACY_HOST_SOURCES"):
        require(removed not in cmake, f"deleted C API ownership returned: {removed}")

    product_source_sets: set[str] = set()
    for variable in ("LUAX_COMMON_SOURCES", "LUAX_AST_SOURCES", "LUAX_BYTECODE_SOURCES", "LUAX_BUNDLE_SOURCES",
                     "LUAX_COMPILER_SOURCES", "LUAX_VM_SOURCES"):
        match = re.search(rf"set\({variable}\s+(.*?)\n\)", cmake, re.DOTALL)
        require(match is not None, f"product source ownership list is missing: {variable}")
        sources = set(re.findall(r"src/[A-Za-z0-9_./-]+\.cpp", match.group(1)))
        require(sources, f"product source ownership list is empty: {variable}")
        duplicate_sources = product_source_sets & sources
        require(not duplicate_sources,
                f"product sources have multiple component owners: {sorted(duplicate_sources)}")
        product_source_sets.update(sources)
    forbidden_product_sources = sorted(
        source for source in product_source_sets
        if source.startswith(("src/api/", "src/lib/", "src/debugger/"))
    )
    require(not forbidden_product_sources,
            f"product components contain transitional host/debugger sources: {forbidden_product_sources}")

    runtime_source = (root / "src" / "luax" / "runtime.cpp").read_text(encoding="utf-8")
    for symbol in ("Runtime::create", "Runtime::createIsolate", "Isolate::compile", "Isolate::loadBytecode",
                   "Isolate::writeBytecode",
                   "Isolate::findFunction", "Isolate::registerHostFunction", "Isolate::call",
                   "Isolate::memorySnapshot", "Isolate::unload",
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
    for operation in ("Runtime::create", "createIsolate", "compile", "registerHostFunction",
                      "HostFunction", "integer.add", "findFunction", "call", "shutdown"):
        require(operation in example, f"C++ embedding example omits {operation}")

    for fixture in ("unsafe_handle.cpp", "unsafe_function_handle.cpp", "unsafe_byte_io.cpp", "unsafe_binary_sink.cpp",
                    "unsafe_memory_resource.cpp"):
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
    require(re.search(r"target_link_libraries\(luax_cli\s+PRIVATE\s+Luax::DevelopmentRuntime\)", cmake)
            is not None, "Luax CLI must link only to the explicit development Runtime target")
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
