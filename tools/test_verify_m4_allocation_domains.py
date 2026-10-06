#!/usr/bin/env python3
"""Regression tests for allocation-domain aliases and their source gate."""

from __future__ import annotations

from pathlib import Path
import re
import unittest
from unittest.mock import patch

import verify_m4_allocation_domains as verifier


UPTR = "template <typename T>\nusing UPtr = LuaOwnedPtr<T>;"
MAP = (
    "template <typename K, typename V>\n"
    "using Map = std::map<K, V, std::less<K>, "
    "LuaSnapshotStdAllocator<std::pair<const K, V>>>;"
)
SET = (
    "template <typename T>\n"
    "using Set = std::set<T, std::less<T>, LuaSnapshotStdAllocator<T>>;"
)
ALIASES = {"UPtr": UPTR, "Map": MAP, "Set": SET}


def alias_source(**changes: str) -> str:
    return "\n".join((ALIASES | changes).values())


def raw_splice_forgery(declaration: str) -> str:
    return ('const char* fake = R"alias(body)alias\\\n"\n'
            + declaration.replace("\n", " ") + '\n)alias";')


def replace_aliases(source: str, **changes: str) -> str:
    for name, declaration in (ALIASES | changes).items():
        pattern = r"\btemplate\s*<[^;]*?\busing\s+" + name + r"\s*=[^;]*;"
        source, count = re.subn(pattern, lambda _: declaration, source)
        if count != 1:
            raise AssertionError(f"expected one real {name} declaration, got {count}")
    return source


class OwnershipAliasTests(unittest.TestCase):
    def test_accepts_reviewed_aliases(self) -> None:
        verifier.verify_ownership_aliases(alias_source())

    def test_accepts_formatting_comments_and_bound_parameter_names(self) -> None:
        verifier.verify_ownership_aliases(alias_source(
            UPtr="template /*parameter*/ <class Node>\n"
                 "using /*alias*/ UPtr = LuaOwnedPtr < Node > ;",
            Map="template<class Key, typename Item>\n"
                "using Map = std :: map < Key, Item, std :: less <Key>,\n"
                "LuaSnapshotStdAllocator <std :: pair <Key const, Item>> >;",
            Set="template<typename Item>\n"
                "using Set = std::set<Item, std::less<Item>,\n"
                "LuaSnapshotStdAllocator</*same element*/ Item>>;",
        ))

    def test_accepts_real_declaration_continuations(self) -> None:
        verifier.verify_ownership_aliases(alias_source(
            UPtr=UPTR.replace("template <", "template \\\n<")
                     .replace("LuaOwnedPtr", "LuaOwned\\\nPtr"),
            Map=MAP.replace("std::map", "std\\\n::map"),
            Set=SET.replace("template", "tem\\\nplate"),
        ))

    def test_accepts_real_aliases_beside_raw_splice_text(self) -> None:
        verifier.verify_ownership_aliases(alias_source() + "\n" + raw_splice_forgery(UPTR))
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

    def test_rejects_wrong_unique_ownership(self) -> None:
        for owner in ("std::unique_ptr<T>", "std::shared_ptr<T>",
                      "LuaOwnedPtr<U>", "LuaOwnedPtr<const T>"):
            with self.subTest(owner=owner):
                source = alias_source(UPtr=UPTR.replace("LuaOwnedPtr<T>", owner))
                with self.assertRaisesRegex(RuntimeError, "unique ownership"):
                    verifier.verify_ownership_aliases(source)

    def test_rejects_unbound_template_parameter(self) -> None:
        source = alias_source(UPtr=UPTR.replace("typename T", "typename U"))
        with self.assertRaisesRegex(RuntimeError, "unique ownership"):
            verifier.verify_ownership_aliases(source)

    def test_rejects_map_default_or_wrong_allocator(self) -> None:
        bad_maps = (
            "template<typename K, typename V> using Map = std::map<K, V>;",
            MAP.replace("LuaSnapshotStdAllocator", "std::allocator"),
            MAP.replace("std::pair<const K, V>", "std::pair<K, V>"),
            MAP.replace("std::pair<const K, V>", "std::pair<const V, K>"),
            MAP.replace("std::pair<const K, V>", "V"),
            MAP.replace("std::less<K>", "std::less<V>"),
        )
        for declaration in bad_maps:
            with self.subTest(declaration=declaration):
                with self.assertRaisesRegex(RuntimeError, "Map alias"):
                    verifier.verify_ownership_aliases(alias_source(Map=declaration))

    def test_rejects_set_default_or_wrong_allocator(self) -> None:
        bad_sets = (
            "template<typename T> using Set = std::set<T>;",
            SET.replace("LuaSnapshotStdAllocator", "std::allocator"),
            SET.replace("LuaSnapshotStdAllocator<T>", "LuaSnapshotStdAllocator<U>"),
            SET.replace("LuaSnapshotStdAllocator<T>", "LuaSnapshotStdAllocator<const T>"),
            SET.replace("std::less<T>", "std::less<U>"),
        )
        for declaration in bad_sets:
            with self.subTest(declaration=declaration):
                with self.assertRaisesRegex(RuntimeError, "Set alias"):
                    verifier.verify_ownership_aliases(alias_source(Set=declaration))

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

    def test_inventory_counts_ordered_aliases_and_classifies_their_adapters(self) -> None:
        code = verifier.erase_non_code(
            'Map<int, int> values; Set<int> keys; // Map Set\n'
            'const char* text = "Map Set";'
        )
        self.assertEqual(
            verifier.count_patterns(code, verifier.DOMAIN_AWARE_CONSTRUCTS),
            {"project_map": 1, "project_set": 1},
        )
        for construct in ("std_map", "std_set"):
            self.assertEqual(
                verifier.RUNTIME_DEFAULT_RESPONSIBILITIES["src/common/types.hpp", construct],
                "allocator_adapter_definition",
            )


class OwnershipAliasIntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.root = Path(__file__).resolve().parents[1]
        cls.real_read = staticmethod(verifier.read)
        cls.types = cls.real_read(cls.root, "src/common/types.hpp")

    def verify_with_types(self, source: str) -> None:
        def read_override(root: Path, relative: str) -> str:
            if relative == "src/common/types.hpp":
                return source
            return self.real_read(root, relative)

        with patch.object(verifier, "read", side_effect=read_override):
            verifier.verify_domain_implementation(self.root)

    def test_domain_gate_accepts_equivalent_ownership_formatting(self) -> None:
        source = replace_aliases(
            self.types,
            UPtr="template <typename T> /*ownership*/\nusing UPtr = LuaOwnedPtr<T>;",
        )
        self.verify_with_types(source)

    def test_domain_gate_checks_each_ownership_alias(self) -> None:
        changes = (
            ("UPtr", UPTR.replace("LuaOwnedPtr<T>", "std::unique_ptr<T>"), "unique ownership"),
            ("Map", MAP.replace("std::pair<const K, V>", "std::pair<K, V>"), "Map alias"),
            ("Set", SET.replace("LuaSnapshotStdAllocator", "std::allocator"), "Set alias"),
        )
        for name, declaration, message in changes:
            with self.subTest(alias=name):
                with self.assertRaisesRegex(RuntimeError, message):
                    self.verify_with_types(replace_aliases(self.types, **{name: declaration}))
        for name, declaration in ALIASES.items():
            # Put every other real alias before the forged raw delimiter;
            # its spliced quote must not mask an unrelated declaration.
            source = replace_aliases(self.types, **{name: ""}) + "\n" + raw_splice_forgery(declaration)
            message = "unique ownership" if name == "UPtr" else name + " alias"
            with self.subTest(raw_forgery=name):
                with self.assertRaisesRegex(RuntimeError, message):
                    self.verify_with_types(source)

    def test_domain_gate_rejects_comment_only_ownership_claim(self) -> None:
        for declaration in (
            "/* " + UPTR + " */",
            "// continued comment \\   \n" + UPTR.replace("\n", " "),
            "// continued comment \\\t\r\n" + UPTR.replace("\n", " "),
        ):
            with self.subTest(declaration=declaration):
                source = replace_aliases(self.types, UPtr=declaration)
                with self.assertRaisesRegex(RuntimeError, "unique ownership"):
                    self.verify_with_types(source)


if __name__ == "__main__":
    unittest.main()
