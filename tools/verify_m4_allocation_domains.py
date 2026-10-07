#!/usr/bin/env python3
"""Verify the LUX-400 allocation-domain identities and exact source inventory."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
from collections import Counter
from pathlib import Path

from runtime_facade_sources import read_runtime_facade, verify_allocation_contract_registration


SOURCE_ROOTS = ("include/luax", "src")
SOURCE_SUFFIXES = {".h", ".hh", ".hpp", ".cxx", ".cc", ".cpp"}
MANIFEST = "tests/contract/luax_allocation_inventory.json"

# A Runtime-domain source file can mention a default-owning standard type without
# putting supported VM/GC execution storage on that allocator.  LUX-402 closes
# only after every such syntactic hit has an exact responsibility and every new
# or moved hit fails closed here.  These classifications do not waive tests:
# bounded_control_plane is backed by count limits and rollback/retry contracts,
# while host_boundary is closed by LUX-406's stable logical byte/work meter.
RUNTIME_DEFAULT_RESPONSIBILITIES = {
    ("src/common/types.hpp", "std_basic_string"): "allocator_adapter_definition",
    ("src/common/types.hpp", "std_vector"): "allocator_adapter_definition",
    ("src/common/types.hpp", "std_map"): "allocator_adapter_definition",
    ("src/common/types.hpp", "std_set"): "allocator_adapter_definition",
    ("src/common/types.hpp", "std_unordered_map"): "allocator_adapter_definition",
    ("src/common/types.hpp", "std_unordered_set"): "allocator_adapter_definition",
    ("src/luax/hierarchical_memory_resource.cpp", "std_make_shared"): "bounded_control_plane",
    ("src/luax/memory_budget_group.cpp", "std_make_shared"): "bounded_control_plane",
    ("src/luax/memory_budget_group.cpp", "ordinary_new"): "bounded_control_plane",
    ("src/luax/runtime.cpp", "std_string"): "host_boundary",
    ("src/luax/runtime.cpp", "std_vector"): "bounded_control_plane",
    ("src/luax/runtime.cpp", "std_make_shared"): "bounded_control_plane",
    ("src/luax/runtime.cpp", "std_make_unique"): "bounded_control_plane",
    ("src/luax/runtime.cpp", "ordinary_new"): "bounded_control_plane",
    ("src/luax/runtime_config.cpp", "std_string"): "host_boundary",
    ("src/luax/runtime_errors.cpp", "std_string"): "host_boundary",
    ("src/luax/runtime_errors.cpp", "std_vector"): "host_boundary",
    ("src/luax/runtime_errors.hpp", "std_string"): "host_boundary",
    ("src/runtime/lua_allocator.hpp", "std_vector"): "allocator_adapter_definition",
    ("src/runtime/lua_allocator.hpp", "operator_new"): "implementation_metadata",
    ("src/vm/vm_call.cpp", "std_string"): "host_boundary",
}

RUNTIME_RESPONSIBILITY_CLASSES = {
    "allocator_adapter_definition": {
        "closure_owner": "LUX-402",
        "status": "closed",
        "meaning": "The standard owning type is parameterized by a Lua allocator; it is the adapter definition, not a default-heap product instance.",
    },
    "bounded_control_plane": {
        "closure_owner": "LUX-402",
        "status": "closed",
        "meaning": "Host/control-plane metadata is count-bounded, allocation failure is normalized, and failed publication is retryable.",
    },
    "implementation_metadata": {
        "closure_owner": "LUX-402",
        "status": "closed",
        "meaning": "MSVC Debug container-proxy metadata uses an explicit symmetric allocation pair in both allocator adapters; actual container payload remains configured storage.",
    },
    "host_boundary": {
        "closure_owner": "LUX-406",
        "status": "closed",
        "meaning": "Detached public diagnostics, values, callbacks, or names remain Host-owned; their supported crossings use the LUX-406 logical byte/work meter without pretending to own arbitrary Host heap.",
    },
}

# These are syntactic allocation sites or owning types whose default allocator is
# not attached to a Luax allocation domain. The inventory intentionally records
# debt; appearing here does not make a site safe or exempt from its LUX-402/LUX-406 contract.
DEFAULT_CONSTRUCTS = {
    "std_string": r"\bstd::string\b",
    "std_basic_string": r"\bstd::basic_string\b",
    "std_vector": r"\bstd::vector\b",
    "std_map": r"\bstd::map\b",
    "std_unordered_map": r"\bstd::unordered_map\b",
    "std_set": r"\bstd::set\b",
    "std_unordered_set": r"\bstd::unordered_set\b",
    "std_deque": r"\bstd::deque\b",
    "std_list": r"\bstd::list\b",
    "std_function": r"\bstd::function\b",
    "std_move_only_function": r"\bstd::move_only_function\b",
    "std_string_stream": r"\bstd::(?:i|o)?stringstream\b",
    "std_regex": r"\bstd::(?:basic_)?regex\b",
    "std_format": r"\bstd::format\b",
    "std_to_string": r"\bstd::to_string\b",
    "std_make_shared": r"\bstd::make_shared\b",
    "std_make_unique": r"\bstd::make_unique\b",
    "operator_new": r"\boperator\s+new\b",
    "ordinary_new": r"(?<!operator\s)\bnew\s+(?!\()",
    "c_heap": r"(?<![\w:])(?:std::)?(?:malloc|calloc|realloc)\s*\(",
    "project_func": r"\bFunc\b",
    "project_make_unique": r"\bmakeUnique\s*(?:<|\()",
}

DOMAIN_AWARE_CONSTRUCTS = {
    "lua_allocator": r"\bLuaAllocator\b",
    "lua_std_allocator": r"\bLuaStdAllocator\b",
    "lua_snapshot_allocator": r"\bLuaSnapshotStdAllocator\b",
    "lua_vector": r"\bLuaVector\b",
    "lua_owned_vector": r"\bLuaOwnedVector\b",
    "lua_string": r"\bLuaString\b",
    "lua_owned_string": r"\bLuaOwnedString\b",
    "lua_realloc_vector": r"\bLuaReallocVector\b",
    "lua_owned_ptr": r"\bLuaOwnedPtr\b",
    "make_lua_owned": r"\bmakeLuaOwned\s*<",
    "allocate_shared": r"\bstd::allocate_shared\b",
    "scoped_lua_allocator": r"\bScopedLuaAllocator\b",
    "project_str": r"\bStr\b",
    "project_vec": r"\bVec\b",
    "project_map": r"\bMap\b",
    "project_set": r"\bSet\b",
    "project_hash_map": r"\bHashMap\b",
    "project_hash_set": r"\bHashSet\b",
    "project_make_ptr": r"\bmakePtr\s*(?:<|\()",
}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-400 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def erase_non_code(source: str) -> str:
    """Replace comments and literals with spaces while preserving newlines."""

    result = list(source)
    index = 0
    length = len(source)

    def erase(first: int, last: int) -> None:
        for position in range(first, last):
            if result[position] not in ("\r", "\n"):
                result[position] = " "

    while index < length:
        if source.startswith("//", index):
            end = source.find("\n", index + 2)
            end = length if end < 0 else end
            erase(index, end)
            index = end
            continue
        if source.startswith("/*", index):
            end = source.find("*/", index + 2)
            end = length if end < 0 else end + 2
            erase(index, end)
            index = end
            continue

        raw = re.match(r'R"([^\s\\()]*)\(', source[index:])
        if raw is not None:
            delimiter = raw.group(1)
            terminator = ")" + delimiter + '"'
            end = source.find(terminator, index + raw.end())
            end = length if end < 0 else end + len(terminator)
            erase(index, end)
            index = end
            continue

        if source[index] in ('"', "'"):
            quote = source[index]
            end = index + 1
            while end < length:
                if source[end] == "\\":
                    end += 2
                    continue
                end += 1
                if source[end - 1] == quote:
                    break
            erase(index, min(end, length))
            index = end
            continue
        index += 1

    return "".join(result)


def verify_ownership_aliases(source: str) -> None:
    """Validate the reviewed owned aliases, ignoring formatting and non-code."""

    # Continued // comments need splicing first, while raw strings retain
    # their original delimiters. Keep only characters visible as code in
    # both views at the same original offset, so separate forgeries cannot
    # satisfy the views independently. Ordinary declaration splices survive.
    continuation = re.compile(r"\\[ \t\v\f]*(?:\r\n|\n|\r)")
    positions: list[int] = []
    first = 0
    for match in continuation.finditer(source):
        positions.extend(range(first, match.start()))
        first = match.end()
    positions.extend(range(first, len(source)))
    original_code = erase_non_code(source)
    spliced_code = erase_non_code("".join(source[index] for index in positions))
    code = "".join(char if original_code[index] == source[index] else " "
                   for index, char in zip(positions, spliced_code))
    aliases = (
        (r"""
            \btemplate\s*<\s*(?:typename|class)\s+(?P<element>[A-Za-z_]\w*)\s*>
            \s*using\s+UPtr\s*=\s*LuaOwnedPtr\s*<\s*(?P=element)\s*>\s*;
        """, "internal unique ownership alias is not snapshot-owned"),
        (r"""
            \btemplate\s*<\s*(?:typename|class)\s+(?P<key>[A-Za-z_]\w*)\s*,
            \s*(?:typename|class)\s+(?P<value>[A-Za-z_]\w*)\s*>
            \s*using\s+Map\s*=\s*std\s*::\s*map\s*<
                \s*(?P=key)\s*,\s*(?P=value)\s*,
                \s*std\s*::\s*less\s*<\s*(?P=key)\s*>\s*,
                \s*LuaSnapshotStdAllocator\s*<\s*std\s*::\s*pair\s*<
                    \s*(?:const\s+(?P=key)|(?P=key)\s+const)\s*,\s*(?P=value)\s*
                >\s*>\s*
            >\s*;
        """, "Map alias is not snapshot-owned with a const key value_type"),
        (r"""
            \btemplate\s*<\s*(?:typename|class)\s+(?P<element>[A-Za-z_]\w*)\s*>
            \s*using\s+Set\s*=\s*std\s*::\s*set\s*<
                \s*(?P=element)\s*,
                \s*std\s*::\s*less\s*<\s*(?P=element)\s*>\s*,
                \s*LuaSnapshotStdAllocator\s*<\s*(?P=element)\s*>\s*
            >\s*;
        """, "Set alias is not snapshot-owned with its element value_type"),
    )
    for pattern, message in aliases:
        require(re.search(pattern, code, re.VERBOSE) is not None, message)


def classify(path: str) -> tuple[str, str]:
    normalized = path.replace("\\", "/")
    if normalized.startswith("include/luax/") or normalized in {
        "src/luax/byte_io_internal.hpp",
        "src/luax/cli_main.cpp",
        "src/luax/development_services.cpp",
        "src/luax/host.cpp",
        "src/luax/host_api_catalog.cpp",
        "src/luax/host_internal.hpp",
        "src/luax/transfer_codec.cpp",
    } or normalized.startswith("src/tools/"):
        return "host", "LUX-406"
    if normalized.startswith("src/compiler/"):
        return "compiler", "LUX-402"
    if normalized.startswith("src/debug/") or normalized.startswith("src/debugger/"):
        return "debugger", "LUX-402"
    return "runtime", "LUX-402"


def count_patterns(source: str, patterns: dict[str, str]) -> dict[str, int]:
    counts = {
        name: len(re.findall(pattern, source, flags=re.MULTILINE))
        for name, pattern in patterns.items()
    }
    return {name: count for name, count in counts.items() if count != 0}


def build_runtime_responsibilities(files: list[dict[str, object]]) -> dict[str, object]:
    grouped: dict[tuple[str, str], Counter[str]] = {}
    observed_keys: set[tuple[str, str]] = set()
    for entry in files:
        if entry["domain"] != "runtime":
            continue
        path = str(entry["path"])
        default = entry["default_or_unbound_constructs"]
        assert isinstance(default, dict)
        for construct, count in default.items():
            key = (path, str(construct))
            observed_keys.add(key)
            responsibility = RUNTIME_DEFAULT_RESPONSIBILITIES.get(key)
            require(responsibility is not None,
                    f"unclassified Runtime default allocation responsibility: {path}:{construct}")
            grouped.setdefault((path, responsibility), Counter())[str(construct)] += int(count)

    stale = sorted(set(RUNTIME_DEFAULT_RESPONSIBILITIES) - observed_keys)
    require(not stale, f"stale Runtime allocation responsibility classifications: {stale}")

    entries = []
    for (path, responsibility), constructs in sorted(grouped.items()):
        metadata = RUNTIME_RESPONSIBILITY_CLASSES[responsibility]
        entries.append(
            {
                "path": path,
                "responsibility": responsibility,
                "closure_owner": metadata["closure_owner"],
                "status": metadata["status"],
                "constructs": dict(sorted(constructs.items())),
            }
        )
    return {
        "meaning": (
            "Exact responsibility split for Runtime-domain default/unbound syntactic hits. "
            "Every hit must be classified; this is an exit-criteria map, not an allocation allowlist."
        ),
        "classes": RUNTIME_RESPONSIBILITY_CLASSES,
        "entries": entries,
    }


def build_inventory(root: Path) -> dict[str, object]:
    files: list[dict[str, object]] = []
    for source_root in SOURCE_ROOTS:
        for path in sorted((root / source_root).rglob("*")):
            if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
                continue
            relative = path.relative_to(root).as_posix()
            code = erase_non_code(path.read_text(encoding="utf-8"))
            default = count_patterns(code, DEFAULT_CONSTRUCTS)
            aware = count_patterns(code, DOMAIN_AWARE_CONSTRUCTS)
            if not default and not aware:
                continue
            domain, owner = classify(relative)
            files.append(
                {
                    "path": relative,
                    "domain": domain,
                    "closure_owner": owner,
                    "default_or_unbound_constructs": default,
                    "domain_aware_constructs": aware,
                }
            )

    # pathlib.Path ordering follows host path semantics (case-insensitive on
    # Windows, case-sensitive on Linux). Sort the normalized manifest key so
    # one reviewed inventory is stable across every supported platform.
    files.sort(key=lambda entry: entry["path"])

    return {
        "schema_version": 2,
        "source_roots": list(SOURCE_ROOTS),
        "meaning": (
            "Exact syntactic inventory of known allocation constructs. Default/unbound entries are debt, "
            "not an allowlist or a hard-limit safety claim."
        ),
        "domains": {
            "runtime": {"closure_owner": "LUX-402"},
            "compiler": {"closure_owner": "LUX-402"},
            "debugger": {"closure_owner": "LUX-402"},
            "host": {"closure_owner": "LUX-406"},
        },
        "files": files,
        "runtime_default_responsibilities": build_runtime_responsibilities(files),
    }


def verify_domain_implementation(root: Path) -> None:
    domain = read(root, "src/runtime/allocation_domain.hpp")
    allocator = read(root, "src/runtime/lua_allocator.hpp")
    execution_policy = read(root, "src/runtime/execution_policy.hpp")
    services = read(root, "src/runtime/runtime_services.hpp")
    parser = read(root, "src/compiler/parser/parser.cpp")
    codegen_header = read(root, "src/compiler/codegen/codegen_state.hpp")
    codegen_source = read(root, "src/compiler/codegen/codegen.cpp")
    runtime = read_runtime_facade(root, read)
    vm_trace = read(root, "src/vm/vm_trace.cpp")
    trace = read(root, "src/debug/ring_trace_sink.hpp")
    json_trace = read(root, "src/debug/json_trace_sink.cpp")
    value_serializer = read(root, "src/debug/value_serializer.cpp")
    common_types = read(root, "src/common/types.hpp")
    gc_object = read(root, "src/core/gc_object.hpp")
    gc_string = read(root, "src/core/gc_string.cpp")
    userdata_header = read(root, "src/core/userdata.hpp")
    userdata_source = read(root, "src/core/userdata.cpp")
    function_header = read(root, "src/core/function.hpp")
    function_source = read(root, "src/core/function.cpp")
    string_pool_header = read(root, "src/core/string_pool.hpp")
    collector_header = read(root, "src/gc/garbage_collector.hpp")
    collector_source = read(root, "src/gc/garbage_collector.cpp")
    lua_state = read(root, "src/vm/state/lua_state.hpp")
    execution_state = read(root, "src/vm/state/execution_state.cpp")
    global_state = read(root, "src/vm/state/global_state.cpp")
    vm_call = read(root, "src/vm/vm_call.cpp")
    owned_allocator_contract = read(root, "tests/internal/luax_domain_owned_allocator_contract.cpp")
    gc_transaction_contract = read(root, "tests/internal/luax_gc_allocation_transaction_contract.cpp")
    memory_resource_contract = read(root, "tests/contract/luax_memory_resource_contract.cpp")
    continuation_contract = read(root, "tests/contract/luax_structured_continuation_contract.cpp")
    continuation_budget_contract = read(root, "tests/contract/luax_continuation_budget_contract.cpp")
    architecture = read(root, "docs/architecture/allocation-domain-inventory.md")
    owned_allocator_architecture = read(root, "docs/architecture/domain-owned-allocators.md")
    retired_debugger_architecture = read(root, "docs/architecture/retired-debugger-workspace.md")
    cmake = read(root, "CMakeLists.txt")

    require(not (root / "src/common/features.hpp").exists(),
            "retired debugger feature header returned: src/common/features.hpp")
    for retired in ("src/debugger", "tests/unit/debugger", "tests/lua/debugger"):
        retired_path = root / retired
        require(not retired_path.exists() or not any(path.is_file() for path in retired_path.rglob("*")),
                f"retired debugger workspace returned: {retired}")
    debugger_switch_sources = [cmake]
    debugger_switch_sources.extend(
        path.read_text(encoding="utf-8")
        for path in (root / "src").rglob("*")
        if path.is_file() and path.suffix.lower() in SOURCE_SUFFIXES
    )
    debugger_switch_code = "\n".join(debugger_switch_sources)
    for forbidden in ("LUA_CPP_ENABLE_DEBUGGER", "DebugController", '#include "debugger/'):
        require(forbidden not in debugger_switch_code,
                f"retired debugger feature switch or VM hook returned: {forbidden}")

    for token in (
        "AllocationDomain::Runtime",
        "AllocationDomain::Compiler",
        "AllocationDomain::Debugger",
        "allocationDomainName",
    ):
        require(token in domain, f"allocation-domain identity is missing: {token}")
    for token in (
        "inDomain(AllocationDomain",
        "AllocationDomain domain()",
        "AllocationDomain domain_",
        "allocator_.domain() == rhs.domain()",
        "class ScopedLuaAllocator",
        "SnapshotAllocationHeader",
        "currentLuaAllocator()",
        "makeLuaOwnedAs",
    ):
        require(token in allocator, f"LuaAllocator does not retain domain identity: {token}")
    for forbidden in (
        "ImplementationAllocationRegistry",
        "implementationAllocationRegistry",
        "trackImplementationAllocation",
        "releaseImplementationAllocation",
    ):
        require(forbidden not in allocator,
                f"dead process-global implementation-allocation registry returned: {forbidden}")
    for token in (
        "allocateImplementationMetadata",
        "deallocateImplementationMetadata",
        "return ::operator new(bytes)",
        "::operator delete(pointer)",
    ):
        require(token in allocator, f"MSVC implementation metadata allocation is not explicitly paired: {token}")
    require(allocator.count("if (isImplementationMetadata())") >= 4,
            "both borrowed and snapshot allocators must keep MSVC implementation metadata out of Runtime ledgers")
    for token in (
        "class LuaReallocVector",
        "allocator_(currentLuaAllocator() != nullptr ? *currentLuaAllocator() : LuaAllocator{})",
        "void* replacement = allocator_.reallocate(data_, oldBytes, newBytes, alignof(T))",
        "allocator_.deallocate(data_, bytes, alignof(T))",
    ):
        require(token in allocator, f"LuaReallocVector does not retain its allocator snapshot: {token}")
    for forbidden in (r"\bstd::realloc\s*\(", r"\bstd::free\s*\("):
        require(re.search(forbidden, allocator) is None,
                f"LuaReallocVector C heap fallback returned: {forbidden}")
    for token, source, description in (
        ("LuaAllocator allocationAllocator_", gc_object, "GCObject allocation owner is not stored by value"),
        ("LuaSnapshotStdAllocator<T> storage(allocator_)", collector_header,
         "GC object storage is not snapshot-owned"),
        ("LuaSnapshotStdAllocator<std::byte>(&allocationAllocator).deallocate", collector_source,
         "GC object storage is not returned through its creation snapshot"),
        ("LuaSnapshotStdAllocator<char>(&allocator_).allocate", gc_string,
         "long-string payload is not snapshot-owned"),
        ("LuaAllocator allocator;", userdata_header, "userdata payload deleter does not retain an allocator snapshot"),
        ("LuaSnapshotStdAllocator<std::byte> storage(&snapshot)", userdata_source,
         "userdata payload is not snapshot-owned"),
        ("LuaOwnedPtr<luax::HostFunction> hostFunction_", function_header,
         "Runtime-owned HostFunction holder is not allocator-owned"),
        ("makeLuaOwned<luax::HostFunction>", function_source,
         "HostFunction holder construction bypasses the Runtime allocator"),
    ):
        require(token in source, description)
    for forbidden, source, description in (
        ("std::make_unique<T>", collector_header, "GC factory default allocation fallback returned"),
        ("delete obj", collector_source, "GC release default delete fallback returned"),
        ("::operator new", gc_string, "long-string raw allocation fallback returned"),
        ("::operator delete", gc_string, "long-string raw release fallback returned"),
        ("::operator new", userdata_source, "userdata raw allocation fallback returned"),
        ("::operator delete", userdata_source, "userdata raw release fallback returned"),
    ):
        require(forbidden not in source, description)
    for token, source, description in (
        ("using ConstantMapAllocator = LuaSnapshotStdAllocator<ConstantMapValue>", function_header,
         "Proto constant hash storage does not retain an allocator snapshot"),
        ("using ConstantMap = HashMap<ConstantKey, usize, ConstantKeyHash>", function_header,
         "Proto constant hash storage bypasses the domain-owned HashMap alias"),
        ("using PoolAllocator = LuaSnapshotStdAllocator<PoolValue>", string_pool_header,
         "StringPool hash storage does not retain an allocator snapshot"),
        ("using PoolMap = HashMap<StrView, GCString*>", string_pool_header,
         "StringPool hash storage bypasses the domain-owned HashMap alias"),
        ("LuaOwnedVector<luax::OwnedValue> ownedArguments", vm_call,
         "Host bridge argument ownership bypasses the Runtime allocator"),
        ("LuaOwnedVector<luax::ValueView> argumentViews", vm_call,
         "Host bridge argument views bypass the Runtime allocator"),
    ):
        require(token in source, description)
    require("std::unordered_map" not in erase_non_code(function_header + string_pool_header),
            "core hash storage returned to a raw standard allocator declaration")
    require("std::vector<luax::OwnedValue>" not in vm_call and
                "std::vector<luax::ValueView>" not in vm_call,
            "Host bridge argument temporaries returned to the default heap")
    for token, source, description in (
        ("ExecutionPolicy() : ExecutionPolicy(nullptr)", execution_policy,
         "default execution policy bypasses the snapshot-owned constructor"),
        ("std::allocate_shared<ExecutionCancellationState>", execution_policy,
         "execution cancellation state bypasses allocator-owned shared storage"),
        ("LuaSnapshotStdAllocator<ExecutionCancellationState>(allocator)", execution_policy,
         "execution cancellation state does not retain its creation resource"),
        ("executionPolicy_(allocator)", global_state,
         "GlobalState does not route execution cancellation storage through its allocator"),
        ("std::allocate_shared<detail::CancellationRequest>", runtime,
         "public cancellation request bypasses allocator-owned shared storage"),
        ("Lua::LuaSnapshotStdAllocator<detail::CancellationRequest>", runtime,
         "public cancellation request does not retain its Isolate resource"),
    ):
        require(token in source, description)
    require("std::make_shared<ExecutionCancellationState>" not in execution_policy and
                "std::make_shared<detail::CancellationRequest>" not in runtime,
            "cancellation control storage returned to the default heap")
    verify_ownership_aliases(common_types)
    for token, source, description in (
        ("makeLuaOwned<LuaState>", execution_state, "LuaState object blocks bypass snapshot ownership"),
        ("makeLuaOwned<EngineContext>", execution_state,
         "isolated EngineContext object blocks bypass snapshot ownership"),
        ("UPtr<EngineContext> ownedContext_", lua_state,
         "isolated LuaState does not retain allocator-owned context ownership"),
    ):
        require(token in source, description)
    for forbidden, source, description in (
        ("makeUnique", common_types + execution_state + lua_state,
         "retired default unique-object factory returned"),
        ("allocatorOwnedSelf_", execution_state + lua_state,
         "LuaState release still selects a borrowed-allocator destruction branch"),
        ("allocator.allocate(sizeof(LuaState)", execution_state,
         "LuaState object allocation bypasses the snapshot allocation header"),
    ):
        require(forbidden not in source, description)
    for token in (
        "using Str = std::basic_string<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>",
        "using LuaOStringStream =",
        "using Vec = std::vector<T, LuaSnapshotStdAllocator<T>>",
        "LuaSnapshotStdAllocator<std::pair<const K, V>>",
        "LuaSnapshotStdAllocator<T>>",
        "std::allocate_shared<T>(LuaSnapshotStdAllocator<T>(currentLuaAllocator())",
    ):
        require(token in common_types, f"default internal ownership alias is not domain-owned: {token}")
    for token in ("runtimeAllocator", "compilerAllocator", "debuggerAllocator"):
        require(token in services, f"RuntimeServices allocation domain is missing: {token}")

    require("allocator_(services.compilerAllocator)" in parser,
            "parser storage is not explicitly attached to the compiler domain")
    for source in (codegen_header, codegen_source):
        require("std::allocate_shared<CompilationBudget>" in source and "compilerAllocator" in source,
                "CompilationBudget storage/control block is not attached to the compiler domain")
    for token in (
        "Lua::LuaOwnedVector<FunctionSlot>",
        "Lua::LuaOwnedVector<ModuleSlot>",
        "Lua::LuaOwnedPtr<IsolateState>",
        "Lua::makeLuaOwned<detail::IsolateState>",
        "modules.emplace_back(&isolate.context.allocator(),",
        "AllocationDomain::Compiler",
    ):
        require(token in runtime, f"runtime façade metadata migration is missing: {token}")
    # Allocation ownership is exercised by native failure-injection and ledger
    # contracts, not by counting one spelling of a local RAII variable. Shared
    # entry guards may establish the same scope once for several operations.
    # The configured CTest gate below checks executable/source registration.
    require("makeLuaOwnedAs<ErrorRecoveryStrategy" in parser,
            "parser polymorphic recovery ownership is not attached to the compiler allocator")
    require("AllocationDomain::Debugger" in trace and "LuaOwnedVector<TraceEvent>" in trace,
            "ring trace storage is not attached to the debugger domain")
    require(vm_trace.count("ScopedLuaAllocator allocationScope(debuggerAllocator(*L))") >= 5,
            "active VM trace allocation paths are not scoped to the debugger domain")
    for source in (json_trace, value_serializer):
        for forbidden in ("std::format", "std::to_string"):
            require(forbidden not in source,
                    f"active debugger formatting still uses an unbound allocation path: {forbidden}")
    for token in (
        "nested compiler scope overrides the runtime domain",
        "failed owned-vector growth preserves the old block and logical state",
        "unscoped realloc vector fails closed instead of escaping to the C heap",
        "realloc vector snapshots its runtime owner before escaping the allocation scope",
        "failed realloc-vector growth preserves the old block and logical state",
        "realloc-vector growth remains retryable after injected allocation failure",
        "delayed destruction returns every domain-owned byte",
        "type-erased owned deleter destroys the concrete allocation exactly once",
        "active trace serialization is exact and snapshots the debugger domain",
        "VM trace capture overrides its runtime caller with the debugger domain",
        "failed debugger serialization leaves no partial allocation charge",
        "debugger JSON sink preserves the stable JSONL wire form",
        "Proto and StringPool destruction returns hash storage through allocator snapshots",
        "each Host bridge allocation failure is normalized without publishing the callback",
        "failed Host bridge temporaries leave a rolled-back invocation ledger",
        "Host bridge call is retryable after each injected allocation failure",
        "failed cancellation-state construction publishes no shared storage",
        "delayed cancellation-state destruction returns through its allocator snapshot",
        "failed cancellation-request allocation publishes no handle or live bytes",
        "last public cancellation handle returns delayed Runtime storage at any thread-safe lifetime boundary",
        "unconfigured compatibility vector needs no process-global implementation-allocation registry",
        "each HostFunction publication failure destroys the unpublished GC object and callback holder",
        "failed HostFunction environment publication leaves no visible binding",
        "HostFunction environment publication is retryable after every failure point",
        "repeated missing function lookup does not intern Host input or grow Runtime storage",
        "a missing lookup does not prevent later registration of the same name",
    ):
        require(token in owned_allocator_contract, f"domain-owned allocator evidence is missing: {token}")
    # Publication rollback is a behavioral requirement. The native
    # luax_host_namespace_contract fails every allocation point for functions,
    # namespaces, and classes, then checks callback lifetime, descriptor charges,
    # absence of partial bindings, and retry. Looking for a particular cleanup
    # call in this file would reject equivalent RAII ownership without proving
    # any of those guarantees.
    require("context.strings().find(name)" in runtime,
            "findFunction still interns untrusted missing Host names into Runtime storage")
    for token in (
        "each rooted userdata allocation point propagates bad_alloc",
        "failed rooted userdata creation restores GC lists and accounting",
        "each rooted HostFunction allocation point propagates bad_alloc",
        "failed rooted HostFunction creation restores GC lists and accounting",
        "GC object and payload snapshots ignore allocator rebinding",
        "each root LuaState allocation point returns a null state on failure",
        "failed root LuaState initialization restores GC lists and accounting",
        "root LuaState initialization is retryable after every allocation failure",
        "each child LuaState allocation point returns a null state on failure",
        "failed child LuaState initialization preserves parent GC state and accounting",
        "child LuaState initialization is retryable after every allocation failure",
        "isolated LuaState retains its allocator-owned EngineContext until state destruction",
        "allocator-owned UPtr state factory returns every block through its creation resource",
        "failed queue publication never loses a finalizer by publishing FINALIZED early",
        "finalizer scheduling is retryable after every injected allocation failure",
        "failed finalizer-drain copy keeps the callback pending and the reentry guard retryable",
        "finalizer drain succeeds exactly once after allocation failure is removed",
    ):
        require(token in gc_transaction_contract, f"GC allocation-transaction evidence is missing: {token}")
    for token in (
        "failed Isolate construction leaves its bounded control-plane slot reusable",
        "a successful retry consumes exactly one bounded Isolate slot",
        "module hard limit rejects module-attributed compiler storage",
        "module hard-limit failure commits no module slot or generation bytes",
        "invocation hard limit rejects runtime storage with stable budget evidence",
        "failed invocation publishes its rolled-back invocation ledger",
    ):
        require(token in memory_resource_contract,
                f"bounded Runtime control-plane rollback evidence is missing: {token}")
    require("resume allocations retain original module ledger attribution" in continuation_contract,
            "continuation allocation attribution evidence is missing")
    require("resume consumes the original invocation heap headroom" in continuation_budget_contract,
            "continuation allocation budget evidence is missing")
    for token in ("LUX-400", "LUX-401", "LUX-402", "LUX-406", "not an allowlist"):
        require(token in architecture, f"allocation inventory boundary is incomplete: {token}")
    for token in ("LUX-402", "Compiler", "Debugger", "Host", "makeLuaOwnedAs"):
        require(token in owned_allocator_architecture,
                f"domain-owned allocator architecture boundary is incomplete: {token}")
    for token in ("src/debug/", "LUX-404", "38", "LUA_CPP_ENABLE_DEBUGGER", "不发布交互式 debugger"):
        require(token in retired_debugger_architecture,
                f"retired debugger workspace boundary is incomplete: {token}")
    for token in (
        "luax_m4_allocation_domain_contract",
        "luax_domain_owned_allocator_contract",
        "luax_gc_allocation_transaction_contract",
    ):
        require(token in cmake, f"allocation-domain CTest evidence is missing: {token}")


def verify_documented_totals(source: str, inventory: dict[str, object]) -> None:
    totals: Counter[str] = Counter()
    files = inventory["files"]
    assert isinstance(files, list)
    for entry in files:
        assert isinstance(entry, dict)
        default = entry["default_or_unbound_constructs"]
        assert isinstance(default, dict)
        totals[str(entry["domain"])] += sum(int(count) for count in default.values())
    for domain in ("runtime", "compiler", "debugger", "host"):
        require(re.search(r"\b" + domain.title() + r"\s+" + str(totals[domain]) + r"\b", source) is not None,
                f"allocation architecture total differs from observed inventory: {domain}={totals[domain]}")


def summarize(inventory: dict[str, object]) -> str:
    default_by_domain: Counter[str] = Counter()
    aware_by_domain: Counter[str] = Counter()
    files = inventory["files"]
    assert isinstance(files, list)
    for entry in files:
        assert isinstance(entry, dict)
        domain = str(entry["domain"])
        default = entry["default_or_unbound_constructs"]
        aware = entry["domain_aware_constructs"]
        assert isinstance(default, dict) and isinstance(aware, dict)
        default_by_domain[domain] += sum(int(value) for value in default.values())
        aware_by_domain[domain] += sum(int(value) for value in aware.values())
    parts = [
        f"{domain}:default={default_by_domain[domain]},aware={aware_by_domain[domain]}"
        for domain in ("runtime", "compiler", "debugger", "host")
    ]
    responsibilities = inventory["runtime_default_responsibilities"]
    assert isinstance(responsibilities, dict)
    responsibility_counts: Counter[str] = Counter()
    entries = responsibilities["entries"]
    assert isinstance(entries, list)
    for entry in entries:
        assert isinstance(entry, dict)
        constructs = entry["constructs"]
        assert isinstance(constructs, dict)
        responsibility_counts[str(entry["responsibility"])] += sum(int(value) for value in constructs.values())
    parts.append(
        "runtime-responsibilities="
        + "/".join(f"{name}:{responsibility_counts[name]}" for name in sorted(responsibility_counts))
    )
    return ", ".join(parts)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--update", action="store_true", help="rewrite the reviewed exact inventory")
    parser.add_argument("--target-graph", type=Path,
                        help="also verify compiled ownership and registered native allocation contracts")
    parser.add_argument("--build-dir", type=Path, help="configured CTest directory (defaults to target graph parent)")
    parser.add_argument("--config", default="", help="CTest build configuration")
    parser.add_argument("--ctest", default="ctest", help="CTest executable for registration inspection")
    args = parser.parse_args()
    root = args.root.resolve()

    verify_domain_implementation(root)
    if args.target_graph is not None:
        graph = json.loads(args.target_graph.read_text(encoding="utf-8"))
        command = [args.ctest, "--test-dir", str(args.build_dir or args.target_graph.parent),
                   "--show-only=json-v1"]
        if args.config:
            command.extend(["--build-config", args.config])
        configured = subprocess.run(command, check=True, capture_output=True, text=True)
        verify_allocation_contract_registration(root, graph, json.loads(configured.stdout))
    else:
        require(args.build_dir is None and not args.config,
                "--build-dir and --config require --target-graph")
    observed = build_inventory(root)
    domains = {entry["domain"] for entry in observed["files"]}
    require(domains == {"runtime", "compiler", "debugger", "host"},
            f"allocation inventory does not cover every ownership boundary: {sorted(domains)}")

    manifest_path = root / MANIFEST
    if args.update:
        manifest_path.parent.mkdir(parents=True, exist_ok=True)
        manifest_path.write_text(json.dumps(observed, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    else:
        require(manifest_path.is_file(), f"missing reviewed allocation inventory: {MANIFEST}")
        expected = json.loads(manifest_path.read_text(encoding="utf-8"))
        require(expected == observed,
                f"allocation inventory drifted; review the diff and run {Path(__file__).name} --update")
        verify_documented_totals(read(root, "docs/architecture/allocation-domain-inventory.md"), observed)

    print(f"Luax LUX-400 allocation-domain contract passed ({summarize(observed)}).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
