#!/usr/bin/env python3
"""验证有界 LUX-1004 Luax 公开接口长时间运行测试器。"""

from __future__ import annotations

import argparse
import json
import re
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
        result = run([soak, "--duration-seconds", "1", "--json", str(output)])
        payload = json.loads(output.read_text(encoding="utf-8"))
        require(payload["schemaVersion"] == 1 and payload["status"] == "passed",
                "soak schema/status is invalid")
        require(len(payload["sourceRevision"]) == 40 and
                all(c in "0123456789abcdef" for c in payload["sourceRevision"]),
                "soak is not exact-SHA bound")
        iterations = payload["iterations"]
        require(payload["requestedDurationSeconds"] == 1 and payload["durationMilliseconds"] >= 1000,
                "soak did not run for its requested wall duration")
        clock = re.search(
            r"luax-runtime-soak: completed iterations=\d+ steady_elapsed_ms=(\d+) "
            r"wall_elapsed_ms=(\d+) drift_ms=(-?\d+) wall_unix_ms=(\d+)",
            result.stderr,
        )
        require(clock is not None, "soak omitted final clock diagnostics")
        steady_ms, wall_ms, drift_ms, wall_unix_ms = map(int, clock.groups())
        require(steady_ms == payload["durationMilliseconds"] and wall_ms >= 1000 and
                abs(drift_ms) <= 5000 and abs((wall_ms - steady_ms) - drift_ms) <= 1 and
                wall_unix_ms > 0, "soak clock diagnostics or completion boundary drifted")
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
