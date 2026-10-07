#!/usr/bin/env python3
"""Verify the first Luax C++ façade remains stack-free and product-scoped."""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path
from typing import Any

from runtime_facade_sources import verify_runtime_facade_ownership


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
    "Types.hpp",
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


def verify_public_surface(root: Path) -> None:
    include_dir = root / "include" / "luax"
    require(include_dir.is_dir(), "include/luax is missing")

    headers = {path.name for path in include_dir.glob("*.hpp")}
    require(headers == EXPECTED_HEADERS,
            f"public header set mismatch; missing={sorted(EXPECTED_HEADERS - headers)}, "
            f"extra={sorted(headers - EXPECTED_HEADERS)}")

    # Optional public subdirectories, such as bind/, must obey the same boundary.
    for header in sorted(include_dir.rglob("*.hpp")):
        text = header.read_text(encoding="utf-8")
        for pattern, label in FORBIDDEN_PUBLIC_PATTERNS.items():
            require(re.search(pattern, text) is None,
                    f"{header.relative_to(root)} exposes forbidden {label}: {pattern}")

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

    package_consumer = root / "tests" / "packaging" / "consumer" / "luax_main.cpp"
    require(package_consumer.is_file(), "installed Luax consumer is missing")
    consumer_text = package_consumer.read_text(encoding="utf-8")
    require("<luax/Runtime.hpp>" in consumer_text, "installed consumer does not use the Luax SDK")
    require(re.search(r"#[ \t]*include[ \t]*[<\"](?:lua|lauxlib|lualib|lua_runtime)\.h", consumer_text)
            is None, "installed Luax consumer includes a transitional C header")



def verify_target_graph(root: Path, graph: dict[str, Any]) -> None:
    """Check configured ownership and dependency boundaries, not CMake spelling.

    Runtime behavior belongs to executable contracts, raw-handle visibility to
    compile-fail contracts, and install/export usability to cmake_package_consumer.
    None of those contracts depends on a method living in runtime.cpp.
    """
    require(graph.get("schema") == 1, "unsupported facade target graph schema")
    require(Path(graph.get("sourceRoot", "")).resolve() == root.resolve(),
            "facade target graph belongs to a different source root")
    targets = graph.get("targets")
    aliases = graph.get("aliases")
    require(isinstance(targets, dict) and isinstance(aliases, dict),
            "facade target graph must contain targets and aliases")

    components = ("Common", "Ast", "Bytecode", "Bundle", "VM", "Compiler", "Host", "Runtime",
                  "DevelopmentRuntime", "Bind")
    names: dict[str, str] = {}
    for component in components:
        alias = f"Luax::{component}"
        target_name = aliases.get(alias)
        require(target_name in targets, f"{alias} build-tree alias or target is missing")
        target = targets[target_name]
        kind = "INTERFACE_LIBRARY" if component == "Bind" else "STATIC_LIBRARY"
        require(target.get("TYPE") == kind, f"{alias} has the wrong target kind")
        require(target.get("EXPORT_NAME") == component, f"{alias} has the wrong installed export name")
        names[component] = target_name

    def links(target_name: str, property_name: str = "LINK_LIBRARIES") -> set[str]:
        values = targets[target_name].get(property_name, [])
        require(isinstance(values, list) and all(isinstance(value, str) for value in values),
                f"{target_name} has malformed {property_name}")
        result: set[str] = set()
        for value in values:
            require("$<" not in value, f"{target_name} has an unevaluated dependency: {value}")
            for dependency in value.split(";"):
                # CMake wraps links added from another directory in scope markers.
                if dependency and not dependency.startswith("::@"):
                    result.add(aliases.get(dependency, dependency))
        return result

    def dependencies(target_name: str) -> set[str]:
        result: set[str] = set()
        pending = [target_name]
        while pending:
            current = pending.pop()
            if current in result:
                continue
            result.add(current)
            if current in targets:
                pending.extend(links(current) | links(current, "INTERFACE_LINK_LIBRARIES"))
        return result

    runtime = names["Runtime"]
    require({names[component] for component in ("Host", "Bundle", "VM")} <= links(runtime),
            "Luax::Runtime must use the Host, Bundle, and VM components")
    require({names[component] for component in ("Host", "Bundle")} <=
            links(runtime, "INTERFACE_LINK_LIBRARIES"),
            "Luax::Runtime must expose its Host and Bundle dependencies")
    production = dependencies(runtime)
    require(names["Compiler"] not in production and names["DevelopmentRuntime"] not in production,
            "production Luax::Runtime depends on the compiler or development Runtime")
    for component in components:
        require("lua_core" not in dependencies(names[component]),
                f"Luax::{component} links the transitional lua_core monolith")

    def sources(target_name: str) -> set[Path]:
        target = targets[target_name]
        directory = Path(target.get("SOURCE_DIR", root))
        values = target.get("SOURCES", [])
        require(isinstance(values, list) and all(isinstance(value, str) for value in values),
                f"{target_name} has malformed SOURCES")
        return {(directory / source).resolve() for value in values for source in value.split(";")
                if Path(source).suffix.lower() in (".c", ".cc", ".cpp", ".cxx")}

    owners: dict[Path, str] = {}
    for component in components:
        if component in ("DevelopmentRuntime", "Bind"):
            # The two mutually exclusive Runtime archives share their facade.
            continue
        component_sources = sources(names[component])
        require(bool(component_sources), f"Luax::{component} has no translation units")
        for source in component_sources:
            require(source not in owners,
                    f"product source has multiple component owners: {source} ({owners.get(source)}, {component})")
            owners[source] = component
    for source in owners:
        require(not any(source.is_relative_to(root / directory)
                        for directory in ("src/api", "src/lib", "src/debugger")),
                f"product component contains transitional host/debugger source: {source}")
    for target_name in production & targets.keys():
        require(not any(source.is_relative_to(root / "src/compiler") for source in sources(target_name)),
                f"production Luax::Runtime compiles compiler sources through {target_name}")

    if graph.get("toolsEnabled"):
        cli = aliases.get("Luax::CLI")
        require(cli in targets, "Luax CLI target is missing")
        require(targets[cli].get("TYPE") == "EXECUTABLE", "Luax CLI is not an executable")
        require(links(cli) == {names["DevelopmentRuntime"]},
                "Luax CLI must link only to the explicit development Runtime target")
        cli_sources = sources(cli)
        require(bool(cli_sources), "Luax CLI has no translation units")
        cli_text = "\n".join(source.read_text(encoding="utf-8") for source in sorted(cli_sources))
        require("<luax/Runtime.hpp>" in cli_text, "Luax CLI does not consume the public façade")
        for pattern in FORBIDDEN_PUBLIC_PATTERNS:
            require(re.search(pattern, cli_text) is None,
                    f"Luax CLI crosses the public boundary: {pattern}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--target-graph", type=Path, required=True,
                        help="CMake-generated luax-facade-targets-<config>.json")
    args = parser.parse_args()
    root = args.root.resolve()
    verify_public_surface(root)
    graph = json.loads(args.target_graph.read_text(encoding="utf-8"))
    verify_target_graph(root, graph)
    verify_runtime_facade_ownership(root, graph)
    print("Luax M1 facade contract passed: typed public boundary and configured product graph.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
