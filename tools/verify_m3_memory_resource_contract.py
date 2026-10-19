#!/usr/bin/env python3
"""验证 LUX-304 类型化 C++ 内存资源与隔离实例账本边界。"""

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
    require(path.is_file(), f"missing LUX-304 artifact: {relative}")
    return canonicalize_public_type_aliases(path.read_text(encoding="utf-8"))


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
    hierarchy = read(root, "src/luax/hierarchical_memory_resource.hpp") + read(
        root, "src/luax/hierarchical_memory_resource.cpp"
    )
    state_header = read(root, "src/vm/state/lua_state.hpp")
    state_source = read(root, "src/vm/state/execution_state.cpp")
    runtime = read_runtime_facade(root, read)
    cmake = read(root, "CMakeLists.txt")
    compile_fail = read(root, "tests/contract/compile_fail/unsafe_memory_resource.cpp")
    runtime_contract = read(root, "tests/contract/luax_memory_resource_contract.cpp")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    architecture = read(root, "docs/architecture/typed-memory-resource.md")

    for token in (
        "using MemoryResource = std::pmr::memory_resource", "struct MemoryBudgetLimits", "struct MemoryLimits",
        "struct MemoryLedgerSnapshot", "struct MemorySnapshot", "hardLimitBytes", "liveBytes", "peakBytes",
        "successfulAllocations", "failedAllocations", "hardLimitRejections",
    ):
        require(token in public_memory, f"typed memory public contract is missing: {token}")
    for forbidden in (r"\blua_Alloc\b", r"\blua_State\b", r"\bvoid\s*\*", r"extern\s+\"C\""):
        require(re.search(forbidden, public_memory) is None,
                f"Memory.hpp exposes a forbidden legacy boundary: {forbidden}")
    for token in ("std::shared_ptr<MemoryResource> memoryResource", "MemoryLimits memory"):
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
    for forbidden in ("LUA_CPP_LEGACY_C_ABI", "LuaAllocatorFunction", "allocatorUserData"):
        require(forbidden not in services,
                f"EngineContext retains a legacy allocator callback path: {forbidden}")
    require("newResourceState(EngineContext& context)" in state_header and
            "LuaState::newResourceState" in state_source,
            "product root state is not resource-backed")
    require("newAllocatedState" not in state_header and "newAllocatedState" not in state_source,
            "LuaState retains the deleted allocator-callback root-state entry")
    require("LuaAllocatorFunction" not in allocator and "getUserData" not in allocator,
            "internal allocator retains the deleted raw callback/user-data alternative")

    for token in ("class HierarchicalMemoryResource", "MemoryBudgetLedger", "AllocationHeader", "recordFailure",
                  "liveBytesAtLastRejection_"):
        require(token in hierarchy, f"typed memory hierarchy implementation is missing: {token}")
    for token in (
        "makeMemoryLimitError", "std::shared_ptr<HierarchicalMemoryResource> memory", "newResourceState",
        "Isolate::memorySnapshot", "MemoryScope::generation",
    ):
        require(token in runtime, f"runtime memory ledger implementation is missing: {token}")
    require("new Isolate" not in runtime, "runtime memory implementation regressed to raw object construction")

    require("rawAllocator" in compile_fail and "config.memoryResource = rawAllocator" in compile_fail,
            "lua_Alloc-style negative compile fixture is incomplete")
    for token in (
        "LUAX_UNSAFE_MEMORY_RESOURCE_COMPILES", "luax_memory_resource_contract",
    ):
        require(token in cmake, f"memory resource CMake evidence is missing: {token}")
    for token in (
        "hard-limit rejection", "failed growth is transactional", "owner-thread only",
        "returns every resource-owned byte", "upstream allocation exceptions",
    ):
        require(token in runtime_contract, f"memory runtime contract omits evidence: {token}")
    require("memorySnapshot" in consumer, "installed SDK consumer omits memory observation")
    for token in ("LUX-304", "LUX-305", "LUX-400", "LUX-401", "MemoryResource", "liveBytes"):
        require(token in architecture, f"memory-resource architecture boundary is incomplete: {token}")

    print("Luax LUX-304 contract passed: product allocation is typed, per-isolate ledgered, and callback-free.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
