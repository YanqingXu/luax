#!/usr/bin/env python3
"""Reject Lua/Luau-style C ABI symbols in a linked Luax product binary."""

from __future__ import annotations

import argparse
import re
import subprocess
from pathlib import Path


FORBIDDEN_SYMBOL = re.compile(
    r"(?<![A-Za-z0-9])_?(?:lua|luaL|luaopen|luau)_[A-Za-z0-9_]+"
)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--tool", type=Path, required=True)
    parser.add_argument("--format", choices=("dumpbin", "nm"), required=True)
    args = parser.parse_args()

    binary = args.binary.resolve()
    tool = args.tool.resolve()
    if not binary.is_file():
        raise RuntimeError(f"Luax product binary is missing: {binary}")
    if not tool.is_file():
        raise RuntimeError(f"symbol inspection tool is missing: {tool}")

    command = ([str(tool), "/symbols", str(binary)] if args.format == "dumpbin"
               else [str(tool), "-g", str(binary)])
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
        raise RuntimeError(f"symbol inspection failed ({inspected.returncode}): {detail}")
    if not inspected.stdout.strip():
        raise RuntimeError("symbol inspection returned no output")

    forbidden = sorted(set(FORBIDDEN_SYMBOL.findall(inspected.stdout)))
    if forbidden:
        raise RuntimeError(f"Luax product binary contains C ABI symbols: {forbidden}")

    print(f"Luax product symbol contract passed for {binary.name}.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
