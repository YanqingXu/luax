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

    def test_hosted_runner_is_rejected(self):
        for name in verifier.WORKFLOWS:
            text = self.source(name)
            route = verifier.ENDURANCE if name == "nightly.yml" else verifier.LINUX
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "unsupported runner"):
                verifier.verify_workflow(name, text.replace(route, "ubuntu-24.04", 1))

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
