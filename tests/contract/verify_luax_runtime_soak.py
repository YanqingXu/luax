#!/usr/bin/env python3
"""Validate the bounded LUX-1004 Luax façade soak runner."""

from __future__ import annotations

import argparse
import json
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


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--soak", type=Path, required=True)
    args = parser.parse_args()
    soak = str(args.soak.resolve())
    with tempfile.TemporaryDirectory(prefix="luax-runtime-soak-") as temporary:
        output = Path(temporary) / "soak.json"
        run([soak, "--duration-seconds", "1", "--json", str(output)])
        payload = json.loads(output.read_text(encoding="utf-8"))
        require(payload["schemaVersion"] == 1 and payload["status"] == "passed",
                "soak schema/status is invalid")
        require(len(payload["sourceRevision"]) == 40 and
                all(c in "0123456789abcdef" for c in payload["sourceRevision"]),
                "soak is not exact-SHA bound")
        iterations = payload["iterations"]
        require(payload["requestedDurationSeconds"] == 1 and payload["durationMilliseconds"] >= 1000,
                "soak did not run for its requested wall duration")
        require(iterations > 0 and payload["runtimesCreated"] == iterations and
                payload["isolatesClosed"] == iterations and payload["modulesLoaded"] == 2 * iterations and
                payload["modulesUnloaded"] == 2 * iterations and payload["callsCompleted"] == 2 * iterations and
                payload["cancellationsObserved"] == iterations, "soak lifecycle counters drifted")
        require(payload["totalAllocations"] == payload["totalDeallocations"] > 0 and
                payload["maxPeakBytes"] > 0 and payload["finalLiveBytes"] == 0,
                "soak allocator evidence is invalid")
        before = output.read_bytes()
        run([soak, "--duration-seconds", "1", "--json", str(output)], expected=73)
        require(output.read_bytes() == before, "soak replaced existing evidence")
    run([soak, "--help"])
    run([soak, "--version"])
    print("Luax LUX-1004 runtime soak runner contract passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
