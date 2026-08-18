#!/usr/bin/env python3
"""Reject unowned Lua/Luau-style C ABI tokens in Luax product artifacts."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable


FORBIDDEN_SYMBOL = re.compile(
    r"(?<![A-Za-z0-9])_?(?:lua|luaL|luaopen|luau)_[A-Za-z0-9_]+"
)


@dataclass(frozen=True)
class Artifact:
    name: str
    path: Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def parse_artifact(value: str) -> Artifact:
    name, separator, raw_path = value.partition("=")
    require(bool(separator) and bool(name) and bool(raw_path),
            f"artifact must use NAME=PATH syntax: {value!r}")
    require(re.fullmatch(r"[a-z][a-z0-9-]*", name) is not None,
            f"artifact name is invalid: {name!r}")
    return Artifact(name, Path(raw_path).resolve())


def find_forbidden_tokens(output: str) -> set[str]:
    return set(FORBIDDEN_SYMBOL.findall(output))


def load_expected_debt(path: Path | None, symbol_format: str) -> dict[str, set[str]]:
    if path is None:
        return {}

    resolved = path.resolve()
    require(resolved.is_file(), f"symbol debt manifest is missing: {resolved}")
    document = json.loads(resolved.read_text(encoding="utf-8"))
    require(document.get("schema_version") == 1,
            "symbol debt manifest has an unsupported schema_version")
    artifacts = document.get("artifacts")
    require(isinstance(artifacts, dict), "symbol debt manifest artifacts must be an object")

    expected: dict[str, set[str]] = {}
    for artifact_name, entry in artifacts.items():
        require(isinstance(entry, dict), f"debt entry for {artifact_name!r} must be an object")
        require(isinstance(entry.get("owner"), str) and bool(entry["owner"]),
                f"debt entry for {artifact_name!r} has no owner")
        formats = entry.get("formats")
        require(isinstance(formats, dict), f"debt entry for {artifact_name!r} has no formats")
        tokens = formats.get(symbol_format)
        require(isinstance(tokens, list) and all(isinstance(token, str) for token in tokens),
                f"debt entry for {artifact_name!r} has no {symbol_format!r} token list")
        require(len(tokens) == len(set(tokens)),
                f"debt entry for {artifact_name!r} contains duplicate tokens")
        for token in tokens:
            require(FORBIDDEN_SYMBOL.fullmatch(token) is not None,
                    f"debt entry for {artifact_name!r} contains a non-C-ABI token: {token!r}")
        expected[artifact_name] = set(tokens)
    return expected


def inspect_artifact(artifact: Artifact, tool: Path, symbol_format: str) -> set[str]:
    binary = artifact.path
    require(binary.is_file(), f"Luax product artifact is missing: {binary}")
    command = ([str(tool), "/symbols", str(binary)] if symbol_format == "dumpbin"
               else [str(tool), "-g", "-C", str(binary)])
    inspected = subprocess.run(
        command,
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if inspected.returncode != 0:
        detail = inspected.stderr.strip() or inspected.stdout.strip()
        raise RuntimeError(
            f"symbol inspection failed for {artifact.name} ({inspected.returncode}): {detail}"
        )
    require(bool(inspected.stdout.strip()),
            f"symbol inspection returned no output for {artifact.name}")
    return find_forbidden_tokens(inspected.stdout)


def verify_artifacts(
    artifacts: Iterable[Artifact],
    tool: Path,
    symbol_format: str,
    debt_manifest: Path | None = None,
) -> list[str]:
    resolved_tool = tool.resolve()
    require(resolved_tool.is_file(), f"symbol inspection tool is missing: {resolved_tool}")
    artifact_list = list(artifacts)
    require(bool(artifact_list), "at least one Luax product artifact is required")
    names = [artifact.name for artifact in artifact_list]
    require(len(names) == len(set(names)), "Luax product artifact names must be unique")

    expected_debt = load_expected_debt(debt_manifest, symbol_format)
    reports: list[str] = []
    for artifact in artifact_list:
        observed = inspect_artifact(artifact, resolved_tool, symbol_format)
        expected = expected_debt.get(artifact.name, set())
        added = sorted(observed - expected)
        removed = sorted(expected - observed)
        require(not added and not removed,
                f"Luax product artifact {artifact.name!r} C ABI debt mismatch; "
                f"unexpected={added}, no-longer-observed={removed}, "
                f"expected={sorted(expected)}")
        if expected:
            reports.append(f"{artifact.name}: acknowledged exact debt {sorted(expected)}")
        else:
            reports.append(f"{artifact.name}: zero C ABI-shaped tokens")
    return reports


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifact", action="append", type=parse_artifact, default=[])
    parser.add_argument("--binary", type=Path,
                        help="deprecated single-artifact spelling; treated as artifact 'binary'")
    parser.add_argument("--tool", type=Path, required=True)
    parser.add_argument("--format", choices=("dumpbin", "nm"), required=True)
    parser.add_argument("--debt-manifest", type=Path)
    args = parser.parse_args()

    artifacts = list(args.artifact)
    if args.binary is not None:
        require(not artifacts, "--binary cannot be combined with --artifact")
        artifacts.append(Artifact("binary", args.binary.resolve()))

    reports = verify_artifacts(artifacts, args.tool, args.format, args.debt_manifest)
    print("Luax product symbol contract passed:")
    for report in reports:
        print(f"  - {report}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
