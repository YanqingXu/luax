#!/usr/bin/env python3
"""Verify BIND-401/402 structured asynchronous return lowering."""

from __future__ import annotations

import argparse
from pathlib import Path


def read(root: Path, relative: str) -> str:
    path = root / relative
    if not path.is_file():
        raise SystemExit(f"BIND-401/402 contract failed: missing {relative}")
    return path.read_text(encoding="utf-8")


def require(text: str, token: str, context: str) -> None:
    if token not in text:
        raise SystemExit(f"BIND-401/402 contract failed: {context} is missing {token!r}")


def reject(text: str, token: str, context: str) -> None:
    if token in text:
        raise SystemExit(f"BIND-401/402 contract failed: {context} contains forbidden {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    root = parser.parse_args().root.resolve()

    async_return = read(root, "include/luax/bind/AsyncReturn.hpp")
    function = read(root, "include/luax/bind/Function.hpp")
    overload = read(root, "include/luax/bind/Overload.hpp")
    umbrella = read(root, "include/luax/bind/Bind.hpp")
    host = read(root, "include/luax/Host.hpp")
    host_internal = read(root, "src/luax/host_internal.hpp")
    runtime = read(root, "src/luax/runtime.cpp")
    contract = read(root, "tests/contract/luax_bind_async_return_contract.cpp")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    package_bind = read(root, "tests/packaging/consumer/bind_main.cpp")
    package_runtime = read(root, "tests/packaging/consumer/luax_main.cpp")
    installed = read(root, "tools/verify_luax_installed_sdk.py")
    architecture = read(root, "docs/architecture/bind-structured-async-returns.md")
    plan = read(root, "plan.md")
    cmake = read(root, "CMakeLists.txt")

    for token in (
        "template <typename T> struct AsyncReturnCodec;",
        "template <typename Completion = void> class AsyncReturn",
        "AsyncReturn(const AsyncReturn&) = delete",
        "using completion_type = Completion",
        "concept AsyncReturnEncodable",
        "noexcept -> std::same_as<Result<HostSuspend>>",
        "using AsyncCompletion",
        "suspendAsyncReturn",
        "HostSuspend suspension_",
    ):
        require(async_return, token, "public explicit async return codec")
    for forbidden in (
        "ContinuationHandle",
        "TransferValue",
        "coroutine_handle",
        "shared_ptr",
        "std::function",
        "std::thread",
    ):
        reject(async_return, forbidden, "data-only async return header")

    for token in (
        "HostFunctionResultMode::structured_async",
        "appendReturnShapes<AsyncCompletion<typename Traits::return_type>>",
        "functionAsyncReturnEncodable",
        "CompletionPacketEncodable<Completion>",
        "functionReturnEncodable<Return> != functionAsyncReturnEncodable<Return>",
        "auto suspension = suspendAsyncReturn",
        "return HostStep::suspended(std::move(*suspension))",
        "Result<HostStep> invokeFunction",
    ):
        require(function, token, "single sync/async function lowering")
    require(overload, "auto step = invokeFunction<Traits>", "mixed overload lowering")
    require(umbrella, "#include <luax/bind/AsyncReturn.hpp>", "installed Bind umbrella")

    for token in (
        "enum class HostFunctionResultMode",
        "completed",
        "structured_async",
        "HostFunctionResultMode resultMode = HostFunctionResultMode::completed",
    ):
        require(host, token, "public Host descriptor mode")
    require(function, "static_cast<std::uint8_t>(signature.resultMode)",
            "async-aware compatibility identity")
    require(host_internal, "sizeof(std::uint8_t)", "descriptor result-mode accounting")
    require(runtime, "Luax Host function descriptor has an invalid result mode",
            "fail-closed descriptor registration")

    for token in (
        "ApprovedTask",
        "RejectedTask",
        "BorrowedCompletionTask",
        "!BindFunctionAvailable<RawSuspendCallable>",
        "!BindFunctionAvailable<UnapprovedTaskCallable>",
        "!BindFunctionAvailable<BorrowedCompletionCallable>",
        "sync and structured-async signatures have distinct compatibility identities",
        "deterministic overload retains per-signature completion mode",
        "custom Task completion uses the existing TransferValue resume path",
        "Runtime validates codec-produced AwaitRequest before publication",
        "Bind async returns reuse M6 winner/release accounting without a second state machine",
        "manual descriptor rejects an unknown result mode before publication",
    ):
        require(contract, token, "direct BIND-401/402 contract")

    fixtures = (
        "bind_async_raw_host_suspend.cpp",
        "bind_async_unapproved_task.cpp",
        "bind_async_borrowed_completion.cpp",
    )
    for fixture in fixtures:
        require(compile_fail_cmake, fixture, "negative compile graph")
        if not (root / "tests" / "contract" / "compile_fail" / fixture).is_file():
            raise SystemExit(f"BIND-401/402 contract failed: missing negative fixture {fixture}")
    for token in (
        "LUAX_BIND_ASYNC_RAW_HOST_SUSPEND_COMPILES",
        "LUAX_BIND_ASYNC_UNAPPROVED_TASK_COMPILES",
        "LUAX_BIND_ASYNC_BORROWED_COMPLETION_COMPILES",
    ):
        require(cmake, token, "configure-time fail-closed gate")

    for text, context in ((package_bind, "installed Bind-only consumer"),
                          (package_runtime, "installed Runtime consumer")):
        require(text, "luax::bind::AsyncReturn<std::int64_t>", context)
        require(text, "luax::bind::function", context)
    require(package_bind, "HostFunctionResultMode::structured_async", "installed descriptor mode")
    require(package_runtime, "isolate->resume(installedSuspension->continuation",
            "installed structured-async execution")
    require(package_runtime, "isolate->cancel(installedCancelPending->continuation)",
            "installed structured-async cancellation")
    require(installed, '"AsyncReturn.hpp"', "installed header inventory")

    for token in (
        "explicitly approved C++ async return types",
        "AsyncReturnCodec<T>",
        "move-only",
        "data-only",
        "HostStep::suspended",
        "ContinuationHandle",
        "resultMode",
        "distinct compatibility identities",
        "BIND-403",
        "owner-queue packet",
    ):
        require(architecture, token, "documented structured-async boundary")
    require(plan, "`BIND-401`（已完成）", "completed codec task")
    require(plan, "`BIND-402`（已完成）", "completed lowering task")
    require(plan, "`BIND-403`（已完成）", "completed detached completion task")
    require(plan, "`integration: converge generic script runtime port`（LUX-701）", "next task queue")

    for token in (
        "luax_bind_async_return_architecture_contract",
        "luax_bind_async_return_contract",
        "bind-401",
        "bind-402",
        "sanitizer-contract",
        "--artifact bind-async=$<TARGET_FILE:luax_bind_async_return_contract>",
    ):
        require(cmake, token, "registered build/static/symbol gates")

    bind_headers = "\n".join(
        path.read_text(encoding="utf-8") for path in sorted((root / "include" / "luax" / "bind").glob("*.hpp"))
    )
    for forbidden in ("sol::", "lua_State", "lua_CFunction", "Lua::", "ContinuationState"):
        reject(bind_headers, forbidden, "Bind public dependency boundary")

    print(
        "BIND-401/402 structured async return contract passed: only explicitly approved owned types lower to "
        "HostSuspend, descriptors distinguish completion mode, and Runtime/M6 retain sole continuation ownership"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
