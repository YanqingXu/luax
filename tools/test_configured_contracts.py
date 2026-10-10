"""配置语义门禁接受等价构建表达，并拒绝失效的链接/注册/负编译证据。"""

from __future__ import annotations

import copy
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from configured_contracts import ConfiguredContracts
from verify_bind_component_contract import BIND_CONTRACTS, verify_configured_contracts
from verify_m5_vm_compiler_separation import verify_target_graph
from verify_m5_bounded_bytecode_verifier import verify_configured_contracts as verify_bounded_configuration
from verify_m5_bundle_manifest import verify_configured_contracts as verify_bundle_configuration


def fixture(root: Path) -> tuple[dict, dict]:
    components = ("Common", "Ast", "Bytecode", "Bundle", "VM", "Compiler", "Host", "Runtime", "DevelopmentRuntime", "Bind")
    aliases = {f"Luax::{role}": f"private_{role}" for role in components}
    targets = {}
    for role in components:
        name = aliases[f"Luax::{role}"]
        targets[name] = {"TYPE": "INTERFACE_LIBRARY" if role == "Bind" else "STATIC_LIBRARY",
                         "EXPORT_NAME": role, "SOURCE_DIR": str(root),
                         "SOURCES": [] if role == "Bind" else [f"src/{role.lower()}/implementation.cpp"],
                         "LINK_LIBRARIES": [], "INTERFACE_LINK_LIBRARIES": [],
                         "FILE": str(root / "output" / (name + ".lib"))}
    targets[aliases["Luax::Bytecode"]]["SOURCES"] = ["src/bytecode/opcode.cpp"]
    targets[aliases["Luax::VM"]]["SOURCES"].append("src/runtime/bytecode_verifier.cpp")
    targets[aliases["Luax::Bundle"]]["SOURCES"] = ["src/bundle/manifest.cpp"]
    targets[aliases["Luax::Bundle"]]["LINK_LIBRARIES"] = ["Luax::Common"]
    targets[aliases["Luax::VM"]]["LINK_LIBRARIES"] = ["Luax::Common", "Luax::Bytecode", "Luax::Host"]
    targets[aliases["Luax::Compiler"]]["LINK_LIBRARIES"] = ["Luax::Common", "Luax::Ast", "Luax::Bytecode", "Luax::VM"]
    targets[aliases["Luax::Bind"]]["INTERFACE_LINK_LIBRARIES"] = ["Luax::Host"]
    tests, negatives, artifacts = [], [], []
    def test(name: str, command: list[str], labels: list[str]) -> None:
        tests.append({"name": name, "command": command, "properties": [{"name": "LABELS", "value": labels}]})
    for suffix, (artifact, extra_links, fixtures) in BIND_CONTRACTS.items():
        name = f"luax_bind_{suffix}_contract"
        filename = str(root / "output" / (name + ".exe"))
        targets[name] = {"TYPE": "EXECUTABLE", "SOURCE_DIR": str(root),
                         "SOURCES": [f"tests/contract/{name}.cpp"],
                         "LINK_LIBRARIES": ["Luax::Bind", *extra_links], "FILE": filename}
        test(name, [filename], ["bind", "api-contract", "sanitizer-contract"])
        artifacts += ["--artifact", artifact + "=" + filename]
        for source in fixtures:
            path = root / "tests/contract/compile_fail" / source
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("// negative fixture\n", encoding="utf-8")
            negatives.append({"name": "luax_" + path.stem, "source": str(path), "compiled": False, "phase": "compile"})
    name = "luax_vm_compiler_separation_contract"
    filename = str(root / "output" / (name + ".exe"))
    targets[name] = {"TYPE": "EXECUTABLE", "SOURCE_DIR": str(root),
                     "SOURCES": [f"tests/internal/{name}.cpp"], "LINK_LIBRARIES": ["Luax::VM"], "FILE": filename}
    test(name, [filename], ["lux-501", "compiler-separation"])
    test("luax_m5_vm_compiler_separation_architecture_contract",
         [sys.executable, str(root / "tools/verify_m5_vm_compiler_separation.py")], ["lux-501", "compiler-separation"])
    for name, directory, dependency, label, script in (
        ("luax_bounded_bytecode_verifier_contract", "internal", "Luax::VM", "lux-502", "verify_m5_bounded_bytecode_verifier"),
        ("luax_bundle_manifest_contract", "contract", "Luax::Bundle", "lux-504", "verify_m5_bundle_manifest"),
    ):
        filename = str(root / "output" / (name + ".exe"))
        targets[name] = {"TYPE": "EXECUTABLE", "SOURCE_DIR": str(root), "SOURCES": [f"tests/{directory}/{name}.cpp"],
                         "LINK_LIBRARIES": [dependency], "FILE": filename}
        test(name, [filename], [label, "sanitizer-contract"])
        architecture = "luax_m5_" + script.removeprefix("verify_m5_") + "_architecture_contract"
        test(architecture, [sys.executable, str(root / "tools" / (script + ".py"))], [label])
    artifacts += ["--artifact", "bundle=" + targets[aliases["Luax::Bundle"]]["FILE"]]
    test("luax_product_symbol_contract", [sys.executable, str(root / "tools/verify_luax_product_symbols.py"), *artifacts], [])
    test("cmake_package_consumer", ["cmake", f"-DPROJECT_SOURCE_DIR={root.as_posix()}", "-P",
                                    str(root / "tests/packaging/verify_package.cmake")], ["package"])
    return {"schema": 1, "sourceRoot": str(root), "toolsEnabled": True,
            "aliases": aliases, "targets": targets, "compileFailures": negatives, "compileControlPassed": True}, {"tests": tests}


class ConfiguredContractTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()
        self.graph, self.inventory = fixture(self.root)

    def configured(self) -> ConfiguredContracts:
        return ConfiguredContracts(self.root, self.graph, self.inventory)

    def test_reviewed_graph_without_cmake_text_and_private_target_names_is_accepted(self) -> None:
        self.assertFalse((self.root / "CMakeLists.txt").exists())
        verify_target_graph(self.configured())
        verify_configured_contracts(self.configured())
        verify_bounded_configuration(self.configured())
        verify_bundle_configuration(self.configured())

    def test_vm_rejects_direct_transitive_and_alias_compiler_dependencies(self) -> None:
        for dependency in ("Luax::Compiler", "helper", "Private::Helper"):
            with self.subTest(dependency=dependency):
                graph = copy.deepcopy(self.graph)
                graph["aliases"]["Private::Helper"] = "helper"
                graph["targets"]["helper"] = {"TYPE": "INTERFACE_LIBRARY", "INTERFACE_LINK_LIBRARIES": ["Luax::Compiler"]}
                graph["targets"]["private_VM"]["LINK_LIBRARIES"].append(dependency)
                with self.assertRaisesRegex(RuntimeError, "links backward"):
                    verify_target_graph(ConfiguredContracts(self.root, graph, self.inventory))

    def test_vm_rejects_compiler_sources_hidden_in_helpers(self) -> None:
        self.graph["targets"]["helper"] = {"TYPE": "STATIC_LIBRARY", "SOURCE_DIR": str(self.root),
                                            "SOURCES": ["src/compiler/hidden.cpp"]}
        self.graph["targets"]["private_VM"]["LINK_LIBRARIES"].append("helper")
        with self.assertRaisesRegex(RuntimeError, "forbidden source"):
            verify_target_graph(self.configured())

    def test_vm_retains_opcode_ownership_and_compiler_forward_dependencies(self) -> None:
        for target, property_name, value, message in (
            ("private_Bytecode", "SOURCES", [], "physically own"),
            ("private_Compiler", "LINK_LIBRARIES", [], "one-way direction"),
            ("luax_vm_compiler_separation_contract", "LINK_LIBRARIES", ["Luax::VM", "Luax::Compiler"], "wrong direct dependencies"),
        ):
            with self.subTest(target=target):
                graph = copy.deepcopy(self.graph)
                graph["targets"][target][property_name] = value
                with self.assertRaisesRegex(RuntimeError, message):
                    verify_target_graph(ConfiguredContracts(self.root, graph, self.inventory))

    def test_bind_type_export_source_and_host_only_dependency_are_preserved(self) -> None:
        for field, value, message in (("TYPE", "STATIC_LIBRARY", "INTERFACE"), ("EXPORT_NAME", "Other", "exported"),
                                      ("SOURCES", ["src/bind/runtime.cpp"], "runtime implementation"),
                                      ("INTERFACE_LINK_LIBRARIES", ["Luax::Host", "Luax::VM"], "Host-only")):
            with self.subTest(field=field):
                graph = copy.deepcopy(self.graph)
                graph["targets"]["private_Bind"][field] = value
                with self.assertRaisesRegex(RuntimeError, message):
                    verify_configured_contracts(ConfiguredContracts(self.root, graph, self.inventory))

    def test_bind_rejects_transitive_sol2_dependency(self) -> None:
        self.graph["targets"]["sol2_runtime"] = {"TYPE": "INTERFACE_LIBRARY"}
        self.graph["targets"]["private_Host"]["LINK_LIBRARIES"].append("sol2_runtime")
        with self.assertRaisesRegex(RuntimeError, "sol2 dependency"):
            verify_configured_contracts(self.configured())

    def test_registration_must_be_unique_enabled_and_execute_the_real_target(self) -> None:
        for mutation, message in (("duplicate", "one CTest"), ("disabled", "remain enabled"),
                                  ("command", "native target"), ("labels", "labels are missing")):
            with self.subTest(mutation=mutation):
                inventory = copy.deepcopy(self.inventory)
                test = inventory["tests"][0]
                if mutation == "duplicate": inventory["tests"].append(test)
                if mutation == "disabled": test["properties"].append({"name": "DISABLED", "value": True})
                if mutation == "command": test["command"] = ["fake-success.exe"]
                if mutation == "labels": test["properties"] = []
                with self.assertRaisesRegex(RuntimeError, message):
                    verify_configured_contracts(ConfiguredContracts(self.root, self.graph, inventory))

    def test_negative_compile_must_exist_execute_and_fail_exactly_once(self) -> None:
        for mutation in ("missing", "compiled", "duplicate", "wrong_source"):
            with self.subTest(mutation=mutation):
                graph = copy.deepcopy(self.graph)
                if mutation == "missing": graph["compileFailures"].pop(0)
                if mutation == "compiled": graph["compileFailures"][0]["compiled"] = True
                if mutation == "duplicate": graph["compileFailures"].append(graph["compileFailures"][0])
                if mutation == "wrong_source": graph["compileFailures"][0]["source"] = str(self.root / "unused.cpp")
                with self.assertRaisesRegex(RuntimeError, "executed and rejected"):
                    verify_configured_contracts(ConfiguredContracts(self.root, graph, self.inventory))

    def test_symbol_probe_and_installed_consumer_cannot_be_replaced_by_comments(self) -> None:
        for name in ("luax_product_symbol_contract", "cmake_package_consumer"):
            with self.subTest(name=name):
                inventory = copy.deepcopy(self.inventory)
                next(test for test in inventory["tests"] if test["name"] == name)["command"] = ["fake-success"]
                with self.assertRaises(RuntimeError):
                    verify_configured_contracts(ConfiguredContracts(self.root, self.graph, inventory))

    def test_symbol_artifact_must_point_to_the_configured_binary(self) -> None:
        test = next(test for test in self.inventory["tests"] if test["name"] == "luax_product_symbol_contract")
        test["command"][3] = "bind=unrelated.exe"
        with self.assertRaisesRegex(RuntimeError, "configured artifact"):
            verify_configured_contracts(self.configured())

    def test_verifier_cannot_use_an_echo_command_with_the_right_script_argument(self) -> None:
        test = next(test for test in self.inventory["tests"] if test["name"] ==
                    "luax_m5_vm_compiler_separation_architecture_contract")
        test["command"][0] = "echo"
        with self.assertRaisesRegex(RuntimeError, "Python verifier"):
            verify_target_graph(self.configured())

    def test_unevaluated_or_missing_dependency_records_fail_closed(self) -> None:
        for dependency, message in (("$<$<CONFIG:Release>:Luax::Compiler>", "unevaluated"), ("Private::Unknown", "untracked")):
            with self.subTest(dependency=dependency):
                graph = copy.deepcopy(self.graph)
                graph["targets"]["private_VM"]["LINK_LIBRARIES"].append(dependency)
                with self.assertRaisesRegex(RuntimeError, message):
                    verify_target_graph(ConfiguredContracts(self.root, graph, self.inventory))

    def test_untracked_object_input_fails_closed(self) -> None:
        self.graph["targets"]["private_VM"]["SOURCES"].append("output/unknown.obj")
        with self.assertRaisesRegex(RuntimeError, "untracked or ambiguous object"):
            verify_target_graph(self.configured())

    def test_header_only_native_source_does_not_count_as_compiled_evidence(self) -> None:
        self.graph["targets"]["luax_bind_surface_contract"]["COMPILED_SOURCES"] = []
        with self.assertRaisesRegex(RuntimeError, "reviewed source"):
            verify_configured_contracts(self.configured())

    def test_negative_compile_requires_its_successful_control_and_compilation_phase(self) -> None:
        for mutation in ("control", "phase"):
            with self.subTest(mutation=mutation):
                graph = copy.deepcopy(self.graph)
                if mutation == "control": graph["compileControlPassed"] = False
                else: graph["compileFailures"][0]["phase"] = "link"
                with self.assertRaises(RuntimeError):
                    verify_configured_contracts(ConfiguredContracts(self.root, graph, self.inventory))

    def test_bounded_verifier_and_bundle_registration_keep_source_and_link_boundaries(self) -> None:
        for gate, target, field, value in (
            (verify_bounded_configuration, "luax_bounded_bytecode_verifier_contract", "LINK_LIBRARIES", ["Luax::Compiler"]),
            (verify_bounded_configuration, "private_VM", "SOURCES", []),
            (verify_bundle_configuration, "private_Bundle", "LINK_LIBRARIES", ["Luax::VM"]),
            (verify_bundle_configuration, "luax_bundle_manifest_contract", "SOURCES", []),
        ):
            with self.subTest(target=target):
                graph = copy.deepcopy(self.graph)
                graph["targets"][target][field] = value
                with self.assertRaises(RuntimeError):
                    gate(ConfiguredContracts(self.root, graph, self.inventory))


