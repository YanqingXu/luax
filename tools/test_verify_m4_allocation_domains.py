#!/usr/bin/env python3
"""分配域别名及其源码门禁的回归测试。"""

from __future__ import annotations

from pathlib import Path
import re
import tempfile
import unittest
from unittest.mock import patch

import verify_m4_allocation_domains as verifier
import runtime_facade_sources as facade


STR = "using OwnedStr = std::basic_string<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>;"
VEC = "template <typename T> using OwnedVec = std::vector<T, LuaSnapshotStdAllocator<T>>;"
MAP = (
    "template <typename K, typename V>\n"
    "using OwnedMap = std::map<K, V, std::less<K>, "
    "LuaSnapshotStdAllocator<std::pair<const K, V>>>;"
)
SET = (
    "template <typename T>\n"
    "using OwnedSet = std::set<T, std::less<T>, LuaSnapshotStdAllocator<T>>;"
)
HASH_MAP = (
    "template <typename K, typename V, typename Hash = std::hash<K>, "
    "typename KeyEqual = std::equal_to<K>>\n"
    "using OwnedHashMap = std::unordered_map<K, V, Hash, KeyEqual, "
    "LuaSnapshotStdAllocator<std::pair<const K, V>>>;"
)
HASH_SET = (
    "template <typename T> using OwnedHashSet = std::unordered_set<T, "
    "std::hash<T>, std::equal_to<T>, LuaSnapshotStdAllocator<T>>;"
)
ALIASES = {"OwnedStr": STR, "OwnedVec": VEC, "OwnedMap": MAP, "OwnedSet": SET,
           "OwnedHashMap": HASH_MAP, "OwnedHashSet": HASH_SET}


def alias_source(**changes: str) -> str:
    return "\n".join((ALIASES | changes).values())


def raw_splice_forgery(declaration: str) -> str:
    return ('const char* fake = R"alias(body)alias\\\n"\n'
            + declaration.replace("\n", " ") + '\n)alias";')


def replace_aliases(source: str, **changes: str) -> str:
    for name, declaration in changes.items():
        pattern = ((r"\busing\s+" if name == "OwnedStr" else
                    r"\btemplate\s*<[^;]*?\busing\s+") + name + r"\s*=[^;]*;")
        source, count = re.subn(pattern, lambda _: declaration, source)
        if count != 1:
            raise AssertionError(f"expected one real {name} declaration, got {count}")
    return source


