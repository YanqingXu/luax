#!/usr/bin/env python3
"""保持中立异步传输存储不含所有权别名。"""

from __future__ import annotations

from pathlib import Path
import re
import sys
import unittest
from unittest.mock import patch

import verify_m6_async_transfer as verifier


PTR_LEAKS = (
    "Ptr<int> owner;",
    "Ptr <int> owner;",
    "luax::Ptr<int> owner;",
    "luax :: Ptr <int> owner;",
    "::luax :: Ptr <const int> owner;",
    "luax\n::\tPtr\n<int> owner;",
    "Ptr/* owner */<int> owner;",
    "luax::Ptr /* owner\n */ <int> owner;",
    "Ptr // owner\n<int> owner;",
)


class TransferOwnershipTests(unittest.TestCase):
    def test_original_forbidden_tokens_are_still_rejected(self) -> None:
        for token in ("ObjectHandle", "RetainedValueHandle", "std::shared_ptr", "std::unique_ptr",
                      "std::function", "std::move_only_function", "Lua::"):
            with self.subTest(token=token):
                with self.assertRaisesRegex(SystemExit, re.escape("contains forbidden " + repr(token))):
                    verifier.reject_transfer_ownership(token)

    def test_public_ptr_spelling_and_separators_are_rejected(self) -> None:
        for source in PTR_LEAKS:
            with self.subTest(source=source):
                with self.assertRaisesRegex(SystemExit, "TransferValue/AwaitRequest storage"):
                    verifier.reject_transfer_ownership(source)

    def test_other_exact_public_owner_aliases_are_rejected(self) -> None:
        for source in ("luax::UPtr<int> owner;", "luax::Func<void()> callback;",
                       "luax /* owner */ :: UPtr<int> owner;",
                       "luax :: Func<void()> callback;"):
            with self.subTest(source=source):
                with self.assertRaisesRegex(SystemExit, "TransferValue/AwaitRequest storage"):
                    verifier.reject_transfer_ownership(source)

    def test_private_core_names_and_declarations_are_rejected(self) -> None:
        for source in ("luax::core::Str value;", "luax /* core */ :: core :: Value value;",
                       "namespace luax::core {}", "namespace luax { namespace core {} }",
                       "namespace Lua {}", "Lua /* old core */ :: Value value;"):
            with self.subTest(source=source):
                with self.assertRaisesRegex(SystemExit, "TransferValue/AwaitRequest storage"):
                    verifier.reject_transfer_ownership(source)

    def test_names_containing_ptr_are_not_owner_aliases(self) -> None:
        for source in ("OtherPtr<int> value;", "MyPtr<int> value;", "PtrOwner<int> value;", "int Ptr = 0;"):
            with self.subTest(source=source):
                verifier.reject_transfer_ownership(source)


class TransferOwnershipIntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.root = Path(__file__).resolve().parents[1]
        cls.async_path = cls.root / "include/luax/Async.hpp"
        cls.safe_async = cls.async_path.read_text(encoding="utf-8")
        cls.real_read = staticmethod(Path.read_text)

    def verify_with_async(self, source: str) -> int:
        def read_override(path: Path, *args, **kwargs) -> str:
            if path == self.async_path:
                return source
            return self.real_read(path, *args, **kwargs)

        with patch.object(Path, "read_text", new=read_override), \
                patch.object(sys, "argv", ["verify_m6_async_transfer.py", "--root", str(self.root)]), \
                patch("builtins.print"):
            return verifier.main()

    def test_main_accepts_actual_safe_async_and_calls_ownership_guard(self) -> None:
        with patch.object(verifier, "reject_transfer_ownership",
                          wraps=verifier.reject_transfer_ownership) as guard:
            self.assertEqual(self.verify_with_async(self.safe_async), 0)
        guard.assert_called_once_with(self.safe_async)

    def test_main_rejects_standard_and_public_owner_leaks(self) -> None:
        for source in ("std::shared_ptr<int> owner;", "std::unique_ptr<int> owner;", *PTR_LEAKS):
            with self.subTest(source=source):
                with self.assertRaisesRegex(SystemExit, "TransferValue/AwaitRequest storage"):
                    self.verify_with_async(self.safe_async + "\n" + source)

    def test_main_accepts_other_ptr_name(self) -> None:
        self.assertEqual(self.verify_with_async(self.safe_async + "\nOtherPtr<int> value;"), 0)

    def test_main_keeps_required_standard_spelling_checks(self) -> None:
        replacements = (
            ("std::bit_cast<std::uint64_t>", "std::bit_cast<u64>"),
            ("using AwaitRequest = std::variant<", "using AwaitRequest = Var<"),
        )
        for before, after in replacements:
            with self.subTest(before=before):
                self.assertIn(before, self.safe_async)
                with self.assertRaisesRegex(SystemExit, "is missing"):
                    self.verify_with_async(self.safe_async.replace(before, after))


if __name__ == "__main__":
    unittest.main()