class NativeRegistrationFixtureTests(unittest.TestCase):
    def test_helper_preserves_actual_ctest_and_target_properties(self) -> None:
        cmake, ctest = shutil.which("cmake"), shutil.which("ctest")
        if not cmake or not ctest or not shutil.which("ninja"):
            self.skipTest("CMake, CTest and Ninja are needed for configured helper fixtures")
        modules = Path(__file__).resolve().parents[1] / "cmake"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "probe.cpp").write_text("// no build needed\n", encoding="utf-8")
            (root / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(Fixture LANGUAGES NONE)\n"
                'set(CMAKE_CXX_LINK_EXECUTABLE "<CMAKE_COMMAND> -E true")\n'
                'set(CMAKE_CXX_ARCHIVE_CREATE "<CMAKE_COMMAND> -E true")\n'
                'set(CMAKE_CXX_ARCHIVE_FINISH "<CMAKE_COMMAND> -E true")\n'
                f'include("{modules.as_posix()}/LuaxContractTests.cmake")\n'
                f'include("{modules.as_posix()}/LuaxFacadeTargetGraph.cmake")\n'
                "function(lua_configure_target_warnings target)\n"
                '  set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX)\nendfunction()\n'
                "function(lua_configure_runtime_stack target)\n"
                "  target_compile_definitions(${target} PRIVATE STACK_CONTRACT)\nendfunction()\n"
                "enable_testing()\nadd_library(host INTERFACE)\nadd_library(Luax::Host ALIAS host)\n"
                'luax_add_native_contract(probe SOURCES probe.cpp LINK Luax::Host LABELS "boundary;quality" TIMEOUT 17 RUNTIME_STACK)\n'
                'luax_write_facade_target_graph("${CMAKE_CURRENT_BINARY_DIR}/graph-$<CONFIG>.json")\n', encoding="utf-8")
            build = root / "build"
            subprocess.run([cmake, "-G", "Ninja", "-S", str(root), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release"],
                           capture_output=True, text=True, check=True)
            graph = json.loads((build / "graph-Release.json").read_text(encoding="utf-8"))
            # CTest omits a native command from its JSON while the artifact is absent.
            # This fixture verifies registration without compiling or executing it.
            artifact = Path(graph["targets"]["probe"]["FILE"])
            artifact.parent.mkdir(parents=True, exist_ok=True)
            artifact.touch()
            result = subprocess.run([ctest, "--test-dir", str(build), "--show-only=json-v1"],
                                    capture_output=True, text=True, check=True)
            inventory = json.loads(result.stdout)
            configured = ConfiguredContracts(root, graph, inventory)
            configured.native("probe", "probe.cpp", ("Luax::Host",), ("boundary", "quality"))
            properties = {prop["name"]: prop["value"] for prop in inventory["tests"][0]["properties"]}
            self.assertEqual(properties["TIMEOUT"], 17)
            self.assertEqual(graph["targets"]["probe"]["COMPILE_DEFINITIONS"], ["STACK_CONTRACT"])

    def test_compile_failure_probe_cannot_pass_due_to_unresolved_runtime_symbols(self) -> None:
        cmake = shutil.which("cmake")
        if not cmake or not shutil.which("ninja") or not any(shutil.which(tool) for tool in ("cl", "clang++", "g++")):
            self.skipTest("CMake, Ninja and a configured C++ compiler are needed for compile probes")
        modules = Path(__file__).resolve().parents[1] / "cmake"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            probes = root / "tests/contract/compile_fail"
            probes.mkdir(parents=True)
            (probes / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(luax_unsafe_handle LANGUAGES CXX)\n"
                "add_library(luax_compile_contract_control STATIC control.cpp)\n"
                "add_library(luax_probe STATIC probe.cpp)\n", encoding="utf-8")
            (root / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(CompileFixture LANGUAGES CXX)\n"
                f'include("{modules.as_posix()}/LuaxContractTests.cmake")\n'
                f'include("{modules.as_posix()}/LuaxFacadeTargetGraph.cmake")\n'
                'luax_expect_compile_failure(PROBE_COMPILES probe-build probe.cpp "Probe unexpectedly compiled")\n'
                'luax_write_facade_target_graph("${CMAKE_CURRENT_BINARY_DIR}/graph.json")\n', encoding="utf-8")
            allowed = "extern int unresolvedRuntime(); int allowed() { return unresolvedRuntime(); }\n"
            (probes / "control.cpp").write_text(allowed, encoding="utf-8")
            cases = (("rejected", "int invalid = ;\n", True), ("accepted", allowed, False))
            for name, source, expected in cases:
                with self.subTest(name=name):
                    (probes / "probe.cpp").write_text(source, encoding="utf-8")
                    build = root / name
                    result = subprocess.run([cmake, "-G", "Ninja", "-S", str(root), "-B", str(build)],
                                            capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)
                    self.assertEqual(result.returncode == 0, expected, result.stdout + result.stderr)
                    if expected:
                        graph = json.loads((build / "graph.json").read_text(encoding="utf-8"))
                        self.assertIs(graph["compileControlPassed"], True)
                        self.assertEqual(graph["compileFailures"][0]["phase"], "compile")
                        self.assertIs(graph["compileFailures"][0]["compiled"], False)
                    else:
                        self.assertIn("Probe unexpectedly compiled", result.stdout + result.stderr)
            (probes / "control.cpp").write_text("int invalidControl = ;\n", encoding="utf-8")
            result = subprocess.run([cmake, "-G", "Ninja", "-S", str(root), "-B", str(root / "broken-control")],
                                    capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("Public SDK compile control failed", result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
