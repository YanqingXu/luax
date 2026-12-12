from pathlib import Path
import unittest

import verify_local_ci as verifier
from verify_release_governance import REQUIRED_JOB_IDS as GOVERNANCE_JOB_IDS


class LocalCiTests(unittest.TestCase):
    root = Path(__file__).resolve().parents[1]

    def source(self, name="ci.yml"):
        return (self.root / ".github/workflows" / name).read_text(encoding="utf-8")

    def test_current_workflows(self):
        verifier.verify_repository(self.root)
        self.assertEqual(verifier.REQUIRED_JOB_IDS, GOVERNANCE_JOB_IDS)

    def test_runner_pools_cannot_be_swapped(self):
        for name, current, wrong in (
            ("ci.yml", verifier.HOSTED_WINDOWS, verifier.WINDOWS),
            ("ci.yml", verifier.HOSTED_LINUX, verifier.LINUX),
            ("nightly.yml", verifier.HOSTED_LINUX, verifier.ENDURANCE),
            ("nightly.yml", verifier.ENDURANCE, verifier.HOSTED_LINUX),
            ("release.yml", verifier.LINUX, verifier.HOSTED_LINUX),
            ("rc-observation.yml", verifier.LINUX, verifier.HOSTED_LINUX),
        ):
            text = self.source(name).replace(f"runs-on: {current}", f"runs-on: {wrong}", 1)
            with self.subTest(name=name, route=wrong), self.assertRaisesRegex(ValueError, "unsupported runner"):
                verifier.verify_workflow(name, text)

    def test_allocator_and_release_matrices_stay_separate(self):
        for name, current, wrong in (
            ("ci.yml", verifier.HOSTED_LINUX, verifier.LINUX),
            ("release.yml", verifier.WINDOWS, verifier.HOSTED_WINDOWS),
        ):
            text = self.source(name).replace(f"runner: {current}", f"runner: {wrong}", 1)
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "runner matrix"):
                verifier.verify_workflow(name, text)

    def test_nightly_requires_both_jobs(self):
        with self.assertRaisesRegex(ValueError, "required job set"):
            verifier.verify_workflow("nightly.yml", self.source("nightly.yml").split("  runtime-soak:")[0])

    def test_hosted_and_local_linux_preparation_are_separate(self):
        ci = self.source()
        fuzz, soak = self.source("nightly.yml").split("  runtime-soak:")
        for text in (ci, fuzz):
            self.assertIn("bash tools/prepare_hosted_linux_ci.sh", text)
            self.assertNotIn("bash tools/prepare_linux_ci.sh", text)
        for text in (soak, self.source("release.yml")):
            self.assertIn("bash tools/prepare_linux_ci.sh", text)
            self.assertNotIn("bash tools/prepare_hosted_linux_ci.sh", text)

    def test_retired_platform_in_matrix_is_rejected(self):
        text = self.source("release.yml").replace(verifier.WINDOWS, "[self-hosted, macOS, ARM64]", 1)
        with self.assertRaisesRegex(ValueError, "runner matrix"):
            verifier.verify_workflow("release.yml", text)

    def test_endurance_cannot_occupy_short_ci_queue(self):
        text = self.source("nightly.yml").replace(verifier.ENDURANCE, verifier.LINUX, 1)
        with self.assertRaisesRegex(ValueError, "unsupported runner"):
            verifier.verify_workflow("nightly.yml", text)

    def test_untrusted_fork_guard_is_required(self):
        text = self.source().replace(f"    if: {verifier.TRUSTED}\n", "", 1)
        with self.assertRaisesRegex(ValueError, "external fork"):
            verifier.verify_workflow("ci.yml", text)

    def test_removed_required_job_cannot_be_silently_skipped(self):
        text = self.source().replace("      - linux-sanitizers\n", "", 1)
        with self.assertRaisesRegex(ValueError, "aggregate needs"):
            verifier.verify_workflow("ci.yml", text)


if __name__ == "__main__":
    unittest.main()
