#!/usr/bin/env python3
"""验证 LUX-400 分配域标识及精确源码清单。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
import json
import re
import subprocess
from collections import Counter
from pathlib import Path

from runtime_facade_sources import read_runtime_facade, verify_allocation_contract_registration
from cpp_type_spelling import canonicalize_public_type_aliases, canonical_type_code, erase_non_code


SOURCE_ROOTS = ("include/luax", "src")
SOURCE_SUFFIXES = {".h", ".hh", ".hpp", ".cxx", ".cc", ".cpp"}
MANIFEST = "tests/contract/luax_allocation_inventory.json"

# Runtime 域源码可以提及使用默认分配器的标准所有权类型，
# 但这不意味着受支持的 VM/GC 执行存储由该分配器管理。
# 只有每个语法命中都具有精确职责，且新增或移动的命中在此被安全拒绝，
# LUX-402 才能闭环。这些分类不免除测试要求：
# bounded_control_plane 由数量上限和回滚重试合同支撑，
# host_boundary 则由 LUX-406 的稳定逻辑字节与工作量计量器闭环。
RUNTIME_DEFAULT_RESPONSIBILITIES = {
    ("src/common/owned_types.hpp", "std_basic_string"): "allocator_adapter_definition",
    ("src/common/owned_types.hpp", "std_vector"): "allocator_adapter_definition",
    ("src/common/owned_types.hpp", "std_map"): "allocator_adapter_definition",
    ("src/common/owned_types.hpp", "std_set"): "allocator_adapter_definition",
    ("src/common/owned_types.hpp", "std_unordered_map"): "allocator_adapter_definition",
    ("src/common/owned_types.hpp", "std_unordered_set"): "allocator_adapter_definition",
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

# 这些是默认分配器未关联 Luax 分配域的语法分配点或所有权类型。
# 清单有意记录技术欠账；出现在此处并不意味着该位置安全，
# 也不免除其 LUX-402/LUX-406 合同要求。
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

# With no core-owned aliases shadowing the public names, bare names and explicit
# core lookup both resolve to public default-allocator containers. Keep them in
# the default inventory instead of silently treating them as domain-owned.
for _construct, _alias in (
    ("std_string", "Str"), ("std_vector", "Vec"), ("std_map", "Map"),
    ("std_set", "Set"), ("std_unordered_map", "HashMap"),
    ("std_unordered_set", "HashSet"),
):
    DEFAULT_CONSTRUCTS[_construct] += (
        r"|(?<![\w:])(?:::)?(?:(?:luax::)?core::)?" + _alias + r"\b"
    )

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
    "project_str": r"\bOwnedStr\b",
    "project_vec": r"\bOwnedVec\b",
    "project_map": r"\bOwnedMap\b",
    "project_set": r"\bOwnedSet\b",
    "project_hash_map": r"\bOwnedHashMap\b",
    "project_hash_set": r"\bOwnedHashSet\b",
    "project_make_ptr": r"\bmakePtr\s*(?:<|\()",
}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    require(path.is_file(), f"missing LUX-400 artifact: {relative}")
    return canonicalize_public_type_aliases(path.read_text(encoding="utf-8"))


def verify_ownership_aliases(source: str) -> None:
    """验证经过评审的所有权别名，忽略格式和非代码内容。"""

    source = canonicalize_public_type_aliases(source)

    # 续行的 // 注释需要先拼接，而原始字符串保留原有分隔符。
    # 只保留两个视图在同一原始偏移处均可见的代码字符，
    # 避免彼此独立的伪造内容分别满足各视图。
    # 普通声明中的续行拼接仍会保留。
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
            \busing\s+OwnedStr\s*=\s*std\s*::\s*basic_string\s*<\s*char\s*,
            \s*std\s*::\s*char_traits\s*<\s*char\s*>\s*,
            \s*LuaSnapshotStdAllocator\s*<\s*char\s*>\s*>\s*;
        """, "OwnedStr alias is not snapshot-owned"),
        (r"""
            \btemplate\s*<\s*(?:typename|class)\s+(?P<element>[A-Za-z_]\w*)\s*>
            \s*using\s+OwnedVec\s*=\s*std\s*::\s*vector\s*<\s*(?P=element)\s*,
            \s*LuaSnapshotStdAllocator\s*<\s*(?P=element)\s*>\s*>\s*;
        """, "OwnedVec alias is not snapshot-owned"),
        (r"""
            \btemplate\s*<\s*(?:typename|class)\s+(?P<key>[A-Za-z_]\w*)\s*,
            \s*(?:typename|class)\s+(?P<value>[A-Za-z_]\w*)\s*>
            \s*using\s+OwnedMap\s*=\s*std\s*::\s*map\s*<
                \s*(?P=key)\s*,\s*(?P=value)\s*,
                \s*std\s*::\s*less\s*<\s*(?P=key)\s*>\s*,
                \s*LuaSnapshotStdAllocator\s*<\s*std\s*::\s*pair\s*<
                    \s*(?:const\s+(?P=key)|(?P=key)\s+const)\s*,\s*(?P=value)\s*
                >\s*>\s*
            >\s*;
        """, "OwnedMap alias is not snapshot-owned with a const key value_type"),
        (r"""
            \btemplate\s*<\s*(?:typename|class)\s+(?P<element>[A-Za-z_]\w*)\s*>
            \s*using\s+OwnedSet\s*=\s*std\s*::\s*set\s*<
                \s*(?P=element)\s*,
                \s*std\s*::\s*less\s*<\s*(?P=element)\s*>\s*,
                \s*LuaSnapshotStdAllocator\s*<\s*(?P=element)\s*>\s*
            >\s*;
        """, "OwnedSet alias is not snapshot-owned with its element value_type"),
        (r"""
            \btemplate\s*<\s*(?:typename|class)\s+(?P<key>[A-Za-z_]\w*)\s*,
            \s*(?:typename|class)\s+(?P<value>[A-Za-z_]\w*)\s*,
            \s*(?:typename|class)\s+(?P<hash>[A-Za-z_]\w*)\s*=\s*std\s*::\s*hash\s*<\s*(?P=key)\s*>\s*,
            \s*(?:typename|class)\s+(?P<equal>[A-Za-z_]\w*)\s*=\s*std\s*::\s*equal_to\s*<\s*(?P=key)\s*>\s*>
            \s*using\s+OwnedHashMap\s*=\s*std\s*::\s*unordered_map\s*<
                \s*(?P=key)\s*,\s*(?P=value)\s*,\s*(?P=hash)\s*,\s*(?P=equal)\s*,
                \s*LuaSnapshotStdAllocator\s*<\s*std\s*::\s*pair\s*<
                    \s*(?:const\s+(?P=key)|(?P=key)\s+const)\s*,\s*(?P=value)\s*
                >\s*>\s*
            >\s*;
        """, "OwnedHashMap alias is not snapshot-owned with a const key value_type"),
        (r"""
            \btemplate\s*<\s*(?:typename|class)\s+(?P<element>[A-Za-z_]\w*)\s*>
            \s*using\s+OwnedHashSet\s*=\s*std\s*::\s*unordered_set\s*<
                \s*(?P=element)\s*,\s*std\s*::\s*hash\s*<\s*(?P=element)\s*>\s*,
                \s*std\s*::\s*equal_to\s*<\s*(?P=element)\s*>\s*,
                \s*LuaSnapshotStdAllocator\s*<\s*(?P=element)\s*>\s*
            >\s*;
        """, "OwnedHashSet alias is not snapshot-owned with its element value_type"),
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
    source = canonical_type_code(source)
    # The public alias's declaration name is not a second owning construct;
    # its standard-library RHS is already counted. Owned alias declarations
    # retain their established domain-aware inventory classification.
    source = re.sub(
        r"\busing\s+(?P<name>Str|Vec|Map|Set|HashMap|HashSet)(?=\s*=)",
        lambda match: match.group().replace(match.group("name"), " " * len(match.group("name"))),
        source,
    )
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
            code = canonical_type_code(path.read_text(encoding="utf-8"))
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

    # pathlib.Path 排序遵循宿主路径语义：Windows 不区分大小写，
    # Linux 区分大小写。因此按规范化清单键排序，
    # 使经过评审的清单在所有受支持平台上保持稳定。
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
    common_types = read(root, "src/common/lua_types.hpp")
    owned_types = read(root, "src/common/owned_types.hpp")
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
        ("using ConstantMap = OwnedHashMap<ConstantKey, usize, ConstantKeyHash>", function_header,
         "Proto constant hash storage bypasses the domain-owned HashMap alias"),
        ("using PoolAllocator = LuaSnapshotStdAllocator<PoolValue>", string_pool_header,
         "StringPool hash storage does not retain an allocator snapshot"),
        ("using PoolMap = OwnedHashMap<StrView, GCString*>", string_pool_header,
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
        ("luax::core::LuaSnapshotStdAllocator<detail::CancellationRequest>", runtime,
         "public cancellation request does not retain its Isolate resource"),
    ):
        require(token in source, description)
    require("std::make_shared<ExecutionCancellationState>" not in execution_policy and
                "std::make_shared<detail::CancellationRequest>" not in runtime,
            "cancellation control storage returned to the default heap")
    verify_ownership_aliases(owned_types)
    require('#include "common/owned_types.hpp"' in common_types,
            "common types must include the explicit domain-owned type declarations")
    require(re.search(r"\busing\s+(?:Str|Vec|Map|Set|HashMap|HashSet|UPtr)\s*=",
                      erase_non_code(common_types + owned_types)) is None,
            "core aliases must not shadow public short type names")
    for token, source, description in (
        ("makeLuaOwned<LuaState>", execution_state, "LuaState object blocks bypass snapshot ownership"),
        ("makeLuaOwned<EngineContext>", execution_state,
         "isolated EngineContext object blocks bypass snapshot ownership"),
        ("LuaOwnedPtr<EngineContext> ownedContext_", lua_state,
         "isolated LuaState does not retain allocator-owned context ownership"),
    ):
        require(token in source, description)
    for forbidden, source, description in (
        ("makeUnique", common_types + owned_types + execution_state + lua_state,
         "retired default unique-object factory returned"),
        ("allocatorOwnedSelf_", execution_state + lua_state,
         "LuaState release still selects a borrowed-allocator destruction branch"),
        ("allocator.allocate(sizeof(LuaState)", execution_state,
         "LuaState object allocation bypasses the snapshot allocation header"),
    ):
        require(forbidden not in source, description)
    for token in (
        "using OwnedStr = std::basic_string<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>",
        "using LuaOStringStream =",
        "using OwnedVec = std::vector<T, LuaSnapshotStdAllocator<T>>",
        "LuaSnapshotStdAllocator<std::pair<const K, V>>",
        "LuaSnapshotStdAllocator<T>>",
        "std::allocate_shared<T>(LuaSnapshotStdAllocator<T>(currentLuaAllocator())",
    ):
        require(token in owned_types, f"explicit internal ownership alias is not domain-owned: {token}")
    for token in ("runtimeAllocator", "compilerAllocator", "debuggerAllocator"):
        require(token in services, f"RuntimeServices allocation domain is missing: {token}")

    require("allocator_(services.compilerAllocator)" in parser,
            "parser storage is not explicitly attached to the compiler domain")
    for source in (codegen_header, codegen_source):
        require("std::allocate_shared<CompilationBudget>" in source and "compilerAllocator" in source,
                "CompilationBudget storage/control block is not attached to the compiler domain")
    for token in (
        "luax::core::LuaOwnedVector<FunctionSlot>",
        "luax::core::LuaOwnedVector<ModuleSlot>",
        "luax::core::LuaOwnedPtr<IsolateState>",
        "luax::core::makeLuaOwned<detail::IsolateState>",
        "modules.emplace_back(&isolate.context.allocator(),",
        "AllocationDomain::Compiler",
    ):
        require(token in runtime, f"runtime façade metadata migration is missing: {token}")
    # 分配所有权由原生失败注入及账本合同验证，
    # 而不是统计局部 RAII 变量的某种拼写出现次数。
    # 共享入口守卫可以为多个操作统一建立一次作用域。
    # 下方配置后的 CTest 门禁检查可执行文件与源码的注册。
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
    # 发布回滚属于行为要求。原生 luax_host_namespace_contract
    # 会逐一令函数、命名空间和类的每个分配点失败，
    # 随后检查回调生命周期、描述符计费、
    # 不存在部分绑定以及重试行为。在此文件中查找某个特定清理
    # 调用会拒绝等价的 RAII 所有权实现，
    # 却无法证明上述任何保证。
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
