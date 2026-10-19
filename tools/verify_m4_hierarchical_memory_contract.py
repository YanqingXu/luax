#!/usr/bin/env python3
"""验证 LUX-401 分层内存账本产品合同。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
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
    require(path.is_file(), f"missing LUX-401 artifact: {relative}")
    return canonicalize_public_type_aliases(path.read_text(encoding="utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    public_memory = read(root, "include/luax/Memory.hpp")
    public_runtime = read(root, "include/luax/Runtime.hpp")
    public_isolate = read(root, "include/luax/Isolate.hpp")
    hierarchy_header = read(root, "src/luax/hierarchical_memory_resource.hpp")
    hierarchy_source = read(root, "src/luax/hierarchical_memory_resource.cpp")
    group_source = read(root, "src/luax/memory_budget_group.cpp")
    runtime = read_runtime_facade(root, read)
    algorithm_contract = read(root, "tests/internal/luax_hierarchical_memory_contract.cpp")
    product_contract = read(root, "tests/contract/luax_memory_resource_contract.cpp")
    architecture = read(root, "docs/architecture/hierarchical-memory-ledgers.md")
    cmake = read(root, "CMakeLists.txt")

    for token in (
        "enum class MemoryScope",
        "process",
        "service",
        "shard",
        "generation",
        "module",
        "invocation",
        "struct MemoryBudgetLimits",
        "softLimitBytes",
        "hardLimitBytes",
        "emergencyReserveBytes",
        "struct MemoryLedgerSnapshot",
        "reserveProtectedRejections",
        "class MemoryBudgetGroup",
        "createProcess",
        "createService",
    ):
        require(token in public_memory, f"public hierarchical memory contract is missing: {token}")
    for token in ("std::shared_ptr<MemoryBudgetGroup> memoryBudget", "MemoryLimits memory"):
        require(token in public_runtime, f"RuntimeConfig hierarchy is missing: {token}")
    for token in ("moduleMemorySnapshot", "lastInvocationMemorySnapshot"):
        require(token in public_isolate, f"hierarchical observation API is missing: {token}")

    for token in (
        "class MemoryBudgetLedger",
        "class HierarchicalMemoryResource",
        "FixedLedgers",
        "AllocationHeader",
        "std::shared_ptr<MemoryBudgetLedger> module",
        "std::shared_ptr<MemoryBudgetLedger> invocation",
        "std::array<std::shared_ptr<MemoryBudgetLedger>, 6>",
        "MemoryBudgetGroupState",
    ):
        require(token in hierarchy_header or token in hierarchy_source,
                f"hierarchical ownership implementation is missing: {token}")
    for token in (
        "normalLimit()",
        "reserveProtectedRejections_",
        "emergencyLiveBytes_",
        "softLimitCrossings_",
        "upstream_->allocate(chargeBytes",
        "std::construct_at(header",
        "nodesForDeallocation(module, invocation)",
        "upstream_->deallocate(upstreamPointer",
    ):
        require(token in hierarchy_source or token in hierarchy_header,
                f"hierarchical transaction/reserve implementation is missing: {token}")
    for token in ("MemoryBudgetGroup::createProcess", "MemoryBudgetGroup::createService", "state->process",
                  "state->service"):
        require(token in group_source, f"cross-Runtime shared group implementation is missing: {token}")

    for token in (
        "processMemory",
        "serviceMemory",
        "MemoryScope::shard",
        "MemoryScope::generation",
        "MemoryScope::module",
        "MemoryScope::invocation",
        "scopedAttribution(moduleMemory)",
        "lastInvocationMemory",
        "memoryBudget->scope() != MemoryScope::service",
    ):
        require(token in runtime, f"product hierarchy wiring is missing: {token}")

    for token in (
        "atomically charges every fixed hierarchy level",
        "delayed deallocation returns bytes",
        "normal allocation cannot consume the emergency reserve",
        "explicit emergency allocation may consume reserve",
        "upstream failure records no logical charge",
    ):
        require(token in algorithm_contract, f"hierarchical algorithm evidence is missing: {token}")
    for token in (
        "process/service snapshots aggregate live bytes across shard Runtime instances",
        "module hard limit rejects module-attributed compiler storage",
        "invocation hard limit rejects runtime storage",
        "failed growth is transactional",
    ):
        require(token in product_contract, f"public hierarchy evidence is missing: {token}")
    for token in ("LUX-401", "LUX-402", "LUX-406", "Process", "Service", "emergency"):
        require(token in architecture, f"hierarchical memory boundary is incomplete: {token}")
    for token in ("luax_m4_hierarchical_memory_contract", "luax_hierarchical_memory_contract"):
        require(token in cmake, f"LUX-401 CTest evidence is missing: {token}")

    print("Luax LUX-401 contract passed: six-level ledgers, soft/hard limits, and emergency reserve are wired.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
