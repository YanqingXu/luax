"""以 CMake File API 的 compile groups 证明配置后实际编译的源码。"""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any


def apply_compiled_source_model(root: Path, graph: dict[str, Any]) -> None:
    model = graph.get("compiledSourceModel")
    if model is None:
        return  # 旧的人工测试夹具不含生成器证据。
    if not isinstance(model, dict):
        raise RuntimeError("configured graph has malformed compiled source model")
    build = Path(model.get("buildRoot", "")).resolve()
    reply = build / ".cmake/api/v1/reply"
    indexes = sorted(reply.glob("index-*.json"), key=lambda path: path.stat().st_mtime_ns, reverse=True)
    if not indexes:
        raise RuntimeError("CMake File API compiled source reply is missing; reconfigure the build")
    index = json.loads(indexes[0].read_text(encoding="utf-8"))
    codemodel_reply = index.get("reply", {}).get("codemodel-v2", {})
    filename = codemodel_reply.get("jsonFile")
    if not isinstance(filename, str):
        raise RuntimeError("CMake File API codemodel v2 reply is missing")
    codemodel = json.loads((reply / filename).read_text(encoding="utf-8"))
    paths = codemodel.get("paths", {})
    if Path(paths.get("source", "")).resolve() != root.resolve() or Path(paths.get("build", "")).resolve() != build:
        raise RuntimeError("CMake compiled source model belongs to a different checkout or build")
    configurations = [entry for entry in codemodel.get("configurations", [])
                      if entry.get("name") == model.get("configuration")]
    if len(configurations) != 1:
        raise RuntimeError("CMake compiled source configuration is missing or ambiguous")
    compiled = {}
    for entry in configurations[0].get("targets", []):
        target = json.loads((reply / entry["jsonFile"]).read_text(encoding="utf-8"))
        groups = target.get("compileGroups", [])
        sources = []
        for source in target.get("sources", []):
            # File API paths are source-root relative, or absolute outside it;
            # generated files outside the checkout therefore remain absolute.
            path = (root / source["path"]).resolve()
            group = source.get("compileGroupIndex")
            # CMake supplies compileGroupIndex only for an actual translation unit,
            # including nonstandard extensions explicitly marked LANGUAGE CXX.
            if group is not None:
                if type(group) is not int or not 0 <= group < len(groups):
                    raise RuntimeError(f"CMake source has an invalid compile group: {entry['name']}: {path}")
                if groups[group].get("language") in ("C", "CXX"):
                    sources.append(str(path))
            elif path.suffix.lower() in (".o", ".obj"):
                sources.append(str(path))  # opaque object inputs retain their owner edge
        compiled[entry["name"]] = sources
    for name, target in graph["targets"].items():
        target["COMPILED_SOURCES"] = compiled.get(name, [])
