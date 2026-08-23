#!/usr/bin/env python3
"""Validate the LUX-1002 public-façade benchmark schema and accounting."""

from __future__ import annotations

import argparse
import json
import math
import subprocess
import tempfile
from pathlib import Path


def run(command: list[str], expected: int = 0) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(command, text=True, capture_output=True, check=False)
    if result.returncode != expected:
        raise RuntimeError(
            f"command returned {result.returncode}, expected {expected}: {command}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def nearest(values: list[float], quantile: float) -> float:
    ordered = sorted(values)
    return ordered[max(0, math.ceil(quantile * len(ordered)) - 1)]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--benchmark", type=Path, required=True)
    args = parser.parse_args()
    benchmark = str(args.benchmark.resolve())
    samples = 5
    iterations = 100
    with tempfile.TemporaryDirectory(prefix="luax-runtime-benchmark-") as temporary:
        output = Path(temporary) / "result.json"
        run([benchmark, "--samples", str(samples), "--iterations", str(iterations), "--json", str(output)])
        payload = json.loads(output.read_text(encoding="utf-8"))
        require(payload["schemaVersion"] == 1 and payload["success"] is True and payload["runtime"] == "Luax",
                "benchmark identity/schema is invalid")
        require(len(payload["sourceRevision"]) == 40 and all(c in "0123456789abcdef" for c in payload["sourceRevision"]),
                "benchmark is not bound to an exact source revision")
        require(payload["samples"] == samples and payload["iterationsPerSample"] == iterations,
                "benchmark workload identity drifted")
        expected = {
            "compiler_compile_ns",
            "vm_integer_loop_ns",
            "host_typed_call_ns",
            "gc_table_churn_ns",
        }
        distributions = {entry["name"]: entry for entry in payload["distributions"]}
        require(set(distributions) == expected, "benchmark layer set is incomplete")
        for name, entry in distributions.items():
            raw = entry["raw"]
            require(len(raw) == samples and all(math.isfinite(value) and value > 0 for value in raw),
                    f"benchmark distribution {name} has invalid raw samples")
            for field, quantile in (("p50", 0.50), ("p95", 0.95), ("p99", 0.99)):
                require(entry[field] == nearest(raw, quantile), f"benchmark {name} {field} was not recomputed")
        require(all(value > 0 for value in payload["throughput"].values()), "throughput evidence is empty")
        memory = payload["memory"]
        require(memory["hardLimitBytes"] == 64 * 1024 * 1024 and
                memory["hardLimitBytes"] >= memory["peakHeapBytes"] >= memory["liveHeapBytes"] > 0 and
                memory["hardLimitRejections"] == 0 and memory["successfulAllocations"] > 0,
                "heap hard-limit/allocation evidence is invalid")
        require(payload["work"]["completedHostCalls"] == samples * iterations and
                payload["work"]["completedGcCycles"] > 0 and payload["work"]["gcWorkUnits"] > 0,
                "Host/GC work counters do not match the workload")
        before = output.read_bytes()
        run([benchmark, "--samples", str(samples), "--iterations", str(iterations), "--json", str(output)],
            expected=73)
        require(output.read_bytes() == before, "benchmark replaced existing exact-SHA evidence")
    run([benchmark, "--help"])
    run([benchmark, "--version"])
    print("Luax LUX-1002 typed runtime benchmark contract passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
