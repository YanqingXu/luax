#!/usr/bin/env python3
"""实际接口边界及无害重组的回归测试。"""

from __future__ import annotations

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import verify_m1_facade_contract as verifier
import verify_m3_host_function_contract as host_verifier
import verify_m6_continuation_race as race_verifier
import verify_m5_bundle_manifest as bundle_verifier


def graph_fixture(root: Path) -> dict:
    components = ("Common", "Ast", "Bytecode", "Bundle", "VM", "Compiler", "Host", "Runtime",
                  "DevelopmentRuntime", "Bind")
    aliases = {f"Luax::{component}": f"component_{component}" for component in components}
    targets = {
        target: {
            "TYPE": "INTERFACE_LIBRARY" if component == "Bind" else "STATIC_LIBRARY",
            "SOURCE_DIR": str(root),
            "EXPORT_NAME": component,
            "SOURCES": [] if component == "Bind" else [f"src/{component.lower()}/implementation.cpp"],
            "LINK_LIBRARIES": [],
            "INTERFACE_LINK_LIBRARIES": [],
        }
        for component, target in ((component, aliases[f"Luax::{component}"]) for component in components)
    }
    targets[aliases["Luax::Runtime"]]["LINK_LIBRARIES"] = [aliases[f"Luax::{component}"]
                                                          for component in ("Host", "Bundle", "VM")]
    targets[aliases["Luax::Runtime"]]["INTERFACE_LINK_LIBRARIES"] = [aliases[f"Luax::{component}"]
                                                                    for component in ("Host", "Bundle")]
    targets[aliases["Luax::DevelopmentRuntime"]]["LINK_LIBRARIES"] = [aliases["Luax::Compiler"]]
    return {"schema": 1, "sourceRoot": str(root), "toolsEnabled": False,
            "aliases": aliases, "targets": targets}


class FacadeGraphTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.graph = graph_fixture(self.root)

    def tearDown(self) -> None:
        self.temp.cleanup()

    def target(self, component: str) -> dict:
        return self.graph["targets"][self.graph["aliases"][f"Luax::{component}"]]

    def verify(self) -> None:
        verifier.verify_target_graph(self.root, self.graph)

    def enable_cli(self, text: str) -> None:
        self.graph["toolsEnabled"] = True
        self.graph["aliases"]["Luax::CLI"] = "renamed_cli"
        (self.root / "renamed_cli.cpp").write_text(text, encoding="utf-8")
        self.graph["targets"]["renamed_cli"] = {
            "TYPE": "EXECUTABLE", "LINK_LIBRARIES": ["Luax::DevelopmentRuntime"],
            "SOURCE_DIR": str(self.root), "SOURCES": ["renamed_cli.cpp"],
        }

    def test_valid_graph_without_cmake_text_or_runtime_file(self) -> None:
        self.assertFalse((self.root / "CMakeLists.txt").exists())
        self.assertFalse((self.root / "src/luax/runtime.cpp").exists())
        self.verify()

    def test_split_runtime_and_host_sources_and_shared_development_facade(self) -> None:
        self.target("Runtime")["SOURCES"] = ["src/luax/runtime_execution.cpp", "src/luax/runtime_debugger.cpp"]
        self.target("Host")["SOURCES"] = ["src/luax/host_registry.cpp", "src/luax/host_catalog.cpp"]
        self.target("DevelopmentRuntime")["SOURCES"] = list(self.target("Runtime")["SOURCES"])
        self.verify()

    def test_aliases_and_export_names_allow_private_target_renaming(self) -> None:
        self.verify()  # 夹具有意不使用 luax_<component> 目标名。

    def test_missing_alias_wrong_kind_and_export_name_are_rejected(self) -> None:
        for field, value, message in (("TYPE", "SHARED_LIBRARY", "wrong target kind"),
                                      ("EXPORT_NAME", "LegacyRuntime", "wrong installed export name")):
            with self.subTest(field=field):
                original = self.target("Runtime")[field]
                self.target("Runtime")[field] = value
                with self.assertRaisesRegex(RuntimeError, message):
                    self.verify()
                self.target("Runtime")[field] = original
        del self.graph["aliases"]["Luax::Host"]
        with self.assertRaisesRegex(RuntimeError, "alias or target is missing"):
            self.verify()

    def test_direct_and_transitive_compiler_dependencies_are_rejected(self) -> None:
        compiler = self.graph["aliases"]["Luax::Compiler"]
        for property_name in ("LINK_LIBRARIES", "INTERFACE_LINK_LIBRARIES"):
            with self.subTest(property_name=property_name):
                self.target("VM")[property_name].append(compiler)
                with self.assertRaisesRegex(RuntimeError, "depends on the compiler"):
                    self.verify()
                self.target("VM")[property_name].clear()

    def test_helper_cannot_hide_a_compiler_dependency(self) -> None:
        self.graph["targets"]["private_helper"] = {
            "TYPE": "INTERFACE_LIBRARY", "SOURCES": [],
            "INTERFACE_LINK_LIBRARIES": ["Luax::Compiler"],
        }
        self.target("VM")["LINK_LIBRARIES"].append("private_helper")
        with self.assertRaisesRegex(RuntimeError, "depends on the compiler"):
            self.verify()

    def test_compiler_sources_cannot_be_compiled_directly_by_production(self) -> None:
        self.target("VM")["SOURCES"].append("src/compiler/lexer.cpp")
        with self.assertRaisesRegex(RuntimeError, "compiles compiler sources"):
            self.verify()

    def test_transitional_monolith_and_sources_are_rejected(self) -> None:
        self.target("Host")["LINK_LIBRARIES"].append("lua_core")
        with self.assertRaisesRegex(RuntimeError, "transitional lua_core"):
            self.verify()
        self.target("Host")["LINK_LIBRARIES"].clear()
        for directory in ("api", "lib", "debugger"):
            with self.subTest(directory=directory):
                self.target("Host")["SOURCES"] = [f"src/{directory}/legacy.cpp"]
                with self.assertRaisesRegex(RuntimeError, "transitional host/debugger source"):
                    self.verify()

    def test_normalized_source_ownership_rejects_duplicate_relative_paths(self) -> None:
        self.target("Host")["SOURCE_DIR"] = str(self.root / "components/host")
        self.target("Host")["SOURCES"] = ["../../src/vm/implementation.cpp"]
        with self.assertRaisesRegex(RuntimeError, "multiple component owners"):
            self.verify()

    def test_cross_directory_link_markers_do_not_change_dependencies(self) -> None:
        self.target("Runtime")["LINK_LIBRARIES"] = ["::@(directory_id)"] + \
            self.target("Runtime")["LINK_LIBRARIES"] + ["::@"]
        self.verify()

    def test_missing_vm_or_public_host_dependency_is_rejected(self) -> None:
        self.target("Runtime")["LINK_LIBRARIES"].remove(self.graph["aliases"]["Luax::VM"])
        with self.assertRaisesRegex(RuntimeError, "Host, Bundle, and VM"):
            self.verify()
        self.graph = graph_fixture(self.root)
        self.target("Runtime")["INTERFACE_LINK_LIBRARIES"].clear()
        with self.assertRaisesRegex(RuntimeError, "expose its Host and Bundle"):
            self.verify()

    def test_cli_requires_only_development_runtime_when_tools_enabled(self) -> None:
        self.verify()  # 禁用工具的构建不需要可执行文件。
        self.graph["toolsEnabled"] = True
        with self.assertRaisesRegex(RuntimeError, "CLI target is missing"):
            self.verify()
        self.enable_cli("#include <luax/Runtime.hpp>\n")
        self.verify()
        self.graph["targets"]["renamed_cli"]["LINK_LIBRARIES"].append("lua_core")
        with self.assertRaisesRegex(RuntimeError, "CLI must link only"):
            self.verify()

    def test_cli_accepts_public_types_header_and_namespace(self) -> None:
        self.enable_cli("#include <luax/Runtime.hpp>\n#include <luax/Types.hpp>\n"
                        "luax::usize sourceSize = 0;\nluax::Opt<luax::StrView> entry;\n")
        self.verify()

    def test_cli_still_rejects_internal_types_header_and_namespace(self) -> None:
        for leak in ('#include "common/lua_types.hpp"\n', "Lua::i64 argument = 0;\n",
                     "luax::core::LuaState* state;\n", "namespace luax::core {}\n",
                     "namespace Lua {}\n"):
            with self.subTest(leak=leak):
                self.enable_cli("#include <luax/Runtime.hpp>\n#include <luax/Types.hpp>\n" + leak)
                with self.assertRaisesRegex(RuntimeError, "CLI crosses the public boundary"):
                    self.verify()

    def test_graph_from_another_checkout_is_rejected(self) -> None:
        self.graph["sourceRoot"] = str(self.root / "other")
        with self.assertRaisesRegex(RuntimeError, "different source root"):
            self.verify()


class PublicSurfaceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        for header in verifier.EXPECTED_HEADERS:
            self.write(f"include/luax/{header}", "#pragma once\n")
        self.write("examples/luax_embedding.cpp", "#include <luax/Runtime.hpp>\n"
                   "// Runtime::create createIsolate compile registerHostFunction HostFunction\n"
                   "// integer.add findFunction call shutdown\n")
        self.write("src/luax/cli_main.cpp", "#include <luax/Runtime.hpp>\n")
        self.write("tests/packaging/consumer/luax_main.cpp", "#include <luax/Runtime.hpp>\n")
        for fixture in ("unsafe_handle", "unsafe_function_handle", "unsafe_byte_io",
                        "unsafe_binary_sink", "unsafe_memory_resource"):
            self.write(f"tests/contract/compile_fail/{fixture}.cpp", "// negative boundary fixture\n")

    def tearDown(self) -> None:
        self.temp.cleanup()

    def write(self, relative: str, text: str) -> None:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def test_public_surface_does_not_inspect_runtime_implementation(self) -> None:
        verifier.verify_public_surface(self.root)

    def test_public_types_header_accepts_standard_aliases(self) -> None:
        self.write("include/luax/Types.hpp", """#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace luax {
using usize = std::size_t;
using i64 = std::int64_t;
using f64 = double;
using CharPtr = const char*;
using StrView = std::string_view;
template <typename T>
using Opt = std::optional<T>;
template <typename T, usize N>
using Arr = std::array<T, N>;
}
""")
        verifier.verify_public_surface(self.root)

    def test_public_types_header_is_required(self) -> None:
        (self.root / "include/luax/Types.hpp").unlink()
        with self.assertRaisesRegex(RuntimeError, "missing=.*Types.hpp"):
            verifier.verify_public_surface(self.root)

    def test_public_types_header_still_rejects_internal_dependencies(self) -> None:
        for leak, message in (('#include "common/lua_types.hpp"\n', "internal header"),
                              ("using i64 = Lua::i64;\n", "YanLua internal namespace"),
                              ("using State = luax::core::LuaState;\n", "YanLua internal namespace"),
                              ("namespace luax::core {}\n", "YanLua internal namespace"),
                              ("namespace luax { namespace core {} }\n", "YanLua internal namespace"),
                              ("namespace Lua {}\n", "YanLua internal namespace")):
            with self.subTest(leak=leak):
                self.write("include/luax/Types.hpp", "#pragma once\n" + leak)
                with self.assertRaisesRegex(RuntimeError, "forbidden " + message):
                    verifier.verify_public_surface(self.root)

    def test_vm_type_leak_in_header_and_optional_subdirectory_is_rejected(self) -> None:
        for header in ("Runtime.hpp", "bind/Bind.hpp"):
            with self.subTest(header=header):
                self.write(f"include/luax/{header}", "struct lua_State;\n")
                with self.assertRaisesRegex(RuntimeError, "forbidden raw VM state"):
                    verifier.verify_public_surface(self.root)
                self.write(f"include/luax/{header}", "#pragma once\n")


class ConfiguredCMakeGraphTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.cmake = shutil.which("cmake")
        cls.ctest = shutil.which("ctest")
        if not cls.cmake or not cls.ctest:
            raise unittest.SkipTest("CMake and CTest are needed for configured graph fixtures")
        if shutil.which("ninja"):
            cls.generator = "Ninja"
        elif shutil.which("nmake"):
            cls.generator = "NMake Makefiles"
        elif shutil.which("make"):
            cls.generator = "Unix Makefiles"
        else:
            raise unittest.SkipTest("No CMake generator build tool is available")

    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.build = self.root / "build"
        self.modules = Path(__file__).resolve().parents[1] / "cmake"

    def tearDown(self) -> None:
        self.temp.cleanup()

    def configure(self, extra_links: str = "") -> dict:
        # 无需编译器或实际构建：此夹具使用无副作用的归档规则，
        # 验证配置后的目标属性和生成过程。
        prefix = (
            "cmake_minimum_required(VERSION 3.20)\nproject(FacadeFixture LANGUAGES NONE)\n"
            'set(CMAKE_CXX_ARCHIVE_CREATE "<CMAKE_COMMAND> -E true")\n'
            'set(CMAKE_CXX_ARCHIVE_FINISH "<CMAKE_COMMAND> -E true")\n'
            f'include("{self.modules.as_posix()}/LuaxFacadeTargetGraph.cmake")\n'
            f'include("{self.modules.as_posix()}/LuaxContractTests.cmake")\n'
            "set(LUA_CPP_BUILD_TOOLS OFF)\n"
            f'set(Python3_EXECUTABLE "{Path(sys.executable).as_posix()}")\n'
            "enable_testing()\nadd_subdirectory(components)\n"
            'luax_add_python_contract(probe driver.py "boundary;quality" --flag "with spaces")\n'
            'luax_write_facade_target_graph("${CMAKE_CURRENT_BINARY_DIR}/graph-$<CONFIG>.json")\n'
        )
        (self.root / "CMakeLists.txt").write_text(prefix, encoding="utf-8")
        component_dir = self.root / "components"
        component_dir.mkdir(exist_ok=True)
        lines = []
        for component in ("Common", "Ast", "Bytecode", "Bundle", "VM", "Compiler", "Host", "Runtime",
                          "DevelopmentRuntime", "Bind"):
            target = f"renamed_{component}"
            if component == "Bind":
                lines.append(f"add_library({target} INTERFACE)")
            else:
                (component_dir / f"{component}.cpp").write_text("// fixture\n", encoding="utf-8")
                lines.append(f"add_library({target} STATIC {component}.cpp)")
                lines.append(f"set_target_properties({target} PROPERTIES LINKER_LANGUAGE CXX)")
            lines.extend([f"add_library(Luax::{component} ALIAS {target})",
                          f"set_target_properties({target} PROPERTIES EXPORT_NAME {component})"])
        lines.extend([
            "target_link_libraries(renamed_Runtime PUBLIC Luax::Host Luax::Bundle PRIVATE Luax::VM)",
            "target_link_libraries(renamed_DevelopmentRuntime PRIVATE Luax::Compiler)",
            extra_links,
        ])
        # 目标声明可以位于子目录下包含的文件中。
        (component_dir / "CMakeLists.txt").write_text("include(targets.cmake)\n", encoding="utf-8")
        (component_dir / "targets.cmake").write_text("\n".join(lines), encoding="utf-8")
        (self.root / "driver.py").write_text("", encoding="utf-8")
        result = subprocess.run([self.cmake, "-G", self.generator, "-S", str(self.root),
                                 "-B", str(self.build), "-DCMAKE_BUILD_TYPE=Release"],
                                capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return json.loads((self.build / "graph-Release.json").read_text(encoding="utf-8"))

    def test_included_and_subdirectory_declarations_use_actual_properties(self) -> None:
        graph = self.configure()
        verifier.verify_target_graph(self.root, graph)
        self.assertEqual(graph["targets"]["renamed_Host"]["SOURCE_DIR"],
                         (self.root / "components").as_posix())

    def test_configuration_expression_cannot_hide_compiler_link(self) -> None:
        graph = self.configure('target_link_libraries(renamed_VM PRIVATE "$<$<CONFIG:Release>:Luax::Compiler>")')
        with self.assertRaisesRegex(RuntimeError, "depends on the compiler"):
            verifier.verify_target_graph(self.root, graph)

    def test_python_registration_preserves_arguments_labels_and_working_directory(self) -> None:
        self.configure()
        result = subprocess.run([self.ctest, "--test-dir", str(self.build), "--show-only=json-v1"],
                                capture_output=True, text=True, check=True)
        test = json.loads(result.stdout)["tests"][0]
        self.assertEqual(test["name"], "probe")
        self.assertEqual(Path(test["command"][0]), Path(sys.executable))
        self.assertEqual(Path(test["command"][1]), self.root / "driver.py")
        self.assertEqual(test["command"][2:], ["--flag", "with spaces"])
        properties = {prop["name"]: prop["value"] for prop in test["properties"]}
        self.assertEqual(properties["LABELS"], ["boundary", "quality"])
        self.assertEqual(Path(properties["WORKING_DIRECTORY"]), self.root)


class RelatedBoundaryGateTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.source = Path(__file__).resolve().parents[1]

    def tearDown(self) -> None:
        self.temp.cleanup()

    def copy(self, relative: str) -> None:
        target = self.root / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(self.source / relative, target)

    def host_fixture(self) -> None:
        for relative in ("include/luax/Host.hpp", "include/luax/Isolate.hpp", "src/core/function.hpp",
                         "src/vm/vm_call.cpp", "tests/contract/compile_fail/CMakeLists.txt"):
            self.copy(relative)
        # 组件声明可以位于其他文件中：M1 负责实际配置目标图，
        # M3 保留编译失败合同及原生合同。
        (self.root / "CMakeLists.txt").write_text(
            "include(components.cmake)\n"
            "# LUAX_UNSAFE_HOST_CALLBACK_COMPILES luax_host_function_contract\n",
            encoding="utf-8",
        )

    def test_host_boundary_accepts_split_component_and_runtime_definitions(self) -> None:
        self.host_fixture()
        self.assertFalse((self.root / "src/luax/runtime.cpp").exists())
        host_verifier.verify_host_surface(self.root)

    def test_host_boundary_still_rejects_raw_callback_and_missing_typed_contract(self) -> None:
        self.host_fixture()
        header = self.root / "include/luax/Host.hpp"
        original = header.read_text(encoding="utf-8")
        header.write_text(original + "\nstruct lua_State;\n", encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "forbidden legacy boundary"):
            host_verifier.verify_host_surface(self.root)
        header.write_text(original, encoding="utf-8")
        (self.root / "CMakeLists.txt").write_text("include(components.cmake)\n", encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "negative compile contract is missing"):
            host_verifier.verify_host_surface(self.root)

    def race_fixture(self) -> None:
        for relative in ("tests/contract/luax_continuation_race_contract.cpp",
                         "tests/packaging/consumer/luax_main.cpp",
                         "docs/adr/0006-structured-async-continuations.md",
                         "docs/architecture/continuation-race-stress-evidence.md", "plan.md", "CMakeLists.txt"):
            self.copy(relative)
        for module in (self.source / "cmake/tests").glob("*.cmake"):
            self.copy(module.relative_to(self.source).as_posix())

    def test_race_boundary_accepts_shared_entry_guards_without_runtime_token_scan(self) -> None:
        self.race_fixture()
        ci = self.root / ".github/workflows/ci.yml"
        ci.parent.mkdir(parents=True)
        ci.write_text("sanitizer: [address, undefined, thread]\nTSAN_OPTIONS: halt_on_error=1\n", encoding="utf-8")
        self.assertFalse((self.root / "src/luax/runtime.cpp").exists())
        with patch.object(sys, "argv", ["verify_m6_continuation_race.py", "--root", str(self.root)]), \
                patch("builtins.print"):
            self.assertEqual(race_verifier.main(), 0)

    def test_race_boundary_still_requires_real_ci_evidence(self) -> None:
        self.race_fixture()
        with patch.object(sys, "argv", ["verify_m6_continuation_race.py", "--root", str(self.root)]):
            with self.assertRaises(FileNotFoundError):
                race_verifier.main()

    def test_bundle_boundary_uses_resolved_sdk_data(self) -> None:
        bundle_verifier.verify_installed_bundle_boundary()
        for field, missing, message in (("EXPECTED_HEADERS", "Bundle.hpp", "public Bundle header"),
                                        ("COMPONENTS", "bundle", "Bundle component artifact"),
                                        ("EXPECTED_TARGETS", "Luax::Bundle", "Bundle target")):
            with self.subTest(field=field):
                values = set(getattr(bundle_verifier.installed_sdk, field)) - {missing}
                with patch.object(bundle_verifier.installed_sdk, field, values):
                    with self.assertRaisesRegex(RuntimeError, message):
                        bundle_verifier.verify_installed_bundle_boundary()


if __name__ == "__main__":
    unittest.main()
