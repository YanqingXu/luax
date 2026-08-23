#!/usr/bin/env python3
"""Build bounded same-SHA aggregate CI evidence for a Luax main push.

The evidence records what GitHub Actions proved for one commit.  When branch
protection is unavailable it deliberately reports that direct pushes remain
possible; it must not be represented as branch protection.
"""

from __future__ import annotations

import argparse
import json
import os
import pathlib
import re
import sys
import tempfile
from collections.abc import Mapping


EVIDENCE_CLASS = "required-equivalent-ci"
WORKFLOW_NAME = "CI"
WORKFLOW_PATH = ".github/workflows/ci.yml"
REQUIRED_JOB_IDS = (
    "windows-msbuild",
    "linux-cmake",
    "linux-sanitizers",
    "allocator-failure-contract",
    "linux-fuzzers",
    "portability",
    "linux-coverage",
    "linux-lint",
)
SHA_RE = re.compile(r"^[0-9a-f]{40}$")
REPOSITORY_RE = re.compile(r"^[^/\s]+/[^/\s]+$")


class AggregateCiError(ValueError):
    """Raised when the same-SHA CI result is incomplete or malformed."""


def _string(value: object, label: str) -> str:
    if not isinstance(value, str) or not value or value.strip() != value:
        raise AggregateCiError(f"{label} must be a non-empty trimmed string")
    return value


def _positive_decimal(value: object, label: str) -> str:
    text = _string(value, label)
    if not text.isdecimal() or int(text) <= 0:
        raise AggregateCiError(f"{label} must be a positive decimal")
    return text


def verify_required_equivalent_ci(
    *,
    needs: Mapping[str, object],
    repository: str,
    candidate_sha: str,
    event_name: str,
    git_ref: str,
    ref_protected: bool,
    run_id: str,
    run_attempt: str,
) -> dict[str, object]:
    repository = _string(repository, "repository")
    if REPOSITORY_RE.fullmatch(repository) is None:
        raise AggregateCiError("repository must use owner/name")
    candidate_sha = _string(candidate_sha, "candidate SHA")
    if SHA_RE.fullmatch(candidate_sha) is None:
        raise AggregateCiError("candidate SHA must be a lowercase full SHA")
    if event_name != "push" or git_ref != "refs/heads/main":
        raise AggregateCiError("required-equivalent evidence requires an exact main push")
    if not isinstance(ref_protected, bool):
        raise AggregateCiError("ref_protected must be boolean")
    run_id = _positive_decimal(run_id, "run ID")
    run_attempt = _positive_decimal(run_attempt, "run attempt")
    if not isinstance(needs, Mapping) or set(needs) != set(REQUIRED_JOB_IDS):
        raise AggregateCiError("required job set mismatch")

    jobs: list[dict[str, str]] = []
    for job_id in REQUIRED_JOB_IDS:
        entry = needs[job_id]
        if (
            not isinstance(entry, Mapping)
            or set(entry) != {"result", "outputs"}
            or not isinstance(entry.get("outputs"), Mapping)
            or entry.get("outputs")
        ):
            raise AggregateCiError(f"required job entry field set mismatch: {job_id}")
        if entry.get("result") != "success":
            raise AggregateCiError(f"required job did not succeed: {job_id}")
        jobs.append({"id": job_id, "result": "success"})

    return {
        "schema_version": 1,
        "evidence_class": EVIDENCE_CLASS,
        "candidate": {
            "repository": repository,
            "sha": candidate_sha,
            "branch": "main",
        },
        "workflow": {
            "name": WORKFLOW_NAME,
            "path": WORKFLOW_PATH,
            "event_name": "push",
            "git_ref": "refs/heads/main",
            "run_id": run_id,
            "run_attempt": run_attempt,
            "run_url": f"https://github.com/{repository}/actions/runs/{run_id}",
        },
        "controls": {
            "branch_protection_observed": ref_protected,
            "direct_push_prevention": ref_protected,
            "enforcement": (
                "github-branch-protection"
                if ref_protected
                else "evidence-only-not-branch-protection"
            ),
        },
        "required_jobs": jobs,
        "all_required_jobs_passed": True,
    }


def _strict_object(pairs: list[tuple[str, object]]) -> dict[str, object]:
    result: dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise AggregateCiError(f"duplicate JSON field: {key}")
        result[key] = value
    return result


def _parse_needs(raw: str) -> Mapping[str, object]:
    try:
        value = json.loads(raw, object_pairs_hook=_strict_object)
    except (json.JSONDecodeError, UnicodeError) as error:
        raise AggregateCiError(f"needs JSON is invalid: {error}") from error
    if not isinstance(value, Mapping):
        raise AggregateCiError("needs JSON root must be an object")
    return value


def _write_atomic(path: pathlib.Path, value: Mapping[str, object]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(
        mode="w",
        encoding="utf-8",
        newline="\n",
        dir=path.parent,
        prefix=f".{path.name}.",
        suffix=".tmp",
        delete=False,
    ) as temporary:
        json.dump(value, temporary, indent=2, sort_keys=True)
        temporary.write("\n")
        temporary_path = pathlib.Path(temporary.name)
    os.replace(temporary_path, path)


def _parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--needs-json", required=True)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--candidate-sha", required=True)
    parser.add_argument("--event-name", required=True)
    parser.add_argument("--git-ref", required=True)
    parser.add_argument("--ref-protected", choices=("true", "false"), required=True)
    parser.add_argument("--run-id", required=True)
    parser.add_argument("--run-attempt", required=True)
    parser.add_argument("--output", type=pathlib.Path, required=True)
    return parser.parse_args()


def main() -> int:
    args = _parse_args()
    try:
        args.output.unlink(missing_ok=True)
        evidence = verify_required_equivalent_ci(
            needs=_parse_needs(args.needs_json),
            repository=args.repository,
            candidate_sha=args.candidate_sha,
            event_name=args.event_name,
            git_ref=args.git_ref,
            ref_protected=args.ref_protected == "true",
            run_id=args.run_id,
            run_attempt=args.run_attempt,
        )
        _write_atomic(args.output, evidence)
    except (AggregateCiError, OSError) as error:
        print(f"Required-equivalent CI rejected: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
