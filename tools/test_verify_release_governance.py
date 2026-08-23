#!/usr/bin/env python3
"""Contract tests for ADR-0009 private-free release governance."""

from __future__ import annotations

import hashlib
import io
import json
import tempfile
import unittest
import zipfile
from datetime import datetime, timezone
from pathlib import Path

import verify_release_governance as governance


REPOSITORY = "example/luax"
CANDIDATE_SHA = "a" * 40
MAIN_SHA = "b" * 40
VERSION = "0.1.0-rc.1"
TAG = f"v{VERSION}"
RUN_ID = 12345
NOW = datetime(2026, 8, 24, 12, 0, 0, tzinfo=timezone.utc)


def encoded(value: object) -> str:
    return json.dumps(value, sort_keys=True, separators=(",", ":"))


def aggregate() -> dict[str, object]:
    return {
        "schema_version": 1,
        "evidence_class": governance.AGGREGATE_CLASS,
        "candidate": {
            "repository": REPOSITORY,
            "sha": CANDIDATE_SHA,
            "branch": "main",
        },
        "workflow": {
            "name": "CI",
            "path": ".github/workflows/ci.yml",
            "event_name": "push",
            "git_ref": "refs/heads/main",
            "run_id": str(RUN_ID),
            "run_attempt": "2",
            "run_url": f"https://github.com/{REPOSITORY}/actions/runs/{RUN_ID}",
        },
        "controls": {
            "branch_protection_observed": False,
            "direct_push_prevention": False,
            "enforcement": "evidence-only-not-branch-protection",
        },
        "required_jobs": [
            {"id": job_id, "result": "success"}
            for job_id in governance.REQUIRED_JOB_IDS
        ],
        "all_required_jobs_passed": True,
    }


def archive_bytes(value: object | None = None, *, member: str = "required-equivalent-ci.json") -> bytes:
    output = io.BytesIO()
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED) as bundle:
        bundle.writestr(member, encoded(value if value is not None else aggregate()) + "\n")
    return output.getvalue()


def remote_governance(*, archive: bytes | None = None) -> dict[str, object]:
    payload = archive if archive is not None else archive_bytes()
    controls = {name: False for name in governance.CONTROL_NAMES}
    controls["required_ci_checks"] = True
    return {
        "schema": governance.REMOTE_SCHEMA,
        "repository": REPOSITORY,
        "candidate_sha": CANDIDATE_SHA,
        "tag": TAG,
        "default_branch": "main",
        "default_branch_sha": MAIN_SHA,
        "candidate_in_default_branch": True,
        "observed_at": "2026-08-24T12:00:00Z",
        "required_checks": list(governance.REQUIRED_JOB_IDS),
        "controls": controls,
        "branch_protection_url": None,
        "ruleset_urls": [],
        "required_equivalent_ci": {
            "run_id": RUN_ID,
            "run_attempt": 2,
            "run_url": f"https://github.com/{REPOSITORY}/actions/runs/{RUN_ID}",
            "artifact_id": 987,
            "artifact_name": f"required-equivalent-ci-{CANDIDATE_SHA}",
            "size": len(payload),
            "sha256": hashlib.sha256(payload).hexdigest(),
        },
        "direct_push_prevention": False,
        "enforcement": "evidence-only-not-branch-protection",
    }


def attestation() -> dict[str, object]:
    control_states = {name: "compensated" for name in governance.CONTROL_NAMES}
    control_states["required_ci_checks"] = "evidence-enforced"
    return {
        "schema": governance.ATTESTATION_SCHEMA,
        "repository": REPOSITORY,
        "candidate_sha": CANDIDATE_SHA,
        "tag": TAG,
        "version": VERSION,
        "decision": governance.DECISION,
        "approved_by": "release-owner",
        "independent_reviewer": "independent-reviewer",
        "approved_at": "2026-08-23T12:00:00Z",
        "expires_at": "2026-09-22T12:00:00Z",
        "record_url": f"https://github.com/{REPOSITORY}/issues/9#issuecomment-1",
        "controls": control_states,
        "risk_acceptance": "Direct pushes cannot be prevented on the private-free plan.",
        "compensating_controls": sorted(governance.REQUIRED_COMPENSATING_CONTROLS),
    }


