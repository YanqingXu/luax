from __future__ import annotations

import copy
import datetime as dt
import hashlib
import io
import json
import unittest
import zipfile

import verify_yangame_endurance_evidence as verifier
from verify_yangame_integration_evidence import REQUIRED_YANGAME_CHECKS


class FakeApi:
    def __init__(self, run: dict[str, object], artifact: dict[str, object], archive: bytes) -> None:
        self.run = run
        self.artifact = artifact
        self.archive = archive

    def get_json(self, path: str) -> dict[str, object]:
        if path.endswith("/actions/runs/2468"):
            return copy.deepcopy(self.run)
        if path.endswith("/actions/runs/2468/artifacts?per_page=100"):
            return {"artifacts": [copy.deepcopy(self.artifact)]}
        raise AssertionError(f"unexpected API path: {path}")

    def get_bytes(self, url: str) -> bytes:
        if url != self.artifact["archive_download_url"]:
            raise AssertionError(f"unexpected archive URL: {url}")
        return self.archive


def junit(failed: bool = False) -> bytes:
    cases = []
    for index, name in enumerate(verifier.REQUIRED_TESTS):
        marker = "<failure/>" if failed and index == 0 else ""
        cases.append(f'<testcase name="{name}">{marker}</testcase>')
    return ("<testsuite>" + "".join(cases) + "</testsuite>").encode()


def endurance_report(yangame_sha: str, luax_sha: str) -> dict[str, object]:
    duration = verifier.MINIMUM_SECONDS
    interval = 600
    checkpoints = [
        {
            "elapsedMilliseconds": elapsed * 1_000,
            "heapLiveBytes": 240_000,
            "heapPeakBytes": 241_000,
            "activeContinuationCount": 0,
            "continuationRetainedBytes": 0,
            "suspendedCoroutineCount": 0,
            "suspendedCoroutineBytes": 0,
            "liveStateCount": 1,
            "reloadCandidateStateCount": 0,
        }
        for elapsed in range(0, duration + 1, interval)
    ]
    return {
        "schemaVersion": 1,
        "success": True,
        "workload": "yangame-luax-tcp-profile-endurance",
        "yangameRevision": yangame_sha,
        "luaxRevision": luax_sha,
        "gameNetCoreRevision": verifier.GAME_NET_CORE_SHA,
        "compiler": "GCC 14.2.0",
        "os": "Linux",
        "requestedDurationSeconds": duration,
        "actualDurationMilliseconds": duration * 1_000,
        "checkpointIntervalSeconds": interval,
        "completedProfiles": duration * 10,
        "checkpoints": checkpoints,
        "shutdown": {
            "lifecycle": 3,
            "heapLiveBytes": 0,
            "activeContinuationCount": 0,
            "continuationRetainedBytes": 0,
            "suspendedCoroutineCount": 0,
            "suspendedCoroutineBytes": 0,
            "liveStateCount": 0,
            "reloadCandidateStateCount": 0,
        },
    }


class YanGameEnduranceEvidenceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.repository = "YanqingXu/YanGameServer"
        self.yangame_sha = "a" * 40
        self.luax_sha = "b" * 40
        self.now = dt.datetime(2026, 8, 23, 12, 0, tzinfo=dt.timezone.utc)
        self.files = {
            "luax-integration-endurance.json": self._json(
                endurance_report(self.yangame_sha, self.luax_sha)
            ),
            "pre-endurance.xml": junit(),
            "post-endurance.xml": junit(),
        }
        self._refresh_metadata()
        self.run = {
            "id": 2468,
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

    def _refresh_metadata(self, duration: int = verifier.MINIMUM_SECONDS) -> None:
        metadata = {
            "schema": "yangame.luax-integration-endurance-metadata/v1",
            "repository": self.repository,
            "yangameSha": self.yangame_sha,
            "luaxRepository": verifier.LUAX_REPOSITORY,
            "luaxSha": self.luax_sha,
            "gameNetCoreRepository": verifier.GAME_NET_CORE_REPOSITORY,
            "gameNetCoreSha": verifier.GAME_NET_CORE_SHA,
            "runId": 2468,
            "runAttempt": 1,
            "workflowRef": (
                "YanqingXu/YanGameServer/"
                ".github/workflows/luax-integration-endurance.yml@refs/heads/main"
            ),
            "refProtected": False,
            "authoritativeStepDurationSeconds": duration,
            "files": {
                name: {"size": len(payload), "sha256": hashlib.sha256(payload).hexdigest()}
                for name, payload in self.files.items()
                if name != "evidence-metadata.json"
            },
        }
        self.files["evidence-metadata.json"] = self._json(metadata)

    def _archive(self) -> bytes:
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, "w", zipfile.ZIP_STORED) as archive:
            for name, payload in self.files.items():
                archive.writestr(name, payload)
        return stream.getvalue()

    def _api(self) -> FakeApi:
        archive = self._archive()
        artifact = {
            "id": 8642,
            "name": (
                f"{verifier.ARTIFACT_PREFIX}-{self.yangame_sha}-{self.luax_sha}-"
                f"{verifier.GAME_NET_CORE_SHA}"
            ),
            "expired": False,
            "size_in_bytes": len(archive),
            "digest": "sha256:" + hashlib.sha256(archive).hexdigest(),
            "archive_download_url": (
                "https://api.github.com/repos/YanqingXu/YanGameServer/"
                "actions/artifacts/8642/zip"
            ),
        }
        return FakeApi(self.run, artifact, archive)

    def verify(self) -> dict[str, object]:
        return verifier.verify_endurance_evidence(
            self._api(),
            self.repository,
            self.yangame_sha,
            self.luax_sha,
            2468,
            self.governance,
            self.now,
        )

    def test_normalizes_independently_recomputed_endurance(self) -> None:
        result = self.verify()
        self.assertEqual(verifier.NORMALIZED_CLASS, result["evidence_class"])
        self.assertEqual(verifier.MINIMUM_SECONDS, result["authoritative_step_duration_seconds"])
        self.assertTrue(result["endurance"]["shutdown_zero"])
        self.assertEqual(4, len(result["tests"]["pre"]))

    def test_rejects_report_digest_drift(self) -> None:
        report = json.loads(self.files["luax-integration-endurance.json"])
        report["completedProfiles"] += 1
        self.files["luax-integration-endurance.json"] = self._json(report)
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "descriptor"):
            self.verify()

    def test_rejects_sustained_heap_growth(self) -> None:
        report = json.loads(self.files["luax-integration-endurance.json"])
        report["checkpoints"][-1]["heapLiveBytes"] += verifier.HEAP_STABILIZATION_BYTES + 1
        report["checkpoints"][-1]["heapPeakBytes"] = report["checkpoints"][-1]["heapLiveBytes"]
        self.files["luax-integration-endurance.json"] = self._json(report)
        self._refresh_metadata()
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "sustained growth"):
            self.verify()

    def test_rejects_failed_post_endurance_matrix(self) -> None:
        self.files["post-endurance.xml"] = junit(failed=True)
        self._refresh_metadata()
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "did not pass"):
            self.verify()

    def test_rejects_short_authoritative_step(self) -> None:
        self._refresh_metadata(duration=verifier.MINIMUM_SECONDS - 1)
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "authoritative"):
            self.verify()

    def test_rejects_wrong_workflow_head(self) -> None:
        self.run["head_sha"] = "c" * 40
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "successful main dispatch"):
            self.verify()

    def test_rejects_protection_state_contradiction(self) -> None:
        metadata = json.loads(self.files["evidence-metadata.json"])
        metadata["refProtected"] = True
        self.files["evidence-metadata.json"] = self._json(metadata)
        with self.assertRaisesRegex(verifier.IntegrationEvidenceError, "contradicts"):
            self.verify()


if __name__ == "__main__":
    unittest.main()
