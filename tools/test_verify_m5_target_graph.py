#!/usr/bin/env python3
"""配置后的编译器与 VM 工具边界回归测试。"""

from __future__ import annotations

from pathlib import Path
import copy
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import verify_m5_deterministic_bytecode_tools as bytecode_gate
from configured_target_graph import TargetGraph
from cmake_evidence import read_cmake_evidence
from test_configured_contracts import ConfiguredContractTests, NativeRegistrationFixtureTests
from m5_target_graph import verify_deterministic_tools, verify_production_runtime, verify_signed_bundle_tool


def graph_fixture(root: Path) -> dict:
    components = ("Common", "Ast", "Bytecode", "Bundle", "VM", "Compiler", "Host", "Runtime",
                  "DevelopmentRuntime", "ToolSupport")
    targets = {
        component: {"TYPE": "STATIC_LIBRARY", "SOURCE_DIR": str(root),
                    "SOURCES": [f"src/{component.lower()}/implementation.cpp"],
                    "LINK_LIBRARIES": [], "INTERFACE_LINK_LIBRARIES": []}
        for component in components
    }
    aliases = {f"Luax::{name}": name for name in components}
    targets["Runtime"].update({
        "LINK_LIBRARIES": ["Host", "Bundle", "VM"], "INTERFACE_LINK_LIBRARIES": ["Host", "Bundle"],
        "COMPILE_DEFINITIONS": ["LUAX_PRODUCTION_RUNTIME=1"],
    })
    targets["DevelopmentRuntime"].update({
        "LINK_LIBRARIES": ["Host", "Bundle", "Compiler"],
        "SOURCES": targets["Runtime"]["SOURCES"] + ["src/luax/development_services.cpp"],
        "COMPILE_DEFINITIONS": ["LUAX_DEVELOPMENT_RUNTIME=1"],
        "INTERFACE_COMPILE_DEFINITIONS": ["LUAX_DEVELOPMENT_RUNTIME=1"],
    })
    targets["Compiler"]["LINK_LIBRARIES"] = ["VM", "Ast"]
    targets["VM"]["LINK_LIBRARIES"] = ["Common", "Host", "Bytecode"]
    targets["ToolSupport"]["LINK_LIBRARIES"] = ["Host"]
    targets["Bundle"]["SOURCES"] = [
        "src/bundle/artifact.cpp", "src/bundle/ed25519.cpp",
        "src/third_party/monocypher/monocypher.cpp", "src/third_party/monocypher/monocypher-ed25519.cpp",
    ]
    for role, output, source, dependencies in (
        ("CompilerTool", "luaxc", "luaxc_main.cpp", ["ToolSupport", "DevelopmentRuntime"]),
        ("BytecodeTool", "luax-bytecode", "luax_bytecode_main.cpp", ["ToolSupport", "VM"]),
        ("BundleTool", "luax-bundle", "luax_bundle_main.cpp", ["ToolSupport", "Bundle", "VM"]),
    ):
        aliases[f"Luax::{role}"] = role
        targets[role] = {
            "TYPE": "EXECUTABLE", "OUTPUT_NAME": output, "SOURCE_DIR": str(root),
            "SOURCES": [f"src/tools/{source}"], "LINK_LIBRARIES": dependencies,
        }
    targets["luax_production_bundle_contract"] = {
        "TYPE": "EXECUTABLE", "SOURCE_DIR": str(root),
        "SOURCES": ["tests/internal/luax_production_bundle_contract.cpp"],
        "LINK_LIBRARIES": ["Runtime", "VM", "Host", "Bundle"],
    }
    return {"schema": 1, "sourceRoot": str(root), "targets": targets, "aliases": aliases, "toolsEnabled": True}


