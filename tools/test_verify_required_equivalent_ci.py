#!/usr/bin/env python3

from __future__ import annotations

import copy
import unittest

import verify_required_equivalent_ci as verifier


class RequiredEquivalentCiTests(unittest.TestCase):
    def setUp(self) -> None:
        self.sha = "a" * 40
        self.needs = {
            name: {"result": "success", "outputs": {}}
            for name in verifier.REQUIRED_JOB_IDS
        }

    def verify(self, **overrides: object) -> dict[str, object]:
        arguments: dict[str, object] = {
            "needs": self.needs,
            "repository": "YanqingXu/luax",
            "candidate_sha": self.sha,
            "event_name": "push",
            "git_ref": "refs/heads/main",
            "ref_protected": False,
            "run_id": "123",
            "run_attempt": "1",
        }
        arguments.update(overrides)
        return verifier.verify_required_equivalent_ci(**arguments)

    def test_accepts_exact_main_push_with_all_required_jobs(self) -> None:
        evidence = self.verify()
        self.assertEqual("required-equivalent-ci", evidence["evidence_class"])
        self.assertEqual(self.sha, evidence["candidate"]["sha"])
        self.assertEqual(
            list(verifier.REQUIRED_JOB_IDS),
            [job["id"] for job in evidence["required_jobs"]],
        )
        self.assertTrue(evidence["all_required_jobs_passed"])
        self.assertFalse(evidence["controls"]["direct_push_prevention"])
        self.assertEqual(
            "evidence-only-not-branch-protection",
            evidence["controls"]["enforcement"],
        )

    def test_preserves_truthful_branch_protection_observation(self) -> None:
        evidence = self.verify(ref_protected=True)
        self.assertTrue(evidence["controls"]["branch_protection_observed"])
        self.assertTrue(evidence["controls"]["direct_push_prevention"])
        self.assertEqual(
            "github-branch-protection",
            evidence["controls"]["enforcement"],
        )

    def test_rejects_missing_required_job(self) -> None:
        needs = copy.deepcopy(self.needs)
        needs.pop(verifier.REQUIRED_JOB_IDS[0])
        with self.assertRaisesRegex(verifier.AggregateCiError, "job set mismatch"):
            self.verify(needs=needs)

    def test_rejects_extra_job(self) -> None:
        needs = copy.deepcopy(self.needs)
        needs["unexpected"] = {"result": "success", "outputs": {}}
        with self.assertRaisesRegex(verifier.AggregateCiError, "job set mismatch"):
            self.verify(needs=needs)

    def test_rejects_failed_or_skipped_job(self) -> None:
        for result in ("failure", "cancelled", "skipped", "in_progress"):
            with self.subTest(result=result):
                needs = copy.deepcopy(self.needs)
                needs[verifier.REQUIRED_JOB_IDS[0]]["result"] = result
                with self.assertRaisesRegex(
                    verifier.AggregateCiError, "required job did not succeed"
                ):
                    self.verify(needs=needs)

    def test_rejects_pull_request_or_non_main_ref(self) -> None:
        with self.assertRaisesRegex(verifier.AggregateCiError, "main push"):
            self.verify(event_name="pull_request")
        with self.assertRaisesRegex(verifier.AggregateCiError, "main push"):
            self.verify(git_ref="refs/heads/feature")

    def test_rejects_invalid_identity_or_run_number(self) -> None:
        with self.assertRaisesRegex(verifier.AggregateCiError, "full SHA"):
            self.verify(candidate_sha="abc")
        with self.assertRaisesRegex(verifier.AggregateCiError, "run ID"):
            self.verify(run_id="0")
        with self.assertRaisesRegex(verifier.AggregateCiError, "run attempt"):
            self.verify(run_attempt="x")

    def test_rejects_malformed_needs_entry(self) -> None:
        needs = copy.deepcopy(self.needs)
        needs[verifier.REQUIRED_JOB_IDS[0]] = {
            "result": "success",
            "outputs": {},
            "extra": True,
        }
        with self.assertRaisesRegex(verifier.AggregateCiError, "entry field set"):
            self.verify(needs=needs)


if __name__ == "__main__":
    unittest.main()
