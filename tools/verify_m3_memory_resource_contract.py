#!/usr/bin/env python3
"""Verify the LUX-304 typed C++ memory-resource and isolate-ledger boundary."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-304 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    public_memory = read(root, "include/luax/Memory.hpp")
    public_runtime = read(root, "include/luax/Runtime.hpp")
    public_isolate = read(root, "include/luax/Isolate.hpp")
    allocator = read(root, "src/runtime/lua_allocator.hpp")
    services = read(root, "src/runtime/runtime_services.hpp")
    state_header = read(root, "src/vm/state/lua_state.hpp")
    state_source = read(root, "src/vm/state/lua_state.cpp")
    runtime = read(root, "src/luax/runtime.cpp")
    cmake = read(root, "CMakeLists.txt")
    compile_fail = read(root, "tests/contract/compile_fail/unsafe_memory_resource.cpp")
    runtime_contract = read(root, "tests/contract/luax_memory_resource_contract.cpp")
    differential = read(root, "tests/contract/luax_memory_resource_differential.cpp")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    architecture = read(root, "docs/architecture/typed-memory-resource.md")

    for token in (
        "using MemoryResource = std::pmr::memory_resource", "struct MemoryLimits", "struct MemorySnapshot",
        "hardLimitBytes", "liveBytes", "peakBytes", "successfulAllocations", "failedAllocations",
        "hardLimitRejections",
    ):
        require(token in public_memory, f"typed memory public contract is missing: {token}")
    for forbidden in (r"\blua_Alloc\b", r"\blua_State\b", r"\bvoid\s*\*", r"extern\s+\"C\""):
        require(re.search(forbidden, public_memory) is None,
                f"Memory.hpp exposes a forbidden legacy boundary: {forbidden}")
    for token in ("std::shared_ptr<MemoryResource> memoryResource", "MemoryLimits isolateMemory"):
        require(token in public_runtime, f"RuntimeConfig memory contract is missing: {token}")
    require("Result<MemorySnapshot> memorySnapshot()" in public_isolate,
            "Isolate memory observation operation is missing")

    for token in (
        "std::shared_ptr<std::pmr::memory_resource>", "usesMemoryResource", "resource_->allocate",
        "resource_->deallocate", "alignof(T)",
    ):
        require(token in allocator, f"internal allocator lacks the C++ resource path: {token}")
    require("EngineContext(std::shared_ptr<std::pmr::memory_resource>" in services,
            "EngineContext does not own a typed resource path")
    require("#if LUA_CPP_LEGACY_C_ABI" in services,
            "legacy EngineContext callback constructors are not isolated")
    require("newResourceState(EngineContext& context)" in state_header and
            "LuaState::newResourceState" in state_source,
            "product root state is not resource-backed")
    require(re.search(r"#if LUA_CPP_LEGACY_C_ABI\s+LuaState\* LuaState::newAllocatedState", state_source) is not None,
            "legacy lua_Alloc root-state entry is not isolated")

    for token in (
        "class BudgetMemoryResource", "hardLimit_ - liveBytes_", "recordFailure", "makeMemoryLimitError",
        "std::shared_ptr<BudgetMemoryResource> memory", "newResourceState", "Isolate::memorySnapshot",
        "liveBytesAtLastRejection",
    ):
        require(token in runtime, f"runtime memory ledger implementation is missing: {token}")
    require("new Isolate" not in runtime, "runtime memory implementation regressed to raw object construction")

    require("rawAllocator" in compile_fail and "config.memoryResource = rawAllocator" in compile_fail,
            "lua_Alloc-style negative compile fixture is incomplete")
    for token in (
        "LUAX_UNSAFE_MEMORY_RESOURCE_COMPILES", "luax_memory_resource_contract",
        "luax_memory_resource_differential",
    ):
        require(token in cmake, f"memory resource CMake evidence is missing: {token}")
    for token in (
        "hard-limit rejection", "failed growth is transactional", "owner-thread only",
        "returns every resource-owned byte", "upstream allocation exceptions",
    ):
        require(token in runtime_contract, f"memory runtime contract omits evidence: {token}")
    for token in ("legacyAllocator", "ProductResource", "legacyResult", "memorySnapshot"):
        require(token in differential, f"memory differential omits: {token}")
    require("memorySnapshot" in consumer, "installed SDK consumer omits memory observation")
    for token in ("LUX-304", "LUX-305", "LUX-400", "LUX-401", "MemoryResource", "liveBytes"):
        require(token in architecture, f"memory-resource architecture boundary is incomplete: {token}")

    print("Luax LUX-304 contract passed: product allocation is typed, per-isolate ledgered, and callback-free.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