class ToolBoundaryRegressionTests(unittest.TestCase):
    def setUp(self) -> None:
        self.root = Path(__file__).resolve().parents[1]
        self.cmake = read_cmake_evidence(self.root)
        self.real_read = bytecode_gate.read
        self.graph = graph_fixture(self.root)
        self.temp = tempfile.TemporaryDirectory()
        self.graph_path = Path(self.temp.name) / "graph.json"

    def tearDown(self) -> None:
        self.temp.cleanup()

    def verify(self, cmake: str) -> int:
        self.graph_path.write_text(json.dumps(self.graph), encoding="utf-8")
        def read(root: Path, relative: str) -> str:
            return cmake if relative == "CMakeLists.txt" else self.real_read(root, relative)

        with patch.object(bytecode_gate, "read", side_effect=read), \
                patch.object(sys, "argv", ["gate", "--root", str(self.root),
                                           "--target-graph", str(self.graph_path)]), patch("builtins.print"):
            return bytecode_gate.main()

    def test_appended_compiler_dependency_is_rejected(self) -> None:
        changed = self.cmake + "\ntarget_link_libraries(luax_bytecode_tool PRIVATE Luax::Compiler)\n"
        self.graph["targets"]["BytecodeTool"]["LINK_LIBRARIES"].append("Luax::Compiler")
        with self.assertRaisesRegex(RuntimeError, "compiler|compilation"):
            self.verify(changed)

    def test_transitive_compiler_dependency_is_rejected(self) -> None:
        changed = self.cmake + "\n" + "\n".join((
            "add_library(tool_helper INTERFACE)",
            "target_link_libraries(tool_helper INTERFACE Luax::Compiler)",
            "target_link_libraries(luax_bytecode_tool PRIVATE tool_helper)",
        ))
        self.graph["targets"]["tool_helper"] = {
            "TYPE": "INTERFACE_LIBRARY", "INTERFACE_LINK_LIBRARIES": ["Luax::Compiler"],
        }
        self.graph["targets"]["BytecodeTool"]["LINK_LIBRARIES"].append("tool_helper")
        with self.assertRaisesRegex(RuntimeError, "compiler|compilation"):
            self.verify(changed)

    def test_multiline_target_declaration_is_accepted(self) -> None:
        changed = self.cmake.replace(
            "add_executable(luax_compiler_tool src/tools/luaxc_main.cpp)",
            "add_executable(luax_compiler_tool\n    src/tools/luaxc_main.cpp\n)",
        )
        self.assertEqual(self.verify(changed), 0)

    def test_target_declaration_can_move_into_an_included_file(self) -> None:
        changed = self.cmake.replace(
            "add_executable(luax_compiler_tool src/tools/luaxc_main.cpp)", "include(compiler_tool.cmake)")
        self.assertEqual(self.verify(changed), 0)


