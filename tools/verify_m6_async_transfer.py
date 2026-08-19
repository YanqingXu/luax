#!/usr/bin/env python3
"""Verify the LUX-602 neutral AwaitRequest and TransferValue boundary."""

from __future__ import annotations

import argparse
from pathlib import Path


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-602 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"LUX-602 contract failed: {context} contains forbidden {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    async_api = (root / "include/luax/Async.hpp").read_text(encoding="utf-8")
    host = (root / "include/luax/Host.hpp").read_text(encoding="utf-8")
    execution = (root / "include/luax/Execution.hpp").read_text(encoding="utf-8")
    isolate = (root / "include/luax/Isolate.hpp").read_text(encoding="utf-8")
    runtime = (root / "src/luax/runtime.cpp").read_text(encoding="utf-8")
    contract = (root / "tests/contract/luax_structured_continuation_contract.cpp").read_text(encoding="utf-8")
    architecture = (root / "docs/architecture/async-await-transfer-boundary.md").read_text(encoding="utf-8")
    plan = (root / "plan.md").read_text(encoding="utf-8")

    for token in (
        "class TransferValue", "TransferValueKind::tagged_scalar", "TransferValueKind::array",
        "TransferValueKind::object", "std::bit_cast<std::uint64_t>",
        "struct TransferValueLimits", "validateTransferValues(", "TransferValue object keys must be unique",
    ):
        require(async_api, token, "bounded pointer-free transfer surface")
    for token in (
        "struct RpcAwait", "struct RepositoryAwait", "struct TimerAwait", "struct ActorMessageAwait",
        "using AwaitRequest = std::variant<RpcAwait, RepositoryAwait, TimerAwait, ActorMessageAwait>",
        "validateAwaitRequest(", "valueless_by_exception()", "maxRequestBytes", "maxTimerDelayNanoseconds",
    ):
        require(async_api, token, "neutral await surface")
    for token in ("ObjectHandle", "RetainedValueHandle", "std::shared_ptr", "std::unique_ptr",
                  "std::function", "std::move_only_function", "Lua::"):
        reject(async_api, token, "TransferValue/AwaitRequest storage")

    require(host, "AwaitRequest request;", "HostSuspend request ownership")
    require(execution, "AwaitRequest request;", "published suspension request ownership")
    require(isolate, "std::span<const TransferValue> values", "owner resume transfer boundary")
    reject(isolate, "resume(ContinuationHandle continuation,\n                                                std::span<const ValueView>",
           "legacy borrowed resume boundary")

    for token in (
        "validateRuntimeAwaitRequest", "validateTransferTaggedScalars", "pushTransferValue",
        "config.awaitRequests.transferValue", "HostResourceKind::retained_bytes",
        "HostResourceKind::copy_bytes", "std::this_thread::get_id() != control_->owner",
    ):
        require(runtime, token, "Runtime validation, metering, and owner publication")
    for token in (
        "neutral AwaitRequest variant validation", "owner-thread resume enforcement",
        "pointer-free structured TransferValue reaches script", "nested TransferValue depth limit",
        "AwaitRequest name limit", "TimerAwait delay limit", "validation failure preserves pending continuation",
        "structured TransferValue is metered before VM materialization",
    ):
        require(contract, token, "dynamic LUX-602 evidence")
    for token in (
        "owner queue", "pointer-free", "RpcAwait", "RepositoryAwait", "TimerAwait", "ActorMessageAwait",
        "canonical", "LUX-603", "YanGameServer",
    ):
        require(architecture, token, "documented async transfer boundary")
    require(plan, "`LUX-602`（已完成）", "implementation plan evidence")
    require(plan, "`LUX-603`（已完成）", "completed terminal arbitration successor")
    require(plan, "`LUX-604`（已完成）", "completed continuation-budget successor")
    require(plan, "`LUX-605`（已完成）", "completed continuation-race successor")
    require(plan, "`BIND-401`（已完成）", "completed Bind async return codec")
    require(plan, "`BIND-402`（已完成）", "completed Bind async callable lowering")
    require(plan, "`BIND-403`（已完成）", "completed detached Bind completion boundary")
    require(plan, "`integration: authorize YanGameServer Luax adapter`（LUX-700）",
            "queue advancement beyond the Bind workflow")

    for text, context in ((async_api, "public async API"), (host, "Host suspension API"),
                          (execution, "execution API"), (isolate, "Isolate API"),
                          (runtime, "Runtime implementation")):
        reject(text, "YanGameServer", context)

    print("LUX-602 neutral AwaitRequest and pointer-free TransferValue contract passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
