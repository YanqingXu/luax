#!/usr/bin/env python3
"""Reject hosted/retired platforms and accidental short-CI/endurance queue mixing.

Routing intentionally uses canonical one-line YAML forms. General YAML syntax and
expression validation belongs to actionlint; this contract limits execution sites.
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

from verify_required_equivalent_ci import REQUIRED_JOB_IDS

WINDOWS = "[self-hosted, Windows, X64, luax-windows]"
LINUX = "[self-hosted, Linux, X64, luax-linux]"
ENDURANCE = "[self-hosted, Linux, X64, luax-endurance]"
MATRIX = "${{ matrix.runner }}"
TRUSTED = "${{ github.event_name != 'pull_request' || github.event.pull_request.head.repo.full_name == github.repository }}"
WORKFLOWS = ("ci.yml", "nightly.yml", "release.yml", "rc-observation.yml")


def verify_workflow(name: str, source: str) -> None:
    if "\njobs:\n" not in source:
        raise ValueError(f"{name}: missing jobs")
    jobs = source.split("\njobs:\n", 1)[1]
    parts = re.split(r"^  ([A-Za-z][A-Za-z0-9_-]*):\s*$", jobs, flags=re.M)
    pairs = list(zip(parts[1::2], parts[2::2]))
    ids = [job_id for job_id, _ in pairs]
    if not ids or len(ids) != len(set(ids)):
        raise ValueError(f"{name}: missing or duplicate job IDs")
    if name == "ci.yml" and set(ids) != set(REQUIRED_JOB_IDS) | {"required-equivalent-ci"}:
        raise ValueError("ci.yml: required job set mismatch")
    for job_id, body in pairs:
        routes = re.findall(r"^    runs-on: (.+)$", body, re.M)
        allowed = {ENDURANCE} if name == "nightly.yml" else {WINDOWS, LINUX, MATRIX}
        if len(routes) != 1 or routes[0] not in allowed:
            raise ValueError(f"{name}/{job_id}: unsupported runner route")
        if routes[0] == MATRIX:
            runners = re.findall(r"^\s+(?:- )?runner: (.+)$", body, re.M)
            if sorted(runners) != sorted((WINDOWS, LINUX)):
                raise ValueError(f"{name}/{job_id}: runner matrix must contain only local Windows/WSL2")
        if name == "ci.yml" and job_id != "required-equivalent-ci":
            if f"    if: {TRUSTED}\n" not in body:
                raise ValueError(f"{name}/{job_id}: external fork execution is not allowed")
        if name == "ci.yml" and job_id == "required-equivalent-ci":
            needs = re.search(r"^    needs:\n((?:      - [a-z-]+\n)+)", body, re.M)
            if not needs or set(re.findall(r"- ([a-z-]+)", needs[1])) != set(REQUIRED_JOB_IDS):
                raise ValueError("ci.yml: aggregate needs do not match required jobs")


def verify_repository(root: Path) -> None:
    for name in WORKFLOWS:
        verify_workflow(name, (root / ".github/workflows" / name).read_text(encoding="utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    try:
        verify_repository(args.root)
    except (OSError, ValueError) as error:
        print(f"Local CI policy failed: {error}")
        return 1
    print("Local CI policy verified: Windows x64 / WSL2 x64, separate endurance queue")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
