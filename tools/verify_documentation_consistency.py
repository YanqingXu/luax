#!/usr/bin/env python3
"""面向发布的文档偏离产品权威来源时安全拒绝。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
import pathlib
import re
import sys


EXPECTED_COMPONENTS = (
    "Common",
    "Ast",
    "Bytecode",
    "Bundle",
    "VM",
    "Compiler",
    "Host",
    "Runtime",
    "DevelopmentRuntime",
    "Bind",
)

RELEASE_DOCS = (
    "README.md",
    "CHANGELOG.md",
    "docs/release/rc-notes-0.1.0.md",
    "docs/release/platform-support.md",
    "plan.md",
)

YANGAME_EVIDENCE_DOCS = (
    "docs/architecture/yangameserver-luax-adapter-authorization.md",
    "docs/architecture/yangameserver-generic-script-port.md",
    "docs/architecture/yangameserver-private-luax-adapter-target.md",
    "docs/architecture/yangameserver-luax-binding-registry.md",
    "docs/architecture/yangameserver-luax-policy-mapping.md",
    "docs/architecture/yangameserver-luax-vertical-script-slices.md",
)

CURRENT_YANGAME_BASELINE = "c58d17657ecddf36e70cea1eced5af30dd1266bd"
HISTORICAL_YANGAME_BASELINE = "e2066a3901cc49cc4e3af44a871f8e067a2ac7f2"
CURRENT_GAME_NET_PIN = "8e4a6edfe22ca43e3308e36ec31bf7f2dea14ac7"

STALE_CLAIMS = (
    (re.compile(r"当前仓库已关闭\s*M0\s*[–-]\s*M9", re.IGNORECASE), "M0-M9 closed claim"),
    (re.compile(r"M0\s*[–-]\s*M9[^\n]{0,120}(?:已经|均已)完成", re.IGNORECASE), "M0-M9 complete claim"),
    (re.compile(r"7\s*个[^\n]{0,80}(?:Luax::|组件)", re.IGNORECASE), "seven-component claim"),
    (re.compile(r"安装\s*`lua_runtime\.h`", re.IGNORECASE), "installed legacy C API claim"),
    (re.compile(r"公开\s*`luaL_load(?:buffer|string|file)`", re.IGNORECASE), "public legacy loader claim"),
    (re.compile(r"`lua_production_worker`", re.IGNORECASE), "retired production worker claim"),
    (re.compile(r"native-module\s+重复生命周期", re.IGNORECASE), "retired native-module soak claim"),
    (re.compile(r"`LUA_CPP_BUILD_DEBUGGER`", re.IGNORECASE), "retired debugger build option claim"),
    (re.compile(r"`(?:remote_protocol|debugger_expression)`", re.IGNORECASE), "retired fuzz target claim"),
    (re.compile(r"protected[- ]main", re.IGNORECASE), "obsolete protected-main claim"),
    (re.compile(r"受保护主干", re.IGNORECASE), "obsolete protected-main claim"),
)


class VerificationError(RuntimeError):
    pass


def read_text(path: pathlib.Path) -> str:
    try:
        return path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as exc:
        raise VerificationError(f"cannot read {path}: {exc}") from exc


def extract_cmake_version(text: str) -> str:
    match = re.search(
        r"\bproject\s*\(\s*luax\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\b",
        text,
        re.IGNORECASE,
    )
    if not match:
        raise VerificationError("CMakeLists.txt does not declare project(luax VERSION X.Y.Z)")
    return match.group(1)


def extract_header_version(text: str) -> str:
    major = re.search(r"\bversionMajor\s*=\s*([0-9]+)\s*;", text)
    minor = re.search(r"\bversionMinor\s*=\s*([0-9]+)\s*;", text)
    patch = re.search(r"\bversionPatch\s*=\s*([0-9]+)\s*;", text)
    value = re.search(r'\bversion\s*=\s*"([0-9]+\.[0-9]+\.[0-9]+)"\s*;', text)
    if not all((major, minor, patch, value)):
        raise VerificationError("Version.hpp does not expose complete numeric and string versions")
    numeric = f"{major.group(1)}.{minor.group(1)}.{patch.group(1)}"
    if numeric != value.group(1):
        raise VerificationError(
            f"Version.hpp numeric version {numeric} differs from string version {value.group(1)}"
        )
    return numeric


def extract_exported_components(targets_text: str) -> set[str]:
    return set(re.findall(r"\badd_library\s*\(Luax::([A-Za-z0-9_]+)\s+", targets_text))


def verify_export_graph(build_dir: pathlib.Path) -> None:
    # 只有当前 CMake 二进制目录生成的导出图才是权威来源。
    # 测试和包使用方构建可能在 build_dir 下创建嵌套构建树；
    # 递归扫描整个目录，会使陈旧的嵌套安装
    # 有机会导致此门禁失败或通过。
    export_dir = build_dir / "CMakeFiles" / "Export"
    target_files = sorted(export_dir.rglob("LuaxTargets.cmake"))
    if not target_files:
        raise VerificationError(f"no generated LuaxTargets.cmake found below {export_dir}")

    expected = set(EXPECTED_COMPONENTS)
    for path in target_files:
        actual = extract_exported_components(read_text(path))
        if actual != expected:
            missing = sorted(expected - actual)
            extra = sorted(actual - expected)
            raise VerificationError(
                f"{path} component set mismatch; missing={missing}, extra={extra}"
            )


def require(text: str, token: str, path: str) -> None:
    if token not in text:
        raise VerificationError(f"{path} does not contain required text: {token}")


def verify_release_docs(root: pathlib.Path, version: str) -> None:
    candidate = f"v{version}-rc.1"
    docs: dict[str, str] = {}
    for relative in RELEASE_DOCS:
        text = read_text(root / relative)
        docs[relative] = text
        require(text, candidate, relative)

    require(docs["README.md"], "0.1 Core Preview", "README.md")
    require(docs["CHANGELOG.md"], "0.1 Core Preview", "CHANGELOG.md")
    require(docs["docs/release/rc-notes-0.1.0.md"], "Core Preview", "RC notes")
    require(docs["plan.md"], "M7–M9 生产集成重新开放", "plan.md")
    require(docs["plan.md"], CURRENT_YANGAME_BASELINE, "plan.md")
    require(docs["plan.md"], CURRENT_GAME_NET_PIN, "plan.md")

    component_docs = (
        "README.md",
        "docs/release/platform-support.md",
        "plan.md",
    )
    for relative in component_docs:
        text = docs[relative]
        require(text, "10 个", relative)
        for component in EXPECTED_COMPONENTS:
            require(text, component, relative)

    platform = docs["docs/release/platform-support.md"]
    for rid in ("windows-x64", "linux-x64"):
        require(platform, rid, "platform support")
    require(platform, "正式发布 RID 只有 `windows-x64` 与 `linux-x64`", "platform support")
    require(platform, "WSL2 Ubuntu 24.04", "platform support")
    require(platform, "仅本机", "platform support")

    for relative, text in docs.items():
        for pattern, label in STALE_CLAIMS:
            if pattern.search(text):
                raise VerificationError(f"{relative} contains stale {label}")

    for relative in YANGAME_EVIDENCE_DOCS:
        text = read_text(root / relative)
        if "本页记录的 YanGameServer SHA 当前无法从远端取得" in text:
            raise VerificationError(f"{relative} contains stale YanGameServer remote claim")
        require(text, CURRENT_YANGAME_BASELINE, relative)
        require(text, HISTORICAL_YANGAME_BASELINE, relative)

    workflow = read_text(root / ".github/workflows/release.yml")
    require(workflow, f'default: "{version}-rc.1"', "release workflow")
    if "rid: macos-arm64" in workflow or "windows-x64 linux-x64 macos-arm64" in workflow:
        raise VerificationError(
            "release workflow publishes macos-arm64 outside the local CI scope"
        )

    ci_workflow = read_text(root / ".github/workflows/ci.yml")
    for token in (
        "runs-on: [self-hosted, Linux, X64, luax-linux]",
        "cc: gcc-14",
        "cxx: g++-14",
        "tools/prepare_linux_ci.sh",
        "Install and consume exact Release package",
        "cmake --install build --prefix",
        "-DLUAX_PACKAGE_ROOT=",
        "-DLUAX_EXPECTED_SOURCE_REVISION=",
        "-DCMAKE_FIND_PACKAGE_NO_PACKAGE_REGISTRY=ON",
        "ctest --test-dir build/installed-consumer",
        "Required-equivalent aggregate CI",
        "tools/verify_required_equivalent_ci.py",
        "required-equivalent-ci-${{ github.sha }}",
    ):
        require(ci_workflow, token, "CI workflow")

    governance_adr = read_text(
        root / "docs/adr/0009-private-free-release-governance.md"
    )
    for token in (
        "Status: Accepted",
        "required-equivalent-ci",
        "direct_push_prevention=false",
        "evidence-only-not-branch-protection",
        "cannot prevent the push itself",
    ):
        require(governance_adr, token, "ADR-0009")


def verify_repository(root: pathlib.Path, build_dir: pathlib.Path) -> None:
    cmake_version = extract_cmake_version(read_cmake_evidence(root))
    header_version = extract_header_version(read_text(root / "include/luax/Version.hpp"))
    if cmake_version != header_version:
        raise VerificationError(
            f"CMake version {cmake_version} differs from Version.hpp {header_version}"
        )
    verify_export_graph(build_dir)
    verify_release_docs(root, cmake_version)


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=pathlib.Path, required=True)
    parser.add_argument("--build-dir", type=pathlib.Path, required=True)
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        verify_repository(args.root.resolve(), args.build_dir.resolve())
    except VerificationError as exc:
        print(f"documentation consistency verification failed: {exc}", file=sys.stderr)
        return 1
    print(
        "Documentation is consistent with version 0.1.0, "
        "v0.1.0-rc.1, and the 10-component Luax export graph."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
