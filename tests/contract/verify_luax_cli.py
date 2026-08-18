#!/usr/bin/env python3
"""Exercise the public-API-only Luax command line tool."""

from __future__ import annotations

import argparse
import subprocess
from pathlib import Path


def run(cli: Path, *arguments: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(cli), *arguments],
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
    )


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cli", type=Path, required=True)
    parser.add_argument("--fixture", type=Path, required=True)
    args = parser.parse_args()

    inline = run(args.cli, "-e", "return true, 6 * 7, 'cli'")
    require(inline.returncode == 0, f"inline execution failed: {inline.stderr}")
    require(inline.stdout == "true\n42\ncli\n", f"unexpected inline output: {inline.stdout!r}")

    chunk_argument = run(args.cli, "-e", "return ...", "--string", "direct")
    require(chunk_argument.returncode == 0, f"typed chunk execution failed: {chunk_argument.stderr}")
    require(chunk_argument.stdout == "direct\n", f"unexpected chunk argument: {chunk_argument.stdout!r}")

    exact_integer = run(args.cli, "-e", "return ...", "--integer", "9223372036854775807")
    require(exact_integer.returncode == 0, f"exact integer execution failed: {exact_integer.stderr}")
    require(exact_integer.stdout == "9223372036854775807\n",
            f"exact integer lost precision: {exact_integer.stdout!r}")

    entry = run(
        args.cli,
        "--entry",
        "combine",
        "--number",
        "40",
        "--bool",
        "true",
        "--string",
        "typed",
        str(args.fixture),
    )
    require(entry.returncode == 0, f"typed entry execution failed: {entry.stderr}")
    require(entry.stdout == "42\ntrue\ntyped\n", f"unexpected typed entry output: {entry.stdout!r}")

    missing = run(args.cli, "--entry", "missing", str(args.fixture))
    require(missing.returncode == 1, f"missing entry exit code was {missing.returncode}")
    require("loading/symbol_not_found" in missing.stderr, f"missing entry was misclassified: {missing.stderr}")

    syntax = run(args.cli, "-e", "return )")
    require(syntax.returncode == 1, f"syntax failure exit code was {syntax.returncode}")
    require("compilation/syntax_error" in syntax.stderr, f"syntax failure was misclassified: {syntax.stderr}")

    invalid = run(args.cli, "--bool", "maybe", str(args.fixture))
    require(invalid.returncode == 64, f"usage failure exit code was {invalid.returncode}")

    integer_overflow = run(args.cli, "--integer", "9223372036854775808", str(args.fixture))
    require(integer_overflow.returncode == 64,
            f"integer overflow usage exit code was {integer_overflow.returncode}")

    version = run(args.cli, "--version")
    require(version.returncode == 0 and version.stdout == "Luax 0.1.0 (M2 preview)\n",
            f"version output mismatch: {version.stdout!r} {version.stderr!r}")

    print("Luax CLI contract passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
