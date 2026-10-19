#!/usr/bin/env python3
"""验证 LUX-303 类型化观察器、安全点和取消边界。"""

from __future__ import annotations

from cpp_namespace_boundary import INTERNAL_NAMESPACE_PATTERN

from cmake_evidence import read_cmake_evidence

import argparse
import re
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    require(path.is_file(), f"missing LUX-303 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    public_execution = read(root, "include/luax/Execution.hpp")
    public_isolate = read(root, "include/luax/Isolate.hpp")
    runtime = read_runtime_facade(root, read)
    policy = read(root, "src/runtime/execution_policy.hpp")
    lua_state_header = read(root, "src/vm/state/lua_state.hpp")
    lua_state_source = read(root, "src/vm/state/execution_state.cpp")
    global_state = read(root, "src/vm/state/global_state.hpp")
    cmake = read(root, "CMakeLists.txt")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    runtime_contract = read(root, "tests/contract/luax_execution_control_contract.cpp")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    architecture = read(root, "docs/architecture/typed-execution-control.md")

    for token in (
        "struct ExecutionLimits", "struct ExecutionSnapshot", "enum class SafepointKind",
        "struct Safepoint", "enum class SafepointAction", "class ExecutionObserver",
        "class CancellationHandle", "MoveOnlyFunction", "Result<SafepointAction>",
        "requestCancellation() const noexcept", "observerInterval",
    ):
        require(token in public_execution, f"typed execution public contract is missing: {token}")
    for forbidden in (
        r"\blua_State\b", r"\blua_Debug\b", r"\blua_Hook\b", r"\bLuaState\b",
        INTERNAL_NAMESPACE_PATTERN, r"\bvoid\s*\*", r"extern\s+\"C\"",
    ):
        require(re.search(forbidden, public_execution) is None,
                f"Execution.hpp exposes a forbidden legacy boundary: {forbidden}")

    for signature in (
        "ExecutionOptions options", "Result<CancellationHandle> cancellationHandle()",
        "Result<ExecutionSnapshot> executionSnapshot()",
    ):
        require(signature in public_isolate, f"Isolate execution-control operation is missing: {signature}")

    for token in (
        "ExecutionSafepointObserver", "ExecutionPolicySnapshot", "setSafepointObserver",
        "clearSafepointObserver", "saturatingAdd", "consumedInstructions_", "consumedNativeWork_",
    ):
        require(token in policy, f"internal execution policy is missing: {token}")
    for token in (
        "PublicExecutionObserver", "ObserverCallbackScope", "ExecutionPolicyScope",
        "executionStopError", "publicExecutionSnapshot", "observerCallbackActive",
        "CancellationHandle::requestCancellation", "Isolate::cancellationHandle",
        "Isolate::executionSnapshot",
    ):
        require(token in runtime, f"runtime execution-control implementation is missing: {token}")
    for forbidden in (r"\blua_Hook\b", r"\blua_sethook\b", r"\blua_atpanic\b"):
        require(re.search(forbidden, runtime) is None,
                f"product runtime uses a legacy execution callback: {forbidden}")

    require("LUA_CPP_LEGACY_C_ABI" not in cmake,
            "the build graph retains a deleted legacy ABI mode")
    for text, label in ((lua_state_header, "LuaState header"), (lua_state_source, "LuaState source"),
                        (global_state, "GlobalState header")):
        for forbidden in ("LUA_CPP_LEGACY_C_ABI", "ApiDebugHook", "PanicFunction",
                          "legacyApiDebugHookStorage_", "legacyPanicStorage_", "lua_State"):
            require(forbidden not in text,
                    f"{label} retains deleted C execution callback state: {forbidden}")

    for token in (
        "instruction budget classification", "native-work budget classification", "monotonic deadline",
        "typed observer cancellation", "observer callback non-reentrancy", "cross-thread cancellation",
        "cancellation handle expires",
    ):
        require(token in runtime_contract, f"runtime contract omits evidence: {token}")
    require("unsafe_execution_observer.cpp" in compile_fail_cmake and
            "LUAX_UNSAFE_EXECUTION_OBSERVER_COMPILES" in cmake,
            "raw-pointer observer negative compile contract is missing")
    require("luax_execution_control_contract" in cmake,
            "execution-control runtime target is missing")
    for token in ("ExecutionOptions", "ExecutionObserver", "executionSnapshot", "cancellationHandle"):
        require(token in consumer, f"installed SDK consumer omits execution control: {token}")
    for token in ("LUX-303", "LUX-304", "LUX-305/306", "M4", "CancellationHandle"):
        require(token in architecture, f"execution-control architecture boundary is incomplete: {token}")

    print("Luax LUX-303 contract passed: execution control is typed, observable, cancellable, and C-hook free.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
