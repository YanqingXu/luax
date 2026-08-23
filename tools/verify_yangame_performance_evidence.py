#!/usr/bin/env python3
"""Verify and independently recompute YanGameServer Integration RC performance evidence."""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import io
import json
import math
from pathlib import Path, PurePosixPath
import statistics
import sys
from typing import Any, Mapping
import urllib.parse
import zipfile

from verify_yangame_integration_evidence import (
    GitHubApi,
    IntegrationEvidenceError,
    _digest,
    _integer,
    _parse_json,
    _sha,
    _string,
    _validated_integration_governance,
)


WORKFLOW_NAME = "Luax Integration RC performance"
WORKFLOW_PATH = ".github/workflows/luax-integration-performance.yml"
ARTIFACT_PREFIX = "luax-integration-rc-performance"
NORMALIZED_CLASS = "luax-yangame-integration-rc-performance-evidence"
PAIR_COUNT = 5
EXPECTED_HEAD_GAME_NET_CORE_SHA = "8e4a6edfe22ca43e3308e36ec31bf7f2dea14ac7"
MAX_ARCHIVE_BYTES = 64 * 1024 * 1024
METRICS = {
    "language_throughput_ops_per_second": ("higher", 0.10),
    "host_call_p99_nanoseconds": ("lower", 0.15),
    "tcp_script_reply_p99_microseconds": ("lower", 0.10),
}


