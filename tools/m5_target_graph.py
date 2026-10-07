"""Compiler-free M5 products and their configured source/dependency owners."""

from __future__ import annotations

from pathlib import Path
from typing import Any

from configured_target_graph import TargetGraph, require


def require_source(graph: TargetGraph, target: str, source: str) -> None:
    require((graph.root / source).resolve() in graph.sources(target),
            f"{target} does not compile its reviewed source: {source}")


def reject_compilation_dependencies(graph: TargetGraph, target: str, *, runtime_allowed: bool = False) -> None:
    forbidden = ("Compiler", "Ast", "DevelopmentRuntime")
    if not runtime_allowed:
        forbidden += ("Runtime",)
    forbidden_targets = {graph.resolve(f"Luax::{component}") for component in forbidden}
    closure = graph.dependencies(target)
    require(not (closure & forbidden_targets),
            f"{target} pulls source compilation or a Runtime facade into its compiler-free boundary: "
            f"{sorted(closure & forbidden_targets)}")
    require("lua_core" not in closure, f"{target} links the transitional lua_core monolith")
    forbidden_sources = set().union(*(graph.sources(owner) for owner in forbidden_targets))
    if runtime_allowed:
        # Runtime variants intentionally share the facade translation units.
        forbidden_sources -= graph.sources("Luax::Runtime")
    for dependency in closure & graph.targets.keys():
        sources = graph.sources(dependency)
        require(not (sources & forbidden_sources) and
                not any(source.is_relative_to(graph.root / "src/compiler") for source in sources),
                f"{target} compiles compiler/Runtime sources through {dependency}")


def require_tool(graph: TargetGraph, role: str, output_name: str, source: str,
                 components: tuple[str, ...]) -> str:
    target = graph.resolve(f"Luax::{role}")
    record = graph.targets[target]
    require(record.get("TYPE") == "EXECUTABLE", f"Luax::{role} must be an executable")
    require(record.get("OUTPUT_NAME", "") == output_name,
            f"Luax::{role} must publish the {output_name} executable")
    require_source(graph, target, source)
    required = {graph.resolve(f"Luax::{component}") for component in components}
    require(required <= graph.dependencies(target),
            f"Luax::{role} is missing required component dependencies: {sorted(required - graph.dependencies(target))}")
    return target


def verify_deterministic_tools(root: Path, data: dict[str, Any]) -> None:
    graph = TargetGraph(root, data)
    compiler = require_tool(graph, "CompilerTool", "luaxc", "src/tools/luaxc_main.cpp",
                            ("ToolSupport", "DevelopmentRuntime"))
    require(graph.resolve("Luax::Runtime") not in graph.dependencies(compiler),
            "luaxc must use DevelopmentRuntime without the production Runtime")
    bytecode = require_tool(graph, "BytecodeTool", "luax-bytecode", "src/tools/luax_bytecode_main.cpp",
                            ("ToolSupport", "VM"))
    reject_compilation_dependencies(graph, bytecode)


def verify_signed_bundle_tool(root: Path, data: dict[str, Any]) -> None:
    graph = TargetGraph(root, data)
    tool = require_tool(graph, "BundleTool", "luax-bundle", "src/tools/luax_bundle_main.cpp",
                        ("ToolSupport", "Bundle", "VM"))
    reject_compilation_dependencies(graph, tool)
    bundle = graph.resolve("Luax::Bundle")
    for source in ("src/bundle/artifact.cpp", "src/bundle/ed25519.cpp",
                   "src/third_party/monocypher/monocypher.cpp",
                   "src/third_party/monocypher/monocypher-ed25519.cpp"):
        require_source(graph, bundle, source)


def verify_production_runtime(root: Path, data: dict[str, Any]) -> None:
    graph = TargetGraph(root, data)
    runtime = graph.resolve("Luax::Runtime")
    development = graph.resolve("Luax::DevelopmentRuntime")
    public = {graph.resolve("Luax::Host"), graph.resolve("Luax::Bundle")}
    require(public | {graph.resolve("Luax::VM")} <= graph.links(runtime),
            "Luax::Runtime must use the Host, Bundle, and VM components")
    require(public <= graph.links(runtime, "INTERFACE_LINK_LIBRARIES"),
            "Luax::Runtime must expose its Host and Bundle dependencies")
    reject_compilation_dependencies(graph, runtime, runtime_allowed=True)
    require("LUAX_PRODUCTION_RUNTIME=1" in graph.values(runtime, "COMPILE_DEFINITIONS"),
            "production Runtime does not select the production implementation")
    require("LUAX_DEVELOPMENT_RUNTIME=1" not in graph.values(runtime, "COMPILE_DEFINITIONS"),
            "production Runtime selects the development implementation")
    require(public | {graph.resolve("Luax::Compiler")} <= graph.links(development),
            "DevelopmentRuntime must explicitly own trusted source compilation")
    require("LUAX_DEVELOPMENT_RUNTIME=1" in graph.values(development, "COMPILE_DEFINITIONS") and
            "LUAX_DEVELOPMENT_RUNTIME=1" in graph.values(development, "INTERFACE_COMPILE_DEFINITIONS"),
            "DevelopmentRuntime mode is not propagated to its consumers")
    consumer = graph.resolve("luax_production_bundle_contract")
    require(graph.targets[consumer].get("TYPE") == "EXECUTABLE", "production contract must be executable")
    require_source(graph, consumer, "tests/internal/luax_production_bundle_contract.cpp")
    expected = public | {runtime, graph.resolve("Luax::VM")}
    require(graph.links(consumer) == expected, "production contract must link exactly Runtime/VM/Host/Bundle")
    reject_compilation_dependencies(graph, consumer, runtime_allowed=True)
