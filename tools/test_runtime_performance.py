from __future__ import annotations

import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

import compare_runtime_performance as verifier
import run_runtime_performance as runner


BASE = "a" * 40
HEAD = "b" * 40


def report(revision: str, vm: float = 100, host: float = 200) -> dict:
    values = {"compiler_compile_ns": 300, "vm_integer_loop_ns": vm,
              "host_typed_call_ns": host, "gc_table_churn_ns": 400}
    return {
        "schemaVersion": 1, "success": True, "runtime": "Luax", "sourceRevision": revision,
        "compiler": "GCC 14.2.0", "os": "Linux", "samples": 31, "iterationsPerSample": 10000,
        "distributions": [{"name": name, "unit": unit, "raw": [values[name]] * 31,
                           "p50": values[name], "p95": values[name], "p99": values[name],
                           "min": values[name], "max": values[name]} for name, unit in verifier.LAYERS.items()],
        "throughput": {"vmOperationsPerSecondP50": 1e9 / vm, "hostCallsPerSecondP50": 1e9 / host,
                       "gcAllocationsPerSecondP50": 1e9 / 400},
        "memory": {"hardLimitBytes": 64 * 1024 * 1024, "peakHeapBytes": 8192, "liveHeapBytes": 4096,
                   "hardLimitRejections": 0, "successfulAllocations": 1000},
        "work": {"completedHostCalls": 310000, "completedGcCycles": 20, "gcWorkUnits": 500},
    }


def environment(start: float, end: float) -> dict:
    duration = end - start
    return {"qualified": True, "blockers": [], "monitorErrors": [], "durationSeconds": duration,
            "childCpuSeconds": duration, "linuxCpuTotalSeconds": duration * 20,
            "linuxCpuBusySeconds": duration, "linuxExternalCpuPercent": 0,
            "hostBusySeconds": duration, "hostLogicalCpuCount": 20, "hostExternalCpuPercent": 0,
            "hostSamples": [{"start": start, "end": end, "busySeconds": duration,
                             "totalSeconds": duration * 20, "cpuPercent": 5, "blockers": []}]}


class IdleQualificationTests(unittest.TestCase):
    def wait_with_samples(self, samples, *, lag=0):
        started = 100
        clock = started

        def sleep(seconds):
            nonlocal clock
            clock += seconds

        def read_host(_path):
            available = [s for s in samples if s["end"] <= clock - lag]
            return {"updatedAtUnix": available[-1]["end"], "samples": available}

        with (patch.object(runner.time, "sleep", sleep),
              patch.object(runner.time, "time", lambda: clock),
              patch.object(runner.time, "monotonic", lambda: clock - started),
              patch.object(runner, "cpu_times", lambda: (clock, 0)),
              patch.object(runner, "blockers", list),
              patch.object(runner, "read_host", read_host)):
            return runner.wait_idle(Path("host.json"), seconds=6, timeout=20)

    def samples(self):
        return [{"start": end - 1, "end": end, "cpuPercent": 0, "blockers": []}
                for end in range(101, 121)]

    def test_idle_checks_cpu_and_blockers_between_polls(self):
        for busy in ({"cpuPercent": 100}, {"blockers": [{"name": "cl.exe"}]}):
            with self.subTest(busy=busy):
                samples = self.samples()
                for sample in samples[::2]:
                    sample.update(busy)
                with self.assertRaisesRegex(runner.EvidenceError, "did not remain idle"):
                    self.wait_with_samples(samples)

    def test_idle_restarts_after_gap_in_host_history(self):
        samples = [s for s in self.samples() if s["end"] != 105]
        result = self.wait_with_samples(samples)
        records = {record["at"]: record for record in result["records"]}
        self.assertFalse(records[106]["qualified"])
        self.assertEqual(result["records"][-1]["at"], 114)

    def test_idle_waits_until_host_samples_cover_the_quiet_period(self):
        result = self.wait_with_samples(self.samples(), lag=1)
        self.assertEqual(result["records"][-1]["at"], 110)


class PerformanceEvidenceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        workload = b"fixed benchmark workload\n"
        (self.root / "benchmark-workload.cpp").write_bytes(workload)
        workload_hash = hashlib.sha256(workload).hexdigest()
        self.manifest = {"schema": verifier.RUN_SCHEMA, "status": "collected", "baseSha": BASE, "headSha": HEAD,
                         "samples": 31, "iterationsPerSample": 10000,
                         "machine": {"system": "Linux", "hostname": "same-host", "compilerVersion": "g++ 14.2.0", "wsl": True},
                         "benchmarkSourceSha256": {"base": workload_hash, "head": workload_hash}, "executions": []}
        for index, (pair, revision) in enumerate(verifier.execution_order()):
            filename = f"{revision}-{pair}.json"
            start, end = 1_700_000_000 + index * 20, 1_700_000_010 + index * 20
            self.manifest["executions"].append({"pair": pair, "revision": revision, "file": filename,
                "exitCode": 0, "startedAtUnix": start, "finishedAtUnix": end, "environment": environment(start, end)})
            self.write_report(filename, report(BASE if revision == "base" else HEAD))
        self.save_manifest()

    def save_manifest(self) -> None:
        (self.root / "run.json").write_text(json.dumps(self.manifest), encoding="utf-8")

    def write_report(self, name: str, value: dict) -> None:
        payload = json.dumps(value).encode()
        (self.root / name).write_bytes(payload)
        entry = next(item for item in self.manifest["executions"] if item["file"] == name)
        entry.update(sha256=hashlib.sha256(payload).hexdigest(), bytes=len(payload))

    def rejected(self, text: str) -> None:
        self.save_manifest()
        with self.assertRaisesRegex(verifier.EvidenceError, text):
            verifier.compare(self.root)

    def test_five_pairs_pass_and_outputs_cannot_be_replaced(self) -> None:
        result = verifier.write_comparison(self.root)
        self.assertEqual(result["status"], "passed")
        self.assertEqual(result["metrics"]["language_throughput_ops_per_second"]["baseMedian"], 10_000_000)
        before = (self.root / "comparison.json").read_bytes()
        with self.assertRaisesRegex(verifier.EvidenceError, "already exist"):
            verifier.write_comparison(self.root)
        self.assertEqual((self.root / "comparison.json").read_bytes(), before)

    def test_regression_is_retained_instead_of_rejected_or_hidden(self) -> None:
        for pair in range(1, 6):
            self.write_report(f"head-{pair}.json", report(HEAD, vm=125, host=250))
        self.save_manifest()
        result = verifier.write_comparison(self.root)
        self.assertEqual(result["status"], "regressed")
        self.assertEqual(set(result["failures"]), set(verifier.GATES))
        self.assertAlmostEqual(result["metrics"]["language_throughput_ops_per_second"]["effectiveRegressionRatio"], .2)
        self.assertAlmostEqual(result["metrics"]["host_call_p99_nanoseconds"]["effectiveRegressionRatio"], .25)
        self.assertTrue((self.root / "report.md").is_file())

    def test_median_of_paired_regressions_not_ratio_of_medians(self) -> None:
        for pair, base_vm in enumerate((10, 100, 1000, 10000, 100000), 1):
            self.write_report(f"base-{pair}.json", report(BASE, vm=base_vm))
            self.write_report(f"head-{pair}.json", report(HEAD, vm=base_vm * (2 if pair == 1 else 1)))
        self.save_manifest()
        metric = verifier.compare(self.root)["metrics"]["language_throughput_ops_per_second"]
        self.assertEqual(metric["pairedRegressionRatios"], [.5, 0, 0, 0, 0])
        self.assertEqual(metric["effectiveRegressionRatio"], 0)
        self.assertTrue(metric["passed"])

    def test_threshold_boundary_and_improvement(self) -> None:
        for pair in range(1, 6):
            self.write_report(f"head-{pair}.json", report(HEAD, vm=100 / .9, host=230))
        self.save_manifest()
        self.assertEqual(verifier.compare(self.root)["status"], "passed")
        for pair in range(1, 6):
            self.write_report(f"head-{pair}.json", report(HEAD, vm=50, host=100))
        self.save_manifest()
        result = verifier.compare(self.root)
        self.assertEqual(result["metrics"]["language_throughput_ops_per_second"]["effectiveRegressionRatio"], -1)

    def test_raw_digest_tampering(self) -> None:
        (self.root / "head-1.json").write_text("{}")
        self.rejected("digest/size mismatch")

    def test_rehashed_false_percentile_is_rejected(self) -> None:
        value = report(HEAD)
        value["distributions"][0]["p95"] = 999
        self.write_report("head-1.json", value)
        self.rejected("summary differs")

    def test_all_layers_recomputed_with_nearest_rank(self) -> None:
        value = report(HEAD)
        entry = value["distributions"][0]
        entry.update(raw=list(range(1, 32)), p50=16, p95=30, p99=31, min=1, max=31)
        result = verifier.validate_report(value, HEAD, "rank")
        self.assertEqual(result["layers"]["compiler_compile_ns"]["p95"], 30)

    def test_duplicate_layers_cannot_hide_missing_layer(self) -> None:
        value = report(HEAD)
        value["distributions"][3] = copy.deepcopy(value["distributions"][0])
        self.write_report("head-1.json", value)
        self.rejected("duplicate layer")

    def test_wrong_revision_toolchain_or_workload(self) -> None:
        for key, value, error in (("sourceRevision", BASE, "revision mismatch"),
                                  ("compiler", "Clang 18", "compiler, OS, or workload"),
                                  ("iterationsPerSample", 9999, "integer >= 10000"),
                                  ("samples", 30, "integer >= 31"), ("os", "Windows", "Linux comparison")):
            with self.subTest(key=key):
                raw = report(HEAD)
                raw[key] = value
                self.write_report("head-1.json", raw)
                self.rejected(error)

    def test_resource_and_work_invariants(self) -> None:
        mutations = (("memory", "hardLimitBytes", 2**63), ("memory", "peakHeapBytes", 65 * 1024 * 1024),
                     ("memory", "hardLimitRejections", 1), ("memory", "successfulAllocations", False),
                     ("work", "completedHostCalls", 1), ("work", "completedGcCycles", 0))
        for section, key, value in mutations:
            with self.subTest(key=key):
                raw = report(HEAD)
                raw[section][key] = value
                with self.assertRaises(verifier.EvidenceError):
                    verifier.validate_report(raw, HEAD, "invalid resource")

    def test_nonfinite_and_boolean_samples_rejected(self) -> None:
        for bad in (True, 0, -1, float("nan"), float("inf")):
            with self.subTest(bad=bad):
                raw = report(HEAD)
                raw["distributions"][0]["raw"][0] = bad
                with self.assertRaises(verifier.EvidenceError):
                    verifier.validate_report(raw, HEAD, "bad sample")

    def test_duplicate_json_keys_and_nonfinite_constants_rejected(self) -> None:
        for raw in (b'{"success":false,"success":true}', b'{"value":NaN}', b'{"value":Infinity}'):
            with self.assertRaises(verifier.EvidenceError):
                verifier.parse_json(raw, "untrusted")

    def test_missing_pair_or_non_alternating_order(self) -> None:
        original = copy.deepcopy(self.manifest)
        self.manifest["executions"].pop()
        self.rejected("five paired runs")
        self.manifest = original
        self.manifest["executions"][2:4] = reversed(self.manifest["executions"][2:4])
        self.rejected("execution order")

    def test_extra_attempts_cannot_be_discarded(self) -> None:
        (self.root / "head-6.json").write_text(json.dumps(report(HEAD)))
        self.rejected("extra attempts")

    def test_archived_workload_must_match_both_builds(self) -> None:
        (self.root / "benchmark-workload.cpp").write_text("changed workload")
        self.rejected("workload digest")

    def test_overlapping_runs_and_failed_processes_rejected(self) -> None:
        original = copy.deepcopy(self.manifest)
        self.manifest["executions"][1]["startedAtUnix"] = self.manifest["executions"][0]["startedAtUnix"]
        self.rejected("overlap")
        self.manifest = original
        self.manifest["executions"][1]["exitCode"] = 70
        self.rejected("exit successfully")

    def test_mismatched_workload_source_rejected(self) -> None:
        self.manifest["benchmarkSourceSha256"]["head"] = "e" * 64
        self.rejected("workload source differs")

    def test_cpu_load_recomputed_and_concurrent_build_rejected(self) -> None:
        original = copy.deepcopy(self.manifest)
        self.manifest["executions"][0]["environment"]["linuxExternalCpuPercent"] = 1
        self.rejected("summary differs")
        self.manifest = copy.deepcopy(original)
        env = self.manifest["executions"][0]["environment"]
        env.update(linuxCpuBusySeconds=20, linuxExternalCpuPercent=5)
        self.rejected("concurrent Linux load")
        self.manifest = original
        self.manifest["executions"][0]["environment"]["blockers"] = [{"pid": 123, "name": "ninja"}]
        self.rejected("not qualified")

    def test_windows_load_gap_cannot_pass(self) -> None:
        env = self.manifest["executions"][0]["environment"]
        env["hostSamples"][0]["start"] += 2
        self.rejected("monitoring gap")

    def test_child_cpu_cannot_hide_concurrent_work(self) -> None:
        self.manifest["executions"][0]["environment"]["childCpuSeconds"] = 1000
        self.rejected("single-CPU affinity")

    def test_absolute_report_paths_rejected(self) -> None:
        self.manifest["executions"][0]["file"] = "../base-1.json"
        self.rejected("filename mismatch")

    def test_host_monitor_staleness_and_coverage(self) -> None:
        path = self.root / "host.json"
        value = {"schema": "luax.windows-performance-host/v1", "updatedAtUnix": time.time() - 100,
                 "logicalCpuCount": 20, "samples": [{"start": 10, "end": 12, "busySeconds": 4}]}
        path.write_text(json.dumps(value))
        with self.assertRaisesRegex(verifier.EvidenceError, "stale"):
            runner.read_host(path)
        value["updatedAtUnix"] = time.time()
        value["samples"][-1]["end"] = value["updatedAtUnix"]
        value["samples"][-1]["start"] = value["updatedAtUnix"] - 2
        path.write_text(json.dumps(value))
        payload = runner.read_host(path)
        sample_end = value["updatedAtUnix"]
        self.assertEqual(runner.host_window(payload, sample_end - 1.5, sample_end - .5)[0], 2)
        with self.assertRaisesRegex(verifier.EvidenceError, "cover"):
            runner.host_window(payload, sample_end - 3, sample_end)

    def archive_fixture(self) -> dict:
        verifier.write_comparison(self.root)
        runner.progress(self.root, "complete", result="passed")
        runner.write_json_new(self.root / "idle-before-warmup.json", {"quietSeconds": 60})
        provenance = {}
        tools_dir = self.root / "collector-tools"
        tools_dir.mkdir()
        for name in ("compare_runtime_performance.py", "run_runtime_performance.py", "monitor_performance_host.py"):
            (tools_dir / name).write_bytes(Path(__file__).with_name(name).read_bytes())
        for revision, commit in (("base", BASE), ("head", HEAD)):
            provenance[revision] = {"sha": commit, "sourceClean": True}
            for phase in ("clone", "checkout", "configure", "build"):
                (self.root / f"{revision}-{phase}.log").touch()
            (self.root / f"{revision}-CMakeCache.txt").write_text("CMAKE_BUILD_TYPE:STRING=Release\n")
            warmup = f"warmup-{revision}"
            runner.write_json_new(self.root / f"{warmup}.json", report(commit))
            runner.write_json_new(self.root / f"{warmup}.environment.json", environment(100, 110))
            (self.root / f"{warmup}.log").touch()
        runner.write_json_new(self.root / "build-provenance.json", provenance)
        for run in self.manifest["executions"]:
            path = self.root / run["file"]
            (self.root / f"idle-{path.name}").write_text('{"quietSeconds": 10}')
            runner.write_json_new(path.with_suffix(".environment.json"), run["environment"])
            path.with_suffix(".log").touch()
        archive = self.root.with_suffix(".zip")
        checksum = self.root.with_suffix(".sha256.json")
        self.addCleanup(lambda: archive.unlink(missing_ok=True))
        self.addCleanup(lambda: checksum.unlink(missing_ok=True))
        return runner.archive_evidence(self.root)

    def verify_existing(self) -> subprocess.CompletedProcess:
        return subprocess.run([sys.executable, verifier.__file__, "--evidence-dir", str(self.root),
                               "--verify-existing"], capture_output=True, text=True, check=False)

    def test_verify_existing_requires_checksum_index(self) -> None:
        self.archive_fixture()
        (self.root / "SHA256SUMS").unlink()
        result = self.verify_existing()
        self.assertEqual(result.returncode, 1)
        self.assertIn("SHA256SUMS", result.stderr)

    def test_verify_existing_requires_collection_artifacts_even_if_index_matches_directory(self) -> None:
        self.archive_fixture()
        index = self.root / "SHA256SUMS"
        lines = index.read_text(encoding="utf-8").splitlines(keepends=True)
        for filename in ("warmup-base.json", "idle-head-5.json", "base-2.environment.json",
                         "build-provenance.json", "head-configure.log", "collector-tools/monitor_performance_host.py"):
            with self.subTest(filename=filename):
                path = self.root / filename
                contents = path.read_bytes()
                path.unlink()
                index.write_text("".join(line for line in lines if line.rstrip().split("  ", 1)[1] != filename),
                                 encoding="utf-8")
                result = self.verify_existing()
                self.assertEqual(result.returncode, 1)
                self.assertIn(filename, result.stderr)
                path.write_bytes(contents)

    def test_archive_contains_verifiable_hashes_and_refuses_replacement(self) -> None:
        receipt = self.archive_fixture()
        self.assertEqual(hashlib.sha256(self.root.with_suffix(".zip").read_bytes()).hexdigest(), receipt["sha256"])
        verified = self.verify_existing()
        self.assertEqual(verified.returncode, 0, verified.stderr)
        self.assertEqual(json.loads(verified.stdout)["status"], "passed")
        verifier.verify_checksums(self.root)
        for line in (self.root / "SHA256SUMS").read_text().splitlines():
            expected, filename = line.split("  ", 1)
            self.assertEqual(hashlib.sha256((self.root / filename).read_bytes()).hexdigest(), expected)
        with self.assertRaises(FileExistsError):
            runner.archive_evidence(self.root)
        (self.root / "report.md").write_text("tampered summary")
        with self.assertRaisesRegex(verifier.EvidenceError, "checksum differs"):
            verifier.verify_checksums(self.root)


if __name__ == "__main__":
    unittest.main()
