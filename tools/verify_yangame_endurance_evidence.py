#!/usr/bin/env python3
"""Verify and independently recompute YanGameServer 72-hour endurance evidence."""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import sys
from typing import Any, Mapping
import urllib.parse
import xml.etree.ElementTree as ET
import zipfile

from verify_yangame_integration_evidence import (
    GitHubApi,
    IntegrationEvidenceError,
    _digest,
    _expect_fields,
    _integer,
    _parse_json,
    _sha,
    _string,
    _validated_integration_governance,
)


WORKFLOW_NAME = "Luax 72-hour integration endurance"
WORKFLOW_PATH = ".github/workflows/luax-integration-endurance.yml"
ARTIFACT_PREFIX = "luax-integration-endurance"
NORMALIZED_CLASS = "luax-yangame-integration-endurance-evidence"
LUAX_REPOSITORY = "YanqingXu/luax"
GAME_NET_CORE_REPOSITORY = "YanqingXu/game-net-core"
GAME_NET_CORE_SHA = "8e4a6edfe22ca43e3308e36ec31bf7f2dea14ac7"
MINIMUM_SECONDS = 72 * 60 * 60
HEAP_STABILIZATION_BYTES = 64 * 1024
MAX_ARCHIVE_BYTES = 64 * 1024 * 1024
ZIP_FILES = {
    "luax-integration-endurance.json",
    "pre-endurance.xml",
    "post-endurance.xml",
    "evidence-metadata.json",
}
REQUIRED_TESTS = tuple(
    sorted(
        {
            "yangame-luax-module-bundle",
            "yangame-luax-effect-replay",
            "yangame-luax-tcp-e2e",
            "yangame-multiprocess-profile",
        }
    )
)


def _zip_payloads(archive: bytes) -> dict[str, bytes]:
    try:
        with zipfile.ZipFile(io.BytesIO(archive)) as zipped:
            entries = zipped.infolist()
            names = [entry.filename for entry in entries]
            if len(entries) != len(ZIP_FILES) or set(names) != ZIP_FILES:
                raise IntegrationEvidenceError("endurance artifact ZIP file set mismatch")
            result: dict[str, bytes] = {}
            total = 0
            for entry in entries:
                path = PurePosixPath(entry.filename)
                if (
                    entry.is_dir()
                    or path.is_absolute()
                    or ".." in path.parts
                    or len(path.parts) != 1
                    or entry.file_size > MAX_ARCHIVE_BYTES
                ):
                    raise IntegrationEvidenceError("endurance artifact ZIP entry is unsafe")
                payload = zipped.read(entry)
                total += len(payload)
                if total > MAX_ARCHIVE_BYTES:
                    raise IntegrationEvidenceError("endurance artifact ZIP expands beyond limit")
                result[entry.filename] = payload
            return result
    except zipfile.BadZipFile as error:
        raise IntegrationEvidenceError("endurance artifact is not a readable ZIP") from error


def _validated_tests(payload: bytes, phase: str) -> list[dict[str, str]]:
    try:
        root = ET.fromstring(payload)
    except ET.ParseError as error:
        raise IntegrationEvidenceError(f"{phase} endurance JUnit is malformed: {error}") from error
    cases = root.findall(".//testcase")
    if root.tag == "testcase":
        cases = [root]
    observed: list[str] = []
    for case in cases:
        name = (case.get("name") or "").strip()
        if not name or name in observed:
            raise IntegrationEvidenceError(f"{phase} endurance test names are missing or duplicated")
        if any(case.find(marker) is not None for marker in ("failure", "error", "skipped")):
            raise IntegrationEvidenceError(f"{phase} endurance test did not pass: {name}")
        observed.append(name)
    if tuple(sorted(observed)) != REQUIRED_TESTS:
        raise IntegrationEvidenceError(f"{phase} endurance test matrix mismatch")
    return [{"name": name, "status": "passed"} for name in REQUIRED_TESTS]


