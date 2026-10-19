#!/usr/bin/env python3
"""验证 LUX-300 类型化 HostFunction 产品边界。"""

from __future__ import annotations

from cpp_namespace_boundary import INTERNAL_NAMESPACE_PATTERN

from cmake_evidence import read_cmake_evidence

import argparse
import re
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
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
                      r"\bvoid\s*\*", r"extern\s+\"C\"", INTERNAL_NAMESPACE_PATTERN):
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
    # M1 根据配置后的 CMake 属性检查实际 Host 归属及 Runtime 不含编译器的依赖，
    # 包括位于其他文件中的声明。

    for token in ("HostFunctionAccess::invoke", "detachHostArgument", "pushHostResult",
                  "HostCallError", "isHostFunction"):
        require(token in vm_call, f"VM typed Host dispatch is missing: {token}")
    # 注册与重入由 luax_host_function_contract 验证：
    # 错误线程注册、重复发布、同一 Runtime 的回调重入、
    # 抛出异常的回调以及过期句柄。实现可以使用
    # 共享操作守卫或拆分后的 Runtime 编译单元。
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