def _number(value: Any, context: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise IntegrationEvidenceError(f"{context} must be numeric")
    result = float(value)
    if not math.isfinite(result) or result <= 0:
        raise IntegrationEvidenceError(f"{context} must be finite and positive")
    return result


def _close(actual: Any, expected: float, context: str) -> float:
    if isinstance(actual, bool) or not isinstance(actual, (int, float)):
        raise IntegrationEvidenceError(f"{context} must be numeric")
    value = float(actual)
    if not math.isfinite(value):
        raise IntegrationEvidenceError(f"{context} must be finite")
    if not math.isclose(value, expected, rel_tol=1e-12, abs_tol=1e-9):
        raise IntegrationEvidenceError(f"{context} does not match raw evidence")
    return value


def _nearest_rank(values: list[float], quantile: float) -> float:
    ordered = sorted(values)
    if not ordered:
        raise IntegrationEvidenceError("performance distribution is empty")
    return ordered[max(0, math.ceil(quantile * len(ordered)) - 1)]


def _expected_files() -> set[str]:
    return {
        "comparison.json",
        "evidence-metadata.json",
        *{
            f"{revision}-{component}-{index}.json"
            for revision in ("base", "head")
            for component in ("luax", "yangame")
            for index in range(1, PAIR_COUNT + 1)
        },
    }


def _zip_payloads(archive: bytes) -> dict[str, bytes]:
    try:
        with zipfile.ZipFile(io.BytesIO(archive)) as zipped:
            entries = zipped.infolist()
            if {entry.filename for entry in entries} != _expected_files():
                raise IntegrationEvidenceError("performance artifact ZIP file set mismatch")
            result: dict[str, bytes] = {}
            total = 0
            for entry in entries:
                path = PurePosixPath(entry.filename)
                if entry.is_dir() or path.is_absolute() or ".." in path.parts or len(path.parts) != 1:
                    raise IntegrationEvidenceError("performance artifact ZIP entry is unsafe")
                payload = zipped.read(entry)
                total += len(payload)
                if total > MAX_ARCHIVE_BYTES:
                    raise IntegrationEvidenceError("performance artifact ZIP expands beyond limit")
                result[entry.filename] = payload
            return result
    except zipfile.BadZipFile as error:
        raise IntegrationEvidenceError("performance artifact is not a readable ZIP") from error


def _distribution(report: Mapping[str, Any], name: str, context: str) -> list[float]:
    raw_distributions = report.get("distributions")
    if not isinstance(raw_distributions, list):
        raise IntegrationEvidenceError(f"{context} distributions are missing")
    matches = [entry for entry in raw_distributions if isinstance(entry, dict) and entry.get("name") == name]
    if len(matches) != 1 or not isinstance(matches[0].get("raw"), list):
        raise IntegrationEvidenceError(f"{context} {name} distribution is missing or duplicated")
    raw = matches[0]["raw"]
    if len(raw) < 31:
        raise IntegrationEvidenceError(f"{context} {name} has fewer than 31 samples")
    values = [_number(value, f"{context} {name} sample {index}") for index, value in enumerate(raw)]
    for field, quantile in (("p50", 0.50), ("p95", 0.95), ("p99", 0.99)):
        _close(matches[0].get(field), _nearest_rank(values, quantile), f"{context} {name} {field}")
    return values


def _luax_values(report: Mapping[str, Any], sha: str, context: str) -> tuple[float, float, str, str]:
    if (
        report.get("schemaVersion") != 1
        or report.get("success") is not True
        or report.get("runtime") != "Luax"
        or _sha(report.get("sourceRevision"), f"{context} source revision") != sha
        or _integer(report.get("samples"), f"{context} samples") < 31
        or _integer(report.get("iterationsPerSample"), f"{context} iterations") < 10_000
    ):
        raise IntegrationEvidenceError(f"{context} Luax identity or workload mismatch")
    compiler = _string(report.get("compiler"), f"{context} compiler")
    operating_system = _string(report.get("os"), f"{context} OS")
    if operating_system != "Linux" or compiler.lower() == "unknown":
        raise IntegrationEvidenceError(f"{context} must use a known Linux compiler")
    vm = _distribution(report, "vm_integer_loop_ns", context)
    host = _distribution(report, "host_typed_call_ns", context)
    memory = report.get("memory")
    if not isinstance(memory, dict):
        raise IntegrationEvidenceError(f"{context} memory evidence is missing")
    hard_limit = _number(memory.get("hardLimitBytes"), f"{context} hard limit")
    peak = _number(memory.get("peakHeapBytes"), f"{context} peak heap")
    live = _number(memory.get("liveHeapBytes"), f"{context} live heap")
    if live > peak or peak > hard_limit:
        raise IntegrationEvidenceError(f"{context} violated its heap hard limit")
    return 1_000_000_000.0 / statistics.median(vm), _nearest_rank(host, 0.99), compiler, operating_system


def _yangame_value(
    report: Mapping[str, Any],
    yangame_sha: str,
    luax_sha: str,
    game_net_core_sha: str,
    context: str,
) -> tuple[float, str, str]:
    expected_chain = [
        "tcp",
        "framing/session",
        "gateway",
        "actor/execution-cell",
        "luax-dispatch",
        "response",
    ]
    if (
        report.get("schemaVersion") != 1
        or report.get("success") is not True
        or report.get("benchmark") != "yangame-luax-tcp-script-reply"
        or _sha(report.get("yangameRevision"), f"{context} YanGameServer revision") != yangame_sha
        or _sha(report.get("luaxRevision"), f"{context} Luax revision") != luax_sha
        or _sha(report.get("gameNetCoreRevision"), f"{context} game-net-core revision")
        != game_net_core_sha
        or report.get("warmupRequests") != 5
        or report.get("chain") != expected_chain
    ):
        raise IntegrationEvidenceError(f"{context} YanGame identity, chain, or workload mismatch")
    measured = _integer(report.get("measuredRequests"), f"{context} measured requests")
    distribution = report.get("tcpScriptReplyMicroseconds")
    if not isinstance(distribution, dict) or not isinstance(distribution.get("raw"), list):
        raise IntegrationEvidenceError(f"{context} TCP distribution is missing")
    raw = [_number(value, f"{context} TCP sample {index}") for index, value in enumerate(distribution["raw"])]
    if measured < 31 or len(raw) != measured:
        raise IntegrationEvidenceError(f"{context} TCP sample count mismatch")
    p99 = _nearest_rank(raw, 0.99)
    _close(distribution.get("p99"), p99, f"{context} TCP p99")
    compiler = _string(report.get("compiler"), f"{context} compiler")
    operating_system = _string(report.get("os"), f"{context} OS")
    if operating_system != "Linux" or compiler.lower() == "unknown":
        raise IntegrationEvidenceError(f"{context} must use a known Linux compiler")
    return p99, compiler, operating_system


def _regression(base: float, head: float, direction: str) -> float:
    return (base - head) / base if direction == "higher" else (head - base) / base


def _recompute(files: Mapping[str, bytes], expected_yangame: str, expected_luax: str) -> dict[str, Any]:
    comparison = _parse_json(files["comparison.json"], "performance comparison")
    expected_fields = {
        "schema",
        "status",
        "executionOrder",
        "aggregation",
        "base",
        "head",
        "machine",
        "heapPolicy",
        "metrics",
        "failures",
        "inputSha256",
    }
    if set(comparison) != expected_fields:
        raise IntegrationEvidenceError("performance comparison field set mismatch")
    if (
        comparison["schema"] != "yangame.integration-rc-performance/v1"
        or comparison["status"] != "passed"
        or comparison["executionOrder"] != "alternating-base-head-on-the-same-runner"
        or comparison["aggregation"] != "median-of-five-paired-run-regressions"
        or comparison["heapPolicy"] != "finite-generation-hard-limit-observed-in-every-luax-run"
        or comparison["failures"] != []
    ):
        raise IntegrationEvidenceError("performance comparison policy did not pass")
    base = comparison.get("base")
    head = comparison.get("head")
    revision_fields = {"yangameSha", "luaxSha", "gameNetCoreSha"}
    if not isinstance(base, dict) or set(base) != revision_fields:
        raise IntegrationEvidenceError("performance base revision pair is malformed")
    if not isinstance(head, dict) or set(head) != revision_fields:
        raise IntegrationEvidenceError("performance head revision pair is malformed")
    base_yangame = _sha(base["yangameSha"], "performance base YanGameServer SHA")
    base_luax = _sha(base["luaxSha"], "performance base Luax SHA")
    base_game_net_core = _sha(
        base["gameNetCoreSha"], "performance base game-net-core SHA"
    )
    head_yangame = _sha(head["yangameSha"], "performance head YanGameServer SHA")
    head_luax = _sha(head["luaxSha"], "performance head Luax SHA")
    head_game_net_core = _sha(
        head["gameNetCoreSha"], "performance head game-net-core SHA"
    )
    if (head_yangame, head_luax) != (expected_yangame, expected_luax):
        raise IntegrationEvidenceError("performance head does not match the release candidate")
    if head_game_net_core != EXPECTED_HEAD_GAME_NET_CORE_SHA:
        raise IntegrationEvidenceError("performance head game-net-core pin mismatch")
    if (base_yangame, base_luax, base_game_net_core) == (
        head_yangame,
        head_luax,
        head_game_net_core,
    ):
        raise IntegrationEvidenceError("performance base and head pairs are identical")

    raw_digests = comparison.get("inputSha256")
    expected_raw_files = _expected_files() - {"comparison.json", "evidence-metadata.json"}
    if not isinstance(raw_digests, dict) or set(raw_digests) != expected_raw_files:
        raise IntegrationEvidenceError("performance raw digest index mismatch")
    for name in sorted(expected_raw_files):
        if _digest(raw_digests[name], f"performance raw digest {name}") != hashlib.sha256(files[name]).hexdigest():
            raise IntegrationEvidenceError(f"performance raw digest mismatch: {name}")

    values = {name: {"base": [], "head": []} for name in METRICS}
    machine: tuple[str, str] | None = None
    for revision, yangame_sha, luax_sha, game_net_core_sha in (
        ("base", base_yangame, base_luax, base_game_net_core),
        ("head", head_yangame, head_luax, head_game_net_core),
    ):
        for index in range(1, PAIR_COUNT + 1):
            luax = _parse_json(files[f"{revision}-luax-{index}.json"], f"{revision} Luax run {index}")
            yangame = _parse_json(files[f"{revision}-yangame-{index}.json"], f"{revision} YanGame run {index}")
            language, host, luax_compiler, luax_os = _luax_values(luax, luax_sha, f"{revision} Luax run {index}")
            tcp, yangame_compiler, yangame_os = _yangame_value(
                yangame,
                yangame_sha,
                luax_sha,
                game_net_core_sha,
                f"{revision} YanGame run {index}",
            )
            observed_machine = (luax_compiler, luax_os)
            if observed_machine != (yangame_compiler, yangame_os):
                raise IntegrationEvidenceError("Luax/YanGame performance toolchains differ")
            if machine is None:
                machine = observed_machine
            elif machine != observed_machine:
                raise IntegrationEvidenceError("base/head performance machines differ")
            values["language_throughput_ops_per_second"][revision].append(language)
            values["host_call_p99_nanoseconds"][revision].append(host)
            values["tcp_script_reply_p99_microseconds"][revision].append(tcp)

    reported_machine = comparison.get("machine")
    if machine is None or reported_machine != {"compiler": machine[0], "os": machine[1]}:
        raise IntegrationEvidenceError("performance machine identity mismatch")
    reported_metrics = comparison.get("metrics")
    if not isinstance(reported_metrics, dict) or set(reported_metrics) != set(METRICS):
        raise IntegrationEvidenceError("performance metric set mismatch")
    normalized_metrics: dict[str, Any] = {}
    for name, (direction, limit) in METRICS.items():
        metric = reported_metrics[name]
        fields = {
            "direction",
            "maximumRegressionRatio",
            "baseMedian",
            "headMedian",
            "pairedRegressionRatios",
            "effectiveRegressionRatio",
            "passed",
        }
        if not isinstance(metric, dict) or set(metric) != fields:
            raise IntegrationEvidenceError(f"performance metric field mismatch: {name}")
        base_values = values[name]["base"]
        head_values = values[name]["head"]
        paired = sorted(
            _regression(base_value, head_value, direction)
            for base_value, head_value in zip(base_values, head_values, strict=True)
        )
        effective = statistics.median(paired)
        if metric["direction"] != direction or metric["passed"] is not True:
            raise IntegrationEvidenceError(f"performance metric policy mismatch: {name}")
        _close(metric["maximumRegressionRatio"], limit, f"{name} threshold")
        _close(metric["baseMedian"], statistics.median(base_values), f"{name} base median")
        _close(metric["headMedian"], statistics.median(head_values), f"{name} head median")
        _close(metric["effectiveRegressionRatio"], effective, f"{name} regression")
        if effective > limit:
            raise IntegrationEvidenceError(f"performance metric exceeds threshold: {name}")
        raw_paired = metric["pairedRegressionRatios"]
        if not isinstance(raw_paired, list) or len(raw_paired) != PAIR_COUNT:
            raise IntegrationEvidenceError(f"performance paired ratios mismatch: {name}")
        for index, expected in enumerate(paired):
            value = raw_paired[index]
            if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isclose(
                float(value), expected, rel_tol=1e-12, abs_tol=1e-9
            ):
                raise IntegrationEvidenceError(f"performance paired ratio mismatch: {name}")
        normalized_metrics[name] = {
            "direction": direction,
            "maximum_regression_ratio": limit,
            "effective_regression_ratio": effective,
            "passed": True,
        }
    return {
        "base": {
            "yangame_sha": base_yangame,
            "luax_sha": base_luax,
            "game_net_core_sha": base_game_net_core,
        },
        "head": {
            "yangame_sha": head_yangame,
            "luax_sha": head_luax,
            "game_net_core_sha": head_game_net_core,
        },
        "machine": {"compiler": machine[0], "os": machine[1]},
        "metrics": normalized_metrics,
        "raw_report_count": len(expected_raw_files),
    }


def verify_performance_evidence(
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
        raise IntegrationEvidenceError("performance run ID must be positive")
    observed_at = (now or dt.datetime.now(dt.timezone.utc)).astimezone(dt.timezone.utc)
    governance = _validated_integration_governance(
        integration_governance, repository, yangame_sha
    )
    encoded_repository = "/".join(urllib.parse.quote(part, safe="") for part in repository.split("/"))
    run = api.get_json(f"/repos/{encoded_repository}/actions/runs/{run_id}")
    if (
        _integer(run.get("id"), "performance workflow run id") != run_id
        or _sha(run.get("head_sha"), "performance workflow head SHA") != yangame_sha
        or run.get("name") != WORKFLOW_NAME
        or run.get("path") != WORKFLOW_PATH
        or run.get("head_branch") != "main"
        or run.get("event") != "workflow_dispatch"
        or run.get("status") != "completed"
        or run.get("conclusion") != "success"
        or not isinstance(run.get("repository"), dict)
        or run["repository"].get("full_name", "").lower() != repository.lower()
    ):
        raise IntegrationEvidenceError("performance workflow is not a successful main dispatch")
    page = api.get_json(f"/repos/{encoded_repository}/actions/runs/{run_id}/artifacts?per_page=100")
    artifacts = page.get("artifacts")
    expected_name = (
        f"{ARTIFACT_PREFIX}-{yangame_sha}-{luax_sha}-"
        f"{EXPECTED_HEAD_GAME_NET_CORE_SHA}"
    )
    if not isinstance(artifacts, list) or any(not isinstance(item, dict) for item in artifacts):
        raise IntegrationEvidenceError("performance artifact response is malformed")
    matches = [item for item in artifacts if item.get("name") == expected_name]
    if len(matches) != 1 or matches[0].get("expired") is not False:
        raise IntegrationEvidenceError("exact performance artifact is missing, ambiguous, or expired")
    artifact = matches[0]
    archive = api.get_bytes(_string(artifact.get("archive_download_url"), "performance artifact URL"))
    archive_digest = _digest(artifact.get("digest"), "performance artifact digest")
    if _integer(artifact.get("size_in_bytes"), "performance artifact size") != len(archive):
        raise IntegrationEvidenceError("performance artifact API size mismatch")
    if hashlib.sha256(archive).hexdigest() != archive_digest:
        raise IntegrationEvidenceError("performance artifact API digest mismatch")
    files = _zip_payloads(archive)
    metadata = _parse_json(files["evidence-metadata.json"], "performance metadata")
    if set(metadata) != {
        "schema",
        "repository",
        "runId",
        "runAttempt",
        "event",
        "workflowRef",
        "refProtected",
    }:
        raise IntegrationEvidenceError("performance metadata field set mismatch")
    workflow_ref = _string(metadata.get("workflowRef"), "performance workflow ref")
    if (
        metadata.get("schema") != "yangame.integration-rc-performance-metadata/v1"
        or _string(metadata.get("repository"), "performance repository").lower() != repository.lower()
        or _integer(metadata.get("runId"), "performance metadata run id") != run_id
        or _integer(metadata.get("runAttempt"), "performance run attempt") <= 0
        or metadata.get("event") != "workflow_dispatch"
        or not workflow_ref.endswith(f"{WORKFLOW_PATH}@refs/heads/main")
        or not isinstance(metadata.get("refProtected"), bool)
    ):
        raise IntegrationEvidenceError("performance workflow metadata is not exact-main eligible")
    if metadata["refProtected"] is not governance["controls"]["branch_protection_observed"]:
        raise IntegrationEvidenceError("performance protection state contradicts integration governance")
    recomputed = _recompute(files, yangame_sha, luax_sha)
    return {
        "schema_version": 1,
        "evidence_class": NORMALIZED_CLASS,
        "verified_at_utc": observed_at.isoformat(),
        "workflow": {
            "name": WORKFLOW_NAME,
            "run_id": run_id,
            "run_attempt": metadata["runAttempt"],
            "workflow_ref": workflow_ref,
        },
        "governance": governance,
        "github_artifact": {
            "id": _integer(artifact.get("id"), "performance artifact id"),
            "name": expected_name,
            "size": len(archive),
            "sha256": archive_digest,
            "archive_download_url": artifact["archive_download_url"],
        },
        **recomputed,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--yangame-sha", required=True)
    parser.add_argument("--luax-sha", required=True)
    parser.add_argument("--run-id", type=int, required=True)
    parser.add_argument("--github-token", required=True)
    parser.add_argument("--integration-evidence", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(sys.argv[1:] if argv is None else argv)
    try:
        integration = _parse_json(
            args.integration_evidence.read_bytes(), "normalized integration evidence"
        )
        evidence = verify_performance_evidence(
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
        print(f"YanGameServer performance evidence rejected: {error}", file=sys.stderr)
        return 1
    print(f"YanGameServer performance evidence verified for {args.yangame_sha}/{args.luax_sha}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