def _validated_report(
    payload: bytes,
    expected_yangame: str,
    expected_luax: str,
    expected_game_net_core: str,
) -> dict[str, Any]:
    report = _parse_json(payload, "integration endurance report")
    _expect_fields(
        report,
        {
            "schemaVersion",
            "success",
            "workload",
            "yangameRevision",
            "luaxRevision",
            "gameNetCoreRevision",
            "compiler",
            "os",
            "requestedDurationSeconds",
            "actualDurationMilliseconds",
            "checkpointIntervalSeconds",
            "completedProfiles",
            "checkpoints",
            "shutdown",
        },
        "integration endurance report",
    )
    compiler = _string(report["compiler"], "endurance compiler")
    if (
        report["schemaVersion"] != 1
        or report["success"] is not True
        or report["workload"] != "yangame-luax-tcp-profile-endurance"
        or _sha(report["yangameRevision"], "endurance YanGameServer SHA") != expected_yangame
        or _sha(report["luaxRevision"], "endurance Luax SHA") != expected_luax
        or _sha(report["gameNetCoreRevision"], "endurance game-net-core SHA")
        != expected_game_net_core
        or report["os"] != "Linux"
        or compiler.lower() == "unknown"
    ):
        raise IntegrationEvidenceError("endurance report identity or platform mismatch")
    requested = _integer(report["requestedDurationSeconds"], "endurance requested duration")
    actual_ms = _integer(report["actualDurationMilliseconds"], "endurance actual duration")
    interval = _integer(report["checkpointIntervalSeconds"], "endurance checkpoint interval")
    completed = _integer(report["completedProfiles"], "endurance completed profiles")
    if (
        requested < MINIMUM_SECONDS
        or actual_ms < requested * 1_000
        or interval == 0
        or interval > requested
        or completed < requested
    ):
        raise IntegrationEvidenceError("endurance duration, checkpoint, or workload minimum was not met")

    checkpoints = report["checkpoints"]
    minimum_checkpoints = requested // interval + 1
    if not isinstance(checkpoints, list) or len(checkpoints) < minimum_checkpoints:
        raise IntegrationEvidenceError("endurance checkpoint coverage is incomplete")
    checkpoint_fields = {
        "elapsedMilliseconds",
        "heapLiveBytes",
        "heapPeakBytes",
        "activeContinuationCount",
        "continuationRetainedBytes",
        "suspendedCoroutineCount",
        "suspendedCoroutineBytes",
        "liveStateCount",
        "reloadCandidateStateCount",
    }
    baseline_live: int | None = None
    previous_elapsed = -1
    maximum_live = 0
    maximum_peak = 0
    for index, checkpoint in enumerate(checkpoints):
        if not isinstance(checkpoint, dict):
            raise IntegrationEvidenceError(f"endurance checkpoint {index} must be an object")
        _expect_fields(checkpoint, checkpoint_fields, f"endurance checkpoint {index}")
        elapsed = _integer(checkpoint["elapsedMilliseconds"], f"checkpoint {index} elapsed")
        live = _integer(checkpoint["heapLiveBytes"], f"checkpoint {index} heap live")
        peak = _integer(checkpoint["heapPeakBytes"], f"checkpoint {index} heap peak")
        if elapsed < previous_elapsed or peak < live:
            raise IntegrationEvidenceError("endurance checkpoint order or heap accounting is invalid")
        if index == 0 and elapsed > 1_000:
            raise IntegrationEvidenceError("endurance first checkpoint was not captured at startup")
        if index > 0 and elapsed - previous_elapsed > interval * 1_000 + 60_000:
            raise IntegrationEvidenceError("endurance checkpoint coverage contains a gap")
        if baseline_live is None:
            baseline_live = live
        if live > baseline_live + HEAP_STABILIZATION_BYTES:
            raise IntegrationEvidenceError("endurance heap live bytes show sustained growth")
        for field in (
            "activeContinuationCount",
            "continuationRetainedBytes",
            "suspendedCoroutineCount",
            "suspendedCoroutineBytes",
        ):
            if _integer(checkpoint[field], f"checkpoint {index} {field}") != 0:
                raise IntegrationEvidenceError("endurance retained continuation or coroutine resources")
        if (
            _integer(checkpoint["liveStateCount"], f"checkpoint {index} live states") != 1
            or _integer(
                checkpoint["reloadCandidateStateCount"],
                f"checkpoint {index} reload candidate states",
            )
            != 0
        ):
            raise IntegrationEvidenceError("endurance generation state is not stable")
        previous_elapsed = elapsed
        maximum_live = max(maximum_live, live)
        maximum_peak = max(maximum_peak, peak)
    if previous_elapsed < requested * 1_000:
        raise IntegrationEvidenceError("endurance final checkpoint is shorter than requested")

    expected_shutdown = {
        "lifecycle": 3,
        "heapLiveBytes": 0,
        "activeContinuationCount": 0,
        "continuationRetainedBytes": 0,
        "suspendedCoroutineCount": 0,
        "suspendedCoroutineBytes": 0,
        "liveStateCount": 0,
        "reloadCandidateStateCount": 0,
    }
    if report["shutdown"] != expected_shutdown:
        raise IntegrationEvidenceError("endurance shutdown did not return tracked resources to zero")
    return {
        "requested_duration_seconds": requested,
        "actual_duration_milliseconds": actual_ms,
        "checkpoint_interval_seconds": interval,
        "completed_profiles": completed,
        "checkpoint_count": len(checkpoints),
        "initial_heap_live_bytes": baseline_live,
        "maximum_heap_live_bytes": maximum_live,
        "maximum_heap_peak_bytes": maximum_peak,
        "final_heap_live_bytes": checkpoints[-1]["heapLiveBytes"],
        "shutdown_zero": True,
    }