class OwnershipAliasTests(unittest.TestCase):
    def test_accepts_reviewed_aliases(self) -> None:
        verifier.verify_ownership_aliases(alias_source())

    def test_accepts_public_parameterized_aliases(self) -> None:
        source = alias_source()
        for standard, public in (("std::vector", "luax::Vec"), ("std::map", "luax::Map"),
                                 ("std::set", "luax::Set"),
                                 ("std::unordered_map", "luax::HashMap"),
                                 ("std::unordered_set", "luax::HashSet")):
            source = source.replace(standard, public)
        verifier.verify_ownership_aliases(source)

    def test_accepts_formatting_comments_and_bound_parameter_names(self) -> None:
        verifier.verify_ownership_aliases(alias_source(
            OwnedVec="template /*parameter*/ <class Node>\n"
                     "using /*alias*/ OwnedVec = std :: vector < Node, LuaSnapshotStdAllocator<Node>> ;",
            OwnedMap="template<class Key, typename Item>\n"
                     "using OwnedMap = std :: map < Key, Item, std :: less <Key>,\n"
                     "LuaSnapshotStdAllocator <std :: pair <Key const, Item>> >;",
            OwnedSet="template<typename Item>\n"
                     "using OwnedSet = std::set<Item, std::less<Item>,\n"
                     "LuaSnapshotStdAllocator</*same element*/ Item>>;",
        ))

    def test_accepts_real_declaration_continuations(self) -> None:
        verifier.verify_ownership_aliases(alias_source(
            OwnedVec=VEC.replace("template <", "template \\\n<")
                        .replace("LuaSnapshot", "LuaSnap\\\nshot"),
            OwnedMap=MAP.replace("std::map", "std\\\n::map"),
            OwnedSet=SET.replace("template", "tem\\\nplate"),
        ))

    def test_accepts_real_aliases_beside_raw_splice_text(self) -> None:
        verifier.verify_ownership_aliases(alias_source() + "\n" + raw_splice_forgery(VEC))
        raw = 'const char* text = R"note(line\\\ncontinued)note";'
        for source in (raw + "\n" + alias_source(), alias_source() + "\n" + raw):
            with self.subTest(source=source):
                verifier.verify_ownership_aliases(source)

    def test_rejects_raw_delimiter_splice_forgery(self) -> None:
        for name, declaration in ALIASES.items():
            with self.subTest(alias=name):
                with self.assertRaises(RuntimeError):
                    verifier.verify_ownership_aliases(alias_source(**{name: raw_splice_forgery(declaration)}))

    def test_rejects_combined_comment_and_raw_splice_forgery(self) -> None:
        for name, declaration in ALIASES.items():
            forged = ("// continued comment \\\n" + declaration.replace("\n", " ")
                      + "\n" + raw_splice_forgery(declaration))
            with self.subTest(alias=name):
                with self.assertRaises(RuntimeError):
                    verifier.verify_ownership_aliases(alias_source(**{name: forged}))

    def test_rejects_default_or_wrong_allocator_for_every_owned_alias(self) -> None:
        for name, declaration in ALIASES.items():
            for replacement in ("std::allocator", "LuaStdAllocator"):
                with self.subTest(alias=name, allocator=replacement):
                    with self.assertRaisesRegex(RuntimeError, name + " alias"):
                        verifier.verify_ownership_aliases(alias_source(**{
                            name: declaration.replace("LuaSnapshotStdAllocator", replacement)}))

    def test_rejects_unbound_template_parameter(self) -> None:
        with self.assertRaisesRegex(RuntimeError, "OwnedVec alias"):
            verifier.verify_ownership_aliases(alias_source(OwnedVec=VEC.replace("typename T", "typename U")))

    def test_rejects_map_wrong_value_or_comparator(self) -> None:
        for name, source in (("OwnedMap", MAP), ("OwnedHashMap", HASH_MAP)):
            for value in ("std::pair<K, V>", "std::pair<const V, K>", "V"):
                with self.subTest(alias=name, value=value):
                    with self.assertRaisesRegex(RuntimeError, name + " alias"):
                        verifier.verify_ownership_aliases(alias_source(**{
                            name: source.replace("std::pair<const K, V>", value)}))
        with self.assertRaisesRegex(RuntimeError, "OwnedMap alias"):
            verifier.verify_ownership_aliases(alias_source(OwnedMap=MAP.replace("std::less<K>", "std::less<V>")))

    def test_rejects_set_wrong_element_or_comparator(self) -> None:
        for name, source in (("OwnedSet", SET), ("OwnedHashSet", HASH_SET)):
            for value in ("LuaSnapshotStdAllocator<U>", "LuaSnapshotStdAllocator<const T>"):
                with self.subTest(alias=name, value=value):
                    with self.assertRaisesRegex(RuntimeError, name + " alias"):
                        verifier.verify_ownership_aliases(alias_source(**{
                            name: source.replace("LuaSnapshotStdAllocator<T>", value)}))

    def test_rejects_declarations_forged_in_comments_and_literals(self) -> None:
        for name, declaration in ALIASES.items():
            for wrapped in (
                "// " + declaration.replace("\n", " "),
                "/* " + declaration + " */",
                'const char* fake = "' + declaration.replace("\n", " ") + '";',
                'const char* fake = R"alias(' + declaration + ')alias";',
                "// continued comment \\\n" + declaration.replace("\n", " "),
                "// continued comment \\   \n" + declaration.replace("\n", " "),
                "// continued comment \\\t\r\n" + declaration.replace("\n", " "),
            ):
                with self.subTest(alias=name, wrapped=wrapped):
                    with self.assertRaises(RuntimeError):
                        verifier.verify_ownership_aliases(alias_source(**{name: wrapped}))

    def test_inventory_counts_owned_aliases_and_classifies_their_adapters(self) -> None:
        source = 'OwnedMap<int, int> values; OwnedSet<int> keys; // OwnedMap OwnedSet\n'
        self.assertEqual(verifier.count_patterns(source, verifier.DOMAIN_AWARE_CONSTRUCTS),
                         {"project_map": 1, "project_set": 1})
        for construct in ("std_map", "std_set"):
            self.assertEqual(verifier.RUNTIME_DEFAULT_RESPONSIBILITIES["src/common/owned_types.hpp", construct],
                             "allocator_adapter_definition")

    def test_public_short_aliases_retain_default_heap_responsibility(self) -> None:
        source = (
            "luax::Str text; luax::Vec<int> values; luax::Map<int, int> sorted; "
            "luax::Set<int> keys; luax::HashMap<int, int> map; luax::HashSet<int> set; "
            "luax::Func<void()> callback; // luax::Vec<int> fake;\n"
            'const char* description = "luax::Str";'
        )
        self.assertEqual(verifier.count_patterns(source, verifier.DEFAULT_CONSTRUCTS), {
            "std_string": 1, "std_vector": 1, "std_map": 1, "std_set": 1,
            "std_unordered_map": 1, "std_unordered_set": 1, "std_function": 1,
        })
        self.assertEqual(verifier.count_patterns(source, verifier.DOMAIN_AWARE_CONSTRUCTS), {})

    def test_parent_lookup_names_cannot_hide_default_heap_behind_core_or_comments(self) -> None:
        for alias, construct in (("Str", "std_string"), ("Vec", "std_vector"),
                                 ("HashMap", "std_unordered_map"), ("HashSet", "std_unordered_set"),
                                 ("Map", "std_map"), ("Set", "std_set")):
            with self.subTest(alias=alias):
                source = (f"luax /* public */ :: {alias} host; luax::core::{alias} inherited; "
                          f"core::{alias} relative; {alias} bare; "
                          f"luax::core::Owned{alias} owned; Owned{alias} snapshot;")
                self.assertEqual(verifier.count_patterns(source, verifier.DEFAULT_CONSTRUCTS), {construct: 4})
                self.assertEqual(sum(verifier.count_patterns(source, verifier.DOMAIN_AWARE_CONSTRUCTS).values()), 2)

    def test_other_namespace_type_names_are_not_public_lookup(self) -> None:
        self.assertEqual(verifier.count_patterns("other::Vec<int> x; MyStr y;", verifier.DEFAULT_CONSTRUCTS), {})

    def test_public_alias_declaration_does_not_double_count_its_rhs(self) -> None:
        source = "using Str = std::string; template<class T> using Vec = std::vector<T>;"
        self.assertEqual(verifier.count_patterns(source, verifier.DEFAULT_CONSTRUCTS),
                         {"std_string": 1, "std_vector": 1})


class OwnershipAliasIntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.root = Path(__file__).resolve().parents[1]
        cls.real_read = staticmethod(verifier.read)
        cls.types = cls.real_read(cls.root, "src/common/owned_types.hpp")

    def verify_with_types(self, source: str) -> None:
        def read_override(root: Path, relative: str) -> str:
            if relative == "src/common/owned_types.hpp":
                return source
            return self.real_read(root, relative)

        with patch.object(verifier, "read", side_effect=read_override):
            verifier.verify_domain_implementation(self.root)

    def test_domain_gate_accepts_equivalent_ownership_formatting(self) -> None:
        self.verify_with_types(replace_aliases(self.types, OwnedMap=MAP))

    def test_domain_gate_checks_each_ownership_alias(self) -> None:
        for name, declaration in ALIASES.items():
            with self.subTest(alias=name):
                with self.assertRaisesRegex(RuntimeError, name + " alias"):
                    self.verify_with_types(replace_aliases(self.types, **{
                        name: declaration.replace("LuaSnapshotStdAllocator", "std::allocator")}))
            source = replace_aliases(self.types, **{name: ""}) + "\n" + raw_splice_forgery(declaration)
            with self.subTest(raw_forgery=name):
                with self.assertRaisesRegex(RuntimeError, name + " alias"):
                    self.verify_with_types(source)

    def test_domain_gate_rejects_comment_only_ownership_claim(self) -> None:
        for declaration in ("/* " + VEC + " */", "// continued comment \\   \n" + VEC,
                            "// continued comment \\\t\r\n" + VEC):
            with self.subTest(declaration=declaration):
                with self.assertRaisesRegex(RuntimeError, "OwnedVec alias"):
                    self.verify_with_types(replace_aliases(self.types, OwnedVec=declaration))

    def test_domain_gate_rejects_reintroduced_core_short_name_shadowing(self) -> None:
        for alias in ("Str", "Vec", "HashMap", "HashSet", "Map", "Set", "UPtr"):
            with self.subTest(alias=alias):
                with self.assertRaisesRegex(RuntimeError, "must not shadow"):
                    self.verify_with_types(self.types + f"\nusing {alias} = OwnedStr;\n")


class RuntimeFacadeSourceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        for relative in facade.RUNTIME_FACADE_SOURCE_PATHS:
            path = self.root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(f"// {relative}\n", encoding="utf-8")
        self.graph = {
            "schema": 1, "sourceRoot": str(self.root),
            "aliases": {"Luax::Runtime": "production", "Luax::DevelopmentRuntime": "development"},
            "targets": {
                name: {"TYPE": "STATIC_LIBRARY", "SOURCE_DIR": str(self.root),
                       "SOURCES": list(facade.RUNTIME_FACADE_SOURCE_PATHS)}
                for name in ("production", "development")
            },
        }
        self.tests = {"tests": []}
        for name, source in facade.ALLOCATION_CONTRACT_SOURCES.items():
            self.graph["targets"][name] = {
                "TYPE": "EXECUTABLE", "SOURCE_DIR": str(self.root), "SOURCES": [source],
            }
            self.tests["tests"].append({"name": name, "command": [str(self.root / "build" / name)]})

    def tearDown(self) -> None:
        self.temp.cleanup()

    def verify(self) -> None:
        facade.verify_allocation_contract_registration(self.root, self.graph, self.tests)

    def test_reads_only_reviewed_sources_and_rejects_missing_extraction(self) -> None:
        unrelated = self.root / "src/luax/unrelated.cpp"
        unrelated.write_text("not Runtime facade evidence", encoding="utf-8")
        source = facade.read_runtime_facade(self.root)
        self.assertNotIn("not Runtime facade evidence", source)
        for relative in facade.RUNTIME_FACADE_SOURCE_PATHS:
            self.assertIn(relative, source)
        (self.root / "src/luax/runtime_errors.cpp").unlink()
        with self.assertRaisesRegex(RuntimeError, "missing reviewed Runtime facade source"):
            facade.read_runtime_facade(self.root)

    def test_compiled_extractions_and_native_contracts_are_accepted(self) -> None:
        self.verify()

    def test_unused_extracted_file_cannot_satisfy_implementation_evidence(self) -> None:
        for owner in ("production", "development"):
            with self.subTest(owner=owner):
                self.graph["targets"][owner]["SOURCES"].remove("src/luax/runtime_config.cpp")
                with self.assertRaisesRegex(RuntimeError, "does not compile reviewed facade sources"):
                    self.verify()
                self.graph["targets"][owner]["SOURCES"].append("src/luax/runtime_config.cpp")

    def test_graph_from_other_checkout_is_rejected(self) -> None:
        self.graph["sourceRoot"] = str(self.root / "other")
        with self.assertRaisesRegex(RuntimeError, "different source root"):
            self.verify()

    def test_evidence_requires_native_source_and_executable_target(self) -> None:
        name = next(iter(facade.ALLOCATION_CONTRACT_SOURCES))
        target = self.graph["targets"][name]
        original = dict(target)
        for field, value in (("SOURCES", ["tests/unrelated.cpp"]), ("TYPE", "UTILITY")):
            with self.subTest(field=field):
                target[field] = value
                with self.assertRaisesRegex(RuntimeError, "must compile its reviewed source"):
                    self.verify()
                target.update(original)

    def test_names_in_comments_do_not_replace_configured_registration(self) -> None:
        (self.root / "CMakeLists.txt").write_text(
            "\n".join(f"# {name}" for name in facade.ALLOCATION_CONTRACT_SOURCES), encoding="utf-8")
        self.tests["tests"].clear()
        with self.assertRaisesRegex(RuntimeError, "must have one CTest registration"):
            self.verify()

    def test_duplicate_registration_and_wrong_command_are_rejected(self) -> None:
        test = self.tests["tests"][0]
        self.tests["tests"].append(dict(test))
        with self.assertRaisesRegex(RuntimeError, "must have one CTest registration"):
            self.verify()
        self.tests["tests"].pop()
        test["command"] = ["python", "print_contract_name.py"]
        with self.assertRaisesRegex(RuntimeError, "must execute its native target"):
            self.verify()

    def test_disabled_native_contract_does_not_count_as_evidence(self) -> None:
        self.tests["tests"][0]["properties"] = [{"name": "DISABLED", "value": True}]
        with self.assertRaisesRegex(RuntimeError, "must remain enabled"):
            self.verify()

    def test_allocation_scope_variable_names_are_not_contracts(self) -> None:
        root = Path(__file__).resolve().parents[1]
        real_read = verifier.read

        def renamed_scope(root: Path, relative: str) -> str:
            source = real_read(root, relative)
            if relative in facade.RUNTIME_FACADE_SOURCE_PATHS:
                return source.replace("allocationScope", "operationStorage")
            return source

        with patch.object(verifier, "read", side_effect=renamed_scope):
            verifier.verify_domain_implementation(root)

    def test_missing_native_ownership_assertions_are_rejected(self) -> None:
        root = Path(__file__).resolve().parents[1]
        real_read = verifier.read

        def missing_assertion(root: Path, relative: str) -> str:
            return real_read(root, relative).replace(
                "resume allocations retain original module ledger attribution", "removed")

        with patch.object(verifier, "read", side_effect=missing_assertion):
            with self.assertRaisesRegex(RuntimeError, "continuation allocation attribution evidence is missing"):
                verifier.verify_domain_implementation(root)

    def test_documented_totals_follow_the_inventory_instead_of_a_frozen_count(self) -> None:
        inventory = {"files": [
            {"domain": "runtime", "default_or_unbound_constructs": {"std_string": 12, "std_vector": 3}},
            {"domain": "host", "default_or_unbound_constructs": {"std_string": 20}},
        ]}
        summary = "Runtime 15、Compiler 0、Debugger 0、Host 20"
        verifier.verify_documented_totals(summary, inventory)
        with self.assertRaisesRegex(RuntimeError, "runtime=15"):
            verifier.verify_documented_totals(summary.replace("Runtime 15", "Runtime 150"), inventory)


if __name__ == "__main__":
    unittest.main()
