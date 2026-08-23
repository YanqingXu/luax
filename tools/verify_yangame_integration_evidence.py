#!/usr/bin/env python3
"""Verify immutable YanGameServer/Luax exact-SHA integration evidence."""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import re
import sys
import tarfile
from typing import Any, Mapping
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
import zipfile

EVIDENCE_CLASS = "luax-exact-sha-integration"
NORMALIZED_CLASS = "luax-yangame-integration-evidence"
WORKFLOW_NAME = "Luax exact-SHA integration"
WORKFLOW_PATH = ".github/workflows/luax-exact-sha.yml"
ARTIFACT_PREFIX = "luax-rc-exact-sha-evidence"
PRODUCTION_AUTHORIZATION_JOB = "Production signing authorization"
SIGNING_EVIDENCE_CLASS = "luax-production-signing-assets"
RELEASE_VERSION = "0.1.0-rc.1"
REQUIRED_YANGAME_CHECKS = {
    "Contract fallback / Linux",
    "ASan + UBSan / Linux Clang",
    "TSan / Linux Clang",
    "Warnings and contracts / Windows MSVC x64",
    "Bounded native codec fuzz / Linux Clang",
    "Protobuf candidate / Linux",
    "OpenSSL TLS candidate / Linux",
    "MySQL DBProxy candidate / Linux",
    "Real adapters / Linux GCC",
    "Real adapters / Windows MinGW",
    "M0 aggregate",
    "Luax exact-SHA / clean remote checkout",
}
REQUIRED_EQUIVALENT_CLASS = "required-equivalent-ci"
EXPECTED_OPENSSL = {
    "version": "3.5.7",
    "commit": "8cf17aaeb4599f8af87fefd810b5b5fee90fe69e",
    "source_sha256": "a8c0d28a529ca480f9f36cf5792e2cd21984552a3c8e4aa11a24aa31aeac98e8",
}
EXPECTED_MYSQL = {
    "client_version": "8.4.11",
    "client_commit": "99960bf74fa919347e4f4e3ca47672f333d6e91f",
    "client_linux_package_sha256": "383f54e124d5f325d67f0c6912a8f96814eedc761a17ea30112e52fa4cc6b143",
    "client_windows_package_sha256": "a492371d687d2bab088b0062581144a0044b8964baefdf4faa579292b423d25c",
    "client_license_file_sha256": "cb104b45f22bdecc7517916f792726056912586ffa5f4b1b0322d687bc3f3f1e",
    "client_bundled_openssl_version": "3.5.7",
    "server_version": "8.4.12",
    "server_image": "container-registry.oracle.com/mysql/community-server",
    "server_image_digest": "sha256:7dcc4add9183664de3a214daf85a50c3ba6cccfd7534f700b6561bf5b41885be",
    "server_image_platform": "linux/amd64",
}
MAX_ARCHIVE_BYTES = 64 * 1024 * 1024
SHA_RE = re.compile(r"^[0-9a-f]{40}$")
DIGEST_RE = re.compile(r"^[0-9a-f]{64}$")
REPOSITORY_RE = re.compile(r"^[^/\s]+/[^/\s]+$")
REQUIRED_TESTS = tuple(
    sorted(
        {
            "yangame-luax-runtime",
            "yangame-luax-module-bundle",
            "yangame-luax-effect-replay",
            "yangame-luax-tcp-e2e",
            "yangame-multiprocess-profile",
            "yangame-luax-binding-registry",
            "yangame-luax-policy-mapping",
            "yangame-luax-owner-queue",
            "yangame-luax-vertical-script-slices",
            "yangame-luax-integration-governance",
            "yangame-luax-exact-sha-workflow",
            "yangame-luax-adapter-interface-contract",
            "yangame-luax-private-adapter-target",
            "yangame-luax-binding-registry-contract",
            "yangame-luax-policy-mapping-contract",
            "yangame-luax-vertical-script-slices-contract",
            "yangame-luax-owner-queue-contract",
        }
    )
)
BASE_PACKAGE_FILES = {
    "luax-ctest.log",
    "luax-ctest.xml",
    "luax-exact-sha-evidence.json",
    "luax-exact-sha-sbom.cdx.json",
    "m9-scenario-evidence.json",
    "m8-generation-evidence.json",
    "m8-effect-replay-evidence.json",
    "production-service-scan.json",
    "production-build-graph.json",
    "production-dynamic-dependencies.txt",
    "production-symbols.txt",
    "yangame-game.map",
    "release-manifest.toml",
    "third_party_manifest.json",
    "yangame-game-service.tar.gz",
}
PACKAGE_ROLES = {
    "luax-ctest.log": "test-log",
    "luax-ctest.xml": "junit",
    "luax-exact-sha-sbom.cdx.json": "sbom-draft",
    "m8-effect-replay-evidence.json": "m8-effect-replay",
    "m8-generation-evidence.json": "m8-generation",
    "m9-scenario-evidence.json": "m9-scenario",
    "production-build-graph.json": "production-inspection-input",
    "production-dynamic-dependencies.txt": "production-inspection-input",
    "production-service-scan.json": "production-service-scan",
    "production-symbols.txt": "production-inspection-input",
    "release-manifest.toml": "release-manifest",
    "third_party_manifest.json": "dependency-manifest",
    "yangame-game-service.tar.gz": "production-service-archive",
    "yangame-game.map": "production-inspection-input",
}
ZIP_FILES = BASE_PACKAGE_FILES | {
    "SHA256SUMS",
    "required-equivalent-ci.json",
    "signing-asset-evidence.json",
}
PRODUCTION_INSPECTION_FILES = {
    "link_map": "yangame-game.map",
    "build_graph": "production-build-graph.json",
    "symbols": "production-symbols.txt",
    "dynamic_dependencies": "production-dynamic-dependencies.txt",
}
FORBIDDEN_PRODUCTION_MARKERS = (
    b"luax::compiler",
    b"luax::ast",
    b"lua::compiler",
    b"lua::parser",
    b"lua::lexer",
    b"lua::ast",
    b"lua::codegen",
    b"developmentruntime",
    b"lua_state",
    b"lual_",
    b"lua_pcall",
    b"lua_call",
    b"luaopen_",
    b"luau_",
    b"luaxc",
    b"luax-bundle",
)
LUA_C_ABI_SYMBOL_RE = re.compile(
    rb"(?m)(?:^|\s)(?:lua_[A-Za-z0-9_]*|luaL_[A-Za-z0-9_]*|luau_[A-Za-z0-9_]*)(?=[^A-Za-z0-9_]|$)"
)
FORBIDDEN_PRODUCTION_PATHS = (
    "/include/luax/compiler/",
    "/include/luax/ast/",
    "/src/compiler/",
    "/src/luax/cli_main.cpp",
    "/src/ast/",
    "/developmentruntime",
    "/tools/luaxc",
    "/tools/luax-bundle",
)
M8_GENERATION_SCENARIOS = [
    "signed-generation-outer-verification",
    "prepare-shadow-activate-commit-collect",
    "prepare-shadow-activate-rollback-collect",
    "old-continuation-stays-on-old-generation",
    "foreign-host-api-fail-closed-before-residency",
    "legal-effect-shadow-divergence-no-state-change",
    "activation-state-commit-failure-transactional",
    "candidate-heap-oom-retry-zero-live-bytes",
    "resident-byte-budget-fail-closed",
    "foreign-prepare-collect-race-owner-rejected",
]
M8_EFFECT_REPLAY_SCENARIOS = [
    "typed-effect-batch-authoritative-commit-once",
    "replay-compares-effect-with-mock-only",
    "cross-epoch-replay-fail-closed-no-side-effect",
    "effect-replay-shutdown-zero-live-resources",
]
M9_CHAIN = [
    "tcp",
    "framing/session",
    "gateway",
    "actor/execution-cell",
    "luax-dispatch",
    "await-request",
    "owner-queue",
    "luax-resume",
    "effect/state-commit",
    "response",
]
M9_SCENARIOS = [
    "signed-bundle-normal-completion",
    "await-owner-queue-resume-effect-state-commit-response",
    "disconnect-cancellation-single-release",
    "duplicate-session-command-rejected",
    "stale-module-epoch-fail-closed",
    "old-generation-continuation-after-activation",
    "candidate-generation-new-request",
    "rollback-to-active-generation",
    "luax-heap-oom-fail-closed-no-continuation",
    "post-oom-recovery",
    "profile-queue-count-backpressure",
    "profile-queue-byte-backpressure",
    "authentication-deadline",
    "detached-session-expiry",
    "profile-await-deadline-cancellation",
    "pending-isolate-close-zero-resources",
    "shutdown-zero-live-resources",
]
SIGNING_ASSET_PATHS = (
    "bin/luax/gameplay/player/login.capabilities",
    "bin/luax/gameplay/player/login.luxb.hex",
    "bin/luax/trusted_public_key.hex",
)
FORBIDDEN_SIGNING_FIXTURE_DIGESTS = {
    "bin/luax/gameplay/player/login.luxb.hex":
        "3d16479b574fec6ef55aa1933690973649b25c979778cc5a8d9f4e9265fbcdb1",
    "bin/luax/trusted_public_key.hex":
        "40d359139cfd8af4ff3ebfbf9c8845468ca7876582189c11d3293b832f660632",
}


