#!/usr/bin/env python3
"""工作流产物证据元数据的合同测试。"""

from __future__ import annotations

import json
import io
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from datetime import datetime, timezone
from pathlib import Path
from unittest import mock

import write_workflow_evidence as evidence
import verify_release_evidence as release_evidence


NOW = datetime(2026, 7, 26, 8, 9, 10, tzinfo=timezone.utc)
CANDIDATE_SHA = "ABCDEF0123456789ABCDEF0123456789ABCDEF01"


def github_environment(kind: str = "runtime-soak-evidence") -> dict[str, str]:
    workflow, job = evidence.KIND_CONTEXT[kind]
    return {
        "GITHUB_REPOSITORY": "example/lua",
        "GITHUB_SHA": CANDIDATE_SHA,
        "GITHUB_RUN_ID": "123456",
        "GITHUB_RUN_ATTEMPT": "2",
        "GITHUB_EVENT_NAME": "workflow_dispatch",
        "GITHUB_WORKFLOW_REF": f"example/lua/.github/workflows/{workflow}@refs/heads/main",
        "GITHUB_JOB": job,
    }


class WorkflowEvidenceTests(unittest.TestCase):
    @unittest.skipUnless(os.name == "nt" and shutil.which("pwsh") and shutil.which("git"),
                         "Windows CI bootstrap requires PowerShell and Git")
    def test_windows_bootstrap_trusts_only_job_checkout_and_preserves_git_config(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as directory:
            temporary = Path(directory)
            workspace = temporary / "checkout"
            other_checkout = temporary / "other"
            environment = {
                key: value for key, value in os.environ.items()
                if not key.startswith("GIT_CONFIG_")
            }
            environment.update(
                GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=str(temporary / "empty.gitconfig"),
                GIT_CONFIG_COUNT="1", GIT_CONFIG_KEY_0="core.autocrlf", GIT_CONFIG_VALUE_0="false",
                GIT_TEST_ASSUME_DIFFERENT_OWNER="1", GITHUB_WORKSPACE=str(workspace),
                GITHUB_ENV=str(temporary / "github-env"), GITHUB_PATH=str(temporary / "github-path"),
            )
            for checkout in (workspace, other_checkout):
                subprocess.run(["git", "init", str(checkout)], env=environment,
                               check=True, capture_output=True)
            command = ["git", "-C", str(workspace), "rev-parse", "--show-toplevel"]
            rejected = subprocess.run(command, env=environment, capture_output=True, text=True)
            self.assertNotEqual(rejected.returncode, 0)
            self.assertIn("dubious ownership", rejected.stderr)

            prepared = subprocess.run(
                ["pwsh", "-NoProfile", "-File", str(repository / "tools/prepare_windows_ci.ps1")],
                env=environment, capture_output=True, text=True, errors="replace",
            )
            self.assertEqual(prepared.returncode, 0, prepared.stdout + prepared.stderr)
            exported = dict(line.split("=", 1) for line in
                            (temporary / "github-env").read_text(encoding="utf-8-sig").splitlines())
            self.assertEqual(exported["GIT_CONFIG_COUNT"], "2")
            self.assertEqual(exported["GIT_CONFIG_KEY_1"], "safe.directory")
            self.assertEqual(Path(exported["GIT_CONFIG_VALUE_1"]), workspace)
            # Model the next CI step: only GITHUB_ENV survives the child shell.
            environment.update(exported)
            accepted = subprocess.run(command, env=environment, capture_output=True, text=True)
            self.assertEqual(accepted.returncode, 0, accepted.stderr)
            preserved = subprocess.run(["git", "config", "--get", "core.autocrlf"],
                                       env=environment, capture_output=True, text=True, check=True)
            self.assertEqual(preserved.stdout.strip(), "false")
            unrelated = subprocess.run(
                ["git", "-C", str(other_checkout), "rev-parse", "--show-toplevel"],
                env=environment, capture_output=True, text=True,
            )
            self.assertNotEqual(unrelated.returncode, 0)
            self.assertIn("dubious ownership", unrelated.stderr)

    def test_windows_proxy_is_scoped_to_trusted_self_hosted_jobs(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        ci = (repository / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        trusted_event = (
            "github.event_name != 'pull_request' || "
            "github.event.pull_request.head.repo.full_name == github.repository"
        )
        proxy_jobs = set()
        for job in re.finditer(r"(?ms)^  ([\w-]+):\n(.*?)(?=^  \S|\Z)", ci):
            proxies = re.findall(r"(?m)^      (HTTPS?_PROXY): (.+)$", job.group(2))
            if not proxies:
                continue
            proxy_jobs.add(job.group(1))
            with self.subTest(job=job.group(1)):
                self.assertEqual([name for name, _ in proxies], ["HTTPS_PROXY", "HTTP_PROXY"])
                self.assertNotRegex(job.group(2), r"(?m)^      https?_proxy:")
                self.assertIn("    if: ${{ " + trusted_event + " }}\n", job.group(2))
                expected = "${{ vars.LUAX_WINDOWS_PROXY }}"
                if job.group(1) == "allocator-failure-contract":
                    expected = "${{ matrix.rid == 'windows-x64' && vars.LUAX_WINDOWS_PROXY || '' }}"
                for _, expression in proxies:
                    # Fork PRs are skipped at job level; Linux gets no Windows proxy.
                    self.assertEqual(expression, expected)
        self.assertEqual(proxy_jobs, {"windows-msbuild", "allocator-failure-contract"})

    def test_windows_tool_bootstrap_runs_between_checkout_and_configure(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        ci = (repository / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        for job in ("windows-msbuild", "allocator-failure-contract"):
            with self.subTest(job=job):
                match = re.search(rf"(?ms)^  {job}:\n(.*?)(?=^  \S|\Z)", ci)
                self.assertIsNotNone(match)
                steps = re.findall(
                    r"(?ms)^      - name: [^\n]+\n(.*?)(?=^      - name:|\Z)",
                    match.group(1),
                )
                bootstrap = [i for i, step in enumerate(steps) if "tools/prepare_windows_ci.ps1" in step]
                self.assertEqual(len(bootstrap), 1)
                index = bootstrap[0]
                self.assertLess(next(i for i, step in enumerate(steps) if "actions/checkout@" in step), index)
                self.assertLess(index, next(i for i, step in enumerate(steps) if "cmake -S . -B" in step))
                self.assertIn("shell: pwsh", steps[index])
                self.assertNotIn("continue-on-error:", steps[index])
                if job == "allocator-failure-contract":
                    self.assertIn("if: runner.os == 'Windows'", steps[index])
                else:
                    self.assertNotRegex(steps[index], r"(?m)^        if:")

    def test_ci_path_filters_preserve_documented_policy_checks(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        ci = (repository / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        # JSON policies and Markdown contract records under docs are CI inputs.
        # Keep the ignored path list explicit instead of approximating GitHub globs.
        for event in ("pull_request", "push"):
            with self.subTest(event=event):
                event_match = re.search(
                    rf"(?ms)^  {event}:\n(.*?)(?=^  \S|^\S|\Z)", ci
                )
                self.assertIsNotNone(event_match)
                event_body = event_match.group(1)
                self.assertNotRegex(event_body, r"(?m)^    paths:")
                ignored_match = re.search(
                    r"(?ms)^    paths-ignore:\n(.*?)(?=^    \S|\Z)", event_body
                )
                self.assertIsNotNone(ignored_match)
                ignored = [
                    value.strip("\"'")
                    for value in re.findall(r"(?m)^      - (.+)$", ignored_match.group(1))
                ]
                self.assertEqual(ignored, ["README.md"])

    def test_ci_ctest_commands_reject_empty_test_selection(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        ci = (repository / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        commands = []
        for run in re.finditer(r"(?m)^( +)run: (.*)$", ci):
            indent = len(run.group(1))
            body = run.group(2)
            if body in ("|", "|-", ">", ">-"):
                lines = []
                for line in ci[run.end() :].splitlines():
                    if line.strip() and len(line) - len(line.lstrip()) <= indent:
                        break
                    lines.append(line)
                separator = " " if body.startswith(">") else "\n"
                body = separator.join(lines)
                body = re.sub(r"[\\`]\s*\n", " ", body)
            commands.extend(re.findall(r"\bctest\s+[^\n]+", body))

        self.assertGreaterEqual(len(commands), 6)
        for command in commands:
            with self.subTest(command=command):
                self.assertIn("--no-tests=error", command)

    def test_ci_verifies_first_config_registration_before_building(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        ci = (repository / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        jobs = {
            "windows-msbuild": ("build", "${{ matrix.configuration }}", 1),
            "linux-cmake": ("build", None, 1),
            "linux-sanitizers": ("build", None, 1),
            "allocator-failure-contract": ("build/allocator", "Debug", 2),
            "linux-coverage": ("build/coverage", None, 1),
        }
        for job, (build_dir, config, configure_count) in jobs.items():
            with self.subTest(job=job):
                job_match = re.search(
                    rf"(?ms)^  {job}:\n(.*?)(?=^  \S|\Z)", ci
                )
                self.assertIsNotNone(job_match)
                steps = re.findall(
                    r"(?ms)^      - name: [^\n]+\n(.*?)(?=^      - name:|\Z)",
                    job_match.group(1),
                )
                configure_pattern = rf"\bcmake -S \. -B {re.escape(build_dir)}(?:\s|$)"
                configure_steps = [
                    index for index, step in enumerate(steps)
                    if re.search(configure_pattern, step)
                ]
                verification_steps = [
                    index for index, step in enumerate(steps)
                    if "tools/verify_ctest_registration.py" in step
                ]
                build_steps = [
                    index for index, step in enumerate(steps)
                    if re.search(rf"\bcmake --build {re.escape(build_dir)}(?:\s|$)", step)
                ]
                self.assertEqual(len(configure_steps), 1)
                self.assertEqual(len(verification_steps), 1)
                self.assertTrue(build_steps)
                configure_index = configure_steps[0]
                verification_index = verification_steps[0]
                self.assertLess(configure_index, verification_index)
                self.assertLess(verification_index, build_steps[0])
                # The allocator job has one configure per OS branch; other jobs
                # configure once so a warm cache cannot mask missing registrations.
                self.assertEqual(
                    len(re.findall(configure_pattern, steps[configure_index])),
                    configure_count,
                )
                verification = steps[verification_index]
                self.assertIn("--require-testing", verification)
                self.assertRegex(verification, rf"--build-dir {re.escape(build_dir)}(?:\s|$)")
                self.assertNotRegex(verification, r"(?m)^        (?:if|continue-on-error):")
                if config is not None:
                    self.assertIn(f"--config {config}", verification)

    def test_deleted_debugger_build_mode_is_absent(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        ci = (repository / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        nightly = (repository / ".github/workflows/nightly.yml").read_text(encoding="utf-8")
        release = (repository / ".github/workflows/release.yml").read_text(encoding="utf-8")

        ci_allocator = ci[ci.index("  allocator-failure-contract:") : ci.index("  linux-fuzzers:")]
        for workflow in (ci, nightly, release):
            self.assertNotIn("LUA_CPP_BUILD_DEBUGGER", workflow)
        self.assertIn('cmake -S . -B build/allocator -G "Visual Studio 18 2026" -A x64', ci_allocator)
        self.assertIn("luax_memory_resource_contract", ci_allocator)

    def test_fuzz_target_policy_matches_workflows_cmake_and_release_verifier(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        expected = evidence.LONG_FUZZ_TARGETS
        self.assertEqual(expected, release_evidence.EXPECTED_FUZZ_TARGETS)

        cmake = (repository / "CMakeLists.txt").read_text(encoding="utf-8")
        cmake_base = re.search(r"set\(LUA_FUZZ_TARGETS ([^)]+)\)", cmake)
        self.assertIsNotNone(cmake_base)
        cmake_targets = tuple(cmake_base.group(1).split())
        self.assertEqual(cmake_targets, expected)

        for relative_path in (".github/workflows/ci.yml", ".github/workflows/nightly.yml"):
            workflow = (repository / relative_path).read_text(encoding="utf-8")
            shell_match = re.search(r"targets=\(([^)]+)\)", workflow)
            self.assertIsNotNone(shell_match, relative_path)
            self.assertEqual(tuple(shell_match.group(1).split()), expected, relative_path)
            for target in expected:
                self.assertIn(f"fuzz_{target}", workflow, relative_path)

        nightly = (repository / ".github/workflows/nightly.yml").read_text(encoding="utf-8")
        metadata_match = re.search(r"--parameter 'fuzz_targets=(\[[^']+\])'", nightly)
        self.assertIsNotNone(metadata_match)
        self.assertEqual(tuple(json.loads(metadata_match.group(1))), expected)

        checklist = (repository / "docs/release/release-checklist.md").read_text(encoding="utf-8")
        for target in expected:
            self.assertIn(f"`{target}`", checklist)

    def test_nightly_long_fuzz_timeout_covers_the_maximum_campaign(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        nightly = (repository / ".github/workflows/nightly.yml").read_text(encoding="utf-8")
        long_fuzz = nightly[nightly.index("  long-fuzz:") :]

        timeout_match = re.search(r"^    timeout-minutes: (\d+)$", long_fuzz, re.MULTILINE)
        maximum_match = re.search(
            r"FUZZ_SECONDS_PER_TARGET <= (\d+)", long_fuzz
        )
        targets_match = re.search(r"targets=\(([^)]+)\)", long_fuzz)
        input_block = nightly[
            nightly.index("      fuzz_seconds_per_target:") :
            nightly.index("\npermissions:")
        ]
        default_match = re.search(r'^        default: "(\d+)"$', input_block, re.MULTILINE)

        self.assertIsNotNone(timeout_match)
        self.assertIsNotNone(maximum_match)
        self.assertIsNotNone(targets_match)
        self.assertIsNotNone(default_match)

        timeout_seconds = int(timeout_match.group(1)) * 60
        maximum_seconds_per_target = int(maximum_match.group(1))
        targets = tuple(targets_match.group(1).split())
        setup_and_upload_budget_seconds = 30 * 60

        self.assertEqual(int(default_match.group(1)), 600)
        self.assertEqual(maximum_seconds_per_target, 1200)
        self.assertEqual(targets, evidence.LONG_FUZZ_TARGETS)
        self.assertGreater(
            timeout_seconds,
            len(targets) * maximum_seconds_per_target + setup_and_upload_budget_seconds,
        )
        self.assertEqual(
            release_evidence.TIMED_JOB_STEPS["Long sanitizer fuzz"][1],
            len(targets) * 600,
        )

    def test_nightly_runtime_soak_is_exact_24_hour_self_hosted_campaign(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        nightly = (repository / ".github/workflows/nightly.yml").read_text(encoding="utf-8")
        runtime_soak = nightly[nightly.index("  runtime-soak:") :]
        input_block = nightly[
            nightly.index("      soak_minutes:") : nightly.index("\npermissions:")
        ]

        default_match = re.search(r'^        default: "(\d+)"$', input_block, re.MULTILINE)
        timeout_match = re.search(
            r"^    timeout-minutes: (\d+)$",
            runtime_soak,
            re.MULTILINE,
        )
        self.assertIsNotNone(default_match)
        self.assertIsNotNone(timeout_match)
        self.assertEqual(
            int(default_match.group(1)),
            evidence.MINIMUM_RUNTIME_SOAK_MINUTES,
        )
        self.assertEqual(
            evidence.MINIMUM_RUNTIME_SOAK_MINUTES,
            release_evidence.MINIMUM_RUNTIME_SOAK_MINUTES,
        )
        self.assertGreater(
            int(timeout_match.group(1)),
            evidence.MINIMUM_RUNTIME_SOAK_MINUTES,
        )
        self.assertIn(
            "runs-on: [self-hosted, Linux, X64, luax-endurance]",
            runtime_soak,
        )
        self.assertIn(
            "if: ${{ github.event_name == 'schedule' || inputs.run_runtime_soak }}",
            runtime_soak,
        )
        self.assertIn("((SOAK_MINUTES == 1440))", runtime_soak)
        self.assertIn("--duration-seconds \"$((SOAK_MINUTES * 60))\"", runtime_soak)
        self.assertIn("--parameter soak_minutes=$SOAK_MINUTES", runtime_soak)
        self.assertIn("name: runtime-soak-evidence", runtime_soak)
        self.assertNotIn("native_module", runtime_soak)
        self.assertEqual(
            release_evidence.TIMED_JOB_STEPS["Luax 24-hour candidate soak"][1],
            24 * 60 * 60,
        )

    def test_nightly_manual_fuzz_only_switch_defaults_to_full_release_evidence(self) -> None:
        repository = Path(__file__).resolve().parents[1]
        nightly = (repository / ".github/workflows/nightly.yml").read_text(encoding="utf-8")
        input_block = nightly[
            nightly.index("      run_runtime_soak:") : nightly.index("\npermissions:")
        ]

        self.assertIn(
            "description: Run the 24-hour soak (required for release evidence)",
            input_block,
        )
        self.assertRegex(input_block, r"(?m)^        type: boolean$")
        self.assertRegex(input_block, r"(?m)^        default: true$")

    def test_builds_exact_sha_payload(self) -> None:
        payload = evidence.build_evidence(
            "runtime-soak-evidence",
            {"soak_minutes": 24 * 60},
            github_environment(),
            now=NOW,
        )

        self.assertEqual(
            payload,
            {
                "schema": "lua-cpp.workflow-evidence/v1",
                "kind": "runtime-soak-evidence",
                "repository": "example/lua",
                "candidate_sha": CANDIDATE_SHA.lower(),
                "run_id": 123456,
                "run_attempt": 2,
                "event": "workflow_dispatch",
                "workflow_ref": "example/lua/.github/workflows/nightly.yml@refs/heads/main",
                "job": "runtime-soak",
                "result": "passed",
                "created_at": "2026-07-26T08:09:10Z",
                "parameters": {"soak_minutes": 24 * 60},
            },
        )

    def test_parses_json_parameters_and_rejects_duplicate_keys(self) -> None:
        parameters = evidence.parse_parameters(
            [
                "fuzz_seconds_per_target=600",
                'fuzz_targets=["undump","bytecode_verifier","parser","stdlib_numeric_arguments",'
                '"gc_lifecycle","bundle_loader"]',
            ]
        )
        self.assertEqual(parameters["fuzz_seconds_per_target"], 600)
        self.assertEqual(parameters["fuzz_targets"], list(evidence.LONG_FUZZ_TARGETS))

        with self.assertRaisesRegex(evidence.EvidenceError, "duplicate parameter key"):
            evidence.parse_parameters(["duration=10", "duration=20"])

    def test_rejects_invalid_parameter_syntax_and_json(self) -> None:
        invalid_items = (
            ["missing-separator"],
            ["Uppercase=1"],
            ["empty="],
            ["value=not-json"],
            ['value={"key":1,"key":2}'],
        )
        for items in invalid_items:
            with self.subTest(items=items), self.assertRaises(evidence.EvidenceError):
                evidence.parse_parameters(items)

    def test_rejects_every_missing_github_field(self) -> None:
        parameters = {"soak_minutes": 24 * 60}
        for field in github_environment():
            environment = github_environment()
            del environment[field]
            with self.subTest(field=field), self.assertRaisesRegex(
                evidence.EvidenceError,
                field,
            ):
                evidence.build_evidence(
                    "runtime-soak-evidence",
                    parameters,
                    environment,
                    now=NOW,
                )

    def test_rejects_invalid_sha_and_run_identity(self) -> None:
        cases = {
            "GITHUB_SHA": ("f" * 39, "not-hex-" + "0" * 32),
            "GITHUB_RUN_ID": ("0", "-1", "1.5"),
            "GITHUB_RUN_ATTEMPT": ("0", "attempt-two"),
            "GITHUB_EVENT_NAME": ("workflow dispatch", " push"),
            "GITHUB_JOB": ("runtime soak", ""),
        }
        parameters = {"soak_minutes": 24 * 60}
        for field, invalid_values in cases.items():
            for invalid_value in invalid_values:
                environment = github_environment()
                environment[field] = invalid_value
                with self.subTest(field=field, value=invalid_value), self.assertRaises(
                    evidence.EvidenceError
                ):
                    evidence.build_evidence(
                        "runtime-soak-evidence",
                        parameters,
                        environment,
                        now=NOW,
                    )

    def test_rejects_foreign_or_malformed_workflow_ref(self) -> None:
        parameters = {"soak_minutes": 24 * 60}
        for workflow_ref in (
            "other/lua/.github/workflows/nightly.yml@refs/heads/main",
            "example/lua/nightly.yml@refs/heads/main",
            "example/lua/.github/workflows/nightly.yml",
            "example/lua/.github/workflows/nightly.yml@refs/heads/main with-space",
        ):
            environment = github_environment()
            environment["GITHUB_WORKFLOW_REF"] = workflow_ref
            with self.subTest(workflow_ref=workflow_ref), self.assertRaises(
                evidence.EvidenceError
            ):
                evidence.build_evidence(
                    "runtime-soak-evidence",
                    parameters,
                    environment,
                    now=NOW,
                )

    def test_runtime_soak_requires_candidate_duration_parameter(self) -> None:
        valid = {"soak_minutes": 24 * 60}
        invalid_parameters = (
            {},
            {"soak_minutes": 24 * 60 - 1},
            {"soak_minutes": "1440"},
            {"soak_minutes": True},
            {"soak_minutes": 24 * 60, "extra": 1},
        )
        for parameters in invalid_parameters:
            with self.subTest(parameters=parameters), self.assertRaises(
                evidence.EvidenceError
            ):
                evidence.build_evidence(
                    "runtime-soak-evidence",
                    parameters,
                    github_environment(),
                    now=NOW,
                )

        payload = evidence.build_evidence(
            "runtime-soak-evidence",
            valid,
            github_environment(),
            now=NOW,
        )
        self.assertEqual(payload["parameters"], valid)

    def test_long_fuzz_requires_duration_and_exact_targets(self) -> None:
        valid = {
            "fuzz_seconds_per_target": 600,
            "fuzz_targets": list(evidence.LONG_FUZZ_TARGETS),
        }
        invalid_parameters = (
            {"fuzz_targets": list(evidence.LONG_FUZZ_TARGETS)},
            {
                "fuzz_seconds_per_target": 0,
                "fuzz_targets": list(evidence.LONG_FUZZ_TARGETS),
            },
            {
                "fuzz_seconds_per_target": 600,
                "fuzz_targets": list(evidence.LONG_FUZZ_TARGETS[:3]),
            },
            {
                "fuzz_seconds_per_target": 600,
                "fuzz_targets": ["undump"] * len(evidence.LONG_FUZZ_TARGETS),
            },
            {
                "fuzz_seconds_per_target": 600,
                "fuzz_targets": list(evidence.LONG_FUZZ_TARGETS),
                "extra": 1,
            },
        )
        for parameters in invalid_parameters:
            with self.subTest(parameters=parameters), self.assertRaises(
                evidence.EvidenceError
            ):
                evidence.build_evidence(
                    "long-fuzz-evidence",
                    parameters,
                    github_environment("long-fuzz-evidence"),
                    now=NOW,
                )

        payload = evidence.build_evidence(
            "long-fuzz-evidence",
            valid,
            github_environment("long-fuzz-evidence"),
            now=NOW,
        )
        self.assertEqual(payload["parameters"], valid)

    def test_rejects_unsupported_kind_and_non_finite_json(self) -> None:
        with self.assertRaisesRegex(evidence.EvidenceError, "unsupported"):
            evidence.build_evidence(
                "unknown-kind",
                {},
                github_environment(),
                now=NOW,
            )
        with self.assertRaisesRegex(evidence.EvidenceError, "finite JSON"):
            evidence.build_evidence(
                "component-coverage",
                {"ratio": float("nan")},
                github_environment("component-coverage"),
                now=NOW,
            )

    def test_rejects_kind_from_wrong_workflow_or_job(self) -> None:
        environment = github_environment("component-coverage")
        environment["GITHUB_JOB"] = "linux-runtime-benchmark"
        with self.assertRaisesRegex(evidence.EvidenceError, "job linux-coverage"):
            evidence.build_evidence(
                "component-coverage",
                {},
                environment,
                now=NOW,
            )

        environment = github_environment("component-coverage")
        environment["GITHUB_WORKFLOW_REF"] = (
            "example/lua/.github/workflows/nightly.yml@refs/heads/main"
        )
        with self.assertRaisesRegex(evidence.EvidenceError, "ci.yml"):
            evidence.build_evidence(
                "component-coverage",
                {},
                environment,
                now=NOW,
            )

    def test_ci_artifacts_reject_nonempty_parameters(self) -> None:
        for kind in ("component-coverage", "runtime-benchmark-evidence"):
            with self.subTest(kind=kind), self.assertRaisesRegex(
                evidence.EvidenceError,
                "parameters must be empty",
            ):
                evidence.build_evidence(
                    kind,
                    {"unexpected": 1},
                    github_environment(kind),
                    now=NOW,
                )

    def test_atomic_write_uses_required_basename_and_replaces_payload(self) -> None:
        payload = evidence.build_evidence(
            "component-coverage",
            {},
            github_environment("component-coverage"),
            now=NOW,
        )
        with tempfile.TemporaryDirectory() as temporary_directory:
            root = Path(temporary_directory)
            output = root / evidence.EVIDENCE_BASENAME
            output.write_text("stale", encoding="utf-8")

            evidence.atomic_write_json(output, payload)

            self.assertEqual(json.loads(output.read_text(encoding="utf-8")), payload)
            self.assertEqual(
                list(root.glob(f".{evidence.EVIDENCE_BASENAME}.*.tmp")),
                [],
            )
            with self.assertRaisesRegex(evidence.EvidenceError, "basename"):
                evidence.atomic_write_json(root / "wrong-name.json", payload)

    def test_atomic_write_preserves_existing_file_when_replace_fails(self) -> None:
        payload = evidence.build_evidence(
            "runtime-benchmark-evidence",
            {},
            github_environment("runtime-benchmark-evidence"),
            now=NOW,
        )
        with tempfile.TemporaryDirectory() as temporary_directory:
            root = Path(temporary_directory)
            output = root / evidence.EVIDENCE_BASENAME
            output.write_text("original", encoding="utf-8")

            with mock.patch.object(evidence.os, "replace", side_effect=OSError("replace failed")):
                with self.assertRaisesRegex(OSError, "replace failed"):
                    evidence.atomic_write_json(output, payload)

            self.assertEqual(output.read_text(encoding="utf-8"), "original")
            self.assertEqual(
                list(root.glob(f".{evidence.EVIDENCE_BASENAME}.*.tmp")),
                [],
            )

    def test_main_does_not_replace_output_after_validation_failure(self) -> None:
        with tempfile.TemporaryDirectory() as temporary_directory:
            output = Path(temporary_directory) / evidence.EVIDENCE_BASENAME
            output.write_text("original", encoding="utf-8")
            environment = github_environment()
            environment["GITHUB_SHA"] = "bad"

            stderr = io.StringIO()
            with redirect_stderr(stderr):
                exit_code = evidence.main(
                    [
                        "--kind",
                        "component-coverage",
                        "--output",
                        str(output),
                    ],
                    environment=environment,
                )

            self.assertEqual(exit_code, 2)
            self.assertIn("GITHUB_SHA", stderr.getvalue())
            self.assertEqual(output.read_text(encoding="utf-8"), "original")

    def test_main_writes_typed_long_fuzz_payload(self) -> None:
        with tempfile.TemporaryDirectory() as temporary_directory:
            output = Path(temporary_directory) / evidence.EVIDENCE_BASENAME
            stdout = io.StringIO()
            with redirect_stdout(stdout):
                exit_code = evidence.main(
                    [
                        "--kind",
                        "long-fuzz-evidence",
                        "--output",
                        str(output),
                        "--parameter",
                        "fuzz_seconds_per_target=600",
                        "--parameter",
                        'fuzz_targets=["undump","bytecode_verifier","parser",'
                        '"stdlib_numeric_arguments","gc_lifecycle","bundle_loader"]',
                    ],
                    environment=github_environment("long-fuzz-evidence"),
                )

            self.assertEqual(exit_code, 0)
            payload = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual(payload["kind"], "long-fuzz-evidence")
            self.assertEqual(payload["parameters"]["fuzz_seconds_per_target"], 600)
            self.assertEqual(
                payload["parameters"]["fuzz_targets"],
                list(evidence.LONG_FUZZ_TARGETS),
            )


if __name__ == "__main__":
    unittest.main()
