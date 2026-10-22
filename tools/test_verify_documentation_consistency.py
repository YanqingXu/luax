#!/usr/bin/env python3

from __future__ import annotations

import pathlib
import tempfile
import unittest

import verify_documentation_consistency as verifier


COMPONENT_LIST = ", ".join(verifier.EXPECTED_COMPONENTS)
YANGAME_EVIDENCE_DOCS = (
    "docs/architecture/yangameserver-luax-adapter-authorization.md",
    "docs/architecture/yangameserver-generic-script-port.md",
    "docs/architecture/yangameserver-private-luax-adapter-target.md",
    "docs/architecture/yangameserver-luax-binding-registry.md",
    "docs/architecture/yangameserver-luax-policy-mapping.md",
    "docs/architecture/yangameserver-luax-vertical-script-slices.md",
)


class DocumentationConsistencyTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.temp.name)
        self.build = self.root / "build"
        self.write_fixture()

    def tearDown(self) -> None:
        self.temp.cleanup()

    def write(self, relative: str, text: str) -> None:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def write_fixture(self) -> None:
        self.write("CMakeLists.txt", "project(luax VERSION 0.1.0 LANGUAGES CXX)\n")
        self.write(
            "include/luax/Version.hpp",
            'versionMajor = 0;\nversionMinor = 1;\nversionPatch = 0;\nversion = "0.1.0";\n',
        )
        self.write(".github/workflows/release.yml", 'default: "0.1.0-rc.1"\n')
        self.write(
            ".github/workflows/ci.yml",
            "runs-on: [self-hosted, Linux, X64, luax-linux]\n"
            "cc: gcc-14\n"
            "cxx: g++-14\n"
            "tools/prepare_linux_ci.sh\n"
            "- name: Install and consume exact Release package\n"
            "  run: |\n"
            "    cmake --install build --prefix install\n"
            "    cmake -DLUAX_PACKAGE_ROOT=install "
            "-DLUAX_EXPECTED_SOURCE_REVISION=sha "
            "-DCMAKE_FIND_PACKAGE_NO_PACKAGE_REGISTRY=ON\n"
            "    ctest --test-dir build/installed-consumer\n"
            "# Required-equivalent aggregate CI\n"
            "python3 tools/verify_required_equivalent_ci.py\n"
            "name: required-equivalent-ci-${{ github.sha }}\n",
        )
        common = f"v0.1.0-rc.1 0.1 Core Preview 10 个 {COMPONENT_LIST}\n"
        self.write("README.md", common)
        self.write("CHANGELOG.md", "v0.1.0-rc.1 0.1 Core Preview\n")
        self.write("docs/release/rc-notes-0.1.0.md", "v0.1.0-rc.1 Core Preview\n")
        self.write(
            "docs/release/platform-support.md",
            common
            + "RIDs: `windows-x64`, `linux-x64`, `macos-arm64`. "
            + "正式发布 RID 只有 `windows-x64` 与 `linux-x64`; "
            + "仅本机 Windows / WSL2 Ubuntu 24.04；macos-arm64 不执行\n",
        )
        self.write(
            "plan.md",
            common
            + "M7–M9 生产集成重新开放\n"
            + verifier.CURRENT_YANGAME_BASELINE
            + "\n"
            + verifier.CURRENT_GAME_NET_PIN
            + "\n",
        )
        self.write(
            "docs/adr/0009-private-free-release-governance.md",
            "Status: Accepted\nrequired-equivalent-ci\n"
            "direct_push_prevention=false\n"
            "evidence-only-not-branch-protection\n"
            "cannot prevent the push itself\n",
        )
        for relative in YANGAME_EVIDENCE_DOCS:
            self.write(
                relative,
                "当前可达 YanGameServer 实现基线 "
                f"{verifier.CURRENT_YANGAME_BASELINE}；历史恢复基线 "
                "e2066a3901cc49cc4e3af44a871f8e067a2ac7f2。\n",
            )
        targets = self.build / "CMakeFiles/Export/test/LuaxTargets.cmake"
        targets.parent.mkdir(parents=True, exist_ok=True)
        targets.write_text(
            "".join(f"add_library(Luax::{name} STATIC IMPORTED)\n" for name in verifier.EXPECTED_COMPONENTS),
            encoding="utf-8",
        )

    def assert_rejected(self, expected: str) -> None:
        with self.assertRaisesRegex(verifier.VerificationError, expected):
            verifier.verify_repository(self.root, self.build)

    def test_accepts_matching_truth_sources_and_docs(self) -> None:
        verifier.verify_repository(self.root, self.build)

    def test_rejects_version_header_drift(self) -> None:
        self.write(
            "include/luax/Version.hpp",
            'versionMajor = 0;\nversionMinor = 1;\nversionPatch = 1;\nversion = "0.1.1";\n',
        )
        self.assert_rejected("CMake version")

    def test_rejects_export_component_drift(self) -> None:
        target = self.build / "CMakeFiles/Export/test/LuaxTargets.cmake"
        target.write_text(target.read_text(encoding="utf-8").replace("Luax::Bind", "Luax::Legacy"), encoding="utf-8")
        self.assert_rejected("component set mismatch")

    def test_ignores_nested_stale_build_exports(self) -> None:
        stale = self.build / "package-test/Release/prefix/lib/cmake/Luax/LuaxTargets.cmake"
        stale.parent.mkdir(parents=True, exist_ok=True)
        stale.write_text("add_library(Luax::Runtime STATIC IMPORTED)\n", encoding="utf-8")
        verifier.verify_repository(self.root, self.build)

    def test_rejects_missing_current_export_even_when_nested_export_exists(self) -> None:
        target = self.build / "CMakeFiles/Export/test/LuaxTargets.cmake"
        nested = self.build / "nested/CMakeFiles/Export/test/LuaxTargets.cmake"
        nested.parent.mkdir(parents=True, exist_ok=True)
        nested.write_text(target.read_text(encoding="utf-8"), encoding="utf-8")
        target.unlink()
        self.assert_rejected("no generated LuaxTargets.cmake")

    def test_rejects_closed_m0_m9_claim(self) -> None:
        self.write("README.md", (self.root / "README.md").read_text(encoding="utf-8") + "当前仓库已关闭 M0–M9\n")
        self.assert_rejected("M0-M9 closed claim")

    def test_rejects_old_c_api_claim(self) -> None:
        self.write("CHANGELOG.md", "v0.1.0-rc.1 0.1 Core Preview 安装 `lua_runtime.h`\n")
        self.assert_rejected("legacy C API")

    def test_rejects_seven_component_claim(self) -> None:
        self.write(
            "docs/release/platform-support.md",
            (self.root / "docs/release/platform-support.md").read_text(encoding="utf-8")
            + "package 只含 7 个 Luax:: 组件\n",
        )
        self.assert_rejected("seven-component claim")

    def test_rejects_missing_formal_rid_scope(self) -> None:
        path = self.root / "docs/release/platform-support.md"
        self.write(
            "docs/release/platform-support.md",
            path.read_text(encoding="utf-8").replace(
                "正式发布 RID 只有 `windows-x64` 与 `linux-x64`", "三个正式发布 RID"
            ),
        )
        self.assert_rejected("正式发布 RID")

    def test_rejects_mutable_linux_compiler_or_missing_install_consumer(self) -> None:
        path = self.root / ".github/workflows/ci.yml"
        self.write(
            ".github/workflows/ci.yml",
            path.read_text(encoding="utf-8").replace("gcc-14", "gcc", 1),
        )
        self.assert_rejected("cc: gcc-14")

    def test_rejects_macos_as_a_formal_release_rid(self) -> None:
        path = self.root / ".github/workflows/release.yml"
        self.write(
            ".github/workflows/release.yml",
            path.read_text(encoding="utf-8") + "rid: macos-arm64\n",
        )
        self.assert_rejected("outside the local CI scope")

    def test_rejects_stale_yangame_remote_claim(self) -> None:
        relative = YANGAME_EVIDENCE_DOCS[0]
        self.write(
            relative,
            "本页记录的 YanGameServer SHA 当前无法从远端取得；回退到 e2066a3。\n",
        )
        self.assert_rejected("stale YanGameServer remote claim")


if __name__ == "__main__":
    unittest.main()
