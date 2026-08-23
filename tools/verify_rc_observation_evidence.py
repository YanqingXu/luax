#!/usr/bin/env python3
"""Verify the post-publication 72-hour Integration RC observation window."""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import sys
import tempfile
from collections.abc import Mapping, Sequence
from typing import Any
import urllib.error
import urllib.parse
import urllib.request


ATTESTATION_SCHEMA = "lua-cpp.rc-observation-attestation/v1"
EVIDENCE_CLASS = "lua-cpp.rc-observation-evidence"
RELEASE_MANIFEST_SCHEMA = "lua-cpp.release-evidence/v3"
INTEGRATION_CLASS = "luax-yangame-integration-evidence"
PERFORMANCE_CLASS = "luax-yangame-integration-rc-performance-evidence"
ENDURANCE_CLASS = "luax-yangame-integration-endurance-evidence"
RELEASE_WORKFLOW_PATH = ".github/workflows/release.yml"
NIGHTLY_WORKFLOW_PATH = ".github/workflows/nightly.yml"
PERFORMANCE_WORKFLOW_PATH = ".github/workflows/luax-integration-performance.yml"
ENDURANCE_WORKFLOW_PATH = ".github/workflows/luax-integration-endurance.yml"
MINIMUM_WINDOW_SECONDS = 72 * 60 * 60
MAX_NIGHTLY_GAP = dt.timedelta(hours=26)
MAX_JSON_BYTES = 16 * 1024 * 1024
MAX_RELEASE_FILE_BYTES = 256 * 1024 * 1024

SHA_RE = re.compile(r"^[0-9a-f]{40}$")
DIGEST_RE = re.compile(r"^[0-9a-f]{64}$")
VERSION_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+-rc\.[1-9][0-9]*$")
TAG_RE = re.compile(r"^v[0-9]+\.[0-9]+\.[0-9]+-rc\.[1-9][0-9]*$")
REPOSITORY_RE = re.compile(r"^[^/\s]+/[^/\s]+$")
LOGIN_RE = re.compile(r"^[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?$")
ATTESTATION_FIELDS = {
    "schema",
    "repository",
    "candidate_sha",
    "yangame_sha",
    "game_net_core_sha",
    "tag",
    "version",
    "window_started_at_utc",
    "window_ended_at_utc",
    "decision",
    "approved_by",
    "independent_reviewer",
    "approved_at_utc",
    "defects",
    "rollback",
    "slo_input",
}


class ObservationError(ValueError):
    """Raised when an observation input cannot close the RC gate."""


