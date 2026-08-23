#!/usr/bin/env python3
"""Run high-signal clang-tidy checks over project translation units."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys


PROJECT_ROOTS = {"src", "tests", "benchmarks", "examples"}
OWNED_ROOTS = PROJECT_ROOTS | {"include"}
CPP_SUFFIXES = {".cc", ".cpp", ".cxx"}
HEADER_SUFFIXES = {".h", ".hpp"}
EXCLUDED_PREFIXES = {("src", "third_party")}
HUNK_PATTERN = re.compile(r"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@")
HIGH_SIGNAL_CHECKS = (
    "-*",
    "bugprone-implicit-widening-of-multiplication-result",
    "bugprone-suspicious-stringview-data-usage",
    "bugprone-unused-return-value",
    "portability-*",
    "-portability-template-virtual-member-function",
    "-portability-avoid-pragma-once",
)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", required=True, help="directory containing compile_commands.json")
    parser.add_argument("--clang-tidy", default="clang-tidy", help="clang-tidy executable")
    parser.add_argument(
        "--diff-range",
        help="Git diff range whose changed lines receive clang-tidy diagnostics",
    )
    return parser.parse_args()


def is_owned_cpp(relative: Path) -> bool:
    return (
        bool(relative.parts)
        and relative.parts[0] in OWNED_ROOTS
        and relative.suffix in CPP_SUFFIXES | HEADER_SUFFIXES
        and not any(relative.parts[: len(prefix)] == prefix for prefix in EXCLUDED_PREFIXES)
    )


def parse_hunk_ranges(diff: str) -> list[list[int]]:
    ranges: list[list[int]] = []
    for line in diff.splitlines():
        match = HUNK_PATTERN.match(line)
        if match is None:
            continue
        start = int(match.group(1))
        count = int(match.group(2) or "1")
        if count == 0:
            continue
        end = start + count - 1
        if ranges and start <= ranges[-1][1] + 1:
            ranges[-1][1] = max(ranges[-1][1], end)
        else:
            ranges.append([start, end])
    return ranges


def changed_line_filter(root: Path, diff_range: str) -> list[dict[str, object]]:
    names = subprocess.run(
        ["git", "diff", "--name-only", "-z", "--diff-filter=ACMRT", diff_range],
        cwd=root,
        check=True,
        capture_output=True,
    ).stdout.decode("utf-8").split("\0")
    filters: list[dict[str, object]] = []
    for name in names:
        if not name:
            continue
        relative = Path(name)
        if not is_owned_cpp(relative):
            continue
        diff = subprocess.run(
            ["git", "diff", "--unified=0", "--no-color", diff_range, "--", name],
            cwd=root,
            check=True,
            capture_output=True,
            text=True,
            encoding="utf-8",
        ).stdout
        ranges = parse_hunk_ranges(diff)
        if ranges:
            filters.append({"name": str((root / relative).resolve()), "lines": ranges})
    return filters


def project_translation_units(root: Path, database_path: Path) -> list[str]:
    with database_path.open(encoding="utf-8") as database_file:
        database = json.load(database_file)

    files: set[str] = set()
    for entry in database:
        source = Path(entry["file"])
        if not source.is_absolute():
            source = Path(entry["directory"]) / source
        source = source.resolve()
        try:
            relative = source.relative_to(root)
        except ValueError:
            continue
        if is_owned_cpp(relative) and source.suffix in CPP_SUFFIXES:
            files.add(str(source))
    return sorted(files)


def main() -> int:
    args = parse_args()
    root = Path(__file__).resolve().parent.parent
    build_dir = Path(args.build_dir)
    if not build_dir.is_absolute():
        build_dir = root / build_dir
    database_path = build_dir / "compile_commands.json"
    if not database_path.is_file():
        print(f"missing compile database: {database_path}", file=sys.stderr)
        return 2

    files = project_translation_units(root, database_path)
    if not files:
        print("compile database contains no project translation units", file=sys.stderr)
        return 2

    line_filter: list[dict[str, object]] | None = None
    if args.diff_range:
        try:
            line_filter = changed_line_filter(root, args.diff_range)
        except (OSError, subprocess.CalledProcessError, UnicodeError) as exc:
            print(f"cannot resolve clang-tidy diff range {args.diff_range!r}: {exc}", file=sys.stderr)
            return 2
        if not line_filter:
            print("clang-tidy: no changed project C++ lines")
            return 0

    checks = ",".join(HIGH_SIGNAL_CHECKS)
    scope = "changed lines across" if line_filter is not None else "all lines in"
    print(f"clang-tidy: checking {scope} {len(files)} project translation units")
    command = [
        args.clang_tidy,
        "-p",
        str(build_dir),
        "--quiet",
        f"--checks={checks}",
        "--warnings-as-errors=*",
    ]
    if line_filter is not None:
        command.append(f"--line-filter={json.dumps(line_filter, separators=(',', ':'))}")
    command.extend(files)
    completed = subprocess.run(
        command,
        cwd=root,
        check=False,
    )
    return completed.returncode


if __name__ == "__main__":
    raise SystemExit(main())
