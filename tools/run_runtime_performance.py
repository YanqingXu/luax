#!/usr/bin/env python3
"""从两个干净的 exact-SHA 检出构建并采集 Luax Core 的五组性能对照。"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
import zipfile

if os.name == "posix":
    import resource

from compare_runtime_performance import (
    EvidenceError, RUN_SCHEMA, compare, execution_order, integer, number, parse_json, require,
    sha, validate_report, write_comparison, write_new,
    verify_checksums,
)


BLOCKING_NAMES = {"cmake", "ctest", "ninja", "make", "gmake", "cc1", "cc1plus", "collect2", "ld", "ld.lld"}
MAX_BACKGROUND_CPU_PERCENT = 2.0


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        hasher = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            hasher.update(block)
        return hasher.hexdigest()


def write_json_new(path: Path, value: object) -> None:
    write_new(path, (json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n").encode())


def progress(output: Path, stage: str, **details: object) -> None:
    temporary = output / "collection-status.tmp"
    temporary.write_text(json.dumps({"stage": stage, "updatedAtUnix": time.time(), **details},
                                    ensure_ascii=False, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    os.replace(temporary, output / "collection-status.json")


def capture(command: list[str], *, cwd: Path | None = None) -> str:
    return subprocess.check_output(command, cwd=cwd, text=True, encoding="utf-8", stderr=subprocess.STDOUT, timeout=120).strip()


def cpu_times() -> tuple[float, float]:
    fields = [int(value) for value in Path("/proc/stat").read_text().splitlines()[0].split()[1:9]]
    ticks = os.sysconf("SC_CLK_TCK")
    total = sum(fields) / ticks
    return total, total - (fields[3] + fields[4]) / ticks


def blockers(exclude: set[int] | None = None) -> list[dict[str, object]]:
    found = []
    for path in Path("/proc").iterdir():
        if not path.name.isdigit() or int(path.name) in (exclude or set()):
            continue
        try:
            name = (path / "comm").read_text().strip()
            if (path / "stat").read_text().split(") ", 1)[1].startswith("Z"):
                continue
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            continue
        if (name in BLOCKING_NAMES or name.startswith(("gcc", "g++", "clang", "luax_fuzz_", "luax_runtime_so", "luax_runtime_be"))):
            found.append({"pid": int(path.name), "name": name})
    return found


def read_host(path: Path | None) -> dict[str, object] | None:
    if path is None:
        return None
    payload = parse_json(path.read_bytes(), "Windows host monitor")
    require(payload.get("schema") == "luax.windows-performance-host/v1", "host monitor schema mismatch")
    updated = number(payload.get("updatedAtUnix"), "host monitor timestamp")
    require(-2 <= time.time() - updated <= 5, "Windows host monitor is stale or its clock differs")
    require(isinstance(payload.get("samples"), list) and payload["samples"], "host load samples missing")
    latest = payload["samples"][-1]
    require(isinstance(latest, dict) and latest.get("end") == updated, "host sample timestamp differs from monitor update")
    integer(payload.get("logicalCpuCount"), "host logical CPU count", 1)
    return payload


def host_window(payload: dict[str, object], start: float, end: float) -> tuple[float, list[dict[str, object]]]:
    samples = [sample for sample in payload["samples"] if sample["end"] > start and sample["start"] < end]
    require(bool(samples) and samples[0]["start"] <= start and samples[-1]["end"] >= end,
            "Windows host monitor does not cover the measured interval")
    busy = 0.0
    previous = start
    for sample in samples:
        left, right = max(start, sample["start"]), min(end, sample["end"])
        require(sample["end"] > sample["start"] and left <= previous + .05,
                "Windows host monitor has a time gap")
        previous = right
        busy += number(sample["busySeconds"], "host busy time", positive=False) * (right - left) / (sample["end"] - sample["start"])
    return busy, samples


def wait_idle(host_path: Path | None, seconds: float, timeout: float = 1800) -> dict[str, object]:
    deadline = time.monotonic() + timeout
    quiet_since = None
    host_cursor = time.time()
    quiet_wall_start = host_cursor
    records = []
    total, busy = cpu_times()
    while time.monotonic() < deadline:
        time.sleep(2)
        next_total, next_busy = cpu_times()
        require(next_total > total and next_busy >= busy, "Linux CPU counters moved backwards")
        usage = 100 * (next_busy - busy) / (next_total - total)
        total, busy = next_total, next_busy
        active = blockers()
        host = read_host(host_path)
        now = time.time()
        host_usage = 0.0
        covered = True
        if host is not None:
            # The Windows collector publishes more frequently than this loop polls.
            samples = [sample for sample in host["samples"] if sample["end"] > host_cursor]
            covered = bool(samples) and samples[0]["start"] <= host_cursor
            for index, sample in enumerate(samples):
                require(sample["start"] < sample["end"], "invalid Windows host sample interval")
                if index and sample["start"] != samples[index - 1]["end"]:
                    covered = False
                host_usage = max(host_usage, number(sample["cpuPercent"], "host CPU percent", positive=False))
                active.extend(sample["blockers"])
            host_cursor = host["updatedAtUnix"]
        good = covered and not active and usage <= MAX_BACKGROUND_CPU_PERCENT and host_usage <= MAX_BACKGROUND_CPU_PERCENT
        records.append({"at": now, "linuxCpuPercent": usage, "hostCpuPercent": host_usage,
                        "blockers": active, "qualified": good})
        records = records[-max(40, int(seconds) + 4):]
        if good:
            if quiet_since is None:
                quiet_since = time.monotonic()
                quiet_wall_start = now
            if (time.monotonic() - quiet_since >= seconds and
                    (host is None or host_cursor >= quiet_wall_start + seconds)):
                return {"quietSeconds": seconds, "records": records}
        else:
            quiet_since = None
    raise EvidenceError("machine did not remain idle before the sampling timeout")


def clean_revision(source: Path, expected: str) -> None:
    require(capture(["git", "rev-parse", "HEAD"], cwd=source) == expected, "source HEAD differs from frozen revision")
    require(capture(["git", "status", "--porcelain", "--untracked-files=all"], cwd=source) == "", "source checkout is dirty")


def run_logged(command: list[str], log: Path, env: dict[str, str]) -> None:
    with log.open("xb") as stream:
        process = subprocess.Popen(command, stdout=stream, stderr=subprocess.STDOUT, env=env, start_new_session=True)
        try:
            code = process.wait(timeout=1800)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
            raise EvidenceError(f"command exceeded 30 minutes; see {log.name}")
    require(code == 0, f"command failed ({code}); see {log.name}")


def cache_profile(build: Path) -> dict[str, str]:
    wanted = {"CMAKE_BUILD_TYPE", "CMAKE_CXX_COMPILER", "CMAKE_CXX_FLAGS", "CMAKE_CXX_FLAGS_RELEASE",
              "CMAKE_EXE_LINKER_FLAGS", "CMAKE_GENERATOR", "LUA_CPP_SANITIZER", "LUA_CPP_ENABLE_COVERAGE"}
    values = {}
    for line in (build / "CMakeCache.txt").read_text().splitlines():
        if ":" in line and "=" in line and not line.startswith(("#", "//")):
            key, value = line.split("=", 1)
            key = key.split(":", 1)[0]
            if key in wanted:
                values[key] = value
    require(set(values) == wanted and values["CMAKE_BUILD_TYPE"] == "Release" and
            values["LUA_CPP_SANITIZER"] == "" and values["LUA_CPP_ENABLE_COVERAGE"] == "OFF",
            "benchmark must use a complete Release profile without sanitizer/coverage")
    return values


def collect(binary: Path, output: Path, expected_sha: str, samples: int, iterations: int,
            cpu: int, host_path: Path | None, expected_binary_hash: str, env: dict[str, str]) -> dict[str, object]:
    require(digest(binary) == expected_binary_hash, "benchmark executable changed after build")
    require(not output.exists(), "raw report already exists")
    before_total, before_busy = cpu_times()
    before_child = resource.getrusage(resource.RUSAGE_CHILDREN)
    start = time.time()
    monitor_errors = []
    observed_blockers = []
    stop = threading.Event()
    with output.with_suffix(".log").open("xb") as stream:
        process = subprocess.Popen(["taskset", "--cpu-list", str(cpu), str(binary), "--samples", str(samples),
                                    "--iterations", str(iterations), "--json", str(output)],
                                   stdout=stream, stderr=subprocess.STDOUT, env=env)

        def observe() -> None:
            while not stop.is_set():
                try:
                    observed_blockers.extend(blockers({process.pid}))
                    host = read_host(host_path)
                    if host:
                        observed_blockers.extend(host["samples"][-1]["blockers"])
                except (OSError, EvidenceError, KeyError, TypeError) as exc:
                    monitor_errors.append(str(exc))
                stop.wait(.5)

        observer = threading.Thread(target=observe, daemon=True)
        observer.start()
        try:
            code = process.wait(timeout=600)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise EvidenceError("benchmark exceeded 600 seconds; partial evidence retained")
        finally:
            stop.set()
            observer.join(timeout=10)
            require(not observer.is_alive(), "load observer did not stop after sampling")
    end = time.time()
    after_child = resource.getrusage(resource.RUSAGE_CHILDREN)
    after_total, after_busy = cpu_times()
    child_cpu = after_child.ru_utime + after_child.ru_stime - before_child.ru_utime - before_child.ru_stime
    require(end > start and after_total > before_total, "invalid benchmark timing")
    linux_external = 100 * max(0, after_busy - before_busy - child_cpu) / (after_total - before_total)
    environment: dict[str, object] = {
        "qualified": False, "durationSeconds": end - start, "childCpuSeconds": child_cpu,
        "linuxCpuTotalSeconds": after_total - before_total, "linuxCpuBusySeconds": after_busy - before_busy,
        "linuxExternalCpuPercent": linux_external, "blockers": observed_blockers, "monitorErrors": monitor_errors,
    }
    if host_path:
        deadline = time.monotonic() + 6
        while True:
            host = read_host(host_path)
            if host["samples"][-1]["end"] >= end:
                break
            require(time.monotonic() < deadline, "host monitoring stopped during benchmark")
            time.sleep(.25)
        busy, window = host_window(host, start, end)
        observed_blockers.extend(blocker for sample in window for blocker in sample["blockers"])
        environment.update(hostBusySeconds=busy, hostLogicalCpuCount=host["logicalCpuCount"], hostSamples=window,
                           hostExternalCpuPercent=100 * max(0, busy - child_cpu) / ((end - start) * host["logicalCpuCount"]))
    environment["qualified"] = (not monitor_errors and not observed_blockers and
        linux_external <= MAX_BACKGROUND_CPU_PERCENT and
        environment.get("hostExternalCpuPercent", 0) <= MAX_BACKGROUND_CPU_PERCENT)
    write_json_new(output.with_suffix(".environment.json"), environment)
    require(code == 0, f"{output.name}: benchmark exit {code}")
    payload = output.read_bytes()
    validate_report(parse_json(payload, output.name), expected_sha, output.name)
    require(environment["qualified"], f"{output.name}: concurrent load or incomplete monitoring; result is invalid")
    require(digest(binary) == expected_binary_hash, "benchmark executable changed while sampling")
    return {"file": output.name, "startedAtUnix": start, "finishedAtUnix": end, "exitCode": code,
            "sha256": hashlib.sha256(payload).hexdigest(), "bytes": len(payload), "environment": environment}


def archive_evidence(output: Path) -> dict[str, object]:
    sums = []
    for path in sorted(output.rglob("*")):
        require(not path.is_symlink(), "evidence directory contains a symlink")
        if path.is_file():
            sums.append(f"{digest(path)}  {path.relative_to(output).as_posix()}\n")
    write_new(output / "SHA256SUMS", "".join(sums).encode())
    verify_checksums(output)
    archive = output.with_suffix(".zip")
    with zipfile.ZipFile(archive, "x", zipfile.ZIP_DEFLATED) as zipped:
        for path in sorted(output.rglob("*")):
            if path.is_file():
                zipped.write(path, path.relative_to(output).as_posix())
    with zipfile.ZipFile(archive) as zipped:
        require(zipped.testzip() is None, "final archive CRC check failed")
    receipt = {"file": archive.name, "bytes": archive.stat().st_size, "sha256": digest(archive)}
    write_json_new(archive.with_suffix(".sha256.json"), receipt)
    return receipt


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", type=Path, required=True)
    parser.add_argument("--base", required=True)
    parser.add_argument("--head", required=True)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--compiler", default="g++-14")
    parser.add_argument("--samples", type=int, default=31)
    parser.add_argument("--iterations", type=int, default=10_000)
    parser.add_argument("--cpu", type=int)
    parser.add_argument("--host-monitor", type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    work = args.work_dir.resolve()
    owned_output = False
    try:
        require(platform.system() == "Linux", "run this collector on Linux/WSL")
        base, head = sha(args.base, "base"), sha(args.head, "head")
        require(base != head, "base and head commits must differ")
        require(31 <= args.samples <= 101 and 10_000 <= args.iterations <= 1_000_000,
                "formal workload requires 31..101 samples and 10000..1000000 iterations")
        require(not output.exists() and not work.exists() and not output.with_suffix(".zip").exists() and
                not output.with_suffix(".sha256.json").exists(), "output and work directories must be new")
        require(output != work and not output.is_relative_to(work) and not work.is_relative_to(output),
                "output and build workspace must be separate")
        is_wsl = "microsoft" in platform.release().lower()
        require(not is_wsl or args.host_monitor is not None, "WSL sampling requires a fresh Windows host monitor")
        available = os.sched_getaffinity(0)
        cpu = args.cpu if args.cpu is not None else min(available)
        require(cpu in available, "requested CPU is outside the process affinity mask")
        compiler = shutil.which(args.compiler)
        require(compiler is not None and all(shutil.which(tool) for tool in ("git", "cmake", "ninja", "taskset")),
                "git, CMake, Ninja, taskset and selected C++ compiler are required")
        compiler = str(Path(compiler).resolve())
        repository = args.repository.resolve()
        for revision in (base, head):
            require(capture(["git", "-C", str(repository), "rev-parse", f"{revision}^{{commit}}"] ) == revision,
                    "source commit is unavailable")
        output.mkdir(parents=True)
        owned_output = True
        work.mkdir(parents=True)
        progress(output, "building", baseSha=base, headSha=head)
        env = os.environ.copy()
        for name in list(env):
            if name.startswith("CMAKE_"):
                env.pop(name)
        for name in ("CC", "CXX", "CFLAGS", "CXXFLAGS", "CPPFLAGS", "LDFLAGS", "LD_PRELOAD", "LD_LIBRARY_PATH",
                     "CMAKE_PREFIX_PATH", "CMAKE_PROJECT_TOP_LEVEL_INCLUDES", "ASAN_OPTIONS", "UBSAN_OPTIONS", "TSAN_OPTIONS"):
            env.pop(name, None)
        env.update(LC_ALL="C.UTF-8", LANG="C.UTF-8")
        machine = {"system": "Linux", "hostname": socket.gethostname(), "kernel": platform.release(),
                   "architecture": platform.machine(), "logicalCpuCount": os.cpu_count(), "benchmarkCpu": cpu,
                   "wsl": is_wsl, "compilerVersion": capture([compiler, "--version"]),
                   "cmakeVersion": capture(["cmake", "--version"]), "ninjaVersion": capture(["ninja", "--version"])}
        if args.host_monitor:
            machine["windowsHost"] = read_host(args.host_monitor)["hostname"]
        tools = output / "collector-tools"
        tools.mkdir()
        for name in ("run_runtime_performance.py", "compare_runtime_performance.py", "monitor_performance_host.py"):
            shutil.copyfile(Path(__file__).with_name(name), tools / name)
        builds = {}
        source_hashes = {}
        profiles = {}
        provenance = {}
        for revision, commit in (("base", base), ("head", head)):
            source, build = work / f"source-{revision}", work / f"build-{revision}"
            run_logged(["git", "clone", "--no-checkout", "--no-hardlinks", str(repository), str(source)],
                       output / f"{revision}-clone.log", env)
            run_logged(["git", "-C", str(source), "checkout", "--detach", commit], output / f"{revision}-checkout.log", env)
            clean_revision(source, commit)
            source_hashes[revision] = digest(source / "benchmarks/luax_runtime_benchmark.cpp")
            run_logged(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                        f"-DCMAKE_CXX_COMPILER={compiler}", "-DBUILD_TESTING=ON", "-DLUA_CPP_BUILD_TESTS=ON",
                        "-DLUA_CPP_BUILD_TOOLS=ON", "-DLUA_CPP_BUILD_FUZZERS=OFF", "-DLUA_CPP_ENABLE_COVERAGE=OFF",
                        "-DLUA_CPP_SANITIZER="], output / f"{revision}-configure.log", env)
            run_logged(["cmake", "--build", str(build), "--target", "luax_runtime_benchmark", "--parallel", "2"],
                       output / f"{revision}-build.log", env)
            profiles[revision] = cache_profile(build)
            binary = build / "luax_runtime_benchmark"
            require(binary.is_file(), "benchmark executable was not produced")
            builds[revision] = binary
            provenance[revision] = {"sha": commit, "sourceClean": True, "binarySha256": digest(binary),
                                    "buildProfile": profiles[revision], "compilerExecutableSha256": digest(Path(compiler))}
            shutil.copyfile(build / "CMakeCache.txt", output / f"{revision}-CMakeCache.txt")
        require(profiles["base"] == profiles["head"], "base/head build settings differ")
        require(source_hashes["base"] == source_hashes["head"], "base/head benchmark workload differs")
        require(provenance["base"]["compilerExecutableSha256"] == provenance["head"]["compilerExecutableSha256"],
                "compiler executable changed between builds")
        shutil.copyfile(work / "source-head/benchmarks/luax_runtime_benchmark.cpp", output / "benchmark-workload.cpp")
        write_json_new(output / "build-provenance.json", provenance)
        manifest = {"schema": RUN_SCHEMA, "status": "collected", "baseSha": base, "headSha": head,
                    "samples": args.samples, "iterationsPerSample": args.iterations, "machine": machine,
                    "benchmarkSourceSha256": source_hashes, "executions": []}
        progress(output, "waiting-idle-before-warmup")
        write_json_new(output / "idle-before-warmup.json", wait_idle(args.host_monitor, 60, timeout=4 * 3600))
        for revision, commit in (("base", base), ("head", head)):
            progress(output, "warming-up", revision=revision)
            collect(builds[revision], output / f"warmup-{revision}.json", commit, args.samples, args.iterations,
                    cpu, args.host_monitor, provenance[revision]["binarySha256"], env)
        for pair, revision in execution_order():
            progress(output, "waiting-idle-before-sample", pair=pair, revision=revision)
            write_json_new(output / f"idle-{revision}-{pair}.json", wait_idle(args.host_monitor, 10))
            commit = base if revision == "base" else head
            clean_revision(work / f"source-{revision}", commit)
            progress(output, "collecting", pair=pair, revision=revision)
            run = collect(builds[revision], output / f"{revision}-{pair}.json", commit, args.samples, args.iterations,
                          cpu, args.host_monitor, provenance[revision]["binarySha256"], env)
            run.update(pair=pair, revision=revision)
            manifest["executions"].append(run)
            print(f"Collected {revision} pair {pair}/5", flush=True)
        for revision, commit in (("base", base), ("head", head)):
            clean_revision(work / f"source-{revision}", commit)
        write_json_new(output / "run.json", manifest)
        result = write_comparison(output)
        require(compare(output) == result, "independent comparison changed")
        progress(output, "complete", result=result["status"])
        receipt = archive_evidence(output)
        print(json.dumps({"status": result["status"], "archive": receipt}), flush=True)
        return 0 if result["status"] == "passed" else 2
    except (EvidenceError, OSError, subprocess.SubprocessError, ValueError, KeyError, TypeError) as exc:
        if owned_output:
            progress(output, "invalid", error=str(exc))
            write_json_new(output / "failure.json", {"status": "invalid", "error": str(exc), "at": time.time()})
        print(f"Core performance collection failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
