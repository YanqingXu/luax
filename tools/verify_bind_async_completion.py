#!/usr/bin/env python3
"""验证 BIND-403 独立类型化完成对象与所有者队列边界。"""

from __future__ import annotations

from cpp_namespace_boundary import INTERNAL_NAMESPACE_PATTERN

import argparse
import re
from pathlib import Path

from configured_contracts import ConfiguredContracts, add_configuration_arguments
from verify_bind_component_contract import BIND_CONTRACTS
from cpp_type_spelling import canonicalize_public_type_aliases


def read(root: Path, relative: str) -> str:
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"BIND-403 contract failed: missing {relative}")
    return canonicalize_public_type_aliases(path.read_text(encoding="utf-8"))


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"BIND-403 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"BIND-403 contract failed: {context} contains forbidden {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    add_configuration_arguments(parser)
    args = parser.parse_args()
    root = args.root.resolve()
    configured = ConfiguredContracts.from_arguments(root, args)
    name = "luax_bind_async_completion_contract"
    artifact, extra_links, fixtures = BIND_CONTRACTS["async_completion"]
    configured.native(name, f"tests/contract/{name}.cpp", ("Luax::Bind",) + extra_links, ("sanitizer-contract",))
    configured.negatives(fixtures)
    configured.symbols({artifact: name})
    configured.packaging()
    configured.python("luax_bind_async_completion_architecture_contract",
                      "tools/verify_bind_async_completion.py", ("bind-403",))

    completion = read(root, "include/luax/bind/AsyncCompletion.hpp")
    async_return = read(root, "include/luax/bind/AsyncReturn.hpp")
    function = read(root, "include/luax/bind/Function.hpp")
    umbrella = read(root, "include/luax/bind/Bind.hpp")
    contract = read(root, "tests/contract/luax_bind_async_completion_contract.cpp")
    package_bind = read(root, "tests/packaging/consumer/bind_main.cpp")
    package_runtime = read(root, "tests/packaging/consumer/luax_main.cpp")
    installed = read(root, "tools/verify_luax_installed_sdk.py")
    architecture = read(root, "docs/architecture/bind-detached-async-completions.md")
    transfer_architecture = read(root, "docs/architecture/async-await-transfer-boundary.md")
    plan = read(root, "plan.md")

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
        "std::thread producer",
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
    require(plan, "| `Luax::Bind` | 已验证 |", "current Bind milestone evidence")

    bind_headers = "\n".join(
        path.read_text(encoding="utf-8") for path in sorted((root / "include" / "luax" / "bind").glob("*.hpp"))
    )
    for forbidden in ("sol::", "lua_State", "lua_CFunction", "Lua::", "ContinuationState"):
        reject(bind_headers, forbidden, "Bind public dependency boundary")

    if re.search(INTERNAL_NAMESPACE_PATTERN, bind_headers):
        raise SystemExit("Bind public dependency boundary contains forbidden internal namespace")

    print(
        "BIND-403 detached async completion contract passed: approved typed completions become bounded, "
        "handle-free owner-queue packets and only the owner enters the existing M6 resume/cancel arbitration"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
