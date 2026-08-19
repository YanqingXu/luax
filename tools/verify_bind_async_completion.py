#!/usr/bin/env python3
"""Verify BIND-403 detached typed completion and owner-queue boundaries."""

from __future__ import annotations

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"BIND-403 contract failed: missing {relative}")
    return path.read_text(encoding="utf-8")


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"BIND-403 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"BIND-403 contract failed: {context} contains forbidden {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    completion = read(root, "include/luax/bind/AsyncCompletion.hpp")
    async_return = read(root, "include/luax/bind/AsyncReturn.hpp")
    function = read(root, "include/luax/bind/Function.hpp")
    umbrella = read(root, "include/luax/bind/Bind.hpp")
    contract = read(root, "tests/contract/luax_bind_async_completion_contract.cpp")
    compile_fail = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    package_bind = read(root, "tests/packaging/consumer/bind_main.cpp")
    package_runtime = read(root, "tests/packaging/consumer/luax_main.cpp")
    installed = read(root, "tools/verify_luax_installed_sdk.py")
    architecture = read(root, "docs/architecture/bind-detached-async-completions.md")
    transfer_architecture = read(root, "docs/architecture/async-await-transfer-boundary.md")
    plan = read(root, "plan.md")
    cmake = read(root, "CMakeLists.txt")

    for token in (
        "struct AsyncCompletionLimits",
        "fromRuntimeConfig",
        "TransferValueLimits transferValues",
        "std::vector<TaggedScalarType> taggedScalarTypes",
        "enum class AsyncCompletionPacketKind",
        "class AsyncCompletionFailure",
        "class AsyncCompletionPacket",
        "AsyncCompletionPacket(const AsyncCompletionPacket&) = delete",
        "std::variant<Values, AsyncCompletionFailure> outcome_",
        "concept CompletionPacketEncodable",
        "class AsyncCompletionEncoder",
        "using completion_type = AsyncCompletion<async_return_type>",
    ):
        require(completion, token, "public detached completion API")
    for token in (
        "#include <luax/Isolate.hpp>",
        "#include <luax/Runtime.hpp>",
        "ContinuationHandle",
        "shared_ptr",
        "std::function",
        "std::thread",
        "ExecutionCell",
        "YanGameServer",
    ):
        reject(completion, token, "handle-free completion header")
    require(umbrella, "#include <luax/bind/AsyncCompletion.hpp>", "installed Bind umbrella")

    for token in (
        "ReturnSink sink",
        "encodeReturn(sink",
        "detachCompletionValue",
        "preflightCompletionValues",
        "object handles cannot cross an async completion",
        "validateTransferValues(values, transferLimits)",
        "transferLimits.maxStringBytes = std::min",
        "transferLimits.maxBufferBytes = std::min",
        "AsyncCompletionPacketAccess::failed",
        "maxErrorBytes",
        "failure.location_.reset()",
        "failure.stopReason_ == StopReason::completed || failure.stopReason_ == StopReason::yielded",
        "return Error(code_, phase_, message_",
    ):
        require(completion, token, "strict bounded packet construction")
    reject(completion, "error.cause()", "detached failure storage")
    require(function, "CompletionPacketEncodable<Completion>",
            "async binding rejects non-transferable declared completion types")
    require(async_return, "using AsyncCompletion", "approved completion linkage")

    for token in (
        "BoundedOwnerQueue",
        "std::array<std::optional<luax::bind::AsyncCompletionPacket>, 2>",
        "void produceCompletion(Encoder encoder, Completion completion, BoundedOwnerQueue& queue",
        "std::jthread producer",
        "typed tuple becomes a bounded TransferValue packet",
        "duplicate packet loses M6 arbitration",
        "late completion loses M6 arbitration",
        "shared Error cause does not cross the owner queue",
        "producer-side result limits become a bounded failure packet",
        "non-terminal Task error is normalized to an applicable failure",
        "void completion becomes an empty values packet",
        "bounded queue rejects overload without caller-thread fallback",
        "TransferValue total bytes are checked before detached payload copies",
        "result buffer bytes are bounded before packet construction",
        "misdeclared custom codec cannot leak an object handle into a packet",
        "detached packets reuse M6 winner/loser and exactly-once release metrics",
    ):
        require(contract, token, "direct producer/owner contract")
    producer_start = contract.index("void produceCompletion(")
    producer_end = contract.index("void enqueueOnForeignThread", producer_start)
    producer = contract[producer_start:producer_end]
    for forbidden in ("Isolate", "Continuation", "resume(", "cancel(", "ExecutionSuspended"):
        reject(producer, forbidden, "foreign producer surface")

    fixtures = (
        "bind_async_completion_object_handle.cpp",
        "bind_async_completion_direct_packet.cpp",
    )
    for fixture in fixtures:
        require(compile_fail, fixture, "negative compile graph")
        if not (root / "tests" / "contract" / "compile_fail" / fixture).is_file():
            raise SystemExit(f"BIND-403 contract failed: missing negative fixture {fixture}")
    for token in (
        "LUAX_BIND_ASYNC_COMPLETION_OBJECT_HANDLE_COMPILES",
        "LUAX_BIND_ASYNC_COMPLETION_DIRECT_PACKET_COMPILES",
    ):
        require(cmake, token, "configure-time fail-closed gate")

    for token in (
        "AsyncCompletionEncoder<luax::bind::AsyncReturn<std::int64_t>>",
        "completionEncoder.encode(42)",
        "completionPacket.values()",
    ):
        require(package_bind, token, "installed Bind-only consumer")
    for token in (
        "AsyncCompletionLimits::fromRuntimeConfig(runtimeConfig)",
        "completionEncoder.encode(41)",
        "installedCompletion.values()",
        "isolate->resume(installedSuspension->continuation",
    ):
        require(package_runtime, token, "installed Runtime consumer")
    require(installed, '"AsyncCompletion.hpp"', "installed header inventory")

    for token in (
        "BIND-403",
        "AsyncCompletionEncoder<AsyncReturnType>",
        "move-only AsyncCompletionPacket",
        "ValueCodec",
        "TransferValue",
        "bounded owner queue",
        "resume(values) / cancel(error)",
        "不含 continuation identity",
        "M7 adapter",
    ):
        require(architecture, token, "documented detached completion boundary")
    require(transfer_architecture, "`BIND-403` 已用 handle-free encoder",
            "M6 transfer boundary integration")
    require(plan, "`BIND-403`（已完成）", "completed plan item")
    require(plan, "BIND 原生 C++23 绑定工作流 | 已关闭", "closed Bind workflow")
    require(plan, "`integration: converge generic script runtime port`（LUX-701）", "next queue item")

    for token in (
        "luax_bind_async_completion_architecture_contract",
        "luax_bind_async_completion_contract",
        "bind-403",
        "sanitizer-contract",
        "--artifact bind-completion=$<TARGET_FILE:luax_bind_async_completion_contract>",
    ):
        require(cmake, token, "registered build/static/symbol gates")

    bind_headers = "\n".join(
        path.read_text(encoding="utf-8") for path in sorted((root / "include" / "luax" / "bind").glob("*.hpp"))
    )
    for forbidden in ("sol::", "lua_State", "lua_CFunction", "Lua::", "ContinuationState"):
        reject(bind_headers, forbidden, "Bind public dependency boundary")

    print(
        "BIND-403 detached async completion contract passed: approved typed completions become bounded, "
        "handle-free owner-queue packets and only the owner enters the existing M6 resume/cancel arbitration"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
