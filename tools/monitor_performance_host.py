#!/usr/bin/env python3
"""为 WSL 性能采样记录 Windows 主机负载；不修改或停止其他进程。"""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import socket
import time
from typing import Any


BLOCKING_NAMES = {"cmake.exe", "ctest.exe", "ninja.exe", "msbuild.exe", "cl.exe", "link.exe",
                  "clang.exe", "clang++.exe", "clang-cl.exe", "luax_runtime_benchmark.exe",
                  "luax_runtime_soak.exe"}


class ProcessEntry(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD), ("th32DefaultHeapID", ctypes.c_size_t),
                ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", wintypes.LONG),
                ("dwFlags", wintypes.DWORD), ("szExeFile", wintypes.WCHAR * 260)]


def windows_api() -> Any:
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.GetSystemTimes.argtypes = [ctypes.POINTER(wintypes.FILETIME)] * 3
    kernel.GetSystemTimes.restype = wintypes.BOOL
    kernel.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    kernel.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(ProcessEntry)]
    kernel.Process32FirstW.restype = wintypes.BOOL
    kernel.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(ProcessEntry)]
    kernel.Process32NextW.restype = wintypes.BOOL
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.CloseHandle.restype = wintypes.BOOL
    return kernel


def cpu_times(kernel: Any) -> tuple[float, float]:
    idle, system, user = wintypes.FILETIME(), wintypes.FILETIME(), wintypes.FILETIME()
    if not kernel.GetSystemTimes(ctypes.byref(idle), ctypes.byref(system), ctypes.byref(user)):
        raise ctypes.WinError(ctypes.get_last_error())

    def seconds(value: wintypes.FILETIME) -> float:
        return ((value.dwHighDateTime << 32) + value.dwLowDateTime) / 10_000_000.0

    total = seconds(system) + seconds(user)
    return total, total - seconds(idle)


def blocking_processes(kernel: Any) -> list[dict[str, object]]:
    handle = kernel.CreateToolhelp32Snapshot(0x00000002, 0)
    if handle == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    found = []
    try:
        entry = ProcessEntry()
        entry.dwSize = ctypes.sizeof(entry)
        more = kernel.Process32FirstW(handle, ctypes.byref(entry))
        if not more:
            raise ctypes.WinError(ctypes.get_last_error())
        while more:
            name = entry.szExeFile.lower()
            if name in BLOCKING_NAMES or name.startswith("luax_fuzz_"):
                found.append({"pid": entry.th32ProcessID, "name": name})
            more = kernel.Process32NextW(handle, ctypes.byref(entry))
    finally:
        kernel.CloseHandle(handle)
    return found


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--duration-seconds", type=float, default=0,
                        help="zero monitors until terminated")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("this collector requires Windows; Linux load is recorded by the benchmark runner")
    kernel = windows_api()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temporary = args.output.with_name(args.output.name + ".tmp")
    started = previous_time = time.time()
    previous_total, previous_busy = cpu_times(kernel)
    samples = []
    while args.duration_seconds == 0 or time.time() - started < args.duration_seconds:
        time.sleep(1)
        now = time.time()
        total, busy = cpu_times(kernel)
        total_delta, busy_delta = total - previous_total, busy - previous_busy
        if now <= previous_time or total_delta <= 0 or busy_delta < 0:
            raise RuntimeError("host clock/CPU counters moved backwards")
        samples.append({"start": previous_time, "end": now, "busySeconds": busy_delta,
                        "totalSeconds": total_delta, "cpuPercent": 100 * busy_delta / total_delta,
                        "blockers": blocking_processes(kernel)})
        samples = samples[-300:]
        payload = {"schema": "luax.windows-performance-host/v1", "hostname": socket.gethostname(),
                   "logicalCpuCount": os.cpu_count(), "startedAtUnix": started, "updatedAtUnix": now,
                   "samples": samples}
        temporary.write_text(json.dumps(payload, separators=(",", ":"), allow_nan=False), encoding="utf-8")
        os.replace(temporary, args.output)
        previous_time, previous_total, previous_busy = now, total, busy
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
