#!/usr/bin/env python3
"""使用本地示例辅助代码的公开 SDK 使用方回归测试。"""

from pathlib import Path
import tempfile
import unittest

import verify_m3_no_c_abi_contract as verifier


class ConsumerBoundaryTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.consumer = Path("tests/contract/consumer.cpp")
        self.write("CMakeLists.txt", "add_executable(consumer tests/contract/consumer.cpp)\n")

    def tearDown(self) -> None:
        self.temp.cleanup()

    def write(self, relative: str | Path, text: str) -> None:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def verify(self) -> None:
        verifier.verify_runtime_consumers(self.root)

    def test_direct_public_sdk_consumer_is_accepted(self) -> None:
        self.write(self.consumer, "#include <luax/Runtime.hpp>\n")
        self.verify()

    def test_transitive_example_helpers_and_include_cycles_are_accepted(self) -> None:
        self.write(self.consumer, '#include "concurrent.hpp"\n')
        self.write("examples/game_reference/concurrent.hpp", '#include "common.hpp"\n')
        self.write("examples/game_reference/common.hpp",
                   '#include "concurrent.hpp"\n#include <luax/Runtime.hpp>\n')
        self.verify()

    def test_helper_cannot_hide_a_private_source_header(self) -> None:
        self.write(self.consumer, '#include "../../src/helper.hpp"\n#include <luax/Runtime.hpp>\n')
        self.write("src/helper.hpp", "// private implementation\n")
        with self.assertRaisesRegex(RuntimeError, "private source-tree header"):
            self.verify()

    def test_helper_cannot_hide_internal_angle_includes_or_types(self) -> None:
        self.write(self.consumer, '#include "helper.hpp"\n#include <luax/Runtime.hpp>\n')
        for text in ('#include <core/value.hpp>\n', 'using State = Lua::LuaState;\n',
                     'using State = luax::core::LuaState;\n', 'namespace luax::core {}\n',
                     'namespace Lua {}\n', 'lua_State* state;\n'):
            with self.subTest(text=text):
                self.write("tests/contract/helper.hpp", text)
                with self.assertRaisesRegex(RuntimeError, "crosses the public boundary"):
                    self.verify()

    def test_missing_local_header_is_rejected(self) -> None:
        self.write(self.consumer, '#include "missing.hpp"\n#include <luax/Runtime.hpp>\n')
        with self.assertRaisesRegex(RuntimeError, "unresolved local header"):
            self.verify()

    def test_helper_without_public_sdk_dependency_is_rejected(self) -> None:
        self.write(self.consumer, '#include "helper.hpp"\n')
        self.write("tests/contract/helper.hpp", "// no SDK dependency\n")
        with self.assertRaisesRegex(RuntimeError, "does not consume the Luax public C\\+\\+ API"):
            self.verify()


if __name__ == "__main__":
    unittest.main()