class IntegrationEvidenceError(ValueError):
    """Raised when cross-repository evidence is incomplete or inconsistent."""


def _strict_object(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise IntegrationEvidenceError(f"duplicate JSON field: {key}")
        result[key] = value
    return result


def _parse_json(payload: bytes, context: str) -> dict[str, Any]:
    try:
        value = json.loads(
            payload.decode("utf-8-sig"), object_pairs_hook=_strict_object
        )
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise IntegrationEvidenceError(f"{context} is not strict JSON: {error}") from error
    if not isinstance(value, dict):
        raise IntegrationEvidenceError(f"{context} root must be an object")
    return value


def _expect_fields(value: Mapping[str, Any], expected: set[str], context: str) -> None:
    actual = set(value)
    if actual != expected:
        raise IntegrationEvidenceError(
            f"{context} field set mismatch; "
            f"missing={sorted(expected - actual)}, extra={sorted(actual - expected)}"
        )


def _integer(value: Any, context: str) -> int:
    if not isinstance(value, int) or isinstance(value, bool) or value < 0:
        raise IntegrationEvidenceError(f"{context} must be a non-negative integer")
    return value


def _string(value: Any, context: str) -> str:
    if not isinstance(value, str) or not value or value.strip() != value:
        raise IntegrationEvidenceError(f"{context} must be a non-empty trimmed string")
    return value


def _timestamp(value: Any, context: str) -> dt.datetime:
    text = _string(value, context)
    try:
        parsed = dt.datetime.fromisoformat(text.replace("Z", "+00:00"))
    except ValueError as error:
        raise IntegrationEvidenceError(f"{context} is not ISO-8601") from error
    if parsed.tzinfo is None:
        raise IntegrationEvidenceError(f"{context} must include a timezone")
    return parsed.astimezone(dt.timezone.utc)


def _sha(value: Any, context: str) -> str:
    text = _string(value, context).lower()
    if not SHA_RE.fullmatch(text):
        raise IntegrationEvidenceError(f"{context} must be a lowercase 40-hex SHA")
    return text


def _digest(value: Any, context: str) -> str:
    text = _string(value, context).lower()
    if text.startswith("sha256:"):
        text = text.removeprefix("sha256:")
    if not DIGEST_RE.fullmatch(text):
        raise IntegrationEvidenceError(f"{context} must be a SHA-256 digest")
    return text


def _sha256(payload: bytes) -> str:
    return hashlib.sha256(payload).hexdigest()


class GitHubApi:
    def __init__(self, token: str) -> None:
        if not token.strip():
            raise IntegrationEvidenceError("GitHub token is required")
        self._token = token

    def _request(self, url: str) -> bytes:
        request = urllib.request.Request(
            url,
            headers={
                "Accept": "application/vnd.github+json",
                "Authorization": f"Bearer {self._token}",
                "X-GitHub-Api-Version": "2022-11-28",
                "User-Agent": "luax-yangame-integration-verifier",
            },
        )
        try:
            with urllib.request.urlopen(request, timeout=30) as response:
                declared = response.headers.get("Content-Length")
                if declared is not None:
                    try:
                        declared_bytes = int(declared)
                    except ValueError as error:
                        raise IntegrationEvidenceError(
                            "GitHub response Content-Length is invalid"
                        ) from error
                    if declared_bytes < 0 or declared_bytes > MAX_ARCHIVE_BYTES:
                        raise IntegrationEvidenceError("GitHub response exceeds byte limit")
                payload = response.read(MAX_ARCHIVE_BYTES + 1)
        except (urllib.error.URLError, TimeoutError, OSError) as error:
            raise IntegrationEvidenceError(f"GitHub API request failed: {url}: {error}") from error
        if len(payload) > MAX_ARCHIVE_BYTES:
            raise IntegrationEvidenceError("GitHub response exceeds byte limit")
        return payload

    def get_json(self, path: str) -> dict[str, Any]:
        return _parse_json(self._request(f"https://api.github.com{path}"), path)

    def get_bytes(self, url: str) -> bytes:
        parsed = urllib.parse.urlsplit(url)
        if parsed.scheme != "https" or parsed.hostname != "api.github.com":
            raise IntegrationEvidenceError("artifact download URL is not api.github.com HTTPS")
        return self._request(url)


def _zip_payloads(archive: bytes) -> dict[str, bytes]:
    try:
        with zipfile.ZipFile(io.BytesIO(archive)) as zipped:
            entries = zipped.infolist()
            if {entry.filename for entry in entries} != ZIP_FILES:
                raise IntegrationEvidenceError("integration artifact ZIP file set mismatch")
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
                    raise IntegrationEvidenceError("integration artifact ZIP entry is unsafe")
                payload = zipped.read(entry)
                total += len(payload)
                if total > MAX_ARCHIVE_BYTES:
                    raise IntegrationEvidenceError("integration artifact ZIP expands beyond limit")
                result[entry.filename] = payload
            return result
    except zipfile.BadZipFile as error:
        raise IntegrationEvidenceError("integration artifact is not a readable ZIP") from error


def _validated_tests(junit: bytes) -> list[dict[str, str]]:
    try:
        root = ET.fromstring(junit)
    except ET.ParseError as error:
        raise IntegrationEvidenceError(f"integration JUnit is malformed: {error}") from error
    cases = root.findall(".//testcase")
    if root.tag == "testcase":
        cases = [root]
    observed: list[str] = []
    for case in cases:
        name = (case.get("name") or "").strip()
        if not name or name in observed:
            raise IntegrationEvidenceError("integration JUnit test names are missing or duplicated")
        if any(case.find(marker) is not None for marker in ("failure", "error", "skipped")):
            raise IntegrationEvidenceError(f"integration JUnit test did not pass: {name}")
        observed.append(name)
    if tuple(sorted(observed)) != REQUIRED_TESTS:
        raise IntegrationEvidenceError("integration JUnit test matrix mismatch")
    return [{"name": name, "status": "passed"} for name in REQUIRED_TESTS]


def _validated_scan(
    payload: bytes,
    yangame_sha: str,
    luax_sha: str,
    game_net_sha: str,
    artifact_files: Mapping[str, bytes],
) -> tuple[dict[str, Any], dict[str, tuple[int, str]]]:
    scan = _parse_json(payload, "production service scan")
    _expect_fields(
        scan,
        {
            "schema_version",
            "artifact",
            "sources",
            "compiler_free",
            "lua_c_abi_free",
            "source_free",
            "archive_members_scanned",
            "link_map_scanned",
            "include_graph_scanned",
            "dynamic_dependencies_scanned",
            "symbols_scanned",
            "build_graph",
            "inspection_inputs",
            "files",
        },
        "production service scan",
    )
    if (
        scan["schema_version"] != 2
        or scan["artifact"] != "yangame-game-service"
        or scan["sources"] != {
            "yangame_server": yangame_sha,
            "luax": luax_sha,
            "game_net_core": game_net_sha,
        }
        or scan["compiler_free"] is not True
        or scan["lua_c_abi_free"] is not True
        or scan["source_free"] is not True
        or scan["archive_members_scanned"] is not True
        or scan["link_map_scanned"] is not True
        or scan["include_graph_scanned"] is not True
        or scan["dynamic_dependencies_scanned"] is not True
        or scan["symbols_scanned"] is not True
    ):
        raise IntegrationEvidenceError("production service scan identity or result mismatch")
    build_graph = scan["build_graph"]
    if not isinstance(build_graph, dict):
        raise IntegrationEvidenceError("production service build graph is not an object")
    _expect_fields(
        build_graph,
        {"input_count", "object_count", "include_count"},
        "production service build graph",
    )
    if any(
        _integer(build_graph[field], f"production build graph {field}") <= 0
        for field in ("input_count", "object_count", "include_count")
    ):
        raise IntegrationEvidenceError("production service build graph is empty")
    inspection_inputs = scan["inspection_inputs"]
    if not isinstance(inspection_inputs, dict):
        raise IntegrationEvidenceError("production inspection inputs are not an object")
    _expect_fields(
        inspection_inputs,
        set(PRODUCTION_INSPECTION_FILES),
        "production inspection inputs",
    )
    for key, filename in PRODUCTION_INSPECTION_FILES.items():
        raw = artifact_files[filename]
        _validate_descriptor(
            inspection_inputs[key],
            raw,
            filename,
            {"name", "size", "sha256"},
            f"production inspection {key}",
        )
        if not raw:
            raise IntegrationEvidenceError(f"production inspection {key} is empty")
        lowered = raw.lower()
        if any(marker in lowered for marker in FORBIDDEN_PRODUCTION_MARKERS):
            raise IntegrationEvidenceError(
                f"production inspection {key} contains a forbidden marker"
            )
        if key in {"link_map", "symbols"} and LUA_C_ABI_SYMBOL_RE.search(raw):
            raise IntegrationEvidenceError(
                f"production inspection {key} contains a Lua C ABI symbol"
            )
    dynamic_payload = artifact_files[
        PRODUCTION_INSPECTION_FILES["dynamic_dependencies"]
    ]
    if b"NEEDED" not in dynamic_payload:
        raise IntegrationEvidenceError(
            "production dynamic dependency report has no NEEDED entries"
        )
    raw_graph = _parse_json(
        artifact_files[PRODUCTION_INSPECTION_FILES["build_graph"]],
        "production build graph",
    )
    _expect_fields(
        raw_graph,
        {
            "schema_version",
            "producer",
            "target",
            "input_count",
            "object_count",
            "include_count",
            "inputs",
            "includes",
        },
        "production build graph",
    )
    inputs = raw_graph["inputs"]
    includes = raw_graph["includes"]
    if (
        raw_graph["schema_version"] != 1
        or raw_graph["producer"] != "ninja-dependency-database"
        or raw_graph["target"] != "apps/game/yangame-game"
        or not isinstance(inputs, list)
        or not inputs
        or not all(isinstance(value, str) and value for value in inputs)
        or not isinstance(includes, list)
        or not includes
        or not all(isinstance(value, str) and value for value in includes)
        or raw_graph["input_count"] != len(inputs)
        or raw_graph["include_count"] != len(includes)
        or _integer(raw_graph["object_count"], "production object count") <= 0
        or build_graph
        != {
            "input_count": len(inputs),
            "object_count": raw_graph["object_count"],
            "include_count": len(includes),
        }
    ):
        raise IntegrationEvidenceError("production build graph content mismatch")
    for value in [*inputs, *includes]:
        normalized = "/" + value.replace("\\", "/").lower().lstrip("/")
        if any(marker in normalized for marker in FORBIDDEN_PRODUCTION_PATHS):
            raise IntegrationEvidenceError(
                "production build graph contains a forbidden path"
            )
    raw_files = scan["files"]
    if not isinstance(raw_files, list) or not raw_files:
        raise IntegrationEvidenceError("production service scan has no files")
    files: dict[str, tuple[int, str]] = {}
    ordered: list[str] = []
    for index, raw in enumerate(raw_files):
        if not isinstance(raw, dict):
            raise IntegrationEvidenceError("production service scan file entry is not an object")
        _expect_fields(raw, {"path", "size", "sha256"}, f"scan file {index}")
        path = _string(raw["path"], f"scan file {index} path")
        pure = PurePosixPath(path)
        if pure.is_absolute() or ".." in pure.parts or path in files:
            raise IntegrationEvidenceError("production service scan path is unsafe or duplicated")
        files[path] = (
            _integer(raw["size"], f"scan file {path} size"),
            _digest(raw["sha256"], f"scan file {path} digest"),
        )
        ordered.append(path)
    if ordered != sorted(ordered):
        raise IntegrationEvidenceError("production service scan files are not sorted")
    return scan, files


def _validated_m9_scenario(
    payload: bytes,
    yangame_sha: str,
    luax_sha: str,
    game_net_sha: str,
) -> dict[str, Any]:
    report = _parse_json(payload, "M9 scenario evidence")
    _expect_fields(
        report,
        {
            "schemaVersion",
            "success",
            "evidenceClass",
            "yangameRevision",
            "luaxRevision",
            "gameNetCoreRevision",
            "chain",
            "scenarios",
            "generation",
            "shutdown",
            "effect",
        },
        "M9 scenario evidence",
    )
    generation = report["generation"]
    shutdown = report["shutdown"]
    effect = report["effect"]
    if not isinstance(generation, dict):
        raise IntegrationEvidenceError("M9 generation evidence must be an object")
    if not isinstance(shutdown, dict):
        raise IntegrationEvidenceError("M9 shutdown evidence must be an object")
    if not isinstance(effect, dict):
        raise IntegrationEvidenceError("M9 Effect evidence must be an object")
    _expect_fields(
        generation,
        {"activationCount", "rollbackCount", "oldGenerationResumeCount"},
        "M9 generation evidence",
    )
    _expect_fields(
        shutdown,
        {
            "heapLiveBytes",
            "activeContinuationCount",
            "continuationRetainedBytes",
            "suspendedCoroutineCount",
            "suspendedCoroutineBytes",
            "liveStateCount",
            "reloadCandidateStateCount",
        },
        "M9 shutdown evidence",
    )
    _expect_fields(
        effect,
        {"appliedBatchCount", "activeBatchCount", "activeLogicalBytes"},
        "M9 Effect evidence",
    )
    if (
        report["schemaVersion"] != 1
        or report["success"] is not True
        or report["evidenceClass"] != "yangame-luax-m9-scenario"
        or _sha(report["yangameRevision"], "M9 YanGameServer SHA") != yangame_sha
        or _sha(report["luaxRevision"], "M9 Luax SHA") != luax_sha
        or _sha(report["gameNetCoreRevision"], "M9 game-net-core SHA")
        != game_net_sha
        or report["chain"] != M9_CHAIN
        or report["scenarios"] != M9_SCENARIOS
        or generation
        != {
            "activationCount": 1,
            "rollbackCount": 1,
            "oldGenerationResumeCount": 1,
        }
        or any(_integer(value, f"M9 shutdown {name}") != 0
               for name, value in shutdown.items())
        or effect
        != {
            "appliedBatchCount": 1,
            "activeBatchCount": 0,
            "activeLogicalBytes": 0,
        }
    ):
        raise IntegrationEvidenceError("M9 scenario identity or result mismatch")
    return {
        "evidence_class": "yangame-luax-m9-scenario",
        "chain": list(M9_CHAIN),
        "scenarios": list(M9_SCENARIOS),
        "generation": dict(generation),
        "shutdown": dict(shutdown),
        "effect": dict(effect),
    }


def _validated_m8_generation(
    payload: bytes,
    yangame_sha: str,
    luax_sha: str,
    game_net_sha: str,
) -> dict[str, Any]:
    report = _parse_json(payload, "M8 generation evidence")
    _expect_fields(
        report,
        {
            "schemaVersion",
            "success",
            "evidenceClass",
            "yangameRevision",
            "luaxRevision",
            "gameNetCoreRevision",
            "scenarios",
            "commitLifecycle",
            "rollbackLifecycle",
            "shutdown",
        },
        "M8 generation evidence",
    )
    commit = report["commitLifecycle"]
    rollback = report["rollbackLifecycle"]
    shutdown = report["shutdown"]
    lifecycle_fields = {
        "activeEpoch",
        "residentGenerationCount",
        "referenceCount",
        "activationCount",
        "commitCount",
        "rollbackCount",
        "releasedGenerationCount",
    }
    if not isinstance(commit, dict) or not isinstance(rollback, dict):
        raise IntegrationEvidenceError("M8 generation lifecycle must be an object")
    if not isinstance(shutdown, dict):
        raise IntegrationEvidenceError("M8 generation shutdown must be an object")
    _expect_fields(commit, lifecycle_fields, "M8 commit lifecycle")
    _expect_fields(rollback, lifecycle_fields, "M8 rollback lifecycle")
    _expect_fields(
        shutdown,
        {
            "commitResidentGenerationCount",
            "commitReferenceCount",
            "rollbackResidentGenerationCount",
            "rollbackReferenceCount",
        },
        "M8 generation shutdown",
    )
    if (
        report["schemaVersion"] != 1
        or report["success"] is not True
        or report["evidenceClass"] != "yangame-luax-m8-generation"
        or _sha(report["yangameRevision"], "M8 generation YanGameServer SHA")
        != yangame_sha
        or _sha(report["luaxRevision"], "M8 generation Luax SHA") != luax_sha
        or _sha(
            report["gameNetCoreRevision"], "M8 generation game-net-core SHA"
        )
        != game_net_sha
        or report["scenarios"] != M8_GENERATION_SCENARIOS
        or commit
        != {
            "activeEpoch": 2,
            "residentGenerationCount": 1,
            "referenceCount": 0,
            "activationCount": 1,
            "commitCount": 1,
            "rollbackCount": 0,
            "releasedGenerationCount": 1,
        }
        or rollback
        != {
            "activeEpoch": 1,
            "residentGenerationCount": 1,
            "referenceCount": 0,
            "activationCount": 1,
            "commitCount": 0,
            "rollbackCount": 1,
            "releasedGenerationCount": 1,
        }
        or any(
            _integer(value, f"M8 generation shutdown {name}") != 0
            for name, value in shutdown.items()
        )
    ):
        raise IntegrationEvidenceError("M8 generation identity or result mismatch")
    return {
        "evidence_class": "yangame-luax-m8-generation",
        "scenarios": list(M8_GENERATION_SCENARIOS),
        "commit_lifecycle": dict(commit),
        "rollback_lifecycle": dict(rollback),
        "shutdown": dict(shutdown),
    }


def _validated_m8_effect_replay(
    payload: bytes,
    yangame_sha: str,
    luax_sha: str,
    game_net_sha: str,
) -> dict[str, Any]:
    report = _parse_json(payload, "M8 Effect/Replay evidence")
    _expect_fields(
        report,
        {
            "schemaVersion",
            "success",
            "evidenceClass",
            "yangameRevision",
            "luaxRevision",
            "gameNetCoreRevision",
            "scenarios",
            "metrics",
            "shutdown",
        },
        "M8 Effect/Replay evidence",
    )
    metrics = report["metrics"]
    shutdown = report["shutdown"]
    if not isinstance(metrics, dict) or not isinstance(shutdown, dict):
        raise IntegrationEvidenceError("M8 Effect/Replay metrics must be objects")
    _expect_fields(
        metrics,
        {"authoritativeCalls", "appliedBatchCount", "replayMockCalls", "staleMockCalls"},
        "M8 Effect/Replay metrics",
    )
    _expect_fields(
        shutdown,
        {"heapLiveBytes", "activeBatchCount", "activeLogicalBytes"},
        "M8 Effect/Replay shutdown",
    )
    if (
        report["schemaVersion"] != 1
        or report["success"] is not True
        or report["evidenceClass"] != "yangame-luax-m8-effect-replay"
        or _sha(report["yangameRevision"], "M8 Effect/Replay YanGameServer SHA")
        != yangame_sha
        or _sha(report["luaxRevision"], "M8 Effect/Replay Luax SHA") != luax_sha
        or _sha(
            report["gameNetCoreRevision"], "M8 Effect/Replay game-net-core SHA"
        )
        != game_net_sha
        or report["scenarios"] != M8_EFFECT_REPLAY_SCENARIOS
        or metrics
        != {
            "authoritativeCalls": 1,
            "appliedBatchCount": 1,
            "replayMockCalls": 1,
            "staleMockCalls": 0,
        }
        or any(
            _integer(value, f"M8 Effect/Replay shutdown {name}") != 0
            for name, value in shutdown.items()
        )
    ):
        raise IntegrationEvidenceError("M8 Effect/Replay identity or result mismatch")
    return {
        "evidence_class": "yangame-luax-m8-effect-replay",
        "scenarios": list(M8_EFFECT_REPLAY_SCENARIOS),
        "metrics": dict(metrics),
        "shutdown": dict(shutdown),
    }


def _validate_service_tar(payload: bytes, expected: Mapping[str, tuple[int, str]]) -> None:
    observed: dict[str, tuple[int, str]] = {}
    try:
        with tarfile.open(fileobj=io.BytesIO(payload), mode="r:gz") as archive:
            for member in archive.getmembers():
                normalized = member.name.removeprefix("./")
                if normalized in {"", "."} or member.isdir():
                    continue
                path = PurePosixPath(normalized)
                if (
                    not member.isfile()
                    or path.is_absolute()
                    or ".." in path.parts
                    or normalized in observed
                    or member.size > MAX_ARCHIVE_BYTES
                ):
                    raise IntegrationEvidenceError("production service tar entry is unsafe")
                stream = archive.extractfile(member)
                if stream is None:
                    raise IntegrationEvidenceError("production service tar file is unreadable")
                data = stream.read(MAX_ARCHIVE_BYTES + 1)
                if len(data) > MAX_ARCHIVE_BYTES:
                    raise IntegrationEvidenceError("production service tar file exceeds byte limit")
                observed[normalized] = (len(data), _sha256(data))
    except (tarfile.TarError, OSError) as error:
        raise IntegrationEvidenceError("production service archive is not readable gzip tar") from error
    if observed != dict(expected):
        raise IntegrationEvidenceError("production service tar does not match its scan")


def _validate_source(
    raw: Any, repository: str, sha: str, context: str
) -> dict[str, Any]:
    if not isinstance(raw, dict):
        raise IntegrationEvidenceError(f"{context} source must be an object")
    _expect_fields(raw, {"repository", "sha", "clean", "remote_verified"}, context)
    if (
        _string(raw["repository"], f"{context} repository").lower()
        != repository.lower()
        or _sha(raw["sha"], f"{context} SHA") != sha
        or raw["clean"] is not True
        or raw["remote_verified"] is not True
    ):
        raise IntegrationEvidenceError(f"{context} source identity is invalid")
    return dict(raw)


def _validate_descriptor(
    raw: Any,
    payload: bytes,
    expected_name: str,
    expected_fields: set[str],
    context: str,
) -> dict[str, Any]:
    if not isinstance(raw, dict):
        raise IntegrationEvidenceError(f"{context} descriptor must be an object")
    _expect_fields(raw, expected_fields, context)
    if (
        raw["name"] != expected_name
        or _integer(raw["size"], f"{context} size") != len(payload)
        or _digest(raw["sha256"], f"{context} digest") != _sha256(payload)
    ):
        raise IntegrationEvidenceError(f"{context} descriptor does not match its bytes")
    return dict(raw)


def collect_remote_main_identity(
    api: Any,
    repository: str,
    candidate_sha: str,
    now: dt.datetime | None = None,
) -> dict[str, Any]:
    """Collect only the truthful remote-main identity required by ADR-0028."""

    encoded_repository = "/".join(
        urllib.parse.quote(part, safe="") for part in repository.split("/")
    )
    repo = api.get_json(f"/repos/{encoded_repository}")
    if repo.get("default_branch") != "main":
        raise IntegrationEvidenceError("YanGameServer default branch is not main")
    branch = api.get_json(f"/repos/{encoded_repository}/branches/main")
    commit = branch.get("commit")
    if not isinstance(commit, dict):
        raise IntegrationEvidenceError("YanGameServer main response has no commit")
    main_sha = _sha(commit.get("sha"), "YanGameServer current main SHA")
    comparison = api.get_json(
        f"/repos/{encoded_repository}/compare/{candidate_sha}...{main_sha}"
    )
    merge_base = comparison.get("merge_base_commit")
    if not isinstance(merge_base, dict):
        raise IntegrationEvidenceError("YanGameServer main comparison has no merge base")
    merge_base_sha = _sha(
        merge_base.get("sha"), "YanGameServer current main merge-base SHA"
    )
    if comparison.get("status") not in {"ahead", "identical"} or merge_base_sha != candidate_sha:
        raise IntegrationEvidenceError("YanGameServer candidate is not in current remote main history")
    observed_at = (now or dt.datetime.now(dt.timezone.utc)).astimezone(dt.timezone.utc)
    return {
        "schema": "luax.remote-main-identity/v1",
        "repository": repository,
        "candidate_sha": candidate_sha,
        "default_branch": "main",
        "default_branch_sha": main_sha,
        "candidate_in_default_branch": True,
        "observed_at": observed_at.isoformat(),
    }


def _validated_remote_main_identity(
    raw: Any,
    repository: str,
    yangame_sha: str,
    observed_at: dt.datetime,
) -> dict[str, Any]:
    if not isinstance(raw, dict):
        raise IntegrationEvidenceError("YanGameServer remote-main identity must be an object")
    _expect_fields(
        raw,
        {
            "schema",
            "repository",
            "candidate_sha",
            "default_branch",
            "default_branch_sha",
            "candidate_in_default_branch",
            "observed_at",
        },
        "YanGameServer remote-main identity",
    )
    if (
        raw.get("schema") != "luax.remote-main-identity/v1"
        or _string(raw.get("repository"), "remote-main repository").lower()
        != repository.lower()
        or _sha(raw.get("candidate_sha"), "remote-main candidate SHA") != yangame_sha
        or raw.get("default_branch") != "main"
        or raw.get("candidate_in_default_branch") is not True
        or _timestamp(raw.get("observed_at"), "remote-main observed_at")
        > observed_at + dt.timedelta(minutes=5)
    ):
        raise IntegrationEvidenceError("YanGameServer remote-main identity is invalid")
    _sha(raw.get("default_branch_sha"), "remote-main default branch SHA")
    return dict(raw)


def _validated_required_equivalent_governance(
    payload: bytes,
    repository: str,
    yangame_sha: str,
    remote_main: Mapping[str, Any],
) -> dict[str, Any]:
    evidence = _parse_json(payload, "required-equivalent CI evidence")
    _expect_fields(
        evidence,
        {
            "schema_version",
            "evidence_class",
            "candidate",
            "controls",
            "required_checks",
            "all_required_checks_passed",
        },
        "required-equivalent CI evidence",
    )
    candidate = evidence.get("candidate")
    controls = evidence.get("controls")
    checks = evidence.get("required_checks")
    if (
        evidence.get("schema_version") != 1
        or evidence.get("evidence_class") != REQUIRED_EQUIVALENT_CLASS
        or evidence.get("all_required_checks_passed") is not True
        or not isinstance(candidate, dict)
        or not isinstance(controls, dict)
        or not isinstance(checks, list)
    ):
        raise IntegrationEvidenceError("required-equivalent CI decision is invalid")
    _expect_fields(
        candidate,
        {"repository", "sha", "branch", "main_head_sha", "main_merge_base_sha"},
        "required-equivalent candidate",
    )
    aggregate_main_sha = _sha(candidate.get("main_head_sha"), "aggregate main SHA")
    if (
        _string(candidate.get("repository"), "aggregate repository").lower()
        != repository.lower()
        or _sha(candidate.get("sha"), "aggregate candidate SHA") != yangame_sha
        or candidate.get("branch") != "main"
        or _sha(candidate.get("main_merge_base_sha"), "aggregate merge-base SHA")
        != yangame_sha
    ):
        raise IntegrationEvidenceError("required-equivalent CI candidate identity is invalid")
    _expect_fields(
        controls,
        {"branch_protection_observed", "direct_push_prevention", "enforcement"},
        "required-equivalent controls",
    )
    observed = controls.get("branch_protection_observed")
    if observed is not False or controls.get("direct_push_prevention") is not False:
        raise IntegrationEvidenceError("required-equivalent CI control truth is invalid")
    if controls.get("enforcement") != "evidence-only-not-branch-protection":
        raise IntegrationEvidenceError("required-equivalent CI enforcement claim is invalid")
    normalized_checks: list[dict[str, Any]] = []
    names: set[str] = set()
    for index, check in enumerate(checks):
        if not isinstance(check, dict):
            raise IntegrationEvidenceError(f"required-equivalent check {index} is not an object")
        _expect_fields(check, {"id", "name", "conclusion", "url"}, f"required-equivalent check {index}")
        name = _string(check.get("name"), f"required-equivalent check {index} name")
        run_id = _integer(check.get("id"), f"required-equivalent check {name} ID")
        url = _string(check.get("url"), f"required-equivalent check {name} URL")
        if (
            name in names
            or check.get("conclusion") != "success"
            or run_id <= 0
            or not url.startswith(f"https://github.com/{repository}/")
        ):
            raise IntegrationEvidenceError("required-equivalent CI check is invalid")
        names.add(name)
        normalized_checks.append({"id": run_id, "name": name, "conclusion": "success", "url": url})
    if names != REQUIRED_YANGAME_CHECKS:
        raise IntegrationEvidenceError("required-equivalent CI check set mismatch")
    return {
        "schema_version": 1,
        "evidence_class": REQUIRED_EQUIVALENT_CLASS,
        "repository": repository,
        "candidate_sha": yangame_sha,
        "branch": "main",
        "aggregate_main_head_sha": aggregate_main_sha,
        "current_main_head_sha": remote_main["default_branch_sha"],
        "candidate_in_current_main": True,
        "required_checks": sorted(normalized_checks, key=lambda value: value["name"]),
        "controls": dict(controls),
        "aggregate": {"size": len(payload), "sha256": _sha256(payload)},
    }


def _validated_integration_governance(
    raw: Any,
    repository: str,
    yangame_sha: str,
) -> dict[str, Any]:
    if not isinstance(raw, dict):
        raise IntegrationEvidenceError("normalized integration governance must be an object")
    _expect_fields(
        raw,
        {
            "schema_version",
            "evidence_class",
            "repository",
            "candidate_sha",
            "branch",
            "aggregate_main_head_sha",
            "current_main_head_sha",
            "candidate_in_current_main",
            "required_checks",
            "controls",
            "aggregate",
        },
        "normalized integration governance",
    )
    if (
        raw.get("schema_version") != 1
        or raw.get("evidence_class") != REQUIRED_EQUIVALENT_CLASS
        or _string(raw.get("repository"), "integration governance repository").lower()
        != repository.lower()
        or _sha(raw.get("candidate_sha"), "integration governance candidate SHA")
        != yangame_sha
        or raw.get("branch") != "main"
        or raw.get("candidate_in_current_main") is not True
    ):
        raise IntegrationEvidenceError("normalized integration governance identity is invalid")
    _sha(raw.get("aggregate_main_head_sha"), "integration aggregate main SHA")
    _sha(raw.get("current_main_head_sha"), "integration current main SHA")
    controls = raw.get("controls")
    aggregate = raw.get("aggregate")
    checks = raw.get("required_checks")
    if not isinstance(controls, dict) or not isinstance(aggregate, dict) or not isinstance(checks, list):
        raise IntegrationEvidenceError("normalized integration governance is malformed")
    _expect_fields(controls, {"branch_protection_observed", "direct_push_prevention", "enforcement"}, "integration governance controls")
    observed = controls.get("branch_protection_observed")
    if (
        observed is not False
        or controls.get("direct_push_prevention") is not False
        or controls.get("enforcement") != "evidence-only-not-branch-protection"
    ):
        raise IntegrationEvidenceError("normalized integration governance controls are invalid")
    _expect_fields(aggregate, {"size", "sha256"}, "integration governance aggregate")
    if _integer(aggregate.get("size"), "integration governance aggregate size") <= 0:
        raise IntegrationEvidenceError("integration governance aggregate size is invalid")
    _digest(aggregate.get("sha256"), "integration governance aggregate digest")
    normalized_names: list[str] = []
    for index, check in enumerate(checks):
        if not isinstance(check, dict):
            raise IntegrationEvidenceError(
                f"integration governance check {index} is not an object"
            )
        _expect_fields(
            check,
            {"id", "name", "conclusion", "url"},
            f"integration governance check {index}",
        )
        name = _string(check.get("name"), "integration governance check name")
        if (
            _integer(check.get("id"), f"integration governance check {name} ID") <= 0
            or check.get("conclusion") != "success"
            or not _string(
                check.get("url"), f"integration governance check {name} URL"
            ).startswith(f"https://github.com/{repository}/")
        ):
            raise IntegrationEvidenceError("normalized integration governance check is invalid")
        normalized_names.append(name)
    if normalized_names != sorted(REQUIRED_YANGAME_CHECKS):
        raise IntegrationEvidenceError("normalized integration governance check set mismatch")
    return dict(raw)


def _validated_checksums(files: Mapping[str, bytes]) -> dict[str, Any]:
    try:
        text = files["SHA256SUMS"].decode("utf-8")
    except UnicodeDecodeError as error:
        raise IntegrationEvidenceError("SHA256SUMS is not UTF-8") from error
    expected_names = BASE_PACKAGE_FILES - {"luax-exact-sha-evidence.json"}
    # The exact evidence JSON is written before SHA256SUMS and is also covered.
    expected_names.add("luax-exact-sha-evidence.json")
    entries: dict[str, str] = {}
    for line in text.splitlines():
        match = re.fullmatch(r"([0-9a-f]{64})  ([A-Za-z0-9][A-Za-z0-9_.-]*)", line)
        if match is None or match.group(2) in entries:
            raise IntegrationEvidenceError("SHA256SUMS has an invalid or duplicate entry")
        entries[match.group(2)] = match.group(1)
    if set(entries) != expected_names or list(entries) != sorted(entries):
        raise IntegrationEvidenceError("SHA256SUMS file set is incomplete or non-canonical")
    for name, digest in entries.items():
        if _sha256(files[name]) != digest:
            raise IntegrationEvidenceError(f"SHA256SUMS digest mismatch: {name}")
    return {"algorithm": "SHA-256", "entry_count": len(entries), "verified": True}


def _validated_signing_assets(
    payload: bytes,
    aggregate_payload: bytes,
    scanned_files: Mapping[str, tuple[int, str]],
    yangame_sha: str,
    luax_sha: str,
    game_net_sha: str,
    run_id: int,
    observed_at: dt.datetime,
) -> dict[str, Any]:
    evidence = _parse_json(payload, "production signing asset evidence")
    _expect_fields(
        evidence,
        {
            "schema_version",
            "evidence_class",
            "generated_at_utc",
            "sources",
            "release_version",
            "authorization",
            "workflow",
            "governance",
            "assets",
            "fixture_fingerprints_rejected",
        },
        "production signing asset evidence",
    )
    generated_at = _timestamp(
        evidence["generated_at_utc"], "signing evidence generated_at"
    )
    if generated_at > observed_at + dt.timedelta(minutes=5):
        raise IntegrationEvidenceError("signing evidence was generated in the future")
    if (
        evidence["schema_version"] != 1
        or evidence["evidence_class"] != SIGNING_EVIDENCE_CLASS
        or evidence["sources"]
        != {
            "yangame_server": yangame_sha,
            "luax": luax_sha,
            "game_net_core": game_net_sha,
        }
        or evidence["release_version"] != RELEASE_VERSION
        or evidence["fixture_fingerprints_rejected"] is not True
    ):
        raise IntegrationEvidenceError("production signing asset identity is invalid")

    authorization = evidence["authorization"]
    if not isinstance(authorization, dict):
        raise IntegrationEvidenceError("signing authorization must be an object")
    _expect_fields(
        authorization,
        {
            "decision",
            "approved_by",
            "independent_reviewer",
            "approved_at_utc",
            "expires_at_utc",
            "record_url",
        },
        "signing authorization",
    )
    approver = _string(authorization["approved_by"], "signing approver")
    reviewer = _string(
        authorization["independent_reviewer"], "signing independent reviewer"
    )
    approved_at = _timestamp(
        authorization["approved_at_utc"], "signing authorization approved_at"
    )
    expires_at = _timestamp(
        authorization["expires_at_utc"], "signing authorization expires_at"
    )
    record_url = _string(authorization["record_url"], "signing record URL")
    parsed_record = urllib.parse.urlsplit(record_url)
    if (
        authorization["decision"] != "production-authorized"
        or approver.lower() == reviewer.lower()
        or approved_at > generated_at + dt.timedelta(minutes=5)
        or expires_at <= observed_at
        or expires_at > approved_at + dt.timedelta(days=30)
        or parsed_record.scheme != "https"
        or not parsed_record.hostname
        or parsed_record.hostname.lower()
        in {"example.com", "example.invalid", "localhost"}
    ):
        raise IntegrationEvidenceError("production signing authorization is invalid")

    workflow = evidence["workflow"]
    if not isinstance(workflow, dict):
        raise IntegrationEvidenceError("signing workflow evidence must be an object")
    _expect_fields(
        workflow,
        {"name", "job", "run_id", "run_attempt", "environment"},
        "signing workflow evidence",
    )
    if (
        workflow["name"] != WORKFLOW_NAME
        or workflow["job"] != PRODUCTION_AUTHORIZATION_JOB
        or workflow["run_id"] != str(run_id)
        or not str(workflow["run_attempt"]).isdigit()
        or int(workflow["run_attempt"]) <= 0
        or workflow["environment"] != "release"
    ):
        raise IntegrationEvidenceError("production signing workflow identity is invalid")

    governance = evidence["governance"]
    if not isinstance(governance, dict):
        raise IntegrationEvidenceError("signing governance evidence must be an object")
    _expect_fields(
        governance,
        {
            "evidence_class",
            "size",
            "sha256",
            "enforcement",
            "direct_push_prevention",
        },
        "signing governance evidence",
    )
    if (
        governance.get("evidence_class") != REQUIRED_EQUIVALENT_CLASS
        or _integer(governance.get("size"), "signing governance size")
        != len(aggregate_payload)
        or _digest(governance.get("sha256"), "signing governance digest")
        != _sha256(aggregate_payload)
        or governance.get("direct_push_prevention") is not False
        or governance.get("enforcement") != "evidence-only-not-branch-protection"
    ):
        raise IntegrationEvidenceError("signing governance evidence does not bind the aggregate")

    raw_assets = evidence["assets"]
    if not isinstance(raw_assets, list) or len(raw_assets) != len(SIGNING_ASSET_PATHS):
        raise IntegrationEvidenceError("production signing asset set is incomplete")
    assets: list[dict[str, object]] = []
    for index, raw in enumerate(raw_assets):
        if not isinstance(raw, dict):
            raise IntegrationEvidenceError("production signing asset is not an object")
        _expect_fields(raw, {"path", "size", "sha256"}, f"signing asset {index}")
        path = _string(raw["path"], f"signing asset {index} path")
        size = _integer(raw["size"], f"signing asset {path} size")
        digest = _digest(raw["sha256"], f"signing asset {path} digest")
        if path not in scanned_files or scanned_files[path] != (size, digest):
            raise IntegrationEvidenceError(
                f"signing asset does not match the production service scan: {path}"
            )
        if FORBIDDEN_SIGNING_FIXTURE_DIGESTS.get(path) == digest:
            raise IntegrationEvidenceError(
                f"Integration fixture is forbidden in the RC service: {path}"
            )
        assets.append({"path": path, "size": size, "sha256": digest})
    if tuple(item["path"] for item in assets) != SIGNING_ASSET_PATHS:
        raise IntegrationEvidenceError("production signing asset paths are not canonical")
    return {
        "schema_version": 1,
        "evidence_class": SIGNING_EVIDENCE_CLASS,
        "generated_at_utc": generated_at.isoformat(),
        "sources": {
            "yangame_server": yangame_sha,
            "luax": luax_sha,
            "game_net_core": game_net_sha,
        },
        "release_version": RELEASE_VERSION,
        "authorization": dict(authorization),
        "workflow": dict(workflow),
        "governance": dict(governance),
        "assets": assets,
        "fixture_fingerprints_rejected": True,
    }


def verify_integration_evidence(
    api: Any,
    repository: str,
    yangame_sha: str,
    luax_sha: str,
    game_net_sha: str,
    run_id: int,
    remote_main_identity: Mapping[str, Any],
    now: dt.datetime | None = None,
    service_output: Path | None = None,
) -> dict[str, Any]:
    if not REPOSITORY_RE.fullmatch(repository):
        raise IntegrationEvidenceError("YanGameServer repository is invalid")
    yangame_sha = _sha(yangame_sha, "YanGameServer SHA")
    luax_sha = _sha(luax_sha, "Luax SHA")
    game_net_sha = _sha(game_net_sha, "game-net-core SHA")
    if run_id <= 0:
        raise IntegrationEvidenceError("YanGameServer run ID must be positive")
    observed_at = (now or dt.datetime.now(dt.timezone.utc)).astimezone(dt.timezone.utc)
    remote_main = _validated_remote_main_identity(
        remote_main_identity, repository, yangame_sha, observed_at
    )

    encoded_repository = "/".join(
        urllib.parse.quote(part, safe="") for part in repository.split("/")
    )
    run = api.get_json(f"/repos/{encoded_repository}/actions/runs/{run_id}")
    if (
        _integer(run.get("id"), "workflow run id") != run_id
        or _sha(run.get("head_sha"), "workflow run head SHA") != yangame_sha
        or run.get("name") != WORKFLOW_NAME
        or run.get("path") != WORKFLOW_PATH
        or run.get("head_branch") != "main"
        or run.get("event") != "workflow_dispatch"
        or run.get("status") != "completed"
        or run.get("conclusion") != "success"
        or not isinstance(run.get("repository"), dict)
        or run["repository"].get("full_name", "").lower() != repository.lower()
    ):
        raise IntegrationEvidenceError("YanGameServer workflow run is not an exact successful main run")

    jobs_page = api.get_json(
        f"/repos/{encoded_repository}/actions/runs/{run_id}/jobs?per_page=100"
    )
    jobs = jobs_page.get("jobs")
    if not isinstance(jobs, list) or any(not isinstance(job, dict) for job in jobs):
        raise IntegrationEvidenceError("YanGameServer workflow job response is malformed")
    authorization_jobs = [
        job for job in jobs if job.get("name") == PRODUCTION_AUTHORIZATION_JOB
    ]
    if (
        len(authorization_jobs) != 1
        or authorization_jobs[0].get("status") != "completed"
        or authorization_jobs[0].get("conclusion") != "success"
    ):
        raise IntegrationEvidenceError("production signing authorization job did not pass")

    artifacts_page = api.get_json(
        f"/repos/{encoded_repository}/actions/runs/{run_id}/artifacts?per_page=100"
    )
    artifacts = artifacts_page.get("artifacts")
    if not isinstance(artifacts, list):
        raise IntegrationEvidenceError("YanGameServer artifact response is malformed")
    expected_name = f"{ARTIFACT_PREFIX}-{yangame_sha}-{luax_sha}-{game_net_sha}"
    if any(not isinstance(artifact, dict) for artifact in artifacts):
        raise IntegrationEvidenceError("YanGameServer artifact entry is malformed")
    matches = [artifact for artifact in artifacts if artifact.get("name") == expected_name]
    if len(matches) != 1:
        raise IntegrationEvidenceError("exact YanGameServer integration artifact is missing or ambiguous")
    artifact = matches[0]
    if artifact.get("expired") is not False:
        raise IntegrationEvidenceError("YanGameServer integration artifact is expired")
    artifact_id = _integer(artifact.get("id"), "integration artifact id")
    archive_url = _string(artifact.get("archive_download_url"), "artifact download URL")
    archive = api.get_bytes(archive_url)
    archive_digest = _digest(artifact.get("digest"), "artifact API digest")
    if _integer(artifact.get("size_in_bytes"), "artifact API size") != len(archive):
        raise IntegrationEvidenceError("integration artifact API size mismatch")
    if archive_digest != _sha256(archive):
        raise IntegrationEvidenceError("integration artifact API digest mismatch")

    files = _zip_payloads(archive)
    checksums = _validated_checksums(files)
    governance = _validated_required_equivalent_governance(
        files["required-equivalent-ci.json"],
        repository,
        yangame_sha,
        remote_main,
    )
    tests = _validated_tests(files["luax-ctest.xml"])
    scan, scanned_files = _validated_scan(
        files["production-service-scan.json"],
        yangame_sha,
        luax_sha,
        game_net_sha,
        files,
    )
    m9_scenario = _validated_m9_scenario(
        files["m9-scenario-evidence.json"],
        yangame_sha,
        luax_sha,
        game_net_sha,
    )
    m8_generation = _validated_m8_generation(
        files["m8-generation-evidence.json"],
        yangame_sha,
        luax_sha,
        game_net_sha,
    )
    m8_effect_replay = _validated_m8_effect_replay(
        files["m8-effect-replay-evidence.json"],
        yangame_sha,
        luax_sha,
        game_net_sha,
    )
    _validate_service_tar(files["yangame-game-service.tar.gz"], scanned_files)
    signing_assets = _validated_signing_assets(
        files["signing-asset-evidence.json"],
        files["required-equivalent-ci.json"],
        scanned_files,
        yangame_sha,
        luax_sha,
        game_net_sha,
        run_id,
        observed_at,
    )

    evidence = _parse_json(
        files["luax-exact-sha-evidence.json"], "exact-SHA integration evidence"
    )
    _expect_fields(
        evidence,
        {
            "schema_version",
            "evidence_class",
            "generated_at_utc",
            "workflow",
            "sources",
            "source_override",
            "cache_restore",
            "dependencies",
            "tests",
            "artifacts",
            "package",
        },
        "exact-SHA integration evidence",
    )
    generated_at = _timestamp(evidence["generated_at_utc"], "integration generated_at")
    if generated_at > observed_at + dt.timedelta(minutes=5):
        raise IntegrationEvidenceError("integration evidence was generated in the future")
    if (
        evidence["schema_version"] != 2
        or evidence["evidence_class"] != EVIDENCE_CLASS
        or evidence["source_override"] is not False
        or evidence["cache_restore"] is not False
        or evidence["tests"] != tests
    ):
        raise IntegrationEvidenceError("exact-SHA integration evidence policy mismatch")
    workflow = evidence["workflow"]
    if not isinstance(workflow, dict):
        raise IntegrationEvidenceError("integration workflow evidence must be an object")
    _expect_fields(
        workflow,
        {
            "name",
            "run_id",
            "run_attempt",
            "event_name",
            "git_ref",
            "ref_protected",
            "remote_completion_eligible",
            "promotion_requires_required_equivalent_ci",
        },
        "integration workflow evidence",
    )
    if (
        workflow["name"] != WORKFLOW_NAME
        or workflow["run_id"] != str(run_id)
        or not str(workflow["run_attempt"]).isdigit()
        or int(workflow["run_attempt"]) <= 0
        or workflow["event_name"] != run["event"]
        or workflow["git_ref"] != "refs/heads/main"
        or not isinstance(workflow["ref_protected"], bool)
        or workflow["remote_completion_eligible"] is not True
        or workflow["promotion_requires_required_equivalent_ci"] is not True
    ):
        raise IntegrationEvidenceError("integration workflow is not exact-main promotion eligible")
    if workflow["ref_protected"] is not governance["controls"]["branch_protection_observed"]:
        raise IntegrationEvidenceError("integration workflow protection state contradicts aggregate CI")
    sources = evidence["sources"]
    if not isinstance(sources, dict) or set(sources) != {
        "yangame_server", "luax", "game_net_core"
    }:
        raise IntegrationEvidenceError("integration source evidence is malformed")
    yangame_source = _validate_source(
        sources["yangame_server"], repository, yangame_sha, "YanGameServer"
    )
    luax_source = _validate_source(
        sources["luax"], "YanqingXu/luax", luax_sha, "Luax"
    )
    game_net_source = _validate_source(
        sources["game_net_core"],
        "YanqingXu/game-net-core",
        game_net_sha,
        "game-net-core",
    )
    descriptors = evidence["artifacts"]
    if not isinstance(descriptors, dict) or set(descriptors) != {
        "junit",
        "test_log",
        "sbom_draft",
        "production_service_scan",
        "production_service_archive",
        "m9_scenario",
        "m8_generation",
        "m8_effect_replay",
    }:
        raise IntegrationEvidenceError("integration artifact descriptors are malformed")
    junit_descriptor = _validate_descriptor(
        descriptors["junit"],
        files["luax-ctest.xml"],
        "luax-ctest.xml",
        {"name", "size", "sha256"},
        "integration JUnit",
    )
    log_descriptor = _validate_descriptor(
        descriptors["test_log"],
        files["luax-ctest.log"],
        "luax-ctest.log",
        {"name", "size", "sha256", "required_tests_observed"},
        "integration test log",
    )
    if log_descriptor["required_tests_observed"] != len(REQUIRED_TESTS):
        raise IntegrationEvidenceError("integration test-log descriptor count mismatch")
    sbom_descriptor = _validate_descriptor(
        descriptors["sbom_draft"],
        files["luax-exact-sha-sbom.cdx.json"],
        "luax-exact-sha-sbom.cdx.json",
        {"name", "size", "sha256", "format", "spec_version", "status"},
        "integration SBOM draft",
    )
    if (
        sbom_descriptor["format"] != "CycloneDX"
        or sbom_descriptor["spec_version"] != "1.6"
        or sbom_descriptor["status"] != "integration-rc-draft"
    ):
        raise IntegrationEvidenceError("integration SBOM descriptor policy mismatch")
    scan_descriptor = _validate_descriptor(
        descriptors["production_service_scan"],
        files["production-service-scan.json"],
        "production-service-scan.json",
        {
            "name",
            "size",
            "sha256",
            "file_count",
            "compiler_free",
            "lua_c_abi_free",
            "source_free",
            "archive_members_scanned",
            "link_map_scanned",
            "include_graph_scanned",
            "dynamic_dependencies_scanned",
            "symbols_scanned",
            "inspection_inputs",
        },
        "production service scan",
    )
    if (
        scan_descriptor["file_count"] != len(scanned_files)
        or scan_descriptor["compiler_free"] is not True
        or scan_descriptor["lua_c_abi_free"] is not True
        or scan_descriptor["source_free"] is not True
        or scan_descriptor["archive_members_scanned"] is not True
        or scan_descriptor["link_map_scanned"] is not True
        or scan_descriptor["include_graph_scanned"] is not True
        or scan_descriptor["dynamic_dependencies_scanned"] is not True
        or scan_descriptor["symbols_scanned"] is not True
        or scan_descriptor["inspection_inputs"] != scan["inspection_inputs"]
    ):
        raise IntegrationEvidenceError("production service scan descriptor policy mismatch")
    archive_descriptor = _validate_descriptor(
        descriptors["production_service_archive"],
        files["yangame-game-service.tar.gz"],
        "yangame-game-service.tar.gz",
        {"name", "size", "sha256"},
        "production service archive",
    )
    m9_descriptor = _validate_descriptor(
        descriptors["m9_scenario"],
        files["m9-scenario-evidence.json"],
        "m9-scenario-evidence.json",
        {
            "name",
            "size",
            "sha256",
            "scenario_count",
            "full_chain_verified",
            "shutdown_zero",
        },
        "M9 scenario evidence",
    )
    if (
        m9_descriptor["scenario_count"] != len(M9_SCENARIOS)
        or m9_descriptor["full_chain_verified"] is not True
        or m9_descriptor["shutdown_zero"] is not True
    ):
        raise IntegrationEvidenceError("M9 scenario descriptor policy mismatch")
    m8_generation_descriptor = _validate_descriptor(
        descriptors["m8_generation"],
        files["m8-generation-evidence.json"],
        "m8-generation-evidence.json",
        {
            "name",
            "size",
            "sha256",
            "scenario_count",
            "lifecycle_verified",
            "shutdown_zero",
        },
        "M8 generation evidence",
    )
    if (
        m8_generation_descriptor["scenario_count"]
        != len(M8_GENERATION_SCENARIOS)
        or m8_generation_descriptor["lifecycle_verified"] is not True
        or m8_generation_descriptor["shutdown_zero"] is not True
    ):
        raise IntegrationEvidenceError("M8 generation descriptor policy mismatch")
    m8_effect_replay_descriptor = _validate_descriptor(
        descriptors["m8_effect_replay"],
        files["m8-effect-replay-evidence.json"],
        "m8-effect-replay-evidence.json",
        {
            "name",
            "size",
            "sha256",
            "scenario_count",
            "side_effect_free_replay",
            "shutdown_zero",
        },
        "M8 Effect/Replay evidence",
    )
    if (
        m8_effect_replay_descriptor["scenario_count"]
        != len(M8_EFFECT_REPLAY_SCENARIOS)
        or m8_effect_replay_descriptor["side_effect_free_replay"] is not True
        or m8_effect_replay_descriptor["shutdown_zero"] is not True
    ):
        raise IntegrationEvidenceError("M8 Effect/Replay descriptor policy mismatch")

    dependencies = evidence["dependencies"]
    if not isinstance(dependencies, dict):
        raise IntegrationEvidenceError("integration dependency evidence must be an object")
    _expect_fields(
        dependencies,
        {"component_count", "dependency_manifest", "release_manifest", "openssl", "mysql"},
        "integration dependency evidence",
    )
    if dependencies["component_count"] != 12:
        raise IntegrationEvidenceError("integration dependency component count mismatch")
    dependency_manifest_descriptor = _validate_descriptor(
        dependencies["dependency_manifest"],
        files["third_party_manifest.json"],
        "third_party_manifest.json",
        {"name", "size", "sha256"},
        "dependency manifest",
    )
    release_manifest_descriptor = _validate_descriptor(
        dependencies["release_manifest"],
        files["release-manifest.toml"],
        "release-manifest.toml",
        {"name", "size", "sha256"},
        "release manifest",
    )
    if dependencies["openssl"] != EXPECTED_OPENSSL or dependencies["mysql"] != EXPECTED_MYSQL:
        raise IntegrationEvidenceError("integration OpenSSL/MySQL identity mismatch")

    package = evidence["package"]
    if not isinstance(package, dict):
        raise IntegrationEvidenceError("integration package evidence must be an object")
    _expect_fields(
        package,
        {"checksum_algorithm", "checksum_manifest", "checksum_covers", "files"},
        "integration package evidence",
    )
    if (
        package["checksum_algorithm"] != "SHA-256"
        or package["checksum_manifest"] != "SHA256SUMS"
        or package["checksum_covers"] != sorted(BASE_PACKAGE_FILES)
        or not isinstance(package["files"], list)
        or len(package["files"]) != len(PACKAGE_ROLES)
    ):
        raise IntegrationEvidenceError("integration package policy mismatch")
    package_names: list[str] = []
    for index, entry in enumerate(package["files"]):
        if not isinstance(entry, dict):
            raise IntegrationEvidenceError(f"integration package file {index} is not an object")
        _expect_fields(entry, {"name", "role", "size", "sha256"}, f"integration package file {index}")
        name = _string(entry["name"], f"integration package file {index} name")
        if name not in PACKAGE_ROLES or entry["role"] != PACKAGE_ROLES[name]:
            raise IntegrationEvidenceError("integration package file role mismatch")
        if (
            _integer(entry["size"], f"integration package file {name} size") != len(files[name])
            or _digest(entry["sha256"], f"integration package file {name} digest")
            != _sha256(files[name])
        ):
            raise IntegrationEvidenceError("integration package file descriptor mismatch")
        package_names.append(name)
    if package_names != sorted(PACKAGE_ROLES):
        raise IntegrationEvidenceError("integration package file order/set mismatch")

    sbom = _parse_json(files["luax-exact-sha-sbom.cdx.json"], "integration SBOM")
    components = sbom.get("components")
    if (
        sbom.get("bomFormat") != "CycloneDX"
        or sbom.get("specVersion") != "1.6"
        or not isinstance(components, list)
        or len(components) != 13
    ):
        raise IntegrationEvidenceError("integration SBOM identity or component count mismatch")

    result = {
        "schema_version": 1,
        "evidence_class": NORMALIZED_CLASS,
        "verified_at_utc": observed_at.isoformat(),
        "sources": {
            "yangame_server": yangame_source,
            "luax": luax_source,
            "game_net_core": game_net_source,
        },
        "workflow": dict(workflow),
        "governance": governance,
        "github_artifact": {
            "id": artifact_id,
            "name": expected_name,
            "size": len(archive),
            "sha256": archive_digest,
            "archive_download_url": archive_url,
        },
        "tests": tests,
        "package": {
            "checksums": checksums,
            "sbom_component_count": len(components),
            "dependency_component_count": dependencies["component_count"],
            "dependency_manifest": dependency_manifest_descriptor,
            "release_manifest": release_manifest_descriptor,
        },
        "milestones": {
            "M7": {
                "status": "verified",
                "tests": [
                    "yangame-luax-runtime",
                    "yangame-luax-owner-queue",
                    "yangame-multiprocess-profile",
                ],
            },
            "M8": {
                "status": "verified",
                "tests": [
                    "yangame-luax-module-bundle",
                    "yangame-luax-effect-replay",
                ],
                "generation_report": {
                    "descriptor": m8_generation_descriptor,
                    **m8_generation,
                },
                "effect_replay_report": {
                    "descriptor": m8_effect_replay_descriptor,
                    **m8_effect_replay,
                },
            },
            "M9": {
                "status": "verified",
                "tests": [
                    "yangame-luax-tcp-e2e",
                    "yangame-multiprocess-profile",
                ],
                "scenario_report": {
                    "descriptor": m9_descriptor,
                    **m9_scenario,
                },
            },
        },
        "signing_assets": signing_assets,
        "production_service": {
            "scan": scan_descriptor,
            "archive": archive_descriptor,
            "files": scan["files"],
        },
    }
    if service_output is not None:
        if service_output.exists():
            raise IntegrationEvidenceError("production service output already exists")
        service_output.parent.mkdir(parents=True, exist_ok=True)
        temporary = service_output.with_suffix(service_output.suffix + ".tmp")
        if temporary.exists():
            raise IntegrationEvidenceError("production service temporary output already exists")
        temporary.write_bytes(files["yangame-game-service.tar.gz"])
        temporary.replace(service_output)
    return result


def _parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repository", required=True)
    parser.add_argument("--yangame-sha", required=True)
    parser.add_argument("--luax-sha", required=True)
    parser.add_argument("--game-net-sha", required=True)
    parser.add_argument("--run-id", type=int, required=True)
    parser.add_argument("--github-token", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--service-output", type=Path)
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = _parse_args(sys.argv[1:] if argv is None else argv)
    try:
        evidence = verify_integration_evidence(
            GitHubApi(args.github_token),
            args.repository,
            args.yangame_sha,
            args.luax_sha,
            args.game_net_sha,
            args.run_id,
            collect_remote_main_identity(
                GitHubApi(args.github_token),
                args.repository,
                args.yangame_sha,
            ),
            service_output=args.service_output,
        )
        args.output.parent.mkdir(parents=True, exist_ok=True)
        temporary = args.output.with_suffix(args.output.suffix + ".tmp")
        temporary.write_text(
            json.dumps(evidence, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
        temporary.replace(args.output)
    except (IntegrationEvidenceError, OSError) as error:
        print(f"YanGameServer integration evidence rejected: {error}", file=sys.stderr)
        return 1
    print(
        "YanGameServer integration evidence verified for "
        f"{args.yangame_sha}/{args.luax_sha}/{args.game_net_sha}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
