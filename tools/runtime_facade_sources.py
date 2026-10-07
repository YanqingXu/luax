"""Reviewed Runtime implementation ownership shared by architecture gates.

Source scans follow this explicit group when private implementations move.
The configured graph separately proves that every translation unit is compiled
by both Runtime variants; merely adding an unused file cannot satisfy a gate.
"""

from __future__ import annotations

from pathlib import Path
from typing import Any, Callable


RUNTIME_FACADE_SOURCE_PATHS = (
    "src/luax/runtime.cpp",
    "src/luax/runtime_config.cpp",
    "src/luax/runtime_config.hpp",
    "src/luax/runtime_continuation.cpp",
    "src/luax/runtime_continuation.hpp",
    "src/luax/runtime_errors.cpp",
    "src/luax/runtime_errors.hpp",
)

# These native contracts exercise actual allocation attribution, injected
# failures, rollback, delayed destruction, and continuation budget inheritance.
ALLOCATION_CONTRACT_SOURCES = {
    "luax_domain_owned_allocator_contract": "tests/internal/luax_domain_owned_allocator_contract.cpp",
    "luax_gc_allocation_transaction_contract": "tests/internal/luax_gc_allocation_transaction_contract.cpp",
    "luax_hierarchical_memory_contract": "tests/internal/luax_hierarchical_memory_contract.cpp",
    "luax_memory_resource_contract": "tests/contract/luax_memory_resource_contract.cpp",
    "luax_host_namespace_contract": "tests/contract/luax_host_namespace_contract.cpp",
    "luax_structured_continuation_contract": "tests/contract/luax_structured_continuation_contract.cpp",
    "luax_continuation_budget_contract": "tests/contract/luax_continuation_budget_contract.cpp",
}


def read_runtime_facade(root: Path, reader: Callable[[Path, str], str] | None = None) -> str:
    def read_source(root: Path, relative: str) -> str:
        path = root / relative
        if not path.is_file():
            raise RuntimeError(f"missing reviewed Runtime facade source: {relative}")
        return path.read_text(encoding="utf-8")

    read = reader or read_source
    return "\n".join(read(root, relative) for relative in RUNTIME_FACADE_SOURCE_PATHS)


def target_sources(root: Path, target: dict[str, Any]) -> set[Path]:
    directory = Path(target.get("SOURCE_DIR", root))
    values = target.get("SOURCES", [])
    if not isinstance(values, list) or not all(isinstance(value, str) for value in values):
        raise RuntimeError("configured target has malformed SOURCES")
    return {(directory / source).resolve() for value in values for source in value.split(";")}


def verify_runtime_facade_ownership(root: Path, graph: dict[str, Any]) -> None:
    if graph.get("schema") != 1 or Path(graph.get("sourceRoot", "")).resolve() != root.resolve():
        raise RuntimeError("Runtime facade target graph belongs to a different source root or schema")
    targets = graph.get("targets", {})
    aliases = graph.get("aliases", {})
    expected = {(root / relative).resolve() for relative in RUNTIME_FACADE_SOURCE_PATHS
                if Path(relative).suffix == ".cpp"}
    for component in ("Runtime", "DevelopmentRuntime"):
        name = aliases.get(f"Luax::{component}")
        target = targets.get(name, {})
        if target.get("TYPE") != "STATIC_LIBRARY":
            raise RuntimeError(f"Luax::{component} facade owner is missing or is not a static library")
        missing = expected - target_sources(root, target)
        if missing:
            raise RuntimeError(f"Luax::{component} does not compile reviewed facade sources: {sorted(map(str, missing))}")


def verify_allocation_contract_registration(root: Path, graph: dict[str, Any], tests: dict[str, Any]) -> None:
    verify_runtime_facade_ownership(root, graph)
    targets = graph["targets"]
    registered = tests.get("tests")
    if not isinstance(registered, list):
        raise RuntimeError("configured CTest inventory has no tests")
    for name, relative in ALLOCATION_CONTRACT_SOURCES.items():
        target = targets.get(name, {})
        if target.get("TYPE") != "EXECUTABLE" or (root / relative).resolve() not in target_sources(root, target):
            raise RuntimeError(f"allocation behavior contract must compile its reviewed source: {name}: {relative}")
        matches = [test for test in registered if test.get("name") == name]
        if len(matches) != 1:
            raise RuntimeError(f"allocation behavior contract must have one CTest registration: {name}")
        properties = {prop["name"]: prop.get("value") for prop in matches[0].get("properties", [])}
        if properties.get("DISABLED"):
            raise RuntimeError(f"allocation behavior CTest must remain enabled: {name}")
        command = matches[0].get("command", [])
        if (not isinstance(command, list) or len(command) != 1 or not isinstance(command[0], str)
                or Path(command[0]).name not in (name, name + ".exe")):
            raise RuntimeError(f"allocation behavior CTest must execute its native target: {name}")