def fake_remote_api(archive: bytes, *, comparison_status: str = "ahead"):
    repo_url = f"https://api.github.com/repos/{REPOSITORY}"
    responses: dict[str, object] = {
        repo_url: {"default_branch": "main"},
        f"{repo_url}/branches/main": {"commit": {"sha": MAIN_SHA}},
        f"{repo_url}/compare/{CANDIDATE_SHA}...{MAIN_SHA}": {
            "status": comparison_status,
            "merge_base_commit": {"sha": CANDIDATE_SHA},
        },
        f"{repo_url}/actions/runs/{RUN_ID}": {
            "id": RUN_ID,
            "name": "CI",
            "path": ".github/workflows/ci.yml",
            "head_sha": CANDIDATE_SHA,
            "head_branch": "main",
            "event": "push",
            "status": "completed",
            "conclusion": "success",
            "run_attempt": 2,
        },
        f"{repo_url}/actions/runs/{RUN_ID}/artifacts?per_page=100": {
            "artifacts": [
                {
                    "id": 987,
                    "name": f"required-equivalent-ci-{CANDIDATE_SHA}",
                    "expired": False,
                    "size_in_bytes": len(archive),
                    "digest": f"sha256:{hashlib.sha256(archive).hexdigest()}",
                }
            ]
        },
    }

    def request(url: str, token: str) -> object:
        if token != "test-token" or url not in responses:
            raise AssertionError(f"unexpected request: {url}")
        return responses[url]

    return request, responses


class RemoteGovernanceTests(unittest.TestCase):
    def collect(self, archive: bytes, request) -> dict[str, object]:
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "aggregate.zip"
            path.write_bytes(archive)
            return governance.collect_remote_governance(
                repository=REPOSITORY,
                candidate_sha=CANDIDATE_SHA,
                tag=TAG,
                token="test-token",
                aggregate_archive_path=path,
                aggregate_run_id=RUN_ID,
                now=NOW,
                request_json=request,
            )

    def test_valid_aggregate_is_bound_without_claiming_branch_protection(self) -> None:
        archive = archive_bytes()
        request, _ = fake_remote_api(archive)
        result = self.collect(archive, request)
        self.assertFalse(result["direct_push_prevention"])
        self.assertEqual("evidence-only-not-branch-protection", result["enforcement"])
        self.assertEqual(
            hashlib.sha256(archive).hexdigest(),
            result["required_equivalent_ci"]["sha256"],
        )

    def test_candidate_must_remain_in_remote_main_history(self) -> None:
        archive = archive_bytes()
        request, _ = fake_remote_api(archive, comparison_status="diverged")
        with self.assertRaises(governance.GovernanceError):
            self.collect(archive, request)

    def test_missing_or_failed_required_job_is_rejected(self) -> None:
        for mutate in (
            lambda jobs: jobs.pop(),
            lambda jobs: jobs[0].__setitem__("result", "failure"),
        ):
            with self.subTest(mutate=mutate):
                value = aggregate()
                mutate(value["required_jobs"])
                archive = archive_bytes(value)
                request, _ = fake_remote_api(archive)
                with self.assertRaises(governance.GovernanceError):
                    self.collect(archive, request)

    def test_archive_digest_mismatch_is_rejected(self) -> None:
        archive = archive_bytes()
        request, responses = fake_remote_api(archive)
        url = f"https://api.github.com/repos/{REPOSITORY}/actions/runs/{RUN_ID}/artifacts?per_page=100"
        responses[url]["artifacts"][0]["digest"] = "sha256:" + "0" * 64
        with self.assertRaises(governance.GovernanceError):
            self.collect(archive, request)

    def test_api_and_aggregate_run_attempt_must_match(self) -> None:
        archive = archive_bytes()
        request, responses = fake_remote_api(archive)
        responses[f"https://api.github.com/repos/{REPOSITORY}/actions/runs/{RUN_ID}"]["run_attempt"] = 3
        with self.assertRaises(governance.GovernanceError):
            self.collect(archive, request)

    def test_archive_requires_one_canonical_root_entry(self) -> None:
        archive = archive_bytes(member="nested/required-equivalent-ci.json")
        request, _ = fake_remote_api(archive)
        with self.assertRaises(governance.GovernanceError):
            self.collect(archive, request)