def _validated_metadata(
    payload: bytes,
    files: Mapping[str, bytes],
    repository: str,
    yangame_sha: str,
    luax_sha: str,
    run_id: int,
) -> tuple[dict[str, Any], int]:
    metadata = _parse_json(payload, "endurance metadata")
    _expect_fields(
        metadata,
        {
            "schema",
            "repository",
            "yangameSha",
            "luaxRepository",
            "luaxSha",
            "gameNetCoreRepository",
            "gameNetCoreSha",
            "runId",
            "runAttempt",
            "workflowRef",
            "refProtected",
            "authoritativeStepDurationSeconds",
            "files",
        },
        "endurance metadata",
    )
    workflow_ref = _string(metadata["workflowRef"], "endurance workflow ref")
    if (
        metadata["schema"] != "yangame.luax-integration-endurance-metadata/v1"
        or _string(metadata["repository"], "endurance repository").lower() != repository.lower()
        or _sha(metadata["yangameSha"], "metadata YanGameServer SHA") != yangame_sha
        or _string(metadata["luaxRepository"], "metadata Luax repository").lower()
        != LUAX_REPOSITORY.lower()
        or _sha(metadata["luaxSha"], "metadata Luax SHA") != luax_sha
        or _string(
            metadata["gameNetCoreRepository"], "metadata game-net-core repository"
        ).lower()
        != GAME_NET_CORE_REPOSITORY.lower()
        or _sha(metadata["gameNetCoreSha"], "metadata game-net-core SHA")
        != GAME_NET_CORE_SHA
        or _integer(metadata["runId"], "endurance metadata run id") != run_id
        or _integer(metadata["runAttempt"], "endurance run attempt") <= 0
        or not workflow_ref.endswith(f"{WORKFLOW_PATH}@refs/heads/main")
        or not isinstance(metadata["refProtected"], bool)
    ):
        raise IntegrationEvidenceError("endurance metadata is not exact-main eligible")
    descriptors = metadata["files"]
    expected = ZIP_FILES - {"evidence-metadata.json"}
    if not isinstance(descriptors, dict) or set(descriptors) != expected:
        raise IntegrationEvidenceError("endurance metadata file index mismatch")
    for name in sorted(expected):
        descriptor = descriptors[name]
        if not isinstance(descriptor, dict):
            raise IntegrationEvidenceError(f"endurance descriptor is not an object: {name}")
        _expect_fields(descriptor, {"size", "sha256"}, f"endurance descriptor {name}")
        if (
            _integer(descriptor["size"], f"endurance descriptor {name} size") != len(files[name])
            or _digest(descriptor["sha256"], f"endurance descriptor {name} digest")
            != hashlib.sha256(files[name]).hexdigest()
        ):
            raise IntegrationEvidenceError(f"endurance descriptor does not match bytes: {name}")
    authoritative = _integer(
        metadata["authoritativeStepDurationSeconds"],
        "authoritative endurance step duration",
    )
    return metadata, authoritative


