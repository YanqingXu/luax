#!/usr/bin/env python3
"""Keep CI and fuzzing on GitHub, with soak and release on dedicated runners.

Routing intentionally uses canonical one-line YAML forms. General YAML syntax and
expression validation belongs to actionlint; this contract limits execution sites.
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

from verify_required_equivalent_ci import REQUIRED_JOB_IDS

HOSTED_WINDOWS = "windows-2025"
HOSTED_LINUX = "ubuntu-24.04"
WINDOWS = "[self-hosted, Windows, X64, luax-windows]"
LINUX = "[self-hosted, Linux, X64, luax-linux]"
ENDURANCE = "[self-hosted, Linux, X64, luax-endurance]"
MATRIX = "${{ matrix.runner }}"
TRUSTED = "${{ github.event_name != 'pull_request' || github.event.pull_request.head.repo.full_name == github.repository }}"
WORKFLOWS = ("ci.yml", "nightly.yml", "release.yml", "rc-observation.yml")
NIGHTLY = {"long-fuzz": HOSTED_LINUX, "runtime-soak": ENDURANCE}


def expected_route(name: str, job_id: str) -> str:
    if name == "ci.yml":
        if job_id == "windows-msbuild":
            return HOSTED_WINDOWS
        if job_id == "allocator-failure-contract":
            return MATRIX
        return HOSTED_LINUX
    if name == "nightly.yml":
        return NIGHTLY[job_id]
    if name == "release.yml" and job_id in ("packages", "consume_packages"):
        return MATRIX
    return LINUX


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
    if name == "nightly.yml" and set(ids) != set(NIGHTLY):
        raise ValueError("nightly.yml: required job set mismatch")
    for job_id, body in pairs:
        routes = re.findall(r"^    runs-on: (.+)$", body, re.M)
        if routes != [expected_route(name, job_id)]:
            raise ValueError(f"{name}/{job_id}: unsupported runner route")
        if routes[0] == MATRIX:
            runners = re.findall(r"^\s+(?:- )?runner: (.+)$", body, re.M)
            expected = (HOSTED_WINDOWS, HOSTED_LINUX) if name == "ci.yml" else (WINDOWS, LINUX)
            if sorted(runners) != sorted(expected):
                raise ValueError(f"{name}/{job_id}: runner matrix must contain {expected}")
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
        print(f"CI routing policy failed: {error}")
        return 1
    print("CI routing verified: hosted Windows/Linux and fuzz, self-hosted soak and release")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