class AuthorizationTests(unittest.TestCase):
    def validate(self, value: dict[str, object]) -> dict[str, object]:
        return governance.validate_attestation(
            value,
            expected_repository=REPOSITORY,
            expected_sha=CANDIDATE_SHA,
            expected_tag=TAG,
            expected_version=VERSION,
            now=NOW,
        )

    def test_two_person_thirty_day_authorization_is_valid(self) -> None:
        result = self.validate(attestation())
        self.assertEqual(governance.DECISION, result["decision"])
        self.assertEqual("evidence-enforced", result["controls"]["required_ci_checks"])

    def test_same_reviewer_expired_or_wrong_compensation_is_rejected(self) -> None:
        values = []
        same = attestation()
        same["independent_reviewer"] = same["approved_by"]
        values.append(same)
        expired = attestation()
        expired["expires_at"] = "2026-09-23T12:00:01Z"
        values.append(expired)
        controls = attestation()
        controls["controls"]["branch_must_be_up_to_date"] = "evidence-enforced"
        values.append(controls)
        compensation = attestation()
        compensation["compensating_controls"].pop()
        values.append(compensation)
        for value in values:
            with self.subTest(value=value):
                with self.assertRaises(governance.GovernanceError):
                    self.validate(value)


class EvidenceTests(unittest.TestCase):
    def test_manual_dispatch_is_candidate_only_and_not_publication_authority(self) -> None:
        evidence = governance.build_governance_evidence(
            event="workflow_dispatch",
            repository=REPOSITORY,
            candidate_sha=CANDIDATE_SHA,
            tag=None,
            version=VERSION,
            attestation_json=None,
            remote_governance=remote_governance(),
            now=NOW,
        )
        self.assertEqual("candidate-only", evidence["publication"])
        with self.assertRaises(governance.GovernanceError):
            governance.validate_governance_evidence(
                evidence,
                expected_repository=REPOSITORY,
                expected_sha=CANDIDATE_SHA,
                expected_tag=None,
                expected_version=VERSION,
                now=NOW,
                require_approved=True,
            )

    def test_tag_push_requires_and_normalizes_authorization(self) -> None:
        evidence = governance.build_governance_evidence(
            event="push",
            repository=REPOSITORY,
            candidate_sha=CANDIDATE_SHA,
            tag=TAG,
            version=VERSION,
            attestation_json=encoded(attestation()),
            remote_governance=remote_governance(),
            now=NOW,
        )
        result = governance.validate_governance_evidence(
            evidence,
            expected_repository=REPOSITORY,
            expected_sha=CANDIDATE_SHA,
            expected_tag=TAG,
            expected_version=VERSION,
            now=NOW,
            require_approved=True,
        )
        self.assertEqual("approved", result["publication"])

    def test_stale_output_is_removed_and_success_is_atomic(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "evidence.json"
            archive = root / "aggregate.zip"
            output.write_text("stale", encoding="utf-8")
            archive.write_bytes(archive_bytes())

            def fail_collector(**_: object) -> dict[str, object]:
                raise governance.GovernanceError("injected failure")

            common = [
                "--event", "workflow_dispatch",
                "--repository", REPOSITORY,
                "--sha", CANDIDATE_SHA,
                "--version", VERSION,
                "--github-token", "test-token",
                "--required-equivalent-archive", str(archive),
                "--required-equivalent-run-id", str(RUN_ID),
                "--output", str(output),
            ]
            self.assertEqual(
                1,
                governance.main(common, now=NOW, remote_collector=fail_collector),
            )
            self.assertFalse(output.exists())

            seen: dict[str, object] = {}

            def pass_collector(**kwargs: object) -> dict[str, object]:
                seen.update(kwargs)
                return remote_governance(archive=archive.read_bytes())

            self.assertEqual(
                0,
                governance.main(common, now=NOW, remote_collector=pass_collector),
            )
            self.assertEqual(archive, seen["aggregate_archive_path"])
            parsed = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual("candidate-only", parsed["publication"])


if __name__ == "__main__":
    unittest.main()
