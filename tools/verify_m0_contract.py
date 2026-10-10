#!/usr/bin/env python3
"""验证不可变的 Luax M0 产品与来源合同。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path


EXPECTED_UPSTREAMS = {
    "yanlua": (
        "https://github.com/YanqingXu/lua.git",
        "4ff251ccf45370cd7ddd8b3fe4dfcfeac6cf1a63",
    ),
    "luau": (
        "https://github.com/luau-lang/luau.git",
        "6dafc0dd9909efe534c825d1b1184644e1f7a4e4",
    ),
    "sol2": (
        "https://github.com/ThePhD/sol2.git",
        "c1f95a773c6f8f4fde8ca3efe872e7286afe4444",
    ),
    "yangameserver": (
        "https://github.com/YanqingXu/YanGameServer.git",
        "89e08cfc6984358780ab6659d6c05a33dfd00827",
    ),
    "game-net-core": (
        "https://github.com/YanqingXu/game-net-core.git",
        "944f7222d7aa7a36e12ffda4ad038ec3ae7d30d7",
    ),
}

REQUIRED_ADRS = [
    "0001-no-lua-c-abi.md",
    "0002-dependency-direction.md",
    "0003-numeric-and-domain-id-semantics.md",
    "0004-owner-thread-and-handle-lifetime.md",
    "0005-result-and-error-model.md",
    "0006-structured-async-continuations.md",
    "0007-production-bytecode-only.md",
]


class ContractError(RuntimeError):
    pass


def require(condition: bool, message: str) -> None:
    if not condition:
        raise ContractError(message)


def read_text(path: Path) -> str:
    require(path.is_file(), f"required file is missing: {path}")
    return path.read_text(encoding="utf-8")


def run_git(root: Path, *args: str, check: bool = True) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(
        ["git", "-C", str(root), *args],
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
    )
    if check and result.returncode != 0:
        detail = result.stderr.strip() or result.stdout.strip()
        raise ContractError(f"git {' '.join(args)} failed: {detail}")
    return result


def verify_manifest(root: Path) -> dict[str, object]:
    manifest_path = root / "upstream" / "manifest.json"
    try:
        manifest = json.loads(read_text(manifest_path))
    except json.JSONDecodeError as error:
        raise ContractError(f"invalid JSON in {manifest_path}: {error}") from error

    require(manifest.get("schema") == "luax.upstream-manifest/v1", "unexpected manifest schema")
    require(manifest.get("capturedAt") == "2026-08-18", "manifest baseline date changed")
    policy = manifest.get("policy")
    require(isinstance(policy, dict), "manifest policy must be an object")
    require(policy.get("immutablePins") is True, "upstream pins must be immutable")
    require(policy.get("luauIsRuntimeDependency") is False, "Luau must remain reference-only")
    require(policy.get("sol2IsRuntimeDependency") is False, "sol2 must remain design-reference-only")
    require(policy.get("yanluaHistoryImported") is True, "YanLua history import must be recorded")
    require(policy.get("futurePortsRequireLedgerEntry") is True, "future ports require ledger entries")

    upstreams = manifest.get("upstreams")
    require(isinstance(upstreams, dict), "manifest upstreams must be an object")
    require(set(upstreams) == set(EXPECTED_UPSTREAMS), "manifest upstream set changed")
    for name, (repository, commit) in EXPECTED_UPSTREAMS.items():
        entry = upstreams.get(name)
        require(isinstance(entry, dict), f"upstream {name} must be an object")
        require(entry.get("repository") == repository, f"repository URL mismatch for {name}")
        require(entry.get("commit") == commit, f"commit mismatch for {name}")
        require(re.fullmatch(r"[0-9a-f]{40}", commit) is not None, f"invalid SHA for {name}")
        require(entry.get("license") == "MIT", f"license mismatch for {name}")
    return manifest


def verify_git_provenance(root: Path) -> None:
    require((root / ".git").exists(), "M0 verification requires a Git checkout")
    yanlua_sha = EXPECTED_UPSTREAMS["yanlua"][1]
    ancestry = run_git(root, "merge-base", "--is-ancestor", yanlua_sha, "HEAD", check=False)
    require(ancestry.returncode == 0, "pinned YanLua commit is not an ancestor of HEAD")

    tracked_references = run_git(root, "ls-files", "lua_cpp", "luau", "sol2").stdout.splitlines()
    require(not tracked_references, "local lua_cpp/, luau/, or sol2/ reference repositories are tracked")
    for probe in ("lua_cpp/.luax-ignore-probe", "luau/.luax-ignore-probe", "sol2/.luax-ignore-probe"):
        ignored = run_git(root, "check-ignore", "--quiet", probe, check=False)
        require(ignored.returncode == 0, f"{probe.split('/')[0]}/ is not ignored")


def verify_decisions(root: Path) -> None:
    adr_dir = root / "docs" / "adr"
    index = read_text(adr_dir / "README.md")
    for filename in REQUIRED_ADRS:
        text = read_text(adr_dir / filename)
        require(re.search(r"(?m)^Status: Accepted\s*$", text) is not None, f"ADR not accepted: {filename}")
        require(filename in index, f"ADR index does not reference {filename}")

    cmake = read_cmake_evidence(root)
    require(
        re.search(r"project\s*\(\s*luax\s+VERSION\s+0\.1\.0\s+LANGUAGES\s+CXX\s*\)", cmake) is not None,
        "CMake project identity must be luax 0.1.0 during the core-preview cycle",
    )
    require("lua_core" not in cmake and "LuaCpp::" not in cmake,
            "LUX-305 must not restore the deleted YanLua compatibility target")
    require(re.search(r"add_subdirectory\s*\([^)]*luau", cmake, re.IGNORECASE) is None, "Luau is a linked source dependency")
    require(re.search(r"(?:add_subdirectory|find_package|FetchContent_Declare)\s*\([^)]*sol2",
                      cmake, re.IGNORECASE) is None, "sol2 is a linked source dependency")


def verify_traceability_documents(root: Path) -> None:
    ledger = read_text(root / "upstream" / "porting-ledger.md")
    matrix = read_text(root / "upstream" / "luau-feature-matrix.md")
    notices = read_text(root / "THIRD_PARTY_NOTICES.md")
    baseline = read_text(root / "docs" / "baselines" / "yanlua-4ff251c-windows-msvc-release.md")
    linux_baseline = read_text(root / "docs" / "baselines" / "luax-2d4e8da-linux-gcc-clang.md")
    for name, (_, commit) in EXPECTED_UPSTREAMS.items():
        require(commit in read_text(root / "upstream" / "manifest.json"), f"manifest lost {name} pin")
    require(EXPECTED_UPSTREAMS["yanlua"][1] in ledger, "porting ledger lacks YanLua baseline")
    require(EXPECTED_UPSTREAMS["luau"][1] in matrix, "feature matrix lacks Luau pin")
    require(EXPECTED_UPSTREAMS["luau"][1] in notices, "third-party notices lack Luau pin")
    require(EXPECTED_UPSTREAMS["sol2"][1] in ledger, "porting ledger lacks sol2 design-reference pin")
    require("143 exports" in baseline, "baseline lacks export-symbol evidence")
    require("47 registered tests passed" in baseline, "baseline lacks correctness evidence")
    require("30,445,568 bytes" in baseline, "baseline lacks observed peak-memory evidence")
    require("41 registered Linux tests passed" in linux_baseline, "Linux baseline lacks correctness evidence")
    require("600 total runs" in linux_baseline, "Linux baseline lacks fuzz-smoke evidence")
    require("saved crash artifacts = 0" in linux_baseline, "fuzz smoke produced crash artifacts")
    require((root / "goal.md").is_file() and (root / "plan.md").is_file(), "goal or plan is missing")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    root = args.root.resolve()

    try:
        verify_manifest(root)
        verify_git_provenance(root)
        verify_decisions(root)
        verify_traceability_documents(root)
    except ContractError as error:
        print(f"[FAIL] Luax M0 contract: {error}", file=sys.stderr)
        return 1

    print("[PASS] Luax M0 contract: identity, provenance, ADRs, baseline, and reference isolation")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
