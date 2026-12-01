#!/usr/bin/env python3
"""独立校验并比较五组 Luax Core 原始性能报告。"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
from pathlib import Path, PurePosixPath
import re
import statistics
import sys
from typing import Any


PAIR_COUNT = 5
HARD_LIMIT_BYTES = 64 * 1024 * 1024
MAX_REPORT_BYTES = 2 * 1024 * 1024
SCHEMA = "luax.core-performance-comparison/v1"
RUN_SCHEMA = "luax.core-performance-run/v1"
LAYERS = {
    "compiler_compile_ns": "ns/compile",
    "vm_integer_loop_ns": "ns/operation",
    "host_typed_call_ns": "ns/call",
    "gc_table_churn_ns": "ns/allocation",
}
GATES = {
    "language_throughput_ops_per_second": ("higher", 0.10),
    "host_call_p99_nanoseconds": ("lower", 0.15),
}


class EvidenceError(ValueError):
    pass


def require(condition: bool, message: str) -> None:
    if not condition:
        raise EvidenceError(message)


def number(value: Any, context: str, *, positive: bool = True) -> float:
    require(type(value) in (int, float), f"{context}: numeric value required")
    result = float(value)
    require(math.isfinite(result) and (result > 0 if positive else result >= 0),
            f"{context}: finite {'positive' if positive else 'nonnegative'} value required")
    return result


def integer(value: Any, context: str, minimum: int = 0) -> int:
    require(type(value) is int and value >= minimum, f"{context}: integer >= {minimum} required")
    return value


def sha(value: Any, context: str, length: int = 40) -> str:
    require(isinstance(value, str) and re.fullmatch(rf"[0-9a-f]{{{length}}}", value) is not None,
            f"{context}: exact {length}-hex digest required")
    return value


def close(value: Any, expected: float, context: str) -> None:
    actual = number(value, context, positive=False)
    require(math.isclose(actual, expected, rel_tol=1e-12, abs_tol=1e-9),
            f"{context}: summary differs from raw samples")


def nearest(values: list[float], quantile: float) -> float:
    return sorted(values)[max(0, math.ceil(quantile * len(values)) - 1)]


def parse_json(payload: bytes, context: str) -> dict[str, Any]:
    def unique_pairs(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
        result: dict[str, Any] = {}
        for key, value in pairs:
            require(key not in result, f"{context}: duplicate JSON key {key}")
            result[key] = value
        return result

    require(len(payload) <= MAX_REPORT_BYTES, f"{context}: report exceeds size limit")
    def invalid_constant(value: str) -> None:
        raise EvidenceError(f"{context}: nonfinite JSON constant {value}")

    try:
        result = json.loads(payload, object_pairs_hook=unique_pairs, parse_constant=invalid_constant)
    except (UnicodeError, json.JSONDecodeError) as exc:
        raise EvidenceError(f"{context}: invalid JSON: {exc}") from exc
    require(isinstance(result, dict), f"{context}: JSON object required")
    return result


def validate_report(report: dict[str, Any], expected_sha: str, context: str) -> dict[str, Any]:
    require(type(report.get("schemaVersion")) is int and report["schemaVersion"] == 1 and
            report.get("success") is True and report.get("runtime") == "Luax",
            f"{context}: benchmark identity/schema mismatch")
    require(sha(report.get("sourceRevision"), context) == expected_sha,
            f"{context}: source revision mismatch")
    samples = integer(report.get("samples"), f"{context} samples", 31)
    iterations = integer(report.get("iterationsPerSample"), f"{context} iterations", 10_000)
    require(samples <= 101 and iterations <= 1_000_000, f"{context}: workload exceeds benchmark bounds")
    compiler = report.get("compiler")
    require(isinstance(compiler, str) and compiler.strip() and compiler.lower() != "unknown",
            f"{context}: compiler identity missing")
    require(report.get("os") == "Linux", f"{context}: Linux comparison required")
    distributions = report.get("distributions")
    require(isinstance(distributions, list) and len(distributions) == len(LAYERS),
            f"{context}: exactly four benchmark layers required")
    layers: dict[str, Any] = {}
    for entry in distributions:
        require(isinstance(entry, dict), f"{context}: invalid distribution")
        name = entry.get("name")
        require(isinstance(name, str) and name in LAYERS and name not in layers,
                f"{context}: missing, unknown, or duplicate layer")
        require(entry.get("unit") == LAYERS[name], f"{context} {name}: unit mismatch")
        raw = entry.get("raw")
        require(isinstance(raw, list) and len(raw) == samples, f"{context} {name}: sample count mismatch")
        values = [number(value, f"{context} {name} raw") for value in raw]
        summary = {field: nearest(values, q) for field, q in (("p50", .50), ("p95", .95), ("p99", .99))}
        summary.update(min=min(values), max=max(values))
        for field, value in summary.items():
            close(entry.get(field), value, f"{context} {name} {field}")
        layers[name] = {"unit": LAYERS[name], "median": statistics.median(values), **summary}
    throughput = report.get("throughput")
    expected_throughput = {
        "vmOperationsPerSecondP50": 1e9 / layers["vm_integer_loop_ns"]["p50"],
        "hostCallsPerSecondP50": 1e9 / layers["host_typed_call_ns"]["p50"],
        "gcAllocationsPerSecondP50": 1e9 / layers["gc_table_churn_ns"]["p50"],
    }
    require(isinstance(throughput, dict) and set(throughput) == set(expected_throughput),
            f"{context}: throughput fields mismatch")
    for field, value in expected_throughput.items():
        close(throughput[field], value, f"{context} {field}")
    memory = report.get("memory")
    require(isinstance(memory, dict), f"{context}: memory evidence missing")
    hard = integer(memory.get("hardLimitBytes"), f"{context} hard limit", 1)
    peak = integer(memory.get("peakHeapBytes"), f"{context} peak heap", 1)
    live = integer(memory.get("liveHeapBytes"), f"{context} live heap", 1)
    require(hard == HARD_LIMIT_BYTES and live <= peak <= hard, f"{context}: 64 MiB heap policy violated")
    require(integer(memory.get("hardLimitRejections"), f"{context} rejections") == 0,
            f"{context}: unexpected heap rejection")
    integer(memory.get("successfulAllocations"), f"{context} allocations", 1)
    work = report.get("work")
    require(isinstance(work, dict), f"{context}: work counters missing")
    require(integer(work.get("completedHostCalls"), f"{context} Host calls") == samples * iterations,
            f"{context}: Host work count mismatch")
    integer(work.get("completedGcCycles"), f"{context} GC cycles", 1)
    integer(work.get("gcWorkUnits"), f"{context} GC work", 1)
    return {"compiler": compiler, "os": "Linux", "samples": samples, "iterationsPerSample": iterations,
            "layers": layers, "throughput": expected_throughput, "memory": memory, "work": work}


def execution_order() -> list[tuple[int, str]]:
    return [(pair, revision) for pair in range(1, PAIR_COUNT + 1)
            for revision in (("base", "head") if pair % 2 else ("head", "base"))]


def regression(base: float, head: float, direction: str) -> float:
    return 1.0 - head / base if direction == "higher" else head / base - 1.0


def validate_environment(quiet: Any, machine: dict[str, Any], start: float, end: float, context: str) -> None:
    require(isinstance(quiet, dict) and quiet.get("qualified") is True and quiet.get("blockers") == [] and
            quiet.get("monitorErrors") == [], f"{context}: environment was not qualified")
    duration = number(quiet.get("durationSeconds"), f"{context} duration")
    close(duration, end - start, f"{context} duration")
    child = number(quiet.get("childCpuSeconds"), f"{context} child CPU", positive=False)
    require(child <= duration * 1.05 + .05, f"{context}: child CPU time exceeds single-CPU affinity")
    total = number(quiet.get("linuxCpuTotalSeconds"), f"{context} total CPU")
    busy = number(quiet.get("linuxCpuBusySeconds"), f"{context} busy CPU", positive=False)
    require(busy <= total, f"{context}: impossible Linux CPU counters")
    external = 100 * max(0, busy - child) / total
    close(quiet.get("linuxExternalCpuPercent"), external, f"{context} Linux external CPU")
    require(external <= 2.0, f"{context}: concurrent Linux load")
    if machine.get("wsl") is True:
        cpus = integer(quiet.get("hostLogicalCpuCount"), f"{context} host CPUs", 1)
        host_samples = quiet.get("hostSamples")
        require(isinstance(host_samples, list) and host_samples, f"{context}: raw host load samples missing")
        host_busy = 0.0
        previous = start
        for index, sample in enumerate(host_samples):
            require(isinstance(sample, dict) and sample.get("blockers") == [], f"{context}: host process conflict")
            left = number(sample.get("start"), f"{context} host start")
            right = number(sample.get("end"), f"{context} host end")
            require(left < right and left < end and right > start and left <= previous + .05 and right > previous,
                    f"{context}: host monitoring gap or overlap")
            require(index == 0 or left >= previous - .05, f"{context}: overlapping host monitoring samples")
            begin, finish = max(left, start), min(right, end)
            busy_sample = number(sample.get("busySeconds"), f"{context} host busy", positive=False)
            total_sample = number(sample.get("totalSeconds"), f"{context} host total")
            require(busy_sample <= total_sample, f"{context}: impossible host CPU counters")
            close(sample.get("cpuPercent"), 100 * busy_sample / total_sample, f"{context} host CPU percent")
            host_busy += busy_sample * (finish - begin) / (right - left)
            previous = right
        require(host_samples[0]["start"] <= start and host_samples[-1]["end"] >= end,
                f"{context}: host monitoring does not cover benchmark")
        close(quiet.get("hostBusySeconds"), host_busy, f"{context} host busy total")
        external = 100 * max(0, host_busy - child) / (duration * cpus)
        close(quiet.get("hostExternalCpuPercent"), external, f"{context} host external CPU")
        require(external <= 2.0, f"{context}: concurrent Windows host load")


def compare(directory: Path) -> dict[str, Any]:
    directory = directory.resolve()
    manifest = parse_json((directory / "run.json").read_bytes(), "run.json")
    require(manifest.get("schema") == RUN_SCHEMA and manifest.get("status") == "collected",
            "run.json: complete collection required")
    base = sha(manifest.get("baseSha"), "base SHA")
    head = sha(manifest.get("headSha"), "head SHA")
    require(base != head, "base and head must be different commits")
    workload_hashes = manifest.get("benchmarkSourceSha256")
    require(isinstance(workload_hashes, dict) and set(workload_hashes) == {"base", "head"},
            "benchmark source identities missing")
    require(sha(workload_hashes["base"], "base workload", 64) ==
            sha(workload_hashes["head"], "head workload", 64), "benchmark workload source differs")
    workload = directory / "benchmark-workload.cpp"
    require(workload.is_file() and not workload.is_symlink() and
            hashlib.sha256(workload.read_bytes()).hexdigest() == workload_hashes["head"],
            "archived benchmark workload digest differs")
    machine = manifest.get("machine")
    require(isinstance(machine, dict) and machine.get("system") == "Linux" and
            isinstance(machine.get("hostname"), str) and machine["hostname"] and
            isinstance(machine.get("compilerVersion"), str) and machine["compilerVersion"],
            "runner machine/toolchain metadata missing")
    executions = manifest.get("executions")
    order = execution_order()
    require(isinstance(executions, list) and len(executions) == len(order), "exactly five paired runs required")
    expected_files = {f"{revision}-{pair}.json" for pair, revision in order}
    actual_files = {path.name for path in directory.iterdir() if re.fullmatch(r"(?:base|head)-[0-9]+\.json", path.name)}
    require(actual_files == expected_files, "raw run file set differs; extra attempts cannot be silently discarded")
    reports: dict[str, list[dict[str, Any]]] = {"base": [], "head": []}
    inputs: dict[str, str] = {}
    identity: tuple[Any, ...] | None = None
    previous_end = 0.0
    for run, (pair, revision) in zip(executions, order, strict=True):
        require(isinstance(run, dict) and run.get("pair") == pair and run.get("revision") == revision,
                "execution order must alternate base/head for five pairs")
        filename = f"{revision}-{pair}.json"
        require(run.get("file") == filename, "raw report filename mismatch")
        start = number(run.get("startedAtUnix"), f"{filename} start")
        end = number(run.get("finishedAtUnix"), f"{filename} end")
        require(end > start >= previous_end, "benchmark runs overlap or have invalid timing")
        previous_end = end
        require(run.get("exitCode") == 0 and type(run.get("exitCode")) is int,
                f"{filename}: benchmark did not exit successfully")
        validate_environment(run.get("environment"), machine, start, end, filename)
        path = directory / filename
        require(path.is_file() and not path.is_symlink(), f"{filename}: regular raw report required")
        payload = path.read_bytes()
        digest = hashlib.sha256(payload).hexdigest()
        require(sha(run.get("sha256"), filename, 64) == digest and
                integer(run.get("bytes"), f"{filename} size", 1) == len(payload),
                f"{filename}: raw report digest/size mismatch")
        inputs[filename] = digest
        validated = validate_report(parse_json(payload, filename), base if revision == "base" else head, filename)
        observed = tuple(validated[key] for key in ("compiler", "os", "samples", "iterationsPerSample"))
        if identity is None:
            identity = observed
        require(identity == observed, "base/head compiler, OS, or workload differs")
        reports[revision].append(validated)
    assert identity is not None
    require(manifest.get("samples") == identity[2] and manifest.get("iterationsPerSample") == identity[3],
            "declared workload differs from raw reports")
    metrics = {}
    for name, (direction, limit) in GATES.items():
        values = {
            revision: [1e9 / report["layers"]["vm_integer_loop_ns"]["median"] if direction == "higher"
                       else report["layers"]["host_typed_call_ns"]["p99"] for report in reports[revision]]
            for revision in ("base", "head")
        }
        paired = [regression(b, h, direction) for b, h in zip(values["base"], values["head"], strict=True)]
        effective = statistics.median(paired)
        metrics[name] = {"direction": direction, "maximumRegressionRatio": limit,
                         "baseValues": values["base"], "headValues": values["head"],
                         "baseMedian": statistics.median(values["base"]),
                         "headMedian": statistics.median(values["head"]),
                         "pairedRegressionRatios": paired, "effectiveRegressionRatio": effective,
                         "passed": effective <= limit or math.isclose(effective, limit, abs_tol=1e-12)}
    layers = {
        name: {"unit": unit, **{revision: {
            field: statistics.median(report["layers"][name][field] for report in reports[revision])
            for field in ("p50", "p95", "p99")} for revision in ("base", "head")}}
        for name, unit in LAYERS.items()
    }
    failures = [name for name, metric in metrics.items() if not metric["passed"]]
    return {"schema": SCHEMA, "scope": "local-luax-core-only", "status": "regressed" if failures else "passed",
            "baseSha": base, "headSha": head, "pairCount": PAIR_COUNT,
            "aggregation": "median-of-five-paired-run-regressions",
            "layerSummary": "median-of-five-per-run-nearest-rank-percentiles",
            "compiler": identity[0], "os": identity[1], "samples": identity[2], "iterationsPerSample": identity[3],
            "machine": machine, "metrics": metrics, "layers": layers,
            "resources": {revision: {"hardLimitBytes": HARD_LIMIT_BYTES,
                "peakHeapBytes": max(report["memory"]["peakHeapBytes"] for report in reports[revision]),
                "hardLimitRejections": 0} for revision in ("base", "head")},
            "failures": failures, "inputSha256": inputs,
            "manifestSha256": hashlib.sha256((directory / "run.json").read_bytes()).hexdigest()}


def markdown(result: dict[str, Any]) -> str:
    lines = ["# Luax Core 性能对照报告", "", f"结果：**{result['status']}**", "",
             f"- Base：`{result['baseSha']}`", f"- Head：`{result['headSha']}`",
             f"- 编译器：{result['compiler']}；平台：{result['os']}",
             f"- 五组交替采样，每次 {result['samples']} 个样本，每个样本 {result['iterationsPerSample']} 次迭代。",
             "- 判定使用五个配对回退比例的中位数，保留所有采样，不筛选较快结果。", "",
             "| 指标 | Base 中位数 | Head 中位数 | 配对回退中位数 | 最大回退 | 结果 |",
             "|---|---:|---:|---:|---:|---|"]
    for name, metric in result["metrics"].items():
        lines.append(f"| {name} | {metric['baseMedian']:.3f} | {metric['headMedian']:.3f} | "
                     f"{metric['effectiveRegressionRatio']:.2%} | {metric['maximumRegressionRatio']:.0%} | "
                     f"{'通过' if metric['passed'] else '超标'} |")
    lines.extend(["", "负的回退比例表示改善。以下各分位数为五次独立运行分位数的中位数，不是合并样本的分位数。", "",
                  "| 层 | 单位 | Base p50 / p95 / p99 | Head p50 / p95 / p99 |", "|---|---|---|---|"])
    for name, layer in result["layers"].items():
        values = [" / ".join(f"{layer[revision][field]:.3f}" for field in ("p50", "p95", "p99"))
                  for revision in ("base", "head")]
        lines.append(f"| {name} | {layer['unit']} | {values[0]} | {values[1]} |")
    lines.extend(["", f"内存硬上限：{HARD_LIMIT_BYTES} bytes；Base/Head 最大峰值："
                  f"{result['resources']['base']['peakHeapBytes']} / {result['resources']['head']['peakHeapBytes']} bytes。",
                  "每份报告的 Host/GC 工作计数、原始分布、摘要和资源上限均已独立校验。", "",
                  "范围：本机 Luax Core 对照。共享 Windows/WSL 主机经过负载检查，仍不构成硬件隔离。",
                  "本报告不包含 TCP → script → reply，不替代跨仓 Integration RC 的远端性能制品。", ""])
    return "\n".join(lines)


def write_new(path: Path, payload: bytes) -> None:
    with path.open("xb") as stream:
        stream.write(payload)


def write_comparison(directory: Path) -> dict[str, Any]:
    result = compare(directory)
    require(not (directory / "comparison.json").exists() and not (directory / "report.md").exists(),
            "comparison outputs already exist; refusing to replace evidence")
    write_new(directory / "comparison.json", (json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False) + "\n").encode())
    write_new(directory / "report.md", markdown(result).encode())
    return result


def required_archive_files() -> set[str]:
    files = {"run.json", "comparison.json", "report.md", "collection-status.json",
             "build-provenance.json", "benchmark-workload.cpp", "idle-before-warmup.json",
             "collector-tools/run_runtime_performance.py", "collector-tools/compare_runtime_performance.py",
             "collector-tools/monitor_performance_host.py"}
    samples = []
    for revision in ("base", "head"):
        for suffix in ("clone.log", "checkout.log", "configure.log", "build.log", "CMakeCache.txt"):
            files.add(f"{revision}-{suffix}")
        samples.append(f"warmup-{revision}")
    for pair, revision in execution_order():
        sample = f"{revision}-{pair}"
        files.add(f"idle-{sample}.json")
        samples.append(sample)
    for sample in samples:
        files.update((f"{sample}.json", f"{sample}.environment.json", f"{sample}.log"))
    return files


def verify_checksums(directory: Path) -> None:
    expected: dict[str, str] = {}
    index = directory / "SHA256SUMS"
    require(index.is_file() and not index.is_symlink(), "regular SHA256SUMS file required")
    for line in index.read_text(encoding="utf-8").splitlines():
        fields = line.split("  ", 1)
        require(len(fields) == 2, "invalid checksum index")
        checksum, filename = fields
        path = PurePosixPath(filename)
        require(filename not in expected and not path.is_absolute() and ".." not in path.parts and
                "\\" not in filename and path.as_posix() == filename, "unsafe or duplicate checksum path")
        expected[filename] = sha(checksum, filename, 64)
    missing = required_archive_files().difference(expected)
    require(not missing, f"checksum index missing required files: {', '.join(sorted(missing))}")
    actual = {}
    for path in directory.rglob("*"):
        require(not path.is_symlink(), "symlink in evidence directory")
        if path.is_file() and path != directory / "SHA256SUMS":
            actual[path.relative_to(directory).as_posix()] = hashlib.sha256(path.read_bytes()).hexdigest()
    require(actual == expected, "evidence file set or checksum differs")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--evidence-dir", type=Path, required=True)
    parser.add_argument("--verify-existing", action="store_true")
    args = parser.parse_args()
    try:
        if args.verify_existing:
            verify_checksums(args.evidence_dir)
            result = compare(args.evidence_dir)
            saved = parse_json((args.evidence_dir / "comparison.json").read_bytes(), "comparison.json")
            require(saved == result, "saved comparison differs from independently recomputed evidence")
            require((args.evidence_dir / "report.md").read_text(encoding="utf-8") == markdown(result),
                    "saved Markdown report differs from recomputed evidence")
        else:
            result = write_comparison(args.evidence_dir)
        print(json.dumps({"status": result["status"], "failures": result["failures"]}))
        return 0 if result["status"] == "passed" else 2
    except (EvidenceError, OSError, TypeError) as exc:
        print(f"Core performance evidence rejected: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