def _strict_object(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    value: dict[str, Any] = {}
    for key, item in pairs:
        if key in value:
            raise ObservationError(f"duplicate JSON field: {key}")
        value[key] = item
    return value


def _load_json(path: Path, label: str) -> tuple[dict[str, Any], bytes]:
    if not path.is_file() or path.is_symlink():
        raise ObservationError(f"{label} is not a regular file")
    payload = path.read_bytes()
    if not payload or len(payload) > MAX_JSON_BYTES:
        raise ObservationError(f"{label} size is invalid")
    try:
        value = json.loads(payload.decode("utf-8-sig"), object_pairs_hook=_strict_object)
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise ObservationError(f"{label} is not strict JSON") from error
    if not isinstance(value, dict):
        raise ObservationError(f"{label} root must be an object")
    return value, payload


def _parse_attestation(raw: str) -> Mapping[str, Any]:
    if not raw or raw.strip() != raw or "\n" in raw or "\r" in raw:
        raise ObservationError("observation attestation must be one trimmed JSON line")
    try:
        value = json.loads(raw, object_pairs_hook=_strict_object)
    except json.JSONDecodeError as error:
        raise ObservationError("observation attestation is not strict JSON") from error
    if not isinstance(value, Mapping) or set(value) != ATTESTATION_FIELDS:
        raise ObservationError("observation attestation field set mismatch")
    return value


def _string(value: object, label: str) -> str:
    if not isinstance(value, str) or not value or value.strip() != value:
        raise ObservationError(f"{label} must be a non-empty trimmed string")
    return value


def _integer(value: object, label: str) -> int:
    if not isinstance(value, int) or isinstance(value, bool) or value < 0:
        raise ObservationError(f"{label} must be a non-negative integer")
    return value


def _sha(value: object, label: str) -> str:
    text = _string(value, label)
    if SHA_RE.fullmatch(text) is None:
        raise ObservationError(f"{label} must be a lowercase full SHA")
    return text


def _timestamp(value: object, label: str) -> dt.datetime:
    text = _string(value, label)
    try:
        parsed = dt.datetime.strptime(text, "%Y-%m-%dT%H:%M:%SZ").replace(
            tzinfo=dt.timezone.utc
        )
    except ValueError as error:
        raise ObservationError(
            f"{label} must be canonical UTC YYYY-MM-DDTHH:MM:SSZ"
        ) from error
    return parsed


def _iso_timestamp(value: object, label: str) -> dt.datetime:
    text = _string(value, label)
    try:
        parsed = dt.datetime.fromisoformat(text.replace("Z", "+00:00"))
    except ValueError as error:
        raise ObservationError(f"{label} is not ISO-8601") from error
    if parsed.tzinfo is None:
        raise ObservationError(f"{label} must include a timezone")
    return parsed.astimezone(dt.timezone.utc)


def _mapping(value: object, label: str) -> Mapping[str, Any]:
    if not isinstance(value, Mapping):
        raise ObservationError(f"{label} must be an object")
    return value


def _audit_url(value: object, label: str) -> str:
    text = _string(value, label)
    parsed = urllib.parse.urlsplit(text)
    if (
        parsed.scheme != "https"
        or not parsed.hostname
        or parsed.hostname.lower() in {"example.com", "example.invalid", "localhost"}
    ):
        raise ObservationError(f"{label} must be a non-placeholder HTTPS audit URL")
    return text


def _descriptor(path: Path) -> dict[str, object]:
    payload = path.read_bytes()
    return {
        "name": path.name,
        "size": len(payload),
        "sha256": hashlib.sha256(payload).hexdigest(),
    }


def _validate_release_directory(root: Path) -> tuple[dict[str, Any], dict[str, object]]:
    if not root.is_dir() or root.is_symlink():
        raise ObservationError("release directory is missing or unsafe")
    entries = list(root.iterdir())
    unsafe_entries = sorted(
        path.name for path in entries if path.is_symlink() or not path.is_file()
    )
    if unsafe_entries:
        raise ObservationError(
            "downloaded release contains a non-regular entry: "
            + ", ".join(unsafe_entries)
        )
    checksum_path = root / "SHA256SUMS"
    if not checksum_path.is_file() or checksum_path.is_symlink():
        raise ObservationError("release SHA256SUMS is missing")
    lines = checksum_path.read_text(encoding="utf-8").splitlines()
    expected: dict[str, str] = {}
    for line in lines:
        match = re.fullmatch(r"([0-9a-f]{64})  ([^\r\n]+)", line)
        if match is None:
            raise ObservationError("release SHA256SUMS contains a malformed line")
        name = match.group(2)
        pure = PurePosixPath(name)
        if pure.is_absolute() or len(pure.parts) != 1 or name in expected:
            raise ObservationError("release SHA256SUMS contains an unsafe or duplicate name")
        expected[name] = match.group(1)
    if not expected:
        raise ObservationError("release SHA256SUMS is empty")
    actual_names = {
        path.name
        for path in entries
        if path.name != "SHA256SUMS"
    }
    if actual_names != set(expected):
        raise ObservationError("downloaded release asset set does not match SHA256SUMS")
    for name, digest in expected.items():
        path = root / name
        if path.stat().st_size <= 0 or path.stat().st_size > MAX_RELEASE_FILE_BYTES:
            raise ObservationError(f"release asset size is invalid: {name}")
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ObservationError(f"release asset checksum mismatch: {name}")
    manifest, _ = _load_json(root / "release-evidence.json", "release evidence")
    return manifest, _descriptor(checksum_path)


class GitHubApi:
    def __init__(self, token: str) -> None:
        if not token.strip():
            raise ObservationError("GitHub token is required")
        self._token = token

    def get_json(self, path: str) -> dict[str, Any]:
        request = urllib.request.Request(
            f"https://api.github.com{path}",
            headers={
                "Accept": "application/vnd.github+json",
                "Authorization": f"Bearer {self._token}",
                "X-GitHub-Api-Version": "2022-11-28",
                "User-Agent": "luax-rc-observation-verifier",
            },
        )
        try:
            with urllib.request.urlopen(request, timeout=30) as response:
                payload = response.read(MAX_JSON_BYTES + 1)
        except (urllib.error.URLError, TimeoutError, OSError) as error:
            raise ObservationError(f"GitHub API request failed: {path}") from error
        if len(payload) > MAX_JSON_BYTES:
            raise ObservationError("GitHub API response exceeds byte limit")
        try:
            value = json.loads(payload, object_pairs_hook=_strict_object)
        except json.JSONDecodeError as error:
            raise ObservationError("GitHub API response is not strict JSON") from error
        if not isinstance(value, dict):
            raise ObservationError("GitHub API response root must be an object")
        return value


def _encoded_repository(repository: str) -> str:
    return "/".join(urllib.parse.quote(part, safe="") for part in repository.split("/"))


def _validate_run(
    api: Any,
    repository: str,
    run_id: int,
    *,
    expected_sha: str,
    expected_path: str,
    allowed_events: set[str],
) -> tuple[dict[str, object], dt.datetime, dt.datetime]:
    run = api.get_json(
        f"/repos/{_encoded_repository(repository)}/actions/runs/{run_id}"
    )
    created = _iso_timestamp(run.get("created_at"), "workflow run created_at")
    updated = _iso_timestamp(run.get("updated_at"), "workflow run updated_at")
    if (
        _integer(run.get("id"), "workflow run ID") != run_id
        or _sha(run.get("head_sha"), "workflow run head SHA") != expected_sha
        or run.get("path") != expected_path
        or run.get("event") not in allowed_events
        or run.get("status") != "completed"
        or run.get("conclusion") != "success"
        or created > updated
        or not isinstance(run.get("repository"), Mapping)
        or str(run["repository"].get("full_name", "")).lower()
        != repository.lower()
    ):
        raise ObservationError(f"workflow run is not an exact successful run: {run_id}")
    return (
        {
            "repository": repository,
            "run_id": run_id,
            "head_sha": expected_sha,
            "path": expected_path,
            "event": run["event"],
            "created_at_utc": created.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "completed_at_utc": updated.strftime("%Y-%m-%dT%H:%M:%SZ"),
        },
        created,
        updated,
    )


def verify_observation_evidence(
    *,
    luax_api: Any,
    yangame_api: Any,
    release_directory: Path,
    integration_path: Path,
    performance_path: Path,
    endurance_path: Path,
    repository: str,
    yangame_repository: str,
    candidate_sha: str,
    yangame_sha: str,
    tag: str,
    release_run_id: int,
    nightly_run_ids: Sequence[int],
    attestation_json: str,
    now: dt.datetime | None = None,
) -> dict[str, object]:
    if REPOSITORY_RE.fullmatch(repository) is None or REPOSITORY_RE.fullmatch(
        yangame_repository
    ) is None:
        raise ObservationError("repository identity must use owner/name")
    candidate_sha = _sha(candidate_sha, "Luax candidate SHA")
    yangame_sha = _sha(yangame_sha, "YanGameServer candidate SHA")
    if TAG_RE.fullmatch(tag) is None:
        raise ObservationError("observation tag must be an RC tag")
    version = tag.removeprefix("v")
    if VERSION_RE.fullmatch(version) is None:
        raise ObservationError("observation version is invalid")
    current = now or dt.datetime.now(dt.timezone.utc)
    if current.tzinfo is None:
        raise ObservationError("observation verification time needs a timezone")
    current = current.astimezone(dt.timezone.utc)

    attestation = _parse_attestation(attestation_json)
    game_net_sha = _sha(
        attestation.get("game_net_core_sha"), "attested game-net-core SHA"
    )
    start = _timestamp(attestation.get("window_started_at_utc"), "window start")
    end = _timestamp(attestation.get("window_ended_at_utc"), "window end")
    approved_at = _timestamp(attestation.get("approved_at_utc"), "approval time")
    approver = _string(attestation.get("approved_by"), "observation approver")
    reviewer = _string(
        attestation.get("independent_reviewer"), "observation independent reviewer"
    )
    if (
        attestation.get("schema") != ATTESTATION_SCHEMA
        or str(attestation.get("repository", "")).lower() != repository.lower()
        or _sha(attestation.get("candidate_sha"), "attested Luax SHA")
        != candidate_sha
        or _sha(attestation.get("yangame_sha"), "attested YanGameServer SHA")
        != yangame_sha
        or attestation.get("tag") != tag
        or attestation.get("version") != version
        or attestation.get("decision") != "accepted"
        or LOGIN_RE.fullmatch(approver) is None
        or LOGIN_RE.fullmatch(reviewer) is None
        or approver.lower() == reviewer.lower()
        or (end - start).total_seconds() < MINIMUM_WINDOW_SECONDS
        or end > current
        or approved_at < end
        or approved_at > current + dt.timedelta(minutes=5)
    ):
        raise ObservationError("observation identity, duration, decision, or approval is invalid")

    defects = _mapping(attestation.get("defects"), "defect review")
    if set(defects) != {
        "p0_opened",
        "p1_opened",
        "safety_boundary_regressions",
        "silent_corruption_events",
        "record_url",
    }:
        raise ObservationError("defect review field set mismatch")
    for field in (
        "p0_opened",
        "p1_opened",
        "safety_boundary_regressions",
        "silent_corruption_events",
    ):
        if _integer(defects.get(field), f"defect review {field}") != 0:
            raise ObservationError(f"observation recorded a release-blocking defect: {field}")
    defect_url = _audit_url(defects.get("record_url"), "defect review URL")

    rollback = _mapping(attestation.get("rollback"), "rollback drill")
    if set(rollback) != {"performed", "performed_at_utc", "target", "record_url"}:
        raise ObservationError("rollback drill field set mismatch")
    rollback_at = _timestamp(rollback.get("performed_at_utc"), "rollback drill time")
    rollback_target = _string(rollback.get("target"), "rollback target")
    rollback_url = _audit_url(rollback.get("record_url"), "rollback record URL")
    if rollback.get("performed") is not True or not start <= rollback_at <= end:
        raise ObservationError("rollback drill was not performed inside the observation window")

    slo = _mapping(attestation.get("slo_input"), "v1 SLO input")
    if set(slo) != {"ready_for_v1_review", "metrics_record_url"}:
        raise ObservationError("v1 SLO input field set mismatch")
    metrics_url = _audit_url(slo.get("metrics_record_url"), "metrics record URL")
    if slo.get("ready_for_v1_review") is not True:
        raise ObservationError("observation metrics are not ready for v1 SLO review")

    release_manifest, checksum_descriptor = _validate_release_directory(
        release_directory
    )
    cross = _mapping(
        release_manifest.get("cross_repository_evidence"),
        "release cross-repository evidence",
    )
    sources = _mapping(cross.get("sources"), "release source set")
    release_luax = _mapping(sources.get("luax"), "release Luax source")
    release_yangame = _mapping(sources.get("yangame_server"), "release YanGame source")
    release_game_net = _mapping(
        sources.get("game_net_core"), "release game-net-core source"
    )
    if (
        release_manifest.get("schema") != RELEASE_MANIFEST_SCHEMA
        or str(release_manifest.get("repository", "")).lower() != repository.lower()
        or _sha(release_manifest.get("candidate_sha"), "release candidate SHA")
        != candidate_sha
        or release_manifest.get("version") != version
        or _sha(release_luax.get("sha"), "release Luax SHA") != candidate_sha
        or _sha(release_yangame.get("sha"), "release YanGame SHA") != yangame_sha
        or _sha(release_game_net.get("sha"), "release game-net-core SHA")
        != game_net_sha
    ):
        raise ObservationError("released evidence does not match the observed revision set")

    integration, _ = _load_json(
        integration_path, "normalized integration evidence"
    )
    released_integration = release_directory / "yangame-integration-evidence.json"
    published_integration, _ = _load_json(
        released_integration, "published integration evidence"
    )
    for field in (
        "sources",
        "workflow",
        "github_artifact",
        "tests",
        "milestones",
        "signing_assets",
        "production_service",
    ):
        if integration.get(field) != published_integration.get(field):
            raise ObservationError(
                f"integration evidence changed after publication: {field}"
            )
    for field in ("candidate_sha", "required_checks", "controls"):
        if _mapping(integration.get("governance"), "integration governance").get(
            field
        ) != _mapping(
            published_integration.get("governance"),
            "published integration governance",
        ).get(field):
            raise ObservationError(
                f"integration governance changed after publication: {field}"
            )
    performance, _ = _load_json(performance_path, "observation performance evidence")
    endurance, _ = _load_json(endurance_path, "observation endurance evidence")
    integration_sources = _mapping(integration.get("sources"), "integration sources")
    integration_game_net = _mapping(
        integration_sources.get("game_net_core"),
        "integration game-net-core",
    )
    integration_signing = _mapping(
        integration.get("signing_assets"), "integration signing assets"
    )
    milestones = _mapping(integration.get("milestones"), "integration milestones")
    if set(milestones) != {"M7", "M8", "M9"} or any(
        _mapping(milestones.get(name), f"integration {name}").get("status")
        != "verified"
        for name in ("M7", "M8", "M9")
    ):
        raise ObservationError("integration milestones are not independently verified")
    m8 = _mapping(milestones["M8"], "integration M8")
    m8_generation = _mapping(
        m8.get("generation_report"), "integration M8 generation report"
    )
    m8_effect_replay = _mapping(
        m8.get("effect_replay_report"), "integration M8 Effect/Replay report"
    )
    m8_generation_shutdown = _mapping(
        m8_generation.get("shutdown"), "integration M8 generation shutdown"
    )
    m8_effect_replay_shutdown = _mapping(
        m8_effect_replay.get("shutdown"), "integration M8 Effect/Replay shutdown"
    )
    if (
        m8_generation.get("evidence_class") != "yangame-luax-m8-generation"
        or m8_effect_replay.get("evidence_class")
        != "yangame-luax-m8-effect-replay"
        or not m8_generation_shutdown
        or not m8_effect_replay_shutdown
        or any(
            _integer(value, f"integration M8 generation shutdown {key}") != 0
            for key, value in m8_generation_shutdown.items()
        )
        or any(
            _integer(value, f"integration M8 Effect/Replay shutdown {key}") != 0
            for key, value in m8_effect_replay_shutdown.items()
        )
    ):
        raise ObservationError("integration M8 scenario evidence is invalid")
    m9_scenario = _mapping(
        _mapping(milestones["M9"], "integration M9").get("scenario_report"),
        "integration M9 scenario report",
    )
    m9_shutdown = _mapping(
        m9_scenario.get("shutdown"), "integration M9 shutdown"
    )
    if (
        m9_scenario.get("evidence_class") != "yangame-luax-m9-scenario"
        or not m9_shutdown
        or any(_integer(value, f"integration M9 shutdown {key}") != 0
               for key, value in m9_shutdown.items())
    ):
        raise ObservationError("integration M9 scenario evidence is invalid")
    signing_authorization = _mapping(
        integration_signing.get("authorization"), "integration signing authorization"
    )
    head = _mapping(performance.get("head"), "performance head")
    endurance_sources = _mapping(endurance.get("sources"), "endurance sources")
    if (
        integration.get("schema_version") != 1
        or integration.get("evidence_class") != INTEGRATION_CLASS
        or performance.get("schema_version") != 1
        or performance.get("evidence_class") != PERFORMANCE_CLASS
        or endurance.get("schema_version") != 1
        or endurance.get("evidence_class") != ENDURANCE_CLASS
        or _sha(
            _mapping(integration_sources.get("luax"), "integration Luax").get("sha"),
            "integration Luax SHA",
        )
        != candidate_sha
        or _sha(
            _mapping(
                integration_sources.get("yangame_server"), "integration YanGame"
            ).get("sha"),
            "integration YanGame SHA",
        )
        != yangame_sha
        or _sha(
            integration_game_net.get("sha"),
            "integration game-net-core SHA",
        )
        != game_net_sha
        or signing_authorization.get("decision") != "production-authorized"
        or _sha(head.get("luax_sha"), "performance Luax SHA") != candidate_sha
        or _sha(head.get("yangame_sha"), "performance YanGame SHA") != yangame_sha
        or _sha(head.get("game_net_core_sha"), "performance game-net-core SHA")
        != game_net_sha
        or _sha(
            _mapping(endurance_sources.get("luax"), "endurance Luax").get("sha"),
            "endurance Luax SHA",
        )
        != candidate_sha
        or _sha(
            _mapping(endurance_sources.get("yangame_server"), "endurance YanGame").get(
                "sha"
            ),
            "endurance YanGame SHA",
        )
        != yangame_sha
        or _sha(
            _mapping(
                endurance_sources.get("game_net_core"), "endurance game-net-core"
            ).get("sha"),
            "endurance game-net-core SHA",
        )
        != game_net_sha
    ):
        raise ObservationError("observation evidence revision or authorization set mismatch")

    endurance_summary = _mapping(endurance.get("endurance"), "endurance summary")
    if (
        _integer(
            endurance.get("authoritative_step_duration_seconds"),
            "endurance authoritative duration",
        )
        < MINIMUM_WINDOW_SECONDS
        or _integer(
            endurance_summary.get("requested_duration_seconds"),
            "endurance requested duration",
        )
        < MINIMUM_WINDOW_SECONDS
        or endurance_summary.get("shutdown_zero") is not True
        or _integer(
            endurance_summary.get("final_heap_live_bytes"),
            "endurance final heap live bytes",
        )
        != _integer(
            endurance_summary.get("initial_heap_live_bytes"),
            "endurance initial heap live bytes",
        )
    ):
        raise ObservationError("post-release endurance did not prove stable resources and shutdown")
    metrics = _mapping(performance.get("metrics"), "performance metrics")
    if not metrics or any(
        not isinstance(value, Mapping) or value.get("passed") is not True
        for value in metrics.values()
    ):
        raise ObservationError("post-release relative performance gate did not pass")

    release_run, _, release_completed = _validate_run(
        luax_api,
        repository,
        release_run_id,
        expected_sha=candidate_sha,
        expected_path=RELEASE_WORKFLOW_PATH,
        allowed_events={"push"},
    )
    if release_completed > start:
        raise ObservationError("observation started before release verification completed")
    release_api = luax_api.get_json(
        f"/repos/{_encoded_repository(repository)}/releases/tags/"
        f"{urllib.parse.quote(tag, safe='')}"
    )
    published_at = _iso_timestamp(release_api.get("published_at"), "release published_at")
    api_assets = release_api.get("assets")
    if (
        release_api.get("tag_name") != tag
        or release_api.get("draft") is not False
        or release_api.get("prerelease") is not True
        or published_at > start
        or not isinstance(api_assets, list)
    ):
        raise ObservationError("GitHub Release was not published before observation")
    local_release_files = {
        path.name: path.stat().st_size
        for path in release_directory.iterdir()
        if path.is_file() and not path.is_symlink()
    }
    remote_release_files: dict[str, int] = {}
    for raw in api_assets:
        if not isinstance(raw, Mapping):
            raise ObservationError("GitHub Release asset is malformed")
        name = _string(raw.get("name"), "GitHub Release asset name")
        size = _integer(raw.get("size"), f"GitHub Release asset size {name}")
        if name in remote_release_files:
            raise ObservationError("GitHub Release asset names are duplicated")
        remote_release_files[name] = size
    if remote_release_files != local_release_files:
        raise ObservationError("GitHub Release asset set or size changed during observation")

    performance_run_id = _integer(
        _mapping(performance.get("workflow"), "performance workflow").get("run_id"),
        "performance run ID",
    )
    endurance_run_id = _integer(
        _mapping(endurance.get("workflow"), "endurance workflow").get("run_id"),
        "endurance run ID",
    )
    performance_run, performance_created, performance_completed = _validate_run(
        yangame_api,
        yangame_repository,
        performance_run_id,
        expected_sha=yangame_sha,
        expected_path=PERFORMANCE_WORKFLOW_PATH,
        allowed_events={"workflow_dispatch"},
    )
    endurance_run, endurance_created, endurance_completed = _validate_run(
        yangame_api,
        yangame_repository,
        endurance_run_id,
        expected_sha=yangame_sha,
        expected_path=ENDURANCE_WORKFLOW_PATH,
        allowed_events={"workflow_dispatch"},
    )
    if not (
        start <= performance_created <= performance_completed <= end
        and start <= endurance_created <= endurance_completed <= end
    ):
        raise ObservationError("post-release YanGameServer runs fall outside the window")

    if len(set(nightly_run_ids)) != len(nightly_run_ids) or len(nightly_run_ids) < 3:
        raise ObservationError("at least three unique nightly runs are required")
    nightly_runs: list[dict[str, object]] = []
    nightly_times: list[dt.datetime] = []
    for run_id in nightly_run_ids:
        run, created, completed = _validate_run(
            luax_api,
            repository,
            run_id,
            expected_sha=candidate_sha,
            expected_path=NIGHTLY_WORKFLOW_PATH,
            allowed_events={"schedule", "workflow_dispatch"},
        )
        if not start <= created <= completed <= end:
            raise ObservationError("nightly run falls outside the observation window")
        nightly_runs.append(run)
        nightly_times.append(created)
    ordered = sorted(zip(nightly_times, nightly_runs), key=lambda item: item[0])
    coverage_points = [start, *(item[0] for item in ordered), end]
    if any(
        later - earlier > MAX_NIGHTLY_GAP
        for earlier, later in zip(coverage_points, coverage_points[1:])
    ):
        raise ObservationError("nightly coverage contains a gap longer than 26 hours")
    nightly_runs = [item[1] for item in ordered]

    return {
        "schema_version": 1,
        "evidence_class": EVIDENCE_CLASS,
        "verified_at_utc": current.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "decision": "accepted",
        "sources": {
            "luax": {"repository": repository, "sha": candidate_sha},
            "yangame_server": {
                "repository": yangame_repository,
                "sha": yangame_sha,
            },
            "game_net_core": {
                "repository": "YanqingXu/game-net-core",
                "sha": game_net_sha,
            },
        },
        "release": {
            "tag": tag,
            "version": version,
            "published_at_utc": published_at.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "release_run": release_run,
            "asset_count": len(local_release_files),
            "checksums": checksum_descriptor,
        },
        "window": {
            "started_at_utc": start.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "ended_at_utc": end.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "duration_seconds": int((end - start).total_seconds()),
        },
        "approval": {
            "approved_by": approver,
            "independent_reviewer": reviewer,
            "approved_at_utc": approved_at.strftime("%Y-%m-%dT%H:%M:%SZ"),
        },
        "defects": {
            **{field: 0 for field in defects if field != "record_url"},
            "record_url": defect_url,
        },
        "rollback": {
            "performed": True,
            "performed_at_utc": rollback_at.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "target": rollback_target,
            "record_url": rollback_url,
        },
        "runs": {
            "performance": performance_run,
            "endurance": endurance_run,
            "nightly": nightly_runs,
        },
        "resources": dict(endurance_summary),
        "performance": dict(metrics),
        "v1_slo_input": {
            "ready_for_review": True,
            "metrics_record_url": metrics_url,
        },
        "inputs": {
            "integration": _descriptor(integration_path),
            "performance": _descriptor(performance_path),
            "endurance": _descriptor(endurance_path),
        },
    }


def _write_atomic(path: Path, value: Mapping[str, object]) -> None:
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
        temporary_path = Path(temporary.name)
    os.replace(temporary_path, path)


def _parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--release-directory", type=Path, required=True)
    parser.add_argument("--integration-evidence", type=Path, required=True)
    parser.add_argument("--performance-evidence", type=Path, required=True)
    parser.add_argument("--endurance-evidence", type=Path, required=True)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--yangame-repository", required=True)
    parser.add_argument("--candidate-sha", required=True)
    parser.add_argument("--yangame-sha", required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--release-run-id", type=int, required=True)
    parser.add_argument("--nightly-run-id", type=int, action="append", required=True)
    parser.add_argument("--luax-token", required=True)
    parser.add_argument("--yangame-token", required=True)
    parser.add_argument(
        "--attestation-json",
        default=os.environ.get("LUA_RC_OBSERVATION_ATTESTATION", ""),
    )
    parser.add_argument("--output", type=Path, required=True)
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    args = _parse_args(argv)
    try:
        args.output.unlink(missing_ok=True)
        evidence = verify_observation_evidence(
            luax_api=GitHubApi(args.luax_token),
            yangame_api=GitHubApi(args.yangame_token),
            release_directory=args.release_directory,
            integration_path=args.integration_evidence,
            performance_path=args.performance_evidence,
            endurance_path=args.endurance_evidence,
            repository=args.repository,
            yangame_repository=args.yangame_repository,
            candidate_sha=args.candidate_sha,
            yangame_sha=args.yangame_sha,
            tag=args.tag,
            release_run_id=args.release_run_id,
            nightly_run_ids=args.nightly_run_id,
            attestation_json=args.attestation_json,
        )
        _write_atomic(args.output, evidence)
    except (OSError, ObservationError) as error:
        print(f"RC observation evidence rejected: {error}", file=sys.stderr)
        return 1
    print(f"RC observation accepted for {args.tag}; evidence written to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
