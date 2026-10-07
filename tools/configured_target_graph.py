"""Read evaluated CMake target properties without depending on CMake spelling."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any


# FindThreads can expose these platform link items instead of another target.
# All other dependencies need a graph record: silently treating unknown names
# as system libraries would hide directory-scoped imported targets or aliases.
PLATFORM_LINK_ITEMS = {"pthread", "pthreads", "thread", "-pthread", "-lpthread", "-lpthreads", "-lthread"}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


class TargetGraph:
    def __init__(self, root: Path, graph: dict[str, Any]):
        require(graph.get("schema") == 1, "unsupported target graph schema")
        require(Path(graph.get("sourceRoot", "")).resolve() == root.resolve(),
                "target graph belongs to a different source root")
        self.root = root.resolve()
        self.targets = graph.get("targets")
        self.aliases = graph.get("aliases")
        require(isinstance(self.targets, dict) and isinstance(self.aliases, dict),
                "target graph must contain targets and aliases")

    def resolve(self, name: str) -> str:
        target = self.aliases.get(name, name)
        require(target in self.targets, f"{name} configured target or alias is missing")
        return target

    def values(self, target: str, property_name: str) -> set[str]:
        target = self.resolve(target)
        values = self.targets[target].get(property_name, [])
        require(isinstance(values, list) and all(isinstance(value, str) for value in values),
                f"{target} has malformed {property_name}")
        result: set[str] = set()
        for value in values:
            require("$<" not in value, f"{target} has an unevaluated {property_name}: {value}")
            result.update(part for part in value.split(";") if part)
        return result

    def links(self, target: str, property_name: str = "LINK_LIBRARIES") -> set[str]:
        # CMake wraps dependencies added from another directory in scope markers.
        return {self.aliases.get(value, value) for value in self.values(target, property_name)
                if not value.startswith("::@")}

    def dependencies(self, target: str) -> set[str]:
        result: set[str] = set()
        pending = [self.resolve(target)]
        while pending:
            current = pending.pop()
            if current in result:
                continue
            result.add(current)
            if current in self.targets:
                pending.extend(self.links(current) | self.links(current, "INTERFACE_LINK_LIBRARIES"))
            else:
                require(current != "lua_core", f"{target} links the transitional lua_core monolith")
                require(current in PLATFORM_LINK_ITEMS,
                        f"{target} has an untracked link dependency: {current}; "
                        "make imported targets visible to the graph exporter (for example, IMPORTED GLOBAL)")
        return result

    def sources(self, target: str) -> set[Path]:
        target = self.resolve(target)
        directory = Path(self.targets[target].get("SOURCE_DIR", self.root))
        return {(directory / source).resolve() for source in self.values(target, "SOURCES")
                if Path(source).suffix.lower() in (".c", ".cc", ".cpp", ".cxx")}


def read_target_graph(path: Path) -> dict[str, Any]:
    return json.loads(path.read_text(encoding="utf-8"))