class M5TargetGraphTests(unittest.TestCase):
    def setUp(self) -> None:
        self.root = Path(__file__).resolve().parents[1]
        self.graph = graph_fixture(self.root)

    def test_reviewed_graph_and_shared_runtime_translation_units_are_accepted(self) -> None:
        verify_deterministic_tools(self.root, self.graph)
        verify_signed_bundle_tool(self.root, self.graph)
        verify_production_runtime(self.root, self.graph)

    def test_vm_tools_reject_every_forbidden_component_at_any_link_depth(self) -> None:
        for role, check in (("BytecodeTool", verify_deterministic_tools), ("BundleTool", verify_signed_bundle_tool)):
            for component in ("Compiler", "Ast", "Runtime", "DevelopmentRuntime"):
                for property_name in ("LINK_LIBRARIES", "INTERFACE_LINK_LIBRARIES"):
                    with self.subTest(tool=role, component=component, property=property_name):
                        graph = copy.deepcopy(self.graph)
                        graph["targets"]["helper"] = {"TYPE": "INTERFACE_LIBRARY", property_name: [f"Luax::{component}"]}
                        graph["aliases"]["Private::Helper"] = "helper"
                        graph["targets"][role]["LINK_LIBRARIES"].append("Private::Helper")
                        with self.assertRaisesRegex(RuntimeError, "compiler-free boundary"):
                            check(self.root, graph)

    def test_compiler_and_ast_sources_cannot_hide_inside_a_vm_only_tool_helper(self) -> None:
        for directory in ("compiler", "ast"):
            with self.subTest(directory=directory):
                graph = copy.deepcopy(self.graph)
                graph["targets"]["helper"] = {
                    "TYPE": "STATIC_LIBRARY", "SOURCES": [f"src/{directory}/new_pass.cpp"],
                }
                graph["targets"]["BytecodeTool"]["LINK_LIBRARIES"].append("helper")
                with self.assertRaisesRegex(RuntimeError, "compiles compiler/Runtime sources"):
                    verify_deterministic_tools(self.root, graph)

    def test_missing_tool_dependency_entrypoint_output_or_executable_is_rejected(self) -> None:
        cases = (("LINK_LIBRARIES", ["ToolSupport"], "required component"),
                 ("SOURCES", ["tests/unrelated.cpp"], "reviewed source"),
                 ("TYPE", "STATIC_LIBRARY", "executable"), ("OUTPUT_NAME", "other", "publish"))
        for field, value, message in cases:
            with self.subTest(field=field):
                graph = copy.deepcopy(self.graph)
                graph["targets"]["BytecodeTool"][field] = value
                with self.assertRaisesRegex(RuntimeError, message):
                    verify_deterministic_tools(self.root, graph)

    def test_bundle_crypto_sources_remain_owned_by_bundle_component(self) -> None:
        self.graph["targets"]["Bundle"]["SOURCES"].pop()
        with self.assertRaisesRegex(RuntimeError, "reviewed source"):
            verify_signed_bundle_tool(self.root, self.graph)

    def test_production_runtime_rejects_transitive_compiler_link(self) -> None:
        self.graph["targets"]["VM"]["INTERFACE_LINK_LIBRARIES"].append("Luax::Compiler")
        with self.assertRaisesRegex(RuntimeError, "compiler-free boundary"):
            verify_production_runtime(self.root, self.graph)

    def test_production_modes_and_native_consumer_links_are_preserved(self) -> None:
        cases = (("Runtime", "COMPILE_DEFINITIONS", [], "production implementation"),
                 ("DevelopmentRuntime", "INTERFACE_COMPILE_DEFINITIONS", [], "propagated"),
                 ("luax_production_bundle_contract", "LINK_LIBRARIES", ["Runtime"], "exactly Runtime"))
        for target, field, value, message in cases:
            with self.subTest(target=target, field=field):
                graph = copy.deepcopy(self.graph)
                graph["targets"][target][field] = value
                with self.assertRaisesRegex(RuntimeError, message):
                    verify_production_runtime(self.root, graph)

    def test_unknown_target_graph_schema_or_checkout_is_rejected(self) -> None:
        for field, value in (("schema", 0), ("sourceRoot", str(self.root / "other"))):
            with self.subTest(field=field):
                graph = dict(self.graph, **{field: value})
                with self.assertRaises(RuntimeError):
                    verify_deterministic_tools(self.root, graph)

    def test_unresolved_configuration_expression_is_rejected(self) -> None:
        self.graph["targets"]["BytecodeTool"]["LINK_LIBRARIES"].append("$<$<CONFIG:Release>:Compiler>")
        with self.assertRaisesRegex(RuntimeError, "unevaluated"):
            verify_deterministic_tools(self.root, self.graph)

    def test_missing_dependency_records_are_not_assumed_to_be_system_libraries(self) -> None:
        for dependency in ("Private::Missing", "untracked_helper", "untracked.lib"):
            with self.subTest(dependency=dependency):
                graph = copy.deepcopy(self.graph)
                graph["targets"]["BytecodeTool"]["LINK_LIBRARIES"].append(dependency)
                with self.assertRaisesRegex(RuntimeError, "untracked link dependency"):
                    verify_deterministic_tools(self.root, graph)

    def test_reviewed_platform_thread_link_items_are_accepted(self) -> None:
        self.graph["targets"]["BytecodeTool"]["LINK_LIBRARIES"].extend(("-pthread", "pthread"))
        verify_deterministic_tools(self.root, self.graph)


