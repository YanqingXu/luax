from __future__ import annotations

import copy
import datetime as dt
import hashlib
import io
import json
import unittest
import zipfile

import verify_yangame_performance_evidence as verifier
from verify_yangame_integration_evidence import REQUIRED_YANGAME_CHECKS


class FakeApi:
    def __init__(self, run: dict[str, object], artifact: dict[str, object], archive: bytes) -> None:
        self.run = run
        self.artifact = artifact
        self.archive = archive

    def get_json(self, path: str) -> dict[str, object]:
        if path.endswith("/actions/runs/789"):
            return copy.deepcopy(self.run)
        if path.endswith("/actions/runs/789/artifacts?per_page=100"):
            return {"artifacts": [copy.deepcopy(self.artifact)]}
        raise AssertionError(f"unexpected API path: {path}")

    def get_bytes(self, url: str) -> bytes:
        if url != self.artifact["archive_download_url"]:
            raise AssertionError(f"unexpected archive URL: {url}")
        return self.archive


def distribution(name: str, value: float) -> dict[str, object]:
    return {
        "name": name,
        "unit": "ns/operation",
        "p50": value,
        "p95": value,
        "p99": value,
        "min": value,
        "max": value,
        "raw": [value] * 31,
    }


def luax_report(sha: str, vm: float = 100.0, host: float = 200.0) -> dict[str, object]:
    return {
        "schemaVersion": 1,
        "success": True,
        "runtime": "Luax",
        "sourceRevision": sha,
        "compiler": "GCC 14.2.0",
        "os": "Linux",
        "samples": 31,
        "iterationsPerSample": 10_000,
        "distributions": [
            distribution("compiler_compile_ns", 300.0),
            distribution("vm_integer_loop_ns", vm),
            distribution("host_typed_call_ns", host),
            distribution("gc_table_churn_ns", 400.0),
        ],
        "throughput": {},
        "memory": {
            "hardLimitBytes": 64 * 1024 * 1024,
            "peakHeapBytes": 1024,
            "liveHeapBytes": 512,
            "hardLimitRejections": 0,
            "successfulAllocations": 1,
        },
        "work": {},
    }


def yangame_report(
    yangame_sha: str,
    luax_sha: str,
    game_net_core_sha: str,
    tcp: float = 100.0,
) -> dict[str, object]:
    return {
        "schemaVersion": 1,
        "success": True,
        "benchmark": "yangame-luax-tcp-script-reply",
        "yangameRevision": yangame_sha,
        "luaxRevision": luax_sha,
        "gameNetCoreRevision": game_net_core_sha,
        "compiler": "GCC 14.2.0",
        "os": "Linux",
        "warmupRequests": 5,
        "measuredRequests": 31,
        "chain": [
            "tcp",
            "framing/session",
            "gateway",
            "actor/execution-cell",
            "luax-dispatch",
            "response",
        ],
        "tcpScriptReplyMicroseconds": {"p99": tcp, "raw": [tcp] * 31},
    }


class YanGamePerformanceEvidenceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.repository = "YanqingXu/YanGameServer"
        self.base_yangame = "1" * 40
        self.yangame_sha = "2" * 40
        self.base_luax = "3" * 40
        self.luax_sha = "4" * 40
        self.base_game_net_core = "5" * 40
        self.game_net_core = verifier.EXPECTED_HEAD_GAME_NET_CORE_SHA
        self.now = dt.datetime(2026, 8, 23, 12, 0, tzinfo=dt.timezone.utc)
        self.files = self._files()
        self.run = {
            "id": 789,
            "head_sha": self.yangame_sha,
            "name": verifier.WORKFLOW_NAME,
            "path": verifier.WORKFLOW_PATH,
            "head_branch": "main",
            "event": "workflow_dispatch",
            "status": "completed",
            "conclusion": "success",
            "repository": {"full_name": self.repository},
        }
        self.governance = {
            "schema_version": 1,
            "evidence_class": "required-equivalent-ci",
            "repository": self.repository,
            "candidate_sha": self.yangame_sha,
            "branch": "main",
            "aggregate_main_head_sha": self.yangame_sha,
            "current_main_head_sha": self.yangame_sha,
            "candidate_in_current_main": True,
            "required_checks": [
                {
                    "id": index,
                    "name": name,
                    "conclusion": "success",
                    "url": f"https://github.com/{self.repository}/actions/runs/{index}",
                }
                for index, name in enumerate(sorted(REQUIRED_YANGAME_CHECKS), 1)
            ],
            "controls": {
                "branch_protection_observed": False,
                "direct_push_prevention": False,
                "enforcement": "evidence-only-not-branch-protection",
            },
            "aggregate": {"size": 123, "sha256": "6" * 64},
        }

    @staticmethod
    def _json(value: object) -> bytes:
        return (json.dumps(value, sort_keys=True) + "\n").encode()

    def _files(self) -> dict[str, bytes]:
        files: dict[str, bytes] = {}
        for revision, yangame_sha, luax_sha, game_net_core_sha in (
            ("base", self.base_yangame, self.base_luax, self.base_game_net_core),
            ("head", self.yangame_sha, self.luax_sha, self.game_net_core),
        ):
            for index in range(1, verifier.PAIR_COUNT + 1):
                files[f"{revision}-luax-{index}.json"] = self._json(luax_report(luax_sha))
                files[f"{revision}-yangame-{index}.json"] = self._json(
                    yangame_report(yangame_sha, luax_sha, game_net_core_sha)
                )
        files["comparison.json"] = self._json(self._comparison(files))
        files["evidence-metadata.json"] = self._json(
            {
                "schema": "yangame.integration-rc-performance-metadata/v1",
                "repository": self.repository,
                "runId": 789,
                "runAttempt": 1,
                "event": "workflow_dispatch",
                "workflowRef": (
                    "YanqingXu/YanGameServer/"
                    ".github/workflows/luax-integration-performance.yml@refs/heads/main"
                ),
                "refProtected": False,
            }
        )
        return files

    def _comparison(self, files: dict[str, bytes]) -> dict[str, object]:
        metrics = {
            name: {
                "direction": direction,
                "maximumRegressionRatio": limit,
                "baseMedian": 10_000_000.0 if name.startswith("language") else (200.0 if name.startswith("host") else 100.0),
                "headMedian": 10_000_000.0 if name.startswith("language") else (200.0 if name.startswith("host") else 100.0),
                "pairedRegressionRatios": [0.0] * verifier.PAIR_COUNT,
                "effectiveRegressionRatio": 0.0,
                "passed": True,
            }
            for name, (direction, limit) in verifier.METRICS.items()
        }
        return {
            "schema": "yangame.integration-rc-performance/v1",
            "status": "passed",
            "executionOrder": "alternating-base-head-on-the-same-runner",
            "aggregation": "median-of-five-paired-run-regressions",
            "base": {
                "yangameSha": self.base_yangame,
                "luaxSha": self.base_luax,
                "gameNetCoreSha": self.base_game_net_core,
            },
            "head": {
                "yangameSha": self.yangame_sha,
                "luaxSha": self.luax_sha,
                "gameNetCoreSha": self.game_net_core,
            },
            "machine": {"compiler": "GCC 14.2.0", "os": "Linux"},
            "heapPolicy": "finite-generation-hard-limit-observed-in-every-luax-run",
            "metrics": metrics,
            "failures": [],
            "inputSha256": {
                name: hashlib.sha256(payload).hexdigest()
                for name, payload in files.items()
                if name.endswith(".json") and name not in {"comparison.json", "evidence-metadata.json"}
            },
        }

    def _archive(self) -> bytes:
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, "w", zipfile.ZIP_STORED) as archive:
            for name, payload in self.files.items():
                archive.writestr(name, payload)
        return stream.getvalue()

    def _api(self) -> FakeApi:
        archive = self._archive()
        artifact = {
            "id": 987,
            "name": (
                f"{verifier.ARTIFACT_PREFIX}-{self.yangame_sha}-{self.luax_sha}-"
                f"{verifier.EXPECTED_HEAD_GAME_NET_CORE_SHA}"
            ),
            "expired": False,
            "size_in_bytes": len(archive),
            "digest": "sha256:" + hashlib.sha256(archive).hexdigest(),
            "archive_download_url": (
                "https://api.github.com/repos/YanqingXu/YanGameServer/actions/artifacts/987/zip"
            ),
        }
        return FakeApi(self.run, artifact, archive)

    def verify(self) -> dict[str, object]:
        return verifier.verify_performance_evidence(
            self._api(),
            self.repository,
            self.yangame_sha,
            self.luax_sha,
            789,
            self.governance,
            self.now,
        )

    def test_normalizes_recomputed_relative_performance_evidence(self) -> None:
        result = self.verify()
        self.assertEqual(verifier.NORMALIZED_CLASS, result["evidence_class"])
        self.assertEqual(20, result["raw_report_count"])
        self.assertTrue(all(metric["passed"] for metric in result["metrics"].values()))

    def test_rejects_raw_report_digest_drift(self) -> None:
        report = json.loads(self.files["head-yangame-1.json"])
        report["tcpScriptReplyMicroseconds"]["raw"][0] = 999.0
        self.files["head-yangame-1.json"] = self._json(report)
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "raw digest mismatch"):
            self.verify()

    def test_rejects_forged_pass_above_language_threshold(self) -> None:
        for index in range(1, verifier.PAIR_COUNT + 1):
            name = f"head-luax-{index}.json"
            report = luax_report(self.luax_sha, vm=112.0)
            self.files[name] = self._json(report)
        comparison = self._comparison(self.files)
        self.files["comparison.json"] = self._json(comparison)
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "does not match raw evidence|exceeds threshold"):
            self.verify()

    def test_rejects_heap_peak_above_hard_limit(self) -> None:
        name = "head-luax-1.json"
        report = json.loads(self.files[name])
        report["memory"]["peakHeapBytes"] = 128 * 1024 * 1024
        self.files[name] = self._json(report)
        comparison = self._comparison(self.files)
        self.files["comparison.json"] = self._json(comparison)
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "heap hard limit"):
            self.verify()

    def test_rejects_protection_state_contradiction(self) -> None:
        metadata = json.loads(self.files["evidence-metadata.json"])
        metadata["refProtected"] = True
        self.files["evidence-metadata.json"] = self._json(metadata)
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "contradicts"):
            self.verify()

    def test_rejects_tampered_integration_governance_check(self) -> None:
        self.governance["required_checks"][0]["conclusion"] = "failure"
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "check is invalid"):
            self.verify()


if __name__ == "__main__":
    unittest.main()
