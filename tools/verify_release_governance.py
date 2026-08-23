#!/usr/bin/env python3
"""Validate ADR-0009 private-free release governance for one exact Luax SHA.

The required-equivalent aggregate is an evidence gate, not branch protection.
It cannot prevent direct pushes and therefore must always retain the observed
``direct_push_prevention`` value in normalized release evidence.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from collections.abc import Mapping, Sequence
from datetime import datetime, timedelta, timezone
from pathlib import Path
from typing import Any, Callable


TOOL_VERSION = "3.0.0"
ATTESTATION_SCHEMA = "luax.release-governance-authorization/v3"
REMOTE_SCHEMA = "luax.required-equivalent-governance/v1"
REMOTE_BRANCH_SCHEMA = REMOTE_SCHEMA
EVIDENCE_SCHEMA = "luax.release-governance-evidence/v3"
AGGREGATE_CLASS = "required-equivalent-ci"
DECISION = "private-free-required-equivalent"
CONTROL_NAMES = (
    "required_ci_checks",
    "branch_must_be_up_to_date",
    "pull_request_required",
    "administrator_bypass_blocked",
    "default_branch_force_push_blocked",
    "default_branch_deletion_blocked",
    "tag_creation_restricted",
    "tag_deletion_restricted",
)
BRANCH_CONTROL_NAMES = CONTROL_NAMES[:6]
CONTROL_STATES = {"evidence-enforced", "compensated"}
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
REQUIRED_COMPENSATING_CONTROLS = {
    "required-equivalent-ci",
    "signed-annotated-tags",
    "two-person-time-limited-authorization",
    "sbom-checksum-provenance",
    "post-publication-redownload",
}
ATTESTATION_FIELDS = {
    "schema",
    "repository",
    "candidate_sha",
    "tag",
    "version",
    "decision",
    "approved_by",
    "independent_reviewer",
    "approved_at",
    "expires_at",
    "record_url",
    "controls",
    "risk_acceptance",
    "compensating_controls",
}
EVIDENCE_FIELDS = {
    "schema",
    "generated_at",
    "event",
    "publication",
    "repository",
    "candidate_sha",
    "tag",
    "version",
    "remote",
    "attestation",
}
REMOTE_FIELDS = {
    "schema",
    "repository",
    "candidate_sha",
    "tag",
    "default_branch",
    "default_branch_sha",
    "candidate_in_default_branch",
    "observed_at",
    "required_checks",
    "controls",
    "branch_protection_url",
    "ruleset_urls",
    "required_equivalent_ci",
    "direct_push_prevention",
    "enforcement",
}

_REPOSITORY_RE = re.compile(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+")
_SHA_RE = re.compile(r"[0-9a-f]{40}")
_DIGEST_RE = re.compile(r"[0-9a-f]{64}")
_VERSION_RE = re.compile(r"[0-9]+\.[0-9]+\.[0-9]+(?:-rc\.[0-9]+)?")
_LOGIN_RE = re.compile(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?")


class GovernanceError(RuntimeError):
    """Raised when private-free governance input is incomplete or contradictory."""


def _github_api_json(url: str, token: str) -> object:
    request = urllib.request.Request(
        url,
        headers={
            "Accept": "application/vnd.github+json",
            "Authorization": f"Bearer {token}",
            "User-Agent": "luax-private-free-release-governance",
            "X-GitHub-Api-Version": "2022-11-28",
        },
    )
    try:
        with urllib.request.urlopen(request, timeout=30) as response:
            return json.load(response)
    except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as error:
        raise GovernanceError(f"GitHub API failed for {url}: {error}") from error


def _unique_object(pairs: list[tuple[str, object]]) -> dict[str, object]:
    value: dict[str, object] = {}
    for key, item in pairs:
        if key in value:
            raise GovernanceError(f"duplicate JSON key: {key}")
        value[key] = item
    return value


def _parse_object(raw: str, label: str) -> Mapping[str, Any]:
    if not isinstance(raw, str) or not raw.strip():
        raise GovernanceError(f"{label} JSON is missing")
    try:
        value = json.loads(raw, object_pairs_hook=_unique_object)
    except (UnicodeError, json.JSONDecodeError) as error:
        raise GovernanceError(f"{label} is not strict JSON") from error
    if not isinstance(value, Mapping):
        raise GovernanceError(f"{label} root must be an object")
    return value


def parse_attestation_json(raw: str) -> Mapping[str, Any]:
    if not isinstance(raw, str) or raw != raw.strip() or "\n" in raw or "\r" in raw:
        raise GovernanceError("governance attestation must be one trimmed JSON line")
    return _parse_object(raw, "governance attestation")


def parse_evidence_json(raw: str) -> Mapping[str, Any]:
    return _parse_object(raw, "governance evidence")


def _expect_fields(value: Mapping[str, Any], expected: set[str], label: str) -> None:
    if set(value) != expected:
        raise GovernanceError(
            f"{label} fields mismatch; missing={sorted(expected - set(value))}, "
            f"extra={sorted(set(value) - expected)}"
        )


def _string(value: object, label: str) -> str:
    if not isinstance(value, str) or not value or value != value.strip():
        raise GovernanceError(f"{label} must be a non-empty trimmed string")
    return value


def _repository(value: object, label: str) -> str:
    result = _string(value, label)
    if _REPOSITORY_RE.fullmatch(result) is None:
        raise GovernanceError(f"{label} must use owner/name")
    return result


def _sha(value: object, label: str) -> str:
    result = _string(value, label)
    if _SHA_RE.fullmatch(result) is None:
        raise GovernanceError(f"{label} must be a lowercase full SHA")
    return result


def _digest(value: object, label: str) -> str:
    result = _string(value, label)
    if _DIGEST_RE.fullmatch(result) is None:
        raise GovernanceError(f"{label} must be a lowercase SHA-256 digest")
    return result


def _version(value: object, label: str) -> str:
    result = _string(value, label)
    if _VERSION_RE.fullmatch(result) is None:
        raise GovernanceError(f"{label} is not a supported release version")
    return result


def _positive_integer(value: object, label: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or value <= 0:
        raise GovernanceError(f"{label} must be a positive integer")
    return value


def _timestamp(value: object, label: str) -> datetime:
    text = _string(value, label)
    try:
        parsed = datetime.strptime(text, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc)
    except ValueError as error:
        raise GovernanceError(f"{label} must be canonical UTC YYYY-MM-DDTHH:MM:SSZ") from error
    return parsed


def _format_timestamp(value: datetime) -> str:
    return value.astimezone(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def _record_url(value: object, repository: str) -> str:
    url = _string(value, "attestation.record_url")
    parsed = urllib.parse.urlsplit(url)
    expected_prefix = f"/{repository.lower()}/"
    if (
        parsed.scheme != "https"
        or parsed.hostname is None
        or parsed.hostname.lower() != "github.com"
        or not parsed.path.lower().startswith(expected_prefix)
    ):
        raise GovernanceError("attestation.record_url must be a GitHub record for this repository")
    return url


def _validate_aggregate(
    payload: bytes,
    repository: str,
    candidate_sha: str,
    aggregate_run_id: int,
) -> dict[str, Any]:
    try:
        value = json.loads(payload.decode("utf-8"), object_pairs_hook=_unique_object)
    except (UnicodeError, json.JSONDecodeError) as error:
        raise GovernanceError("required-equivalent CI artifact is unreadable") from error
    if not isinstance(value, Mapping):
        raise GovernanceError("required-equivalent CI root must be an object")
    _expect_fields(
        value,
        {
            "schema_version",
            "evidence_class",
            "candidate",
            "workflow",
            "controls",
            "required_jobs",
            "all_required_jobs_passed",
        },
        "required-equivalent CI",
    )
    candidate = value.get("candidate")
    workflow = value.get("workflow")
    controls = value.get("controls")
    jobs = value.get("required_jobs")
    if not all(isinstance(item, Mapping) for item in (candidate, workflow, controls)) or not isinstance(jobs, list):
        raise GovernanceError("required-equivalent CI nested structure is malformed")
    assert isinstance(candidate, Mapping) and isinstance(workflow, Mapping) and isinstance(controls, Mapping)
    _expect_fields(candidate, {"repository", "sha", "branch"}, "aggregate candidate")
    _expect_fields(
        workflow,
        {"name", "path", "event_name", "git_ref", "run_id", "run_attempt", "run_url"},
        "aggregate workflow",
    )
    _expect_fields(
        controls,
        {"branch_protection_observed", "direct_push_prevention", "enforcement"},
        "aggregate controls",
    )
    run_id_text = _string(workflow.get("run_id"), "aggregate run ID")
    run_attempt_text = _string(workflow.get("run_attempt"), "aggregate run attempt")
    if (
        value.get("schema_version") != 1
        or value.get("evidence_class") != AGGREGATE_CLASS
        or value.get("all_required_jobs_passed") is not True
        or _repository(candidate.get("repository"), "aggregate repository").lower()
        != repository.lower()
        or _sha(candidate.get("sha"), "aggregate candidate SHA") != candidate_sha
        or candidate.get("branch") != "main"
        or workflow.get("name") != "CI"
        or workflow.get("path") != ".github/workflows/ci.yml"
        or workflow.get("event_name") != "push"
        or workflow.get("git_ref") != "refs/heads/main"
        or not run_id_text.isdigit()
        or int(run_id_text) != aggregate_run_id
        or not run_attempt_text.isdigit()
        or int(run_attempt_text) <= 0
        or _string(workflow.get("run_url"), "aggregate run URL")
        != f"https://github.com/{repository}/actions/runs/{aggregate_run_id}"
    ):
        raise GovernanceError("required-equivalent CI identity is invalid")
    observed = controls.get("branch_protection_observed")
    if observed is not False or controls.get("direct_push_prevention") is not False:
        raise GovernanceError("required-equivalent CI control truth is invalid")
    if controls.get("enforcement") != "evidence-only-not-branch-protection":
        raise GovernanceError("required-equivalent CI enforcement claim is invalid")
    normalized_jobs: list[dict[str, str]] = []
    for index, expected_id in enumerate(REQUIRED_JOB_IDS):
        if index >= len(jobs) or not isinstance(jobs[index], Mapping):
            raise GovernanceError("required-equivalent CI job set is incomplete")
        job = jobs[index]
        _expect_fields(job, {"id", "result"}, f"required job {index}")
        if job.get("id") != expected_id or job.get("result") != "success":
            raise GovernanceError("required-equivalent CI job result mismatch")
        normalized_jobs.append({"id": expected_id, "result": "success"})
    if len(jobs) != len(REQUIRED_JOB_IDS):
        raise GovernanceError("required-equivalent CI job set mismatch")
    return {
        "workflow_run_id": aggregate_run_id,
        "workflow_run_attempt": int(workflow["run_attempt"]),
        "workflow_run_url": workflow["run_url"],
        "controls": dict(controls),
        "required_jobs": normalized_jobs,
    }


def collect_remote_governance(
    *,
    repository: str,
    candidate_sha: str,
    tag: str,
    token: str,
    aggregate_archive_path: Path,
    aggregate_run_id: int,
    now: datetime | None = None,
    request_json: Callable[[str, str], object] = _github_api_json,
    api_base: str = "https://api.github.com",
    require_tag_controls: bool = True,
) -> dict[str, object]:
    del require_tag_controls
    repository = _repository(repository, "repository")
    candidate_sha = _sha(candidate_sha, "candidate SHA")
    tag = _string(tag, "tag")
    token = _string(token, "GitHub token")
    aggregate_run_id = _positive_integer(aggregate_run_id, "aggregate run ID")
    if not aggregate_archive_path.is_file() or aggregate_archive_path.is_symlink():
        raise GovernanceError("required-equivalent CI artifact archive is not a regular file")
    archive = aggregate_archive_path.read_bytes()
    if not archive or len(archive) > 2 * 1024 * 1024:
        raise GovernanceError("required-equivalent CI artifact archive size is invalid")
    try:
        with zipfile.ZipFile(aggregate_archive_path) as bundle:
            entries = bundle.infolist()
            if len(entries) != 1 or entries[0].filename != "required-equivalent-ci.json":
                raise GovernanceError(
                    "required-equivalent CI artifact archive must contain exactly "
                    "required-equivalent-ci.json at its root"
                )
            entry = entries[0]
            if entry.is_dir() or entry.flag_bits & 0x1 or entry.file_size > 1024 * 1024:
                raise GovernanceError("required-equivalent CI artifact entry is unsafe")
            payload = bundle.read(entry)
    except (OSError, zipfile.BadZipFile, RuntimeError) as error:
        raise GovernanceError("required-equivalent CI artifact archive is unreadable") from error
    if not payload:
        raise GovernanceError("required-equivalent CI artifact entry is empty")
    current = (now or datetime.now(timezone.utc)).astimezone(timezone.utc)
    base = api_base.rstrip("/")
    encoded_repository = urllib.parse.quote(repository, safe="/")
    repo_url = f"{base}/repos/{encoded_repository}"
    repo = request_json(repo_url, token)
    if not isinstance(repo, Mapping) or repo.get("default_branch") != "main":
        raise GovernanceError("repository default branch is not main")
    branch = request_json(f"{repo_url}/branches/main", token)
    if not isinstance(branch, Mapping) or not isinstance(branch.get("commit"), Mapping):
        raise GovernanceError("remote main response is malformed")
    main_sha = _sha(branch["commit"].get("sha"), "remote main SHA")
    comparison = request_json(f"{repo_url}/compare/{candidate_sha}...{main_sha}", token)
    merge_base = comparison.get("merge_base_commit") if isinstance(comparison, Mapping) else None
    if (
        not isinstance(comparison, Mapping)
        or comparison.get("status") not in {"ahead", "identical"}
        or not isinstance(merge_base, Mapping)
        or _sha(merge_base.get("sha"), "remote main merge-base SHA") != candidate_sha
    ):
        raise GovernanceError("candidate SHA is not in remote main history")
    run = request_json(f"{repo_url}/actions/runs/{aggregate_run_id}", token)
    if (
        not isinstance(run, Mapping)
        or run.get("id") != aggregate_run_id
        or run.get("name") != "CI"
        or run.get("path") != ".github/workflows/ci.yml"
        or run.get("head_sha") != candidate_sha
        or run.get("head_branch") != "main"
        or run.get("event") != "push"
        or run.get("status") != "completed"
        or run.get("conclusion") != "success"
        or isinstance(run.get("run_attempt"), bool)
        or not isinstance(run.get("run_attempt"), int)
        or run.get("run_attempt") <= 0
    ):
        raise GovernanceError("required-equivalent CI workflow run is invalid")
    artifacts_page = request_json(
        f"{repo_url}/actions/runs/{aggregate_run_id}/artifacts?per_page=100", token
    )
    artifacts = artifacts_page.get("artifacts") if isinstance(artifacts_page, Mapping) else None
    expected_name = f"required-equivalent-ci-{candidate_sha}"
    matches = [item for item in artifacts or [] if isinstance(item, Mapping) and item.get("name") == expected_name]
    if len(matches) != 1 or matches[0].get("expired") is not False:
        raise GovernanceError("required-equivalent CI artifact is missing, ambiguous, or expired")
    artifact = matches[0]
    digest = _string(artifact.get("digest"), "aggregate artifact digest")
    archive_sha256 = hashlib.sha256(archive).hexdigest()
    if not digest.startswith("sha256:") or _digest(digest.removeprefix("sha256:"), "aggregate artifact digest") != archive_sha256:
        raise GovernanceError("required-equivalent CI artifact digest mismatch")
    if _positive_integer(artifact.get("size_in_bytes"), "aggregate artifact size") != len(archive):
        raise GovernanceError("required-equivalent CI artifact size mismatch")
    aggregate = _validate_aggregate(payload, repository, candidate_sha, aggregate_run_id)
    if aggregate["workflow_run_attempt"] != run["run_attempt"]:
        raise GovernanceError("required-equivalent CI run attempt mismatch")
    controls = {name: False for name in CONTROL_NAMES}
    controls["required_ci_checks"] = True
    direct_prevention = aggregate["controls"]["direct_push_prevention"]
    return {
        "schema": REMOTE_SCHEMA,
        "repository": repository,
        "candidate_sha": candidate_sha,
        "tag": tag,
        "default_branch": "main",
        "default_branch_sha": main_sha,
        "candidate_in_default_branch": True,
        "observed_at": _format_timestamp(current),
        "required_checks": list(REQUIRED_JOB_IDS),
        "controls": controls,
        "branch_protection_url": None,
        "ruleset_urls": [],
        "required_equivalent_ci": {
            "run_id": aggregate_run_id,
            "run_attempt": aggregate["workflow_run_attempt"],
            "run_url": aggregate["workflow_run_url"],
            "artifact_id": _positive_integer(artifact.get("id"), "aggregate artifact ID"),
            "artifact_name": expected_name,
            "size": len(archive),
            "sha256": archive_sha256,
        },
        "direct_push_prevention": direct_prevention,
        "enforcement": aggregate["controls"]["enforcement"],
    }


def collect_remote_branch_governance(**kwargs: Any) -> dict[str, object]:
    return collect_remote_governance(**kwargs)


def validate_remote_governance(
    remote: Mapping[str, Any],
    *,
    expected_repository: str,
    expected_sha: str,
    expected_tag: str,
    now: datetime | None = None,
) -> dict[str, object]:
    if not isinstance(remote, Mapping):
        raise GovernanceError("remote governance must be an object")
    _expect_fields(remote, REMOTE_FIELDS, "remote governance")
    repository = _repository(remote.get("repository"), "remote.repository")
    candidate_sha = _sha(remote.get("candidate_sha"), "remote.candidate_sha")
    tag = _string(remote.get("tag"), "remote.tag")
    if (
        remote.get("schema") != REMOTE_SCHEMA
        or repository != _repository(expected_repository, "expected repository")
        or candidate_sha != _sha(expected_sha, "expected SHA")
        or tag != _string(expected_tag, "expected tag")
        or remote.get("default_branch") != "main"
        or remote.get("candidate_in_default_branch") is not True
    ):
        raise GovernanceError("remote governance identity is invalid")
    _sha(remote.get("default_branch_sha"), "remote default branch SHA")
    observed_at = _timestamp(remote.get("observed_at"), "remote observed_at")
    current = (now or datetime.now(timezone.utc)).astimezone(timezone.utc)
    if observed_at > current:
        raise GovernanceError("remote governance was observed in the future")
    if remote.get("required_checks") != list(REQUIRED_JOB_IDS):
        raise GovernanceError("remote required-equivalent check set mismatch")
    controls = remote.get("controls")
    if not isinstance(controls, Mapping):
        raise GovernanceError("remote controls must be an object")
    _expect_fields(controls, set(CONTROL_NAMES), "remote controls")
    if controls.get("required_ci_checks") is not True or any(
        controls.get(name) is not False for name in CONTROL_NAMES[1:]
    ):
        raise GovernanceError("remote controls misrepresent private-free enforcement")
    if remote.get("branch_protection_url") is not None or remote.get("ruleset_urls") != []:
        raise GovernanceError("private-free governance must not claim protection URLs")
    direct_prevention = remote.get("direct_push_prevention")
    if direct_prevention is not False:
        raise GovernanceError("private-free governance must record direct_push_prevention=false")
    if remote.get("enforcement") != "evidence-only-not-branch-protection":
        raise GovernanceError("remote enforcement claim contradicts direct-push control")
    aggregate = remote.get("required_equivalent_ci")
    if not isinstance(aggregate, Mapping):
        raise GovernanceError("remote required-equivalent descriptor must be an object")
    _expect_fields(
        aggregate,
        {"run_id", "run_attempt", "run_url", "artifact_id", "artifact_name", "size", "sha256"},
        "remote required-equivalent descriptor",
    )
    run_id = _positive_integer(aggregate.get("run_id"), "aggregate run ID")
    if (
        _positive_integer(aggregate.get("run_attempt"), "aggregate run attempt") <= 0
        or _string(aggregate.get("run_url"), "aggregate run URL")
        != f"https://github.com/{repository}/actions/runs/{run_id}"
        or _positive_integer(aggregate.get("artifact_id"), "aggregate artifact ID") <= 0
        or aggregate.get("artifact_name") != f"required-equivalent-ci-{candidate_sha}"
        or _positive_integer(aggregate.get("size"), "aggregate size") <= 0
    ):
        raise GovernanceError("remote required-equivalent descriptor is invalid")
    _digest(aggregate.get("sha256"), "aggregate SHA-256")
    return dict(remote)


def validate_attestation(
    attestation: Mapping[str, Any],
    *,
    expected_repository: str,
    expected_sha: str,
    expected_tag: str,
    expected_version: str,
    now: datetime | None = None,
) -> dict[str, object]:
    if not isinstance(attestation, Mapping):
        raise GovernanceError("governance attestation must be an object")
    _expect_fields(attestation, ATTESTATION_FIELDS, "governance attestation")
    repository = _repository(attestation.get("repository"), "attestation.repository")
    candidate_sha = _sha(attestation.get("candidate_sha"), "attestation.candidate_sha")
    version = _version(attestation.get("version"), "attestation.version")
    tag = _string(attestation.get("tag"), "attestation.tag")
    if (
        attestation.get("schema") != ATTESTATION_SCHEMA
        or attestation.get("decision") != DECISION
        or repository != _repository(expected_repository, "expected repository")
        or candidate_sha != _sha(expected_sha, "expected SHA")
        or version != _version(expected_version, "expected version")
        or tag != _string(expected_tag, "expected tag")
        or tag != f"v{version}"
    ):
        raise GovernanceError("governance attestation identity or decision is invalid")
    approved_by = _string(attestation.get("approved_by"), "attestation.approved_by")
    reviewer = _string(attestation.get("independent_reviewer"), "attestation.independent_reviewer")
    if (
        _LOGIN_RE.fullmatch(approved_by) is None
        or _LOGIN_RE.fullmatch(reviewer) is None
        or approved_by.casefold() == reviewer.casefold()
    ):
        raise GovernanceError("governance authorization requires two distinct GitHub logins")
    approved_at = _timestamp(attestation.get("approved_at"), "attestation.approved_at")
    expires_at = _timestamp(attestation.get("expires_at"), "attestation.expires_at")
    current = (now or datetime.now(timezone.utc)).astimezone(timezone.utc)
    if approved_at > current or expires_at <= current or expires_at > approved_at + timedelta(days=30):
        raise GovernanceError("governance authorization is expired, future, or exceeds 30 days")
    record_url = _record_url(attestation.get("record_url"), repository)
    controls = attestation.get("controls")
    if not isinstance(controls, Mapping):
        raise GovernanceError("attestation controls must be an object")
    _expect_fields(controls, set(CONTROL_NAMES), "attestation controls")
    expected_controls = {name: "compensated" for name in CONTROL_NAMES}
    expected_controls["required_ci_checks"] = "evidence-enforced"
    if dict(controls) != expected_controls:
        raise GovernanceError("attestation controls do not match ADR-0009 private-free policy")
    risk = _string(attestation.get("risk_acceptance"), "attestation.risk_acceptance")
    compensating = attestation.get("compensating_controls")
    if (
        not isinstance(compensating, list)
        or not all(isinstance(item, str) for item in compensating)
        or len(compensating) != len(set(compensating))
        or set(compensating) != REQUIRED_COMPENSATING_CONTROLS
    ):
        raise GovernanceError("attestation compensating control set mismatch")
    return {
        "schema": ATTESTATION_SCHEMA,
        "repository": repository,
        "candidate_sha": candidate_sha,
        "tag": tag,
        "version": version,
        "decision": DECISION,
        "approved_by": approved_by,
        "independent_reviewer": reviewer,
        "approved_at": _format_timestamp(approved_at),
        "expires_at": _format_timestamp(expires_at),
        "record_url": record_url,
        "controls": expected_controls,
        "risk_acceptance": risk,
        "compensating_controls": sorted(REQUIRED_COMPENSATING_CONTROLS),
    }


def build_governance_evidence(
    *,
    event: str,
    repository: str,
    candidate_sha: str,
    tag: str | None,
    version: str,
    attestation_json: str | None,
    remote_governance: Mapping[str, Any],
    now: datetime | None = None,
) -> dict[str, object]:
    current = (now or datetime.now(timezone.utc)).astimezone(timezone.utc)
    repository = _repository(repository, "repository")
    candidate_sha = _sha(candidate_sha, "candidate SHA")
    version = _version(version, "version")
    prospective_tag = f"v{version}"
    remote = validate_remote_governance(
        remote_governance,
        expected_repository=repository,
        expected_sha=candidate_sha,
        expected_tag=prospective_tag,
        now=current,
    )
    if event == "push":
        if tag != prospective_tag or not attestation_json:
            raise GovernanceError("tag publication requires exact tag and authorization")
        normalized_tag: str | None = prospective_tag
        attestation: dict[str, object] | None = validate_attestation(
            parse_attestation_json(attestation_json),
            expected_repository=repository,
            expected_sha=candidate_sha,
            expected_tag=prospective_tag,
            expected_version=version,
            now=current,
        )
        publication = "approved"
    elif event == "workflow_dispatch":
        if tag not in (None, ""):
            raise GovernanceError("manual candidate evidence must not claim a tag")
        normalized_tag = None
        attestation = None
        publication = "candidate-only"
    else:
        raise GovernanceError(f"unsupported workflow event: {event}")
    return {
        "schema": EVIDENCE_SCHEMA,
        "generated_at": _format_timestamp(current),
        "event": event,
        "publication": publication,
        "repository": repository,
        "candidate_sha": candidate_sha,
        "tag": normalized_tag,
        "version": version,
        "remote": remote,
        "attestation": attestation,
    }


def validate_governance_evidence(
    evidence: Mapping[str, Any],
    *,
    expected_repository: str,
    expected_sha: str,
    expected_tag: str | None,
    expected_version: str,
    now: datetime | None = None,
    require_approved: bool = False,
) -> dict[str, object]:
    if not isinstance(evidence, Mapping):
        raise GovernanceError("governance evidence must be an object")
    _expect_fields(evidence, EVIDENCE_FIELDS, "governance evidence")
    current = (now or datetime.now(timezone.utc)).astimezone(timezone.utc)
    repository = _repository(evidence.get("repository"), "evidence.repository")
    candidate_sha = _sha(evidence.get("candidate_sha"), "evidence.candidate_sha")
    version = _version(evidence.get("version"), "evidence.version")
    if (
        evidence.get("schema") != EVIDENCE_SCHEMA
        or repository != _repository(expected_repository, "expected repository")
        or candidate_sha != _sha(expected_sha, "expected SHA")
        or version != _version(expected_version, "expected version")
    ):
        raise GovernanceError("governance evidence identity is invalid")
    generated_at = _timestamp(evidence.get("generated_at"), "evidence.generated_at")
    if generated_at > current:
        raise GovernanceError("governance evidence was generated in the future")
    remote = validate_remote_governance(
        evidence.get("remote"),
        expected_repository=repository,
        expected_sha=candidate_sha,
        expected_tag=f"v{version}",
        now=current,
    )
    publication = evidence.get("publication")
    event = evidence.get("event")
    if publication == "approved":
        if event != "push" or expected_tag is None or evidence.get("tag") != expected_tag:
            raise GovernanceError("approved governance evidence has the wrong event or tag")
        attestation = validate_attestation(
            evidence.get("attestation"),
            expected_repository=repository,
            expected_sha=candidate_sha,
            expected_tag=expected_tag,
            expected_version=version,
            now=current,
        )
        if _timestamp(attestation["approved_at"], "attestation approved_at") > generated_at:
            raise GovernanceError("governance evidence predates authorization")
        tag: str | None = expected_tag
    elif publication == "candidate-only":
        if require_approved or event != "workflow_dispatch" or expected_tag not in (None, ""):
            raise GovernanceError("candidate-only evidence cannot authorize publication")
        if evidence.get("tag") is not None or evidence.get("attestation") is not None:
            raise GovernanceError("candidate-only evidence contains publication authorization")
        attestation = None
        tag = None
    else:
        raise GovernanceError("governance evidence publication is unsupported")
    return {
        "schema": EVIDENCE_SCHEMA,
        "generated_at": _format_timestamp(generated_at),
        "event": event,
        "publication": publication,
        "repository": repository,
        "candidate_sha": candidate_sha,
        "tag": tag,
        "version": version,
        "remote": remote,
        "attestation": attestation,
    }


def _write_atomic(path: Path, value: Mapping[str, object]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(
        mode="w", encoding="utf-8", newline="\n", dir=path.parent, delete=False
    ) as temporary:
        json.dump(value, temporary, indent=2, sort_keys=True)
        temporary.write("\n")
        temp_path = Path(temporary.name)
    os.replace(temp_path, path)


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--event", default=os.environ.get("GITHUB_EVENT_NAME"))
    parser.add_argument("--repository", default=os.environ.get("GITHUB_REPOSITORY"))
    parser.add_argument("--sha", default=os.environ.get("GITHUB_SHA"))
    parser.add_argument("--tag")
    parser.add_argument("--version", required=True)
    parser.add_argument("--attestation-json", default=os.environ.get("LUA_RELEASE_GOVERNANCE_ATTESTATION"))
    parser.add_argument("--github-token", default=os.environ.get("GITHUB_TOKEN"))
    parser.add_argument("--required-equivalent-archive", type=Path, required=True)
    parser.add_argument("--required-equivalent-run-id", type=int, required=True)
    parser.add_argument("--output", type=Path, default=Path("build/governance-evidence.json"))
    return parser


def main(
    argv: Sequence[str] | None = None,
    *,
    now: datetime | None = None,
    remote_collector: Callable[..., dict[str, object]] = collect_remote_governance,
) -> int:
    args = _parser().parse_args(argv)
    try:
        args.output.unlink(missing_ok=True)
        if not args.event or not args.repository or not args.sha or not args.github_token:
            raise GovernanceError("workflow, repository, SHA, and GitHub token are required")
        current = now or datetime.now(timezone.utc)
        release_version = _version(args.version, "version")
        remote = remote_collector(
            repository=args.repository,
            candidate_sha=args.sha,
            tag=f"v{release_version}",
            token=args.github_token,
            aggregate_archive_path=args.required_equivalent_archive,
            aggregate_run_id=args.required_equivalent_run_id,
            now=current,
        )
        evidence = build_governance_evidence(
            event=args.event,
            repository=args.repository,
            candidate_sha=args.sha,
            tag=args.tag,
            version=release_version,
            attestation_json=args.attestation_json,
            remote_governance=remote,
            now=current,
        )
        _write_atomic(args.output, evidence)
    except Exception as error:
        print(f"release governance verification failed: {error}", file=sys.stderr)
        return 1
    print(
        f"Release governance normalized as {evidence['publication']} "
        f"for {evidence['candidate_sha']}; evidence written to {args.output}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
