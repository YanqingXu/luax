#!/usr/bin/env python3
"""Verify that runtime benchmark evidence embeds the exact build Git SHA."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", required=True, type=Path)
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("--expected-sha", required=True)
    args = parser.parse_args()

    expected = args.expected_sha.lower()
    if re.fullmatch(r"[0-9a-f]{40}", expected) is None:
        print("expected SHA is not lowercase 40-hex", file=sys.stderr)
        return 1
    try:
        report = json.loads(args.report.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        print(f"cannot read benchmark report: {error}", file=sys.stderr)
        return 1
    actual = report.get("git_sha")
    if actual != expected:
        print(f"benchmark SHA mismatch: expected {expected}, got {actual!r}", file=sys.stderr)
        return 1

    result = subprocess.run(
        ["git", "-C", str(args.root), "rev-parse", "HEAD"],
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
    )
    if result.returncode != 0 or result.stdout.strip().lower() != expected:
        print("benchmark expected SHA does not match checkout HEAD", file=sys.stderr)
        return 1

    print(f"[PASS] runtime benchmark embeds exact Git SHA {expected}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
