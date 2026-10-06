#!/usr/bin/env python3
"""Exercise the public-API-only Luax command line tool."""

from __future__ import annotations

import argparse
import json
import subprocess
from pathlib import Path


def run(cli: Path, *arguments: str, input_text: str | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(cli), *arguments],
        input=input_text,
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
    )


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def verify_profiles_and_standard_libraries(cli: Path) -> None:
    strict = run(cli, "-e", "return type(1), 17 // 5, integer.add(9007199254740993, 2)")
    require(strict.returncode == 0, f"default strict profile failed: {strict.stderr}")
    require(strict.stdout == "integer\n3\n9007199254740995\n", f"default strict semantics: {strict.stdout!r}")
    explicit = run(cli, "--profile", "strict", "-e", "return type(1), 17 // 5")
    require(explicit.returncode == 0 and explicit.stdout == "integer\n3\n", "explicit strict profile")
    implicit_global = run(cli, "-e", "unintended_global = 1; return unintended_global")
    require(implicit_global.returncode == 1, "default strict rejects implicit global assignment")
    compat = run(cli, "--profile", "compat", "-e", "legacy_global = 42; return legacy_global, debug, time, json")
    require(compat.returncode == 0 and compat.stdout == "42\nnil\nnil\nnil\n",
            f"explicit compat profile changed: {compat.stdout!r} {compat.stderr}")
    compat_floor = run(cli, "--profile", "compat", "-e", "return 17 // 5")
    require(compat_floor.returncode == 1, "compat must retain its existing parser rules")
    bad_profile = run(cli, "--profile", "unknown", "-e", "return 1")
    require(bad_profile.returncode == 64, "invalid profile is a usage error")

    libraries = run(cli, "-e", """
        local stream = random.new(7)
        local copy = random.clone(stream)
        local current = time.now_ms()
        return type(debug.info(1)), time.format_utc(0), current == time.now_ms(), current > 0,
            type(log.info), utf8.len(utf8.char(20013, 25991)),
            json.encode(json.decode('{"id":9007199254740993}')),
            codec.hexencode('Luax'), random.integer(stream, -99, 99) == random.integer(copy, -99, 99)
    """)
    require(libraries.returncode == 0, f"new libraries unavailable in CLI: {libraries.stderr}")
    require(libraries.stdout == 'table\n1970-01-01T00:00:00.000Z\ntrue\ntrue\nfunction\n2\n'
            '{"id":9007199254740993}\n4c756178\ntrue\n', f"new library results: {libraries.stdout!r}")
    logged = run(cli, "-e", """
        for i = 1, 16 do log.info('cli-event', {id=9007199254740993, ok=true}) end
        return 'script-result'
    """)
    require(logged.returncode == 0 and logged.stdout == "script-result\n",
            f"development logging must preserve stdout: {logged.stdout!r} {logged.stderr!r}")
    require('cli-event' in logged.stderr and '9007199254740993' in logged.stderr,
            f"development sink did not emit to stderr: {logged.stderr!r}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cli", type=Path, required=True)
    parser.add_argument("--fixture", type=Path, required=True)
    args = parser.parse_args()

    # Independent Python oracle for the complete new-library data path.
    mask = (1 << 64) - 1
    state = 123456789
    checksum = id_sum = delta_sum = 0
    for index in range(1, 1001):
        while True:
            state = (state + 0x9E3779B97F4A7C15) & mask
            bits = state
            bits = ((bits ^ (bits >> 30)) * 0xBF58476D1CE4E5B9) & mask
            bits = ((bits ^ (bits >> 27)) * 0x94D049BB133111EB) & mask
            bits ^= bits >> 31
            if bits >= (1 << 64) % 2001:
                break
        delta = bits % 2001 - 1000
        identifier = (1 << 53) + index
        wire = json.dumps({"id": identifier, "name": "中文", "samples": [index, -index], "delta": delta},
                          ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode("utf-8")
        for byte in wire:
            checksum = (checksum * 131 + byte) % 1000000007
        id_sum += identifier
        delta_sum += delta
    pipeline = run(args.cli, str(args.fixture.parent / "luax_standard_library_pipeline.lua"))
    require(pipeline.returncode == 0, f"standard-library pipeline failed: {pipeline.stderr}")
    require(json.loads(pipeline.stdout) == {"count": 1000, "id_sum": id_sum, "delta_sum": delta_sum,
            "codepoints": 2000, "checksum": checksum, "clock_stable": True},
            f"pipeline differs from independent oracle: {pipeline.stdout!r}")
    require('"pipeline.complete"' in pipeline.stderr and f'"id_sum"={id_sum}' in pipeline.stderr,
            f"pipeline log lost exact integer data: {pipeline.stderr!r}")

    stdin = run(args.cli, "-", input_text=" " * (4096 + 17) + "return 'stdin'")
    require(stdin.returncode == 0 and stdin.stdout == "stdin\n",
            f"stdin across read-buffer boundaries failed: {stdin.stdout!r} {stdin.stderr!r}")
    oversized = run(args.cli, "-", input_text=" " * (1024 * 1024 + 1))
    require(oversized.returncode == 66 and "1 MiB CLI input limit" in oversized.stderr,
            f"oversized stdin was not an input error: {oversized.returncode} {oversized.stderr!r}")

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

    minimum_integer = run(args.cli, "-e", "return ...", "--integer", "-9223372036854775808")
    require(minimum_integer.returncode == 0 and minimum_integer.stdout == "-9223372036854775808\n",
            f"minimum signed integer changed: {minimum_integer.stdout!r} {minimum_integer.stderr!r}")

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

    verify_profiles_and_standard_libraries(args.cli)

    print("Luax CLI contract passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
