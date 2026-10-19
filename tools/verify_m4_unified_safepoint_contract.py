#!/usr/bin/env python3
"""验证 LUX-404 统一执行安全点产品合同。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
import re
from pathlib import Path

from runtime_facade_sources import read_runtime_facade
from cpp_type_spelling import canonicalize_public_type_aliases


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    require(path.is_file(), f"missing LUX-404 artifact: {relative}")
    return canonicalize_public_type_aliases(path.read_text(encoding="utf-8"))


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    public_execution = read(root, "include/luax/Execution.hpp")
    public_isolate = read(root, "include/luax/Isolate.hpp")
    policy = read(root, "src/runtime/execution_policy.hpp")
    runtime = read_runtime_facade(root, read)
    lua_state_header = read(root, "src/vm/state/lua_state.hpp")
    lua_state_source = read(root, "src/vm/state/execution_state.cpp")
    contract = read(root, "tests/contract/luax_unified_safepoint_contract.cpp")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    architecture = read(root, "docs/architecture/unified-execution-safepoints.md")
    typed_execution = read(root, "docs/architecture/typed-execution-control.md")
    metrics = read(root, "docs/architecture/resource-category-and-gc-metrics.md")
    retired_debugger = read(root, "docs/architecture/retired-debugger-workspace.md")
    ledger = read(root, "upstream/porting-ledger.md")
    plan = read(root, "plan.md")
    cmake = read(root, "CMakeLists.txt")

    require_tokens(public_execution, (
        "SafepointKind::instruction", "native_work", "gc_assist", "debug_interrupt",
        "std::uint64_t workUnits", "consumedGcWork", "reachedSafepoints",
        "nativeWorkSafepoints", "gcAssistSafepoints", "debugInterruptSafepoints",
        "observerNotifications", "debugInterruptRequested", "class DebugInterruptHandle",
        "requestInterrupt() const noexcept",
    ), "public safepoint contract")
    require("Result<DebugInterruptHandle> debugInterruptHandle() const noexcept" in public_isolate,
            "Isolate debug-interrupt acquisition is missing")

    require_tokens(policy, (
        "enum class ExecutionSafepointKind", "Poll", "Instruction", "NativeWork", "GcAssist",
        "DebugInterrupt", "onSafepoint(ExecutionSafepointKind kind", "reachSafepoint",
        "terminalStop", "dispatchDebugInterrupt", "beginGcWorkWindow", "consumeObservedGcWork",
        "finishGcWorkWindow", "gcWorkBaseline_", "std::weak_ptr<ExecutionCancellationState>",
        "debugInterruptRequested.exchange(false, std::memory_order_acq_rel)",
    ), "internal unified policy")
    require(policy.count("reachSafepoint(") == 5,
            "execution policy must retain one authority plus four instruction/native/GC/poll routes")
    for route in (
        "return reachSafepoint(ExecutionSafepointKind::Poll, 0)",
        "return reachSafepoint(ExecutionSafepointKind::Instruction, 1)",
        "return reachSafepoint(ExecutionSafepointKind::NativeWork, units)",
        "return reachSafepoint(ExecutionSafepointKind::GcAssist, units)",
    ):
        require(route in policy, f"execution path bypasses the unified safepoint: {route}")

    terminal = re.search(r"ExecutionStopReason terminalStop\(\).*?\n    }", policy, re.DOTALL)
    require(terminal is not None, "terminal stop authority is missing")
    terminal_text = terminal.group(0)
    require(terminal_text.index("requested.load") < terminal_text.index("Clock::now"),
            "terminal priority must remain cancellation before deadline")
    require(policy.index("terminalStop()", policy.index("reachSafepoint")) <
            policy.index("remainingInstructions_", policy.index("reachSafepoint")),
            "terminal checks must precede instruction budgets")

    require_tokens(lua_state_header, ("runAutomaticGcAssist",), "LuaState GC-assist boundary")
    require_tokens(lua_state_source, (
        "policy.pollStop()", "gc.getWorkStatistics().totalWorkUnits", "gc.maybeCollectAutomatic(this)",
        "policy.consumeObservedGcWork(beforeWork, afterWork)",
    ), "LuaState GC-assist implementation")
    raw_gc_sites = []
    for path in (root / "src" / "vm").rglob("*.cpp"):
        text = path.read_text(encoding="utf-8")
        if "maybeCollectAutomatic" in text and path != root / "src/vm/state/execution_state.cpp":
            raw_gc_sites.append(path.relative_to(root).as_posix())
    require(not raw_gc_sites, f"VM automatic GC bypasses the safepoint boundary: {raw_gc_sites}")
    for relative in (
        "src/vm/vm_ops.cpp", "src/vm/vm_handlers/vm_handlers_table.cpp",
        "src/vm/vm_handlers/vm_handlers_global_upvalue.cpp",
    ):
        require("runAutomaticGcAssist" in read(root, relative),
                f"automatic GC hotspot omits unified assist: {relative}")

    require_tokens(runtime, (
        "publicSafepointKind", "PublicExecutionObserver", "ExecutionPolicyScope",
        "beginGcWorkWindow", "finishGcWorkWindow", "DebugInterruptHandle::requestInterrupt",
        "Isolate::debugInterruptHandle", "wrongThreadError()", "callbackActive()",
        "Luax execution stopped at the final safepoint",
    ), "runtime publication and lifecycle")
    require_tokens(contract, (
        "native work reaches the unified observer", "ExecutionCell GC delta and unified safepoint accounting",
        "interrupt storm coalesces", "debug interrupt handle acquisition remains owner-thread only",
        "debug interrupt handle expires with the Isolate",
    ), "direct runtime evidence")
    require_tokens(consumer, (
        "debugInterruptHandle", "requestInterrupt", "SafepointKind::debug_interrupt",
        "debugInterruptSafepoints", "debugInterruptRequested",
    ), "installed SDK evidence")

    require_tokens(architecture, (
        "LUX-404", "cancellation → deadline → budget", "instruction", "native_work", "gc_assist",
        "debug_interrupt", "absolute baseline", "coalescing", "ExecutionCell", "不是 debugger API",
    ), "unified-safepoint architecture")
    require("unified-execution-safepoints.md" in typed_execution,
            "typed execution documentation does not advance to LUX-404")
    require("LUX-404" in metrics and "统一 safepoint" in retired_debugger,
            "metrics/debugger boundaries do not describe LUX-404")
    require_tokens(ledger, (
        "`src/runtime/execution_policy.hpp`", "`src/vm/state/execution_state.cpp`",
        "`tests/contract/luax_unified_safepoint_contract.cpp`", "VM/src/lvmexecute.cpp",
        "tests/conformance/interrupt.luau",
    ), "pinned Luau provenance")
    require("| M0–M6 Luax Core | 已验证 |" in plan,
            "plan does not preserve the verified Core milestone")
    require_tokens(cmake, (
        "luax_m4_unified_safepoint_contract", "verify_m4_unified_safepoint_contract.py",
        "luax_unified_safepoint_contract", "lux-404", "--artifact safepoint=",
    ), "CTest and symbol evidence")

    print("Luax LUX-404 contract passed: execution, native work, GC assists, and debug signals share one safepoint authority.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
