#!/usr/bin/env python3
"""验证 LUX-602 中立 AwaitRequest 与 TransferValue 边界。"""

from __future__ import annotations

from cpp_namespace_boundary import INTERNAL_NAMESPACE_PATTERN

import argparse
import re
from pathlib import Path

from runtime_facade_sources import read_runtime_facade
from cpp_type_spelling import canonical_type_code


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"LUX-602 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"LUX-602 contract failed: {context} contains forbidden {token!r}")


def reject_transfer_ownership(text: str) -> None:
    # Preserve the original forbidden-token checks and additionally inspect exact
    # public aliases, including qualified spellings separated by comments.
    text += "\n" + canonical_type_code(text)
    for token in ("ObjectHandle", "RetainedValueHandle", "std::shared_ptr", "std::unique_ptr",
                  "std::function", "std::move_only_function", "Lua::"):
        reject(text, token, "TransferValue/AwaitRequest storage")
    if re.search(INTERNAL_NAMESPACE_PATTERN, text):
        raise SystemExit("LUX-602 contract failed: TransferValue/AwaitRequest storage "
                         "contains forbidden internal namespace")
    if re.search(r"\bPtr(?:\s|/\*[\s\S]*?\*/|//[^\r\n]*(?:\r\n|\r|\n|$))*<", text):
        raise SystemExit("LUX-602 contract failed: TransferValue/AwaitRequest storage "
                         "contains forbidden 'Ptr<...>'")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    async_api = (root / "include/luax/Async.hpp").read_text(encoding="utf-8")
    host = (root / "include/luax/Host.hpp").read_text(encoding="utf-8")
    execution = (root / "include/luax/Execution.hpp").read_text(encoding="utf-8")
    isolate = (root / "include/luax/Isolate.hpp").read_text(encoding="utf-8")
    runtime = read_runtime_facade(root)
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
    reject_transfer_ownership(async_api)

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
    require(plan, "| M0–M6 Luax Core | 已验证 |", "current Core milestone evidence")
    require(plan, "| `Luax::Bind` | 已验证 |", "current Bind milestone evidence")

    for text, context in ((async_api, "public async API"), (host, "Host suspension API"),
                          (execution, "execution API"), (isolate, "Isolate API"),
                          (runtime, "Runtime implementation")):
        reject(text, "YanGameServer", context)

    print("LUX-602 neutral AwaitRequest and pointer-free TransferValue contract passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
