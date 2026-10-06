#!/usr/bin/env python3
"""Verify the LUX-300 typed HostFunction product boundary."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-300 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def verify_host_surface(root: Path) -> None:
    public_host = read(root, "include/luax/Host.hpp")
    public_isolate = read(root, "include/luax/Isolate.hpp")
    function = read(root, "src/core/function.hpp")
    vm_call = read(root, "src/vm/vm_call.cpp")
    cmake = read(root, "CMakeLists.txt")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")

    for token in ("class HostCallContext", "class HostStep", "class HostFunction",
                  "MoveOnlyFunction", "Result<HostStep>", "std::span<const ValueView>"):
        require(token in public_host, f"typed Host public contract is missing: {token}")
    for forbidden in (r"\blua_State\b", r"\bLuaState\b", r"\blua_CFunction\b",
                      r"\bvoid\s*\*", r"extern\s+\"C\"", r"\bLua::"):
        require(re.search(forbidden, public_host) is None,
                f"Host.hpp exposes a forbidden legacy boundary: {forbidden}")
    require("HostFunction(const HostFunction&) = delete" in public_host and
            "HostFunction& operator=(const HostFunction&) = delete" in public_host,
            "HostFunction must remain move-only")
    require(re.search(
        r"registerHostFunction\(ModuleHandle module,\s*std::string_view name,\s*HostFunction function\)",
        public_isolate,
    ) is not None, "Isolate typed Host registration is missing")

    require("enum class Kind" in function and "luax::HostFunction" in function and
            "isNativeCallable" in function,
            "internal Function does not model the typed Script/Host/Native alternatives")
    for forbidden in ("LUA_CPP_LEGACY_C_ABI", "ApiCFunction", "CFunction", "legacyCallbackStorage_"):
        require(forbidden not in function,
                f"internal Function retains legacy callback representation: {forbidden}")
    require("LUA_CPP_LEGACY_C_ABI" not in cmake,
            "the build graph must not retain a deleted legacy ABI mode")
    # M1 checks concrete Host ownership and compiler-free Runtime dependencies
    # from configured CMake properties, including declarations in other files.

    for token in ("HostFunctionAccess::invoke", "detachHostArgument", "pushHostResult",
                  "HostCallError", "isHostFunction"):
        require(token in vm_call, f"VM typed Host dispatch is missing: {token}")
    # Registration and reentrancy are enforced by luax_host_function_contract:
    # wrong-thread registration, duplicate publication, same-Runtime callback
    # reentry, throwing callbacks, and stale handles. Their implementation may
    # use shared operation guards or separate Runtime translation units.
    require("unsafe_host_callback.cpp" in compile_fail_cmake and
            "LUAX_UNSAFE_HOST_CALLBACK_COMPILES" in cmake,
            "raw-pointer Host callback negative compile contract is missing")
    require("luax_host_function_contract" in cmake,
            "typed Host runtime contract target is missing")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    verify_host_surface(args.root.resolve())
    print("Luax LUX-300 contract passed: typed Host boundary and registered compile/runtime contracts.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