class ConfiguredM5GraphTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.cmake = shutil.which("cmake")
        cls.generator = next((name for tool, name in (("ninja", "Ninja"), ("nmake", "NMake Makefiles"),
                                                     ("make", "Unix Makefiles")) if shutil.which(tool)), None)
        if not cls.cmake or not cls.generator:
            raise unittest.SkipTest("CMake and a build generator are needed for configured graph fixtures")

    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.build = self.root / "build"
        self.module = Path(__file__).resolve().parents[1] / "cmake/LuaxFacadeTargetGraph.cmake"

    def tearDown(self) -> None:
        self.temp.cleanup()

    def configure(self, extra: str = "", component_extra: str = "", compile_sources: bool = False) -> dict:
        graph = graph_fixture(self.root)
        lines = []
        for name, record in graph["targets"].items():
            for relative in record["SOURCES"]:
                source = self.root / relative
                source.parent.mkdir(parents=True, exist_ok=True)
                source.write_text("// configured graph fixture\n", encoding="utf-8")
            source_paths = "\n    ".join('"${CMAKE_CURRENT_SOURCE_DIR}/../' + source + '"' for source in record["SOURCES"])
            declaration = "add_executable" if record["TYPE"] == "EXECUTABLE" else "add_library"
            kind = "" if record["TYPE"] == "EXECUTABLE" else " STATIC"
            lines.append(f"{declaration}({name}{kind}\n    {source_paths}\n)")
            lines.append(f"set_target_properties({name} PROPERTIES LINKER_LANGUAGE CXX)")
            if "OUTPUT_NAME" in record:
                lines.append(f'set_target_properties({name} PROPERTIES OUTPUT_NAME "{record["OUTPUT_NAME"]}")')
            alias_kind = "add_executable" if record["TYPE"] == "EXECUTABLE" else "add_library"
            if f"Luax::{name}" in graph["aliases"]:
                lines.append(f"{alias_kind}(Luax::{name} ALIAS {name})")
        for name, record in graph["targets"].items():
            for property_name, keyword in (("LINK_LIBRARIES", "PRIVATE"), ("INTERFACE_LINK_LIBRARIES", "INTERFACE")):
                if record.get(property_name):
                    lines.append(f'target_link_libraries({name} {keyword} {" ".join(record[property_name])})')
            for property_name, keyword in (("COMPILE_DEFINITIONS", "PRIVATE"),
                                            ("INTERFACE_COMPILE_DEFINITIONS", "INTERFACE")):
                if record.get(property_name):
                    lines.append(f'target_compile_definitions({name} {keyword} {" ".join(record[property_name])})')
        prefix = (
            f"cmake_minimum_required(VERSION 3.20)\nproject(ToolGraph LANGUAGES {'CXX' if compile_sources else 'NONE'})\n"
            'set(CMAKE_CXX_ARCHIVE_CREATE "<CMAKE_COMMAND> -E true")\n'
            'set(CMAKE_CXX_ARCHIVE_FINISH "<CMAKE_COMMAND> -E true")\n'
            'set(CMAKE_CXX_LINK_EXECUTABLE "<CMAKE_COMMAND> -E true")\n'
            'set(CMAKE_CXX_COMPILE_OBJECT "<CMAKE_COMMAND> -E true")\n'
            'set(CMAKE_CXX_OUTPUT_EXTENSION ".obj")\n'
            f'include("{self.module.as_posix()}")\nset(LUA_CPP_BUILD_TOOLS ON)\n'
            "add_subdirectory(components)\n" + extra + "\n"
            'luax_write_facade_target_graph("${CMAKE_CURRENT_BINARY_DIR}/graph-$<CONFIG>.json")\n'
        )
        (self.root / "CMakeLists.txt").write_text(prefix, encoding="utf-8")
        components = self.root / "components"
        components.mkdir(exist_ok=True)
        (components / "CMakeLists.txt").write_text("include(targets.cmake)\n", encoding="utf-8")
        (components / "targets.cmake").write_text("\n".join(lines) + "\n" + component_extra, encoding="utf-8")
        result = subprocess.run([self.cmake, "-G", self.generator, "-S", str(self.root), "-B", str(self.build),
                                 "-DCMAKE_BUILD_TYPE=Release"], capture_output=True, text=True,
                                encoding="utf-8", errors="replace", check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return json.loads((self.build / "graph-Release.json").read_text(encoding="utf-8"))

    def test_multiline_and_included_target_definitions_use_configured_properties(self) -> None:
        graph = self.configure()
        verify_deterministic_tools(self.root, graph)
        verify_signed_bundle_tool(self.root, graph)
        verify_production_runtime(self.root, graph)

    def test_appended_direct_and_transitive_compiler_dependencies_are_rejected(self) -> None:
        cases = (
            "target_link_libraries(BytecodeTool PRIVATE Luax::Compiler)",
            "add_library(tool_helper INTERFACE)\n"
            "target_link_libraries(tool_helper INTERFACE Luax::Compiler)\n"
            "target_link_libraries(BytecodeTool PRIVATE tool_helper)",
            "add_library(tool_helper INTERFACE IMPORTED)\n"
            "set_target_properties(tool_helper PROPERTIES INTERFACE_LINK_LIBRARIES Luax::Compiler)\n"
            "add_library(Private::Conditional ALIAS tool_helper)\n"
            'target_link_libraries(BytecodeTool PRIVATE "$<$<CONFIG:Release>:Private::Conditional>")',
        )
        for extra in cases:
            with self.subTest(extra=extra):
                graph = self.configure(extra)
                with self.assertRaisesRegex(RuntimeError, "compiler-free boundary"):
                    verify_deterministic_tools(self.root, graph)

    def test_inactive_configuration_link_does_not_contaminate_release(self) -> None:
        graph = self.configure('target_link_libraries(BytecodeTool PRIVATE "$<$<CONFIG:Debug>:Luax::Compiler>")')
        verify_deterministic_tools(self.root, graph)

    def test_interface_aliases_and_directory_markers_are_resolved(self) -> None:
        graph = self.configure(
            "add_library(helper INTERFACE)\nadd_library(Private::Helper ALIAS helper)\n"
            "target_link_libraries(helper INTERFACE Luax::VM)\n"
            "target_link_libraries(BytecodeTool PRIVATE Private::Helper)"
        )
        verify_deterministic_tools(self.root, graph)
        self.assertIn("helper", TargetGraph(self.root, graph).dependencies("Luax::BytecodeTool"))

    def test_invisible_scoped_imported_helpers_fail_closed(self) -> None:
        for alias in ("Private::Scoped", "plain_scoped_alias", "scoped_helper"):
            with self.subTest(alias=alias):
                declaration = f"add_library({alias} ALIAS scoped_helper)\n" if alias != "scoped_helper" else ""
                graph = self.configure(component_extra=(
                    "add_library(scoped_helper INTERFACE IMPORTED)\n"
                    "set_target_properties(scoped_helper PROPERTIES INTERFACE_LINK_LIBRARIES Luax::Compiler)\n"
                    + declaration + f"target_link_libraries(BytecodeTool PRIVATE {alias})"
                ))
                with self.assertRaisesRegex(RuntimeError, "untracked link dependency"):
                    verify_deterministic_tools(self.root, graph)

    def test_compiler_objects_injected_through_target_sources_are_rejected(self) -> None:
        if not any(shutil.which(tool) for tool in ("cl", "clang++", "g++")):
            self.skipTest("A configured C++ compiler is needed for TARGET_OBJECTS fixtures")
        for consumer in ("VM", "BytecodeTool", "Runtime"):
            with self.subTest(consumer=consumer):
                graph = self.configure(component_extra=(
                    'add_library(injected OBJECT "${CMAKE_SOURCE_DIR}/src/compiler/implementation.cpp")\n'
                    'set_target_properties(injected PROPERTIES LINKER_LANGUAGE CXX)\n'
                    f'target_sources({consumer} PRIVATE "$<TARGET_OBJECTS:injected>")\n'), compile_sources=True)
                self.assertIn("injected", TargetGraph(self.root, graph).dependencies(consumer))
                with self.assertRaisesRegex(RuntimeError, "compiler|Compiler"):
                    if consumer == "Runtime":
                        verify_production_runtime(self.root, graph)
                    else:
                        verify_deterministic_tools(self.root, graph)

    def test_inactive_object_input_does_not_contaminate_release(self) -> None:
        if not any(shutil.which(tool) for tool in ("cl", "clang++", "g++")):
            self.skipTest("A configured C++ compiler is needed for TARGET_OBJECTS fixtures")
        graph = self.configure(component_extra=(
            'add_library(injected OBJECT "${CMAKE_SOURCE_DIR}/src/compiler/implementation.cpp")\n'
            'set_target_properties(injected PROPERTIES LINKER_LANGUAGE CXX)\n'
            'target_sources(VM PRIVATE "$<$<CONFIG:Debug>:$<TARGET_OBJECTS:injected>>")\n'), compile_sources=True)
        self.assertNotIn("injected", TargetGraph(self.root, graph).dependencies("VM"))
        verify_deterministic_tools(self.root, graph)

    def test_header_only_source_cannot_replace_a_compiled_tool_entrypoint(self) -> None:
        graph = self.configure(component_extra=(
            'set_source_files_properties("${CMAKE_SOURCE_DIR}/src/tools/luax_bytecode_main.cpp" PROPERTIES HEADER_FILE_ONLY TRUE)\n'), compile_sources=True)
        self.assertIn((self.root / "src/tools/luax_bytecode_main.cpp").resolve(),
                      {Path(source).resolve() for source in graph["targets"]["BytecodeTool"]["SOURCES"]})
        with self.assertRaisesRegex(RuntimeError, "reviewed source"):
            verify_deterministic_tools(self.root, graph)

    def test_conditional_source_respects_actual_header_only_property(self) -> None:
        graph = self.configure(component_extra=(
            'set_property(TARGET BytecodeTool PROPERTY SOURCES "$<$<CONFIG:Release>:${CMAKE_SOURCE_DIR}/src/tools/luax_bytecode_main.cpp>")\n'
            'set_source_files_properties("${CMAKE_SOURCE_DIR}/src/tools/luax_bytecode_main.cpp" PROPERTIES HEADER_FILE_ONLY TRUE)\n'), compile_sources=True)
        with self.assertRaisesRegex(RuntimeError, "reviewed source"):
            verify_deterministic_tools(self.root, graph)

    def test_explicit_cxx_language_cannot_hide_a_compiler_source_as_header(self) -> None:
        graph = self.configure(component_extra=(
            'file(WRITE "${CMAKE_SOURCE_DIR}/src/compiler/hidden.hpp" "// language fixture\\n")\n'
            'set_source_files_properties("${CMAKE_SOURCE_DIR}/src/compiler/hidden.hpp" PROPERTIES LANGUAGE CXX)\n'
            'add_library(injected STATIC "${CMAKE_SOURCE_DIR}/src/compiler/hidden.hpp")\n'
            'target_link_libraries(BytecodeTool PRIVATE injected)\n'), compile_sources=True)
        self.assertIn((self.root / "src/compiler/hidden.hpp").resolve(), TargetGraph(self.root, graph).sources("injected"))
        with self.assertRaisesRegex(RuntimeError, "compiles compiler/Runtime sources"):
            verify_deterministic_tools(self.root, graph)

    def test_generated_compilation_source_outside_checkout_uses_absolute_file_api_path(self) -> None:
        with tempfile.TemporaryDirectory() as external:
            self.build = Path(external) / "build"
            graph = self.configure(component_extra=(
                'file(WRITE "${CMAKE_BINARY_DIR}/generated.cpp" "// generated fixture\\n")\n'
                'set_source_files_properties("${CMAKE_BINARY_DIR}/generated.cpp" PROPERTIES GENERATED TRUE)\n'
                'target_sources(VM PRIVATE "${CMAKE_BINARY_DIR}/generated.cpp")\n'), compile_sources=True)
            self.assertIn((self.build / "generated.cpp").resolve(), TargetGraph(self.root, graph).sources("VM"))
            verify_deterministic_tools(self.root, graph)


if __name__ == "__main__":
    unittest.main()
