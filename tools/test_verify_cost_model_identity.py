#!/usr/bin/env python3

from __future__ import annotations

import copy
import hashlib
import json
import pathlib
import re
import tempfile
import unittest

import verify_cost_model_identity as verifier


class CostModelIdentityVerifierTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.temp.name)
        self.cost_path = self.root / "docs/compatibility/cost-model-v2.json"
        self.runtime_path = self.root / "docs/compatibility/runtime-v2.json"
        self.library_path = self.root / "docs/compatibility/standard-library-v2.json"
        repository = pathlib.Path(__file__).resolve().parents[1]
        for relative in verifier.FROZEN_V1_SHA256:
            self.write(relative, (repository / relative).read_text(encoding="utf-8"))
        self.write("include/luax/Bundle.hpp", "currentRuntimeCompatibilityVersion = 2;\n")
        self.cost = self.make_cost_fixture()
        for relative in verifier.STANDARD_LIBRARY_ADDITIONAL_SOURCES | {"src/stdlib/utf8_utils.hpp"}:
            if not (self.root / relative).exists():
                self.write(relative, "// standard-library fixture\n")
        self.library = {
            "schema": "luax.standard-library", "identity": "StandardLibraryV2", "version": 2,
            "extensions": copy.deepcopy(verifier.STANDARD_LIBRARY_EXTENSIONS),
            "installation": {
                "language_version": 1, "libraries": "readonly-per-module",
                "external_services": "configure-once-before-execution", "unconfigured_time_and_log": "capability-error",
            },
            "source_sha256": {},
        }
        self.write_descriptors()

    def tearDown(self) -> None:
        self.temp.cleanup()

    def write(self, relative: str, text: str) -> None:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def make_cost_fixture(self) -> dict[str, object]:
        inventory: dict[str, str] = {}
        for relative in sorted(verifier.NATIVE_WORK_SOURCE_PATHS):
            text = "void probe() { consumeNativeWork(1); }\n"
            if relative == "src/runtime/execution_policy.hpp":
                text += (
                    "case ExecutionSafepointKind::Instruction:\n"
                    "--remainingInstructions_;\n"
                    "case ExecutionSafepointKind::NativeWork:\n"
                    "consumedNativeWork_ = saturatingAdd(consumedNativeWork_, workUnits);\n"
                )
            if relative == "src/luax/host_internal.hpp":
                text += "meter.consumeNativeWork(function.descriptor_.baseNativeWork);\n"
            self.write(relative, text)
            inventory[relative] = hashlib.sha256(text.encode("utf-8")).hexdigest()
        return {
            "budget_semantics": {
                "instruction_exhaustion": "reject-before-execution",
                "native_work_exhaustion": "consume-remaining-then-stop",
                "overflow": "saturate-never-wrap",
                "suspend_resume": "inherit-without-refill",
            },
            "charges": {
                "bind_argument_decode": {"units_per_value": 1},
                "bind_return_encode": {"units_per_value": 1},
                "host_function_base": {
                    "minimum_units": 1,
                    "units_source": "HostFunctionDescriptor.baseNativeWork",
                },
                "stdlib_and_vm_native": {
                    "formula": "source-defined-v2",
                    "source_inventory": "source_sha256",
                },
                "vm_instruction": {"timing": "before-execution", "units": 1},
            },
            "identity": "CostModelV2",
            "schema": "luax.cost-model",
            "source_sha256": inventory,
            "version": 2,
        }

    def write_descriptors(self) -> None:
        self.cost_path.parent.mkdir(parents=True, exist_ok=True)
        self.cost_path.write_text(json.dumps(self.cost), encoding="utf-8")
        cost_hash = hashlib.sha256(verifier.canonical_json(self.cost)).hexdigest()
        self.library["source_sha256"] = {
            relative: verifier.sha256_bytes(verifier.normalized_source_bytes(self.root / relative))
            for relative in sorted(verifier.standard_library_sources(self.root))
        }
        self.library_path.write_text(json.dumps(self.library), encoding="utf-8")
        library_hash = verifier.sha256_bytes(verifier.canonical_json(self.library))
        runtime = {
            "bundle_field": "BundleCompatibility.runtime",
            "cost_model": {
                "identity": "CostModelV2",
                "sha256": cost_hash,
                "version": 2,
            },
            "identity": "RuntimeV2",
            "standard_library": {"identity": "StandardLibraryV2", "sha256": library_hash, "version": 2},
            "schema": "luax.runtime-compatibility",
            "version": 2,
        }
        self.runtime_path.write_text(json.dumps(runtime), encoding="utf-8")

    def test_accepts_canonical_composition(self) -> None:
        evidence = verifier.verify_identities(
            self.root, self.cost_path, self.runtime_path
        )
        self.assertEqual(evidence.cost_model_version, 2)
        self.assertRegex(evidence.runtime_sha256, r"^[0-9a-f]{64}$")

    def test_rejects_source_drift(self) -> None:
        path = self.root / "src/stdlib/string_library.cpp"
        path.write_text(path.read_text(encoding="utf-8") + "// drift\n", encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_public_type_aliases_preserve_source_identity(self) -> None:
        path = self.root / "src/stdlib/string_library.cpp"
        fixture = path.read_text(encoding="utf-8")
        standard = fixture + "std::vector<std::string> f(std::span<const std::uint8_t> bytes);\n"
        path.write_text(standard, encoding="utf-8")
        self.cost["source_sha256"][path.relative_to(self.root).as_posix()] = verifier.sha256_bytes(
            standard.encode("utf-8")
        )
        self.write_descriptors()
        path.write_text(fixture + "luax::Vec<luax::Str> f(luax::Span<const luax::u8> bytes);\n", encoding="utf-8")
        verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_alias_expansion_does_not_hide_allocator_or_template_drift(self) -> None:
        path = self.root / "src/stdlib/string_library.cpp"
        fixture = path.read_text(encoding="utf-8")
        standard = fixture + "std::vector<std::string> values;\n"
        path.write_text(standard, encoding="utf-8")
        self.cost["source_sha256"][path.relative_to(self.root).as_posix()] = verifier.sha256_bytes(
            standard.encode("utf-8")
        )
        self.write_descriptors()
        for source in ("Lua::Vec<luax::Str> values;\n", "luax::core::Vec<luax::Str> values;\n", "luax::Vec<luax::StrView> values;\n"):
            with self.subTest(source=source):
                path.write_text(fixture + source, encoding="utf-8")
                with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
                    verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_core_namespace_migration_preserves_identity(self) -> None:
        path = self.root / "src/stdlib/string_library.cpp"
        fixture = path.read_text(encoding="utf-8")
        legacy = ("namespace Lua::Helpers {\nLua::Vec<int> values;\n"
                  "} // namespace Lua::Helpers\nnamespace Lua {\n"
                  "} // 命名空间 Lua\n")
        path.write_text(fixture + legacy, encoding="utf-8")
        self.cost["source_sha256"][path.relative_to(self.root).as_posix()] = verifier.sha256_bytes(
            (fixture + legacy).encode("utf-8")
        )
        self.write_descriptors()
        path.write_text(fixture + legacy.replace("Lua", "luax::core"), encoding="utf-8")
        verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_namespace_normalization_preserves_literals_and_unrelated_comments(self) -> None:
        for source in ('"luax::core::Vec";', '// luax::core is private\n',
                       'R"(\n} // namespace luax::core\n)";',
                       'namespace other::luax::core { }'):
            with self.subTest(source=source):
                self.assertEqual(verifier.normalize_core_namespace_spelling(source), source)
        self.assertEqual(verifier.normalize_core_namespace_spelling("::luax::core::Vec<int> value;"),
                         "::Lua::Vec<int> value;")

    def test_explicit_owned_type_rename_preserves_identity(self) -> None:
        path = self.root / "src/stdlib/string_library.cpp"
        original = path.read_text(encoding="utf-8")
        legacy = "Str text; Vec<Str> values; Lua::HashMap<int, Str> names; Map<int, int> index; Set<int> keys; HashSet<int> ids;\n"
        path.write_text(original + legacy, encoding="utf-8")
        self.cost["source_sha256"][path.relative_to(self.root).as_posix()] = verifier.sha256_bytes(
            verifier.normalized_source_bytes(path))
        self.write_descriptors()
        migrated = re.sub(r"\b(Str|Vec|HashMap|HashSet|Map|Set)\b", r"Owned\1", legacy)
        path.write_text(original + migrated, encoding="utf-8")
        verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
        path.write_text(original + migrated.replace("OwnedVec<OwnedStr>", "OwnedVec<StrView>"), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_owned_normalization_preserves_literals_comments_and_other_owners(self) -> None:
        path = self.root / "src/stdlib/string_library.cpp"
        for source in ('"OwnedStr";', '// OwnedVec is private\n',
                       'R"(OwnedHashMap<int, int>)";', 'other::OwnedStr text;',
                       'luax::OwnedStr text;', 'LuaOwnedPtr<Node> owner;'):
            with self.subTest(source=source):
                self.assertEqual(verifier.normalize_owned_type_spelling(source, path), source)
        self.assertEqual(verifier.normalize_owned_type_spelling("Lua::OwnedVec<OwnedStr> values;", path),
                         "Lua::Vec<Str> values;")

    def test_only_reviewed_unique_pointer_lines_keep_identity(self) -> None:
        for relative, legacy_lines in verifier._REVIEWED_OWNED_POINTER_LINES.items():
            path = self.root / relative
            for legacy in legacy_lines:
                migrated = re.sub(r"(?<![\w:])UPtr\b", "LuaOwnedPtr", legacy)
                with self.subTest(path=relative, line=legacy):
                    self.assertEqual(verifier.normalize_owned_type_spelling(migrated + "\n", path), legacy + "\n")
                    literal = 'R"(\n' + migrated + '\n)";\n'
                    self.assertEqual(verifier.normalize_owned_type_spelling(literal, path), literal)
                    self.assertEqual(verifier.normalize_owned_type_spelling(migrated + " // drift\n", path),
                                     migrated + " // drift\n")
                    other = self.root / "src/stdlib/string_library.cpp"
                    self.assertEqual(verifier.normalize_owned_type_spelling(migrated + "\n", other), migrated + "\n")

    def test_reviewed_pointer_example_normalization_requires_real_comment(self) -> None:
        path = self.root / "src/vm/state/lua_state.hpp"
        line = " * LuaOwnedPtr<LuaState> L = LuaState::create();\n"
        comment = "/**\n" + line + " */\n"
        self.assertEqual(verifier.normalize_owned_type_spelling(comment, path),
                         comment.replace("LuaOwnedPtr", "UPtr"))
        for source in (line, 'R"(\n' + comment + ')";', '"/*";\n' + line):
            with self.subTest(source=source):
                self.assertEqual(verifier.normalize_owned_type_spelling(source, path), source)

    def test_reviewed_scalar_namespace_migration_preserves_identity(self) -> None:
        path = self.root / "src/luax/runtime.cpp"
        original = path.read_text(encoding="utf-8")
        legacy = "\n".join(verifier._REVIEWED_RUNTIME_SCALAR_LINES) + "\n"
        path.write_text(original + legacy, encoding="utf-8")
        self.cost["source_sha256"][path.relative_to(self.root).as_posix()] = verifier.sha256_bytes(
            verifier.normalized_source_bytes(path)
        )
        self.write_descriptors()
        migrated = verifier._CORE_SCALAR_NAME.sub(
            lambda match: match.group().replace("Lua::", "luax::"), legacy
        ).replace("Lua::", "luax::core::")
        path.write_text(original + migrated, encoding="utf-8")
        verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
        path.write_text(original + migrated.replace("luax::u64", "luax::u32"), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_reviewed_scalar_normalization_leaves_literal_payloads_unchanged(self) -> None:
        line = "    const luax::i32 resultCount = isolate.state->getTop();"
        literal = 'R"(\n' + line + '\n)";\n'
        self.assertEqual(verifier.normalize_runtime_scalar_spelling(literal), literal)
        code = literal + line + "\n"
        self.assertEqual(verifier.normalize_runtime_scalar_spelling(code),
                         literal + line.replace("luax::i32", "Lua::i32") + "\n")

    def test_reviewed_development_type_declaration_include_preserves_identity(self) -> None:
        path = self.root / "src/luax/development_services.cpp"
        baseline = "#include <luax/DevelopmentServices.hpp>\n" + path.read_text(encoding="utf-8")
        path.write_text(baseline, encoding="utf-8")
        self.write_descriptors()
        path.write_text(baseline.replace("#include <luax/DevelopmentServices.hpp>\n",
                                        "#include <luax/DevelopmentServices.hpp>\n"
                                        "#include <luax/Types.hpp>\n", 1), encoding="utf-8")
        verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
        for changed in ("#include <luax/Runtime.hpp>\n", "#include <luax/Types.hpp>\n", "// drift\n"):
            with self.subTest(changed=changed):
                reviewed = baseline.replace("#include <luax/DevelopmentServices.hpp>\n",
                                            "#include <luax/DevelopmentServices.hpp>\n"
                                            "#include <luax/Types.hpp>\n", 1)
                path.write_text(reviewed + changed, encoding="utf-8")
                with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
                    verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_type_declaration_include_in_other_sources_remains_identity_sensitive(self) -> None:
        path = self.root / "src/stdlib/string_library.cpp"
        original = path.read_text(encoding="utf-8")
        path.write_text("#include <luax/Types.hpp>\n" + original, encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_private_type_header_rename_preserves_identity(self) -> None:
        path = self.root / "src/stdlib/native_call.hpp"
        original = path.read_text(encoding="utf-8")
        baseline = '#include "common/types.hpp"\n' + original
        path.write_text(baseline, encoding="utf-8")
        self.cost["source_sha256"][path.relative_to(self.root).as_posix()] = verifier.sha256_bytes(
            verifier.normalized_source_bytes(path))
        self.write_descriptors()
        migrated = baseline.replace('"common/types.hpp"', '"common/lua_types.hpp"')
        path.write_text(migrated, encoding="utf-8")
        verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
        for changed in ('#include "common/other_types.hpp"\n' + original,
                        migrated + '#include "common/lua_types.hpp"\n'):
            with self.subTest(changed=changed):
                path.write_text(changed, encoding="utf-8")
                with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
                    verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_private_type_header_normalization_requires_real_reviewed_directive(self) -> None:
        directive = '#include "common/lua_types.hpp"\n'
        for relative in verifier._REVIEWED_LUA_TYPES_INCLUDE_SOURCES:
            with self.subTest(source=relative):
                self.assertEqual(verifier.normalize_lua_types_include(directive, self.root / relative),
                                 '#include "common/types.hpp"\n')
        path = self.root / "src/stdlib/native_call.hpp"
        for source in (
            "// " + directive, "/*\n" + directive + "*/\n",
            'R"example(\n' + directive + ')example";\n',
            'const char* text = "#include \\"common/lua_types.hpp\\"";\n',
            "// continued comment \\\n" + directive,
            '#define DEFINITION #include "common/lua_types.hpp"\n',
            '#include "../common/lua_types.hpp"\n',
            '#include "common/nested/lua_types.hpp"\n',
            '#include "common/lua_types.hpp" // dependency edit\n',
        ):
            with self.subTest(text=source):
                self.assertEqual(verifier.normalize_lua_types_include(source, path), source)
        other = self.root / "src/stdlib/string_library.cpp"
        self.assertEqual(verifier.normalize_lua_types_include(directive, other), directive)
        literal = 'R"example(\n' + directive + ')example";\n'
        self.assertEqual(verifier.normalize_lua_types_include(literal + directive, path),
                         literal + '#include "common/types.hpp"\n')

    def test_portable_move_only_callable_spelling_preserves_identity(self) -> None:
        path = self.root / "include/luax/bind/Class.hpp"
        original = path.read_text(encoding="utf-8")
        standard = (
            "    using resolver_type =\n"
            "        std::move_only_function<"
            "Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;\n"
            + original
        )
        portable = (
            "    using resolver_type = MoveOnlyFunction<"
            "Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;\n"
            + original
        )
        path.write_text(portable, encoding="utf-8")
        self.cost["source_sha256"][path.relative_to(self.root).as_posix()] = hashlib.sha256(
            standard.encode("utf-8")
        ).hexdigest()
        self.write_descriptors()

        evidence = verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
        self.assertEqual(evidence.cost_model_version, 2)

    def test_rejects_untracked_native_work_source(self) -> None:
        self.write("src/stdlib/new_library.cpp", "void f() { consumeNativeWork(2); }\n")
        with self.assertRaisesRegex(verifier.VerificationError, "implementation inventory"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_rejects_semantic_repricing_without_version(self) -> None:
        changed = copy.deepcopy(self.cost)
        changed["charges"]["bind_argument_decode"]["units_per_value"] = 2
        self.cost_path.write_text(json.dumps(changed), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "cost-model charges"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_rejects_runtime_with_stale_cost_hash(self) -> None:
        runtime = json.loads(self.runtime_path.read_text(encoding="utf-8"))
        runtime["cost_model"]["sha256"] = "0" * 64
        self.runtime_path.write_text(json.dumps(runtime), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "runtime cost-model composition"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_rejects_modified_v1_archive(self) -> None:
        path = self.root / "docs/compatibility/cost-model-v1.json"
        descriptor = json.loads(path.read_text(encoding="utf-8"))
        descriptor["version"] = 2
        path.write_text(json.dumps(descriptor), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "frozen V1 archive"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_rejects_stale_runtime_header_version(self) -> None:
        self.write("include/luax/Bundle.hpp", "currentRuntimeCompatibilityVersion = 1;\n")
        with self.assertRaisesRegex(verifier.VerificationError, "version 2"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_rejects_untracked_library_helper(self) -> None:
        self.write("src/stdlib/new_helper.hpp", "// semantic helper\n")
        with self.assertRaisesRegex(verifier.VerificationError, "standard-library source inventory"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_rejects_extracted_debugger_source_drift(self) -> None:
        self.write("src/debug/interactive_debugger.hpp", "// changed debugger safepoint behavior\n")
        with self.assertRaisesRegex(verifier.VerificationError, "standard-library source drifted"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_runtime_helper_extractions_remain_in_compatibility_identity(self) -> None:
        for relative in verifier.RUNTIME_FACADE_SOURCE_PATHS:
            with self.subTest(source=relative):
                self.assertIn(relative, verifier.standard_library_sources(self.root))
                path = self.root / relative
                original = path.read_text(encoding="utf-8")
                path.write_text(original + "// changed Runtime semantics\n", encoding="utf-8")
                with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
                    verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
                path.write_text(original, encoding="utf-8")

    def test_rejects_standard_library_semantics_drift(self) -> None:
        descriptor = copy.deepcopy(self.library)
        descriptor["extensions"]["codec"].append("unsafe_decode")
        self.library_path.write_text(json.dumps(descriptor), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "standard-library extensions"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_shared_native_root_ownership_remains_in_compatibility_identity(self) -> None:
        for relative in ("src/gc/root.hpp", "src/gc/garbage_collector.hpp",
                         "src/gc/garbage_collector.cpp", "src/gc/gc_mark.cpp"):
            with self.subTest(source=relative):
                self.assertIn(relative, verifier.standard_library_sources(self.root))
                path = self.root / relative
                original = path.read_text(encoding="utf-8")
                path.write_text(original + "// changed root ownership\n", encoding="utf-8")
                with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
                    verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
                path.write_text(original, encoding="utf-8")

    def test_rejects_runtime_with_stale_library_hash(self) -> None:
        descriptor = json.loads(self.runtime_path.read_text(encoding="utf-8"))
        descriptor["standard_library"]["sha256"] = "0" * 64
        self.runtime_path.write_text(json.dumps(descriptor), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "runtime standard-library composition"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_vm_operand_and_coercion_helpers_remain_in_runtime_identity(self) -> None:
        for relative in (
            "src/common/lua_error.hpp", "src/common/number_conversion.hpp", "src/vm/vm_internal.hpp",
            "src/vm/vm_handlers/vm_handlers_arith.cpp", "src/vm/vm_handlers/vm_handlers_unary.cpp",
            "src/vm/vm_handlers/vm_handlers_table.cpp", "src/vm/vm_handlers/vm_handlers_loop.cpp",
        ):
            with self.subTest(source=relative):
                path = self.root / relative
                original = path.read_text(encoding="utf-8")
                path.write_text(original + "// changed operand or coercion semantics\n", encoding="utf-8")
                with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
                    verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
                path.write_text(original, encoding="utf-8")

    def test_explicit_refresh_changes_v2_only(self) -> None:
        archived = {relative: (self.root / relative).read_bytes() for relative in verifier.FROZEN_V1_SHA256}
        before = verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
        path = self.root / "src/stdlib/utf8_utils.hpp"
        path.write_text("// reviewed semantic helper change\n", encoding="utf-8")
        updated = verifier.refresh_v2(self.root)
        self.assertNotEqual(before.runtime_sha256, updated.runtime_sha256)
        self.assertNotEqual(before.standard_library_sha256, updated.standard_library_sha256)
        self.assertEqual(before.cost_model_sha256, updated.cost_model_sha256)
        self.assertEqual(archived, {relative: (self.root / relative).read_bytes() for relative in archived})

    def test_default_paths_select_v2(self) -> None:
        options = verifier.parse_args(["--root", str(self.root)])
        self.assertEqual(options.cost_model.name, "cost-model-v2.json")
        self.assertEqual(options.runtime.name, "runtime-v2.json")


if __name__ == "__main__":
    unittest.main()
