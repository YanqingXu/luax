"""Regressions for equivalent public type spellings in architecture evidence."""

from __future__ import annotations

import unittest

from cpp_type_spelling import (
    PUBLIC_TYPE_SPELLINGS, canonical_type_code, canonicalize_public_type_aliases,
)


class PublicTypeSpellingTests(unittest.TestCase):
    def test_expands_only_explicit_public_aliases(self) -> None:
        for alias, standard in PUBLIC_TYPE_SPELLINGS.items():
            with self.subTest(alias=alias):
                self.assertEqual(canonicalize_public_type_aliases(f"luax::{alias}"), standard)
                for unchanged in (alias, f"Lua::{alias}", f"luax::core::{alias}", f"other::luax::{alias}",
                                  f"another_luax::{alias}", f"luax::{alias}Extra"):
                    self.assertEqual(canonicalize_public_type_aliases(unchanged), unchanged)

    def test_preserves_template_arguments_and_distinct_ownership(self) -> None:
        self.assertEqual(
            canonicalize_public_type_aliases(
                "luax::Unexpect<Error>(error); luax::UPtr<Node> owner; "
                "luax::core::UPtr<Node> snapshot; UPtr<Node> local;"
            ),
            "std::unexpected<Error>(error); std::unique_ptr<Node> owner; "
            "luax::core::UPtr<Node> snapshot; UPtr<Node> local;",
        )

    def test_ignores_comments_and_all_literal_forms(self) -> None:
        unchanged = (
            '// luax::Vec\n/* luax::HashMap */\n'
            '"luax::Str"; u8"luax::Func"; R"text(luax::Map)text"; '
            "'x'; // continued comment \\\nluax::Set\n"
        )
        self.assertEqual(canonicalize_public_type_aliases(unchanged), unchanged)
        self.assertEqual(canonicalize_public_type_aliases(unchanged + "luax::Vec<int>"),
                         unchanged + "std::vector<int>")

    def test_preserves_comments_between_qualified_tokens(self) -> None:
        source = "luax /* owning type */ :: Vec<int> values;"
        self.assertEqual(canonicalize_public_type_aliases(source),
                         "std /* owning type */ :: vector<int> values;")
        self.assertEqual(canonical_type_code(source).strip(), "std::vector<int> values;")

    def test_literals_and_digit_separators_do_not_hide_subsequent_code(self) -> None:
        source = "auto count = 1'000; auto c = L'x'; auto u = u8'y'; luax::Str text;"
        self.assertEqual(canonicalize_public_type_aliases(source),
                         "auto count = 1'000; auto c = L'x'; auto u = u8'y'; std::string text;")


if __name__ == "__main__":
    unittest.main()
