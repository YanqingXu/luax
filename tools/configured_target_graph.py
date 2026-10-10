"""读取已求值的 CMake 目标属性，不依赖 CMake 的具体写法。"""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any
from compiled_source_model import apply_compiled_source_model


# FindThreads 可能直接暴露这些平台链接项，而不是其他目标。
# 其他所有依赖都必须在图中有记录：若将未知名称默认为系统库，
# 就可能隐藏目录作用域的导入目标或别名。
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
        apply_compiled_source_model(self.root, graph)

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
        # CMake 会用作用域标记包装从其他目录添加的依赖。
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
                pending.extend(self.links(current) | self.links(current, "INTERFACE_LINK_LIBRARIES") |
                               self.object_dependencies(current))
            else:
                require(current != "lua_core", f"{target} links the transitional lua_core monolith")
                require(current in PLATFORM_LINK_ITEMS,
                        f"{target} has an untracked link dependency: {current}; "
                        "make imported targets visible to the graph exporter (for example, IMPORTED GLOBAL)")
        return result

    def sources(self, target: str) -> set[Path]:
        target = self.resolve(target)
        directory = Path(self.targets[target].get("SOURCE_DIR", self.root))
        property_name = "COMPILED_SOURCES" if "COMPILED_SOURCES" in self.targets[target] else "SOURCES"
        return {(directory / source).resolve() for source in self.values(target, property_name)
                if (property_name == "COMPILED_SOURCES" and Path(source).suffix.lower() not in (".o", ".obj"))
                or (property_name == "SOURCES" and Path(source).suffix.lower() in (".c", ".cc", ".cpp", ".cxx"))}

    def object_dependencies(self, target: str) -> set[str]:
        target = self.resolve(target)
        record = self.targets[target]
        directory = Path(record.get("SOURCE_DIR", self.root))
        property_name = "COMPILED_SOURCES" if "COMPILED_SOURCES" in record else "SOURCES"
        objects = {(directory / source).resolve() for source in self.values(target, property_name)
                   if Path(source).suffix.lower() in (".o", ".obj")}
        owners: dict[Path, set[str]] = {}
        for name, entry in self.targets.items():
            if entry.get("TYPE") != "OBJECT_LIBRARY":
                continue
            for value in self.values(name, "OBJECTS"):
                path = (Path(entry.get("SOURCE_DIR", self.root)) / value).resolve()
                owners.setdefault(path, set()).add(name)
        dependencies = set()
        for path in objects:
            matches = owners.get(path, set())
            require(len(matches) == 1, f"{target} has an untracked or ambiguous object input: {path}")
            dependencies.update(matches)
        return dependencies


def read_target_graph(path: Path) -> dict[str, Any]:
    return json.loads(path.read_text(encoding="utf-8"))
