"""检查实际配置的目标、CTest 命令和已执行的负向编译合同。"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from typing import Any

from configured_target_graph import TargetGraph, read_target_graph, require


def add_configuration_arguments(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--target-graph", type=Path, required=True)
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--config", default="Release")
    parser.add_argument("--ctest", default="ctest")


class ConfiguredContracts:
    def __init__(self, root: Path, graph: dict[str, Any], inventory: dict[str, Any]):
        self.root = root.resolve()
        self.graph = TargetGraph(self.root, graph)
        self.data = graph
        self.tests = inventory.get("tests")
        require(isinstance(self.tests, list), "configured CTest inventory has no tests")

    @classmethod
    def from_arguments(cls, root: Path, args: argparse.Namespace) -> ConfiguredContracts:
        command = [args.ctest, "--test-dir", str(args.build_dir or args.target_graph.parent),
                   "-C", args.config, "--show-only=json-v1"]
        result = subprocess.run(command, capture_output=True, text=True, check=True)
        return cls(root, read_target_graph(args.target_graph), json.loads(result.stdout))

    def test(self, name: str, labels: tuple[str, ...] = ()) -> dict[str, Any]:
        matches = [test for test in self.tests if test.get("name") == name]
        require(len(matches) == 1, f"contract must have one CTest registration: {name}")
        test = matches[0]
        properties = {prop["name"]: prop.get("value") for prop in test.get("properties", [])}
        require(not properties.get("DISABLED"), f"CTest contract must remain enabled: {name}")
        require(set(labels) <= set(properties.get("LABELS", [])), f"CTest labels are missing: {name}: {labels}")
        command = test.get("command")
        require(isinstance(command, list) and command and all(isinstance(item, str) for item in command),
                f"CTest contract has no executable command: {name}")
        return test

    def target_file(self, target: str) -> Path:
        name = self.graph.resolve(target)
        filename = self.graph.targets[name].get("FILE")
        require(isinstance(filename, str) and filename and "$<" not in filename,
                f"configured target has no evaluated artifact: {target}")
        return Path(filename).resolve()

    def native(self, name: str, source: str, links: tuple[str, ...] | None = None,
               labels: tuple[str, ...] = ()) -> None:
        target = self.graph.targets.get(name, {})
        require(target.get("TYPE") == "EXECUTABLE", f"native contract target is missing: {name}")
        require((self.root / source).resolve() in self.graph.sources(name),
                f"native contract must compile its reviewed source: {name}: {source}")
        if links is not None:
            expected = {self.graph.resolve(link) for link in links}
            require(self.graph.links(name) == expected, f"native contract has wrong direct dependencies: {name}")
        command = self.test(name, labels)["command"]
        require(len(command) == 1 and Path(command[0]).resolve() == self.target_file(name),
                f"CTest must execute its native target: {name}")

    def python(self, name: str, script: str, labels: tuple[str, ...] = ()) -> None:
        command = self.test(name, labels)["command"]
        require(len(command) >= 2 and Path(command[0]).resolve() == Path(sys.executable).resolve()
                and Path(command[1]).resolve() == (self.root / script).resolve(),
                f"CTest must execute its reviewed Python verifier: {name}")

    def negatives(self, fixtures: tuple[str, ...]) -> None:
        require(self.data.get("compileControlPassed") is True,
                "negative compile contracts require a successful public SDK compile control")
        records = self.data.get("compileFailures")
        require(isinstance(records, list), "configured graph has no executed negative compile contracts")
        for fixture in fixtures:
            expected = (self.root / "tests/contract/compile_fail" / fixture).resolve()
            matches = [record for record in records if Path(record.get("source", "")).resolve() == expected]
            require(len(matches) == 1 and matches[0].get("compiled") is False and matches[0].get("phase") == "compile",
                    f"negative compile contract must have executed and rejected its fixture: {fixture}")
            require(expected.is_file(), f"negative compile fixture is missing: {fixture}")

    def symbols(self, artifacts: dict[str, str]) -> None:
        if not self.data.get("toolsEnabled"):
            return
        command = self.test("luax_product_symbol_contract")["command"]
        require(len(command) >= 2 and Path(command[0]).resolve() == Path(sys.executable).resolve()
                and Path(command[1]).resolve() ==
                (self.root / "tools/verify_luax_product_symbols.py").resolve(),
                "product symbol CTest must execute the reviewed symbol verifier")
        values = [command[index + 1] for index, value in enumerate(command[:-1]) if value == "--artifact"]
        for role, target in artifacts.items():
            expected = self.target_file(target)
            matches = [value.split("=", 1)[1] for value in values if value.startswith(role + "=")]
            require(len(matches) == 1 and Path(matches[0]).resolve() == expected,
                    f"product symbol CTest must inspect its configured artifact: {role}: {target}")

    def packaging(self) -> None:
        command = self.test("cmake_package_consumer", ("package",))["command"]
        expected = (self.root / "tests/packaging/verify_package.cmake").resolve()
        require(Path(command[0]).name.lower() in ("cmake", "cmake.exe")
                and "-P" in command and command.index("-P") + 1 < len(command)
                and Path(command[command.index("-P") + 1]).resolve() == expected,
                "package CTest must execute the installed SDK consumer verifier")
        require(f"-DPROJECT_SOURCE_DIR={self.root.as_posix()}" in [item.replace("\\", "/") for item in command],
                "package CTest must use this source checkout")
