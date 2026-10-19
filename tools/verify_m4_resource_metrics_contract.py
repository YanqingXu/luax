#!/usr/bin/env python3
"""验证 LUX-403 分类指标与 GC 工作量指标产品合同。"""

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
    require(path.is_file(), f"missing LUX-403 artifact: {relative}")
    return canonicalize_public_type_aliases(path.read_text(encoding="utf-8"))


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    memory = read(root, "include/luax/Memory.hpp")
    metrics = read(root, "include/luax/Metrics.hpp")
    isolate = read(root, "include/luax/Isolate.hpp")
    umbrella = read(root, "include/luax/luax.hpp")
    domain = read(root, "src/runtime/allocation_domain.hpp")
    domain_resource = read(root, "src/runtime/allocation_domain_resource.hpp")
    allocator = read(root, "src/runtime/lua_allocator.hpp")
    hierarchy_header = read(root, "src/luax/hierarchical_memory_resource.hpp")
    hierarchy_source = read(root, "src/luax/hierarchical_memory_resource.cpp")
    gc_header = read(root, "src/gc/garbage_collector.hpp")
    gc_source = read(root, "src/gc/garbage_collector.cpp")
    gc_mark = read(root, "src/gc/gc_mark.cpp")
    gc_sweep = read(root, "src/gc/gc_sweep.cpp")
    gc_finalize = read(root, "src/gc/gc_finalize.cpp")
    runtime = read_runtime_facade(root, read)
    public_contract = read(root, "tests/contract/luax_resource_metrics_contract.cpp")
    hierarchy_contract = read(root, "tests/internal/luax_hierarchical_memory_contract.cpp")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    architecture = read(root, "docs/architecture/resource-category-and-gc-metrics.md")
    ledger = read(root, "upstream/porting-ledger.md")
    plan = read(root, "plan.md")
    cmake = read(root, "CMakeLists.txt")

    require_tokens(memory, (
        "enum class MemoryCategory", "runtime", "compiler", "debugger", "host",
        "memoryCategoryCount = 4", "struct MemoryCategorySnapshot", "liveBytes", "peakBytes",
        "successfulAllocations", "deallocations", "failedAllocations",
        "std::array<MemoryCategorySnapshot, memoryCategoryCount> categories",
    ), "public memory-category contract")
    require_tokens(metrics, (
        "struct GcWorkSnapshot", "totalWorkUnits", "markWorkUnits", "sweepWorkUnits",
        "finalizerWorkUnits", "completedCycles", "collectedObjects", "struct IsolateMetricsSnapshot",
        "MemorySnapshot memory", "GcWorkSnapshot gc",
    ), "public GC-work contract")
    require("#include <luax/Metrics.hpp>" in isolate and "metricsSnapshot() const noexcept" in isolate,
            "Isolate metrics API is missing")
    require("#include <luax/Metrics.hpp>" in umbrella, "umbrella header omits Metrics.hpp")

    require_tokens(domain, ("Runtime", "Compiler", "Debugger", "Host"), "internal allocation domains")
    require_tokens(domain_resource, ("class AllocationDomainResource", "allocateInDomain", "deallocateInDomain"),
                   "category-aware PMR extension")
    require_tokens(allocator, ("dynamic_cast<AllocationDomainResource*>", "allocateInDomain", "deallocateInDomain"),
                   "LuaAllocator domain routing")
    require_tokens(hierarchy_header, ("public luax::core::AllocationDomainResource", "struct CategoryState",
                                      "std::array<CategoryState, memoryCategoryCount>", "MemoryCategory category"),
                   "hierarchical category state")
    require_tokens(hierarchy_source, ("categoryForDomain", "MemoryCategory::runtime", "MemoryCategory::compiler",
                                      "MemoryCategory::debugger", "MemoryCategory::host", "header->category",
                                      "categoryState.peakBytes", "categoryState.failedAllocations"),
                   "hierarchical category accounting")

    require_tokens(gc_header, ("struct GCWorkStatistics", "getWorkStatistics", "recordMarkWork",
                                "recordSweepWork", "recordFinalizerWork", "recordCompletedCycle"),
                   "GC work state")
    require("recordMarkWork" in gc_mark and "recordSweepWork" in gc_sweep and
            "recordFinalizerWork" in gc_finalize,
            "mark/sweep/finalizer work sites are incomplete")
    require_tokens(gc_source, ("addWorkUnits", "workStatistics_.totalWorkUnits", "workStatistics_.completedCycles",
                                "workStatistics_.collectedObjects"), "saturating GC counters")
    require_tokens(runtime, ("publicGcWorkSnapshot", "Isolate::metricsSnapshot", "wrongThreadError()",
                              "callbackActive()", "memory->snapshot()", "getWorkStatistics()"),
                   "owner-thread metrics publication")

    require_tokens(public_contract, ("requireCategoryPartition", "requireGcInvariant",
                                      "automatic collection publishes monotonic object-level GC work",
                                      "Host callback cannot re-enter metricsSnapshot",
                                      "foreign-thread metrics snapshot is rejected",
                                      "metrics snapshot does not allocate from the Isolate resource",
                                      "closed Isolate rejects metrics snapshots"),
                   "public metrics evidence")
    require_tokens(hierarchy_contract, ("LuaAllocator domains reach physical category accounting",
                                         "transactional growth keeps category identity",
                                         "failed allocation is attributed to the attempted category"),
                   "direct category-accounting evidence")
    require_tokens(consumer, ("metricsSnapshot", "MemoryCategory::compiler", "memoryCategoryCount"),
                   "installed SDK metrics evidence")
    require_tokens(architecture, ("LUX-403", "ExecutionCell", "Runtime", "Compiler", "Debugger", "Host",
                                   "LUX-404", "LUX-406", "object-level"),
                   "resource metrics architecture")
    require_tokens(ledger, ("VM/src/lmem.cpp", "VM/include/lua.h", "MemoryCategory"),
                   "Luau memory-category provenance")
    require("| M0–M6 Luax Core | 已验证 |" in plan,
            "plan does not preserve the verified Core milestone")
    require_tokens(cmake, ("luax_m4_resource_metrics_contract", "luax_resource_metrics_contract",
                           "lux-403", "--artifact metrics="), "CTest and symbol evidence")

    print("Luax LUX-403 contract passed: category bytes/peaks and monotonic GC work are observable per Isolate.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
