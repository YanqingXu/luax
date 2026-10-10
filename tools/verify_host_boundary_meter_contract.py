#!/usr/bin/env python3
"""验证 LUX-406/BIND-200 共享 Host 边界计量合同。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    require(path.is_file(), f"missing Host-boundary artifact: {relative}")
    return path.read_text(encoding="utf-8")


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    host = read(root, "include/luax/Host.hpp")
    runtime_api = read(root, "include/luax/Runtime.hpp")
    execution = read(root, "include/luax/Execution.hpp")
    metrics = read(root, "include/luax/Metrics.hpp")
    isolate = read(root, "include/luax/Isolate.hpp")
    host_internal = read(root, "src/luax/host_internal.hpp")
    runtime = read_runtime_facade(root, read)
    vm_call = read(root, "src/vm/vm_call.cpp")
    execution_state = read(root, "src/vm/state/execution_state.cpp")
    global_state = read(root, "src/vm/state/global_state.hpp")
    codec = read(root, "include/luax/bind/ValueCodec.hpp")
    function = read(root, "include/luax/bind/Function.hpp")
    overload = read(root, "include/luax/bind/Overload.hpp")
    dynamic_contract = read(root, "tests/contract/luax_host_boundary_meter_contract.cpp")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    architecture = read(root, "docs/architecture/host-boundary-metering-and-bind-descriptors.md")
    ledger = read(root, "upstream/porting-ledger.md")
    plan = read(root, "plan.md")
    cmake = read(root, "CMakeLists.txt")

    require_tokens(host, (
        "enum class HostResourceKind", "argument_bytes", "result_bytes", "copy_bytes",
        "conversion_bytes", "retained_bytes", "effect_bytes", "diagnostic_bytes",
        "struct HostBoundaryLimits", "struct HostBoundarySnapshot", "struct HostBoundaryMetricsSnapshot",
        "struct HostFunctionDescriptor", "compatibilityIdentity", "class HostCallMeter",
        "consumeNativeWork", "reserveRetainedBytes", "consumeEffectBytes", "measureHostValue",
    ), "public Host accounting surface")
    require("HostBoundaryLimits hostBoundary" in runtime_api, "RuntimeConfig omits Host limits")
    require("HostBoundarySnapshot hostBoundary" in execution, "CallResult omits invocation Host snapshot")
    require("HostBoundaryMetricsSnapshot host" in metrics, "Isolate metrics omit Host totals")
    require("lastHostBoundarySnapshot() const noexcept" in isolate, "Isolate omits last Host snapshot")

    require_tokens(host_internal, ("descriptorStorageBytes", "baseNativeWork", "HostCallMeter& meter"),
                   "manual Host bridge")
    require_tokens(global_state, ("setHostCallMeter", "getHostCallMeter", "hostCallMeter_"),
                   "single invocation authority bridge")
    require_tokens(runtime, ("class HostBoundaryMeter", "class HostBoundaryScope", "chargeHostCrossing",
                             "descriptorPeakBytes", "lastHostBoundarySnapshot", "hostMetrics"),
                   "Runtime Host metering")
    require_tokens(vm_call, ("getHostCallMeter", "chargeHostCrossing", "HostFunctionAccess::invoke"),
                   "VM Host metering")
    require_tokens(execution_state, ("protectedCallDepth_ == 1", "lastHostError_", "getApiExceptionMessage",
                                     "失败的调用账本"),
                   "top-level Host failure rollback")

    require_tokens(codec, ("consumeNativeWork", "consumeConversionBytes", "consumeDiagnosticBytes",
                           "measureHostValue(value)", "descriptor_shape"),
                   "Bind codec metering")
    require_tokens(function, ("makeFunctionDescriptor", "makeFunctionSignature",
                              "finalizeCompatibilityIdentity", "appendReturnShapes"),
                   "Bind immutable descriptors")
    require_tokens(overload, ("static constexpr std::array shapes", "descriptor.signatures.reserve",
                              "finalizeCompatibilityIdentity(descriptor)"),
                   "zero-allocation overload matching and order-independent descriptors")
    require("class HostBoundaryMeter" not in codec + function + overload,
            "Bind defines a second Host budget authority")

    require_tokens(dynamic_contract, ("manual Host call uses exact stable logical units",
                                      "conversion budget rejects before the typed callable",
                                      "descriptor budget rejection", "independent of overload order",
                                      "failed native-work invocation publishes only consumed work"),
                   "dynamic Host/Bind evidence")
    require_tokens(consumer, ("finalMetrics->host", "completedInvocations", "descriptorBytes"),
                   "installed SDK Host metrics evidence")
    require_tokens(architecture, ("LUX-406", "BIND-200", "logical", "ExecutionPolicy", "不构成"),
                   "Host boundary architecture")
    require_tokens(ledger, ("Host boundary", "FunctionDescriptor", "BIND-200"),
                   "provenance record")
    require("| M0–M6 Luax Core | 已验证 |" in plan and "| `Luax::Bind` | 已验证 |" in plan,
            "plan does not preserve the verified Core and Bind milestones")
    require_tokens(cmake, ("luax_host_boundary_meter_contract", "verify_host_boundary_meter_contract.py",
                           "bind-200", "lux-406"), "CTest integration")

    print("Luax LUX-406/BIND-200 contract passed: Host and Bind share one logical invocation meter.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