def verify_endurance_evidence(
    api: Any,
    repository: str,
    yangame_sha: str,
    luax_sha: str,
    run_id: int,
    integration_governance: Mapping[str, Any],
    now: dt.datetime | None = None,
) -> dict[str, Any]:
    yangame_sha = _sha(yangame_sha, "YanGameServer SHA")
    luax_sha = _sha(luax_sha, "Luax SHA")
    if run_id <= 0:
        raise IntegrationEvidenceError("endurance run ID must be positive")
    observed_at = (now or dt.datetime.now(dt.timezone.utc)).astimezone(dt.timezone.utc)
    governance = _validated_integration_governance(
        integration_governance, repository, yangame_sha
    )
    encoded_repository = "/".join(
        urllib.parse.quote(part, safe="") for part in repository.split("/")
    )
    run = api.get_json(f"/repos/{encoded_repository}/actions/runs/{run_id}")
    if (
        _integer(run.get("id"), "endurance workflow run id") != run_id
        or _sha(run.get("head_sha"), "endurance workflow head SHA") != yangame_sha
        or run.get("name") != WORKFLOW_NAME
        or run.get("path") != WORKFLOW_PATH
        or run.get("head_branch") != "main"
        or run.get("event") != "workflow_dispatch"
        or run.get("status") != "completed"
        or run.get("conclusion") != "success"
        or not isinstance(run.get("repository"), dict)
        or run["repository"].get("full_name", "").lower() != repository.lower()
    ):
        raise IntegrationEvidenceError("endurance workflow is not a successful main dispatch")

    page = api.get_json(
        f"/repos/{encoded_repository}/actions/runs/{run_id}/artifacts?per_page=100"
    )
    artifacts = page.get("artifacts")
    expected_name = (
        f"{ARTIFACT_PREFIX}-{yangame_sha}-{luax_sha}-{GAME_NET_CORE_SHA}"
    )
    if not isinstance(artifacts, list) or any(not isinstance(item, dict) for item in artifacts):
        raise IntegrationEvidenceError("endurance artifact response is malformed")
    matches = [item for item in artifacts if item.get("name") == expected_name]
    if len(matches) != 1 or matches[0].get("expired") is not False:
        raise IntegrationEvidenceError("exact endurance artifact is missing, ambiguous, or expired")
    artifact = matches[0]
    archive = api.get_bytes(_string(artifact.get("archive_download_url"), "endurance artifact URL"))
    archive_digest = _digest(artifact.get("digest"), "endurance artifact digest")
    if _integer(artifact.get("size_in_bytes"), "endurance artifact size") != len(archive):
        raise IntegrationEvidenceError("endurance artifact API size mismatch")
    if hashlib.sha256(archive).hexdigest() != archive_digest:
        raise IntegrationEvidenceError("endurance artifact API digest mismatch")

    files = _zip_payloads(archive)
    metadata, authoritative = _validated_metadata(
        files["evidence-metadata.json"],
        files,
        repository,
        yangame_sha,
        luax_sha,
        run_id,
    )
    if metadata["refProtected"] is not governance["controls"]["branch_protection_observed"]:
        raise IntegrationEvidenceError("endurance protection state contradicts integration governance")
    endurance = _validated_report(
        files["luax-integration-endurance.json"],
        yangame_sha,
        luax_sha,
        GAME_NET_CORE_SHA,
    )
    actual_ms = endurance["actual_duration_milliseconds"]
    if (
        authoritative < MINIMUM_SECONDS
        or actual_ms > (authoritative + 2) * 1_000
        or authoritative * 1_000 > actual_ms + 300_000
    ):
        raise IntegrationEvidenceError("authoritative step duration does not bind the endurance report")
    tests = {
        "pre": _validated_tests(files["pre-endurance.xml"], "pre"),
        "post": _validated_tests(files["post-endurance.xml"], "post"),
    }
    return {
        "schema_version": 1,
        "evidence_class": NORMALIZED_CLASS,
        "verified_at_utc": observed_at.isoformat(),
        "sources": {
            "yangame_server": {"repository": repository, "sha": yangame_sha},
            "luax": {"repository": LUAX_REPOSITORY, "sha": luax_sha},
            "game_net_core": {
                "repository": GAME_NET_CORE_REPOSITORY,
                "sha": GAME_NET_CORE_SHA,
            },
        },
        "workflow": {
            "name": WORKFLOW_NAME,
            "path": WORKFLOW_PATH,
            "run_id": run_id,
            "run_attempt": metadata["runAttempt"],
            "workflow_ref": metadata["workflowRef"],
        },
        "governance": governance,
        "github_artifact": {
            "id": _integer(artifact.get("id"), "endurance artifact id"),
            "name": expected_name,
            "size": len(archive),
            "sha256": archive_digest,
            "archive_download_url": artifact["archive_download_url"],
        },
        "authoritative_step_duration_seconds": authoritative,
        "endurance": endurance,
        "tests": tests,
        "files": {
            name: {
                "size": len(files[name]),
                "sha256": hashlib.sha256(files[name]).hexdigest(),
            }
            for name in sorted(ZIP_FILES - {"evidence-metadata.json"})
        },
    }


def _parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--yangame-sha", required=True)
    parser.add_argument("--luax-sha", required=True)
    parser.add_argument("--run-id", type=int, required=True)
    parser.add_argument("--github-token", required=True)
    parser.add_argument("--integration-evidence", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = _parse_args(sys.argv[1:] if argv is None else argv)
    try:
        integration = _parse_json(
            args.integration_evidence.read_bytes(), "normalized integration evidence"
        )
        evidence = verify_endurance_evidence(
            GitHubApi(args.github_token),
            args.repository,
            args.yangame_sha,
            args.luax_sha,
            args.run_id,
            integration.get("governance"),
        )
        args.output.parent.mkdir(parents=True, exist_ok=True)
        temporary = args.output.with_suffix(args.output.suffix + ".tmp")
        temporary.write_text(json.dumps(evidence, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        temporary.replace(args.output)
    except (IntegrationEvidenceError, OSError) as error:
        print(f"YanGameServer endurance evidence rejected: {error}", file=sys.stderr)
        return 1
    print(
        "YanGameServer endurance evidence verified for "
        f"{args.yangame_sha}/{args.luax_sha}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
