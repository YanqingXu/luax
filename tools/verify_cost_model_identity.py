#!/usr/bin/env python3
"""验证当前 V2 运行时、成本模型和库标识，以及冻结的 V1 归档。

评审 V2 实现变更后，使用 --refresh-v2 显式重新生成
源码快照。普通验证绝不重写描述符。
V1 描述符是不可变历史证据，不是当前源码快照。
"""

from __future__ import annotations

import argparse
import dataclasses
import hashlib
import json
import pathlib
import re
import sys
from typing import Any

from runtime_facade_sources import RUNTIME_FACADE_SOURCE_PATHS
from cpp_type_spelling import canonicalize_public_type_aliases, erase_non_code


NATIVE_WORK_SOURCE_PATHS = {
    "include/luax/bind/Class.hpp",
    "include/luax/bind/ValueCodec.hpp",
    "src/luax/host_internal.hpp",
    "src/luax/runtime.cpp",
    "src/runtime/compilation_policy.hpp",
    "src/runtime/execution_policy.hpp",
    "src/stdlib/base_library.cpp",
    "src/stdlib/buffer_library.cpp",
    "src/stdlib/codec_library.cpp",
    "src/stdlib/debug_library.cpp",
    "src/stdlib/integer_library.cpp",
    "src/stdlib/json_library.cpp",
    "src/stdlib/log_library.cpp",
    "src/stdlib/math_library.cpp",
    "src/stdlib/native_call.cpp",
    "src/stdlib/native_call.hpp",
    "src/stdlib/random_library.cpp",
    "src/stdlib/string_library.cpp",
    "src/stdlib/table_library.cpp",
    "src/stdlib/time_library.cpp",
    "src/stdlib/utf8_library.cpp",
    "src/vm/state/execution_state.cpp",
    "src/vm/state/lua_state.hpp",
}
SHA256_PATTERN = re.compile(r"[0-9a-f]{64}")
CURRENT_VERSION = 2
FROZEN_V1_SHA256 = {
    "docs/compatibility/cost-model-v1.json": "10db39ea399f5ee45d0b2038fccf24af58a3db25befa6eaff7d1ac548b342745",
    "docs/compatibility/runtime-v1.json": "ca3f5185c8563d10a25ec08b4b3fdf838bc7e764cfc774b5f09d09babe8dde30",
}
# 运行时配置、诊断和续体语义原本由 runtime.cpp 的成本哈希覆盖。
# 提取实现后，即使这些文件不包含原生工作量计费，
# 也仍应纳入 Runtime 标识的组成部分。
STANDARD_LIBRARY_ADDITIONAL_SOURCES = set(RUNTIME_FACADE_SOURCE_PATHS) | {
    "include/luax/Error.hpp",
    "include/luax/Host.hpp",
    "include/luax/Isolate.hpp",
    "include/luax/StandardServices.hpp",
    "include/luax/DevelopmentServices.hpp",
    "include/luax/Runtime.hpp",
    "include/luax/Language.hpp",
    "src/runtime/language_version.hpp",
    "src/core/function.hpp",
    "src/core/function.cpp",
    "src/compiler/ast.hpp",
    "src/compiler/ast.cpp",
    "src/compiler/codegen/codegen.cpp",
    "src/compiler/parser/parser.hpp",
    "src/compiler/parser/parser.cpp",
    "src/compiler/parser/parser_impl.hpp",
    "src/compiler/parser/parser_primary.cpp",
    "src/compiler/parser/parser_expr.cpp",
    "src/compiler/parser/parser_stmt.cpp",
    "src/compiler/codegen/statement_emitter.cpp",
    "src/runtime/bytecode_verifier.cpp",
    "src/runtime/binary_chunk.cpp",
    "src/vm/vm.cpp",
    "src/luax/development_services.cpp",
    "src/runtime/standard_service_access.hpp",
    "src/runtime/resource_policy.hpp",
    "src/runtime/sandbox_policy.hpp",
    "src/core/table.hpp",
    # 原生结果和临时值的根保护委托给此共享所有权边界。
    "src/gc/root.hpp",
    "src/gc/garbage_collector.hpp",
    "src/gc/garbage_collector.cpp",
    "src/gc/gc_mark.cpp",
    "src/debug/interactive_debugger.hpp",
    # 操作数分类与数值转换共同定义 VM 语义；调用方委托计费时仍须覆盖。
    "src/common/lua_error.hpp",
    "src/common/decimal_conversion.hpp",
    "src/common/number_conversion.hpp",
    "src/vm/vm_internal.hpp",
    "src/vm/vm_ops.cpp",
    "src/vm/vm_handlers/vm_handlers_arith.cpp",
    "src/vm/vm_handlers/vm_handlers_unary.cpp",
    "src/vm/vm_handlers/vm_handlers_table.cpp",
    "src/vm/vm_handlers/vm_handlers_loop.cpp",
    "src/runtime/runtime_random.hpp",
    "src/vm/runtime_diagnostics.cpp",
    "src/vm/runtime_diagnostics.hpp",
}
STANDARD_LIBRARY_EXTENSIONS = {
    "utf8": ["validate", "len", "char", "codepoint", "codes", "offset"],
    "json": ["encode", "decode", "array", "object", "null"],
    "codec": ["hexencode", "hexdecode", "base64encode", "base64decode", "base64urlencode", "base64urldecode"],
    "random": ["new", "clone", "number", "integer"],
    "time": ["now_ms", "parse_utc", "format_utc"],
    "log": ["debug", "info", "warn", "error"],
    "debug": ["traceback", "info"],
}


class VerificationError(RuntimeError):
    pass


@dataclasses.dataclass(frozen=True)
class IdentityEvidence:
    cost_model_version: int
    cost_model_sha256: str
    runtime_version: int
    runtime_sha256: str
    standard_library_version: int
    standard_library_sha256: str


def read_json(path: pathlib.Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise VerificationError(f"cannot read canonical JSON {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise VerificationError(f"canonical JSON root must be an object: {path}")
    return value


def canonical_json(value: dict[str, Any]) -> bytes:
    return json.dumps(
        value,
        ensure_ascii=False,
        sort_keys=True,
        separators=(",", ":"),
    ).encode("utf-8")


# These qualified scalar spellings moved from the former interpreter namespace
# into their public owner. Limit the compatibility spelling exception to the
# reviewed declarations in runtime.cpp; other public alias changes retain the
# existing standard-library canonicalization.
_REVIEWED_RUNTIME_SCALAR_LINES = (
    "    onSafepoint(Lua::ExecutionSafepointKind kind, Lua::u64 workUnits,",
    "    void emitLog(const Lua::Table* environment, LogLevel level, Lua::StrView event,",
    "    const Lua::i32 resultCount = isolate.state->getTop();",
    "    for (Lua::i32 index = 1; index <= resultCount; ++index) {",
    "    const Lua::i32 callStatus = isolate.state->pcall(static_cast<Lua::i32>(arguments.size()), Lua::MULTRET, 0);",
    "    if (values.size() > maxResults || values.size() > static_cast<luax::usize>(std::numeric_limits<Lua::i32>::max())) {",
    "    const Lua::i32 callStatus = isolate.state->resumePCall(static_cast<Lua::i32>(values.size()));",
    "        for (Lua::u8 index = 0; index < proto->getNumUpvalues(); ++index) {",
    "        Lua::Parser parser(Lua::StrView(sourceData, sourceBytes->size()), services);",
    "            for (Lua::u8 index = 0; index < (*generated)->getNumUpvalues(); ++index) {",
)
_CORE_SCALAR_NAME = re.compile(r"\bLua::(?:u64|u8|i32|StrView)\b")


def normalize_core_namespace_spelling(source: str) -> str:
    """Keep the reviewed namespace rename out of frozen V2 source identity.

    Only code tokens and closing namespace comments are migrated. Names inside
    strings, other comments, and different namespace paths remain identity inputs.
    """

    code = erase_non_code(source)
    edits: list[tuple[int, int, str]] = []
    for match in re.finditer(r"(?<![\w:])(?P<global>::)?luax::core\b", code):
        edits.append((match.start(), match.end(), (match.group("global") or "") + "Lua"))
    closing = re.compile(
        r"(?m)^[ \t]*(?P<brace>})[ \t]*//[ \t]*(?:namespace|命名空间)[ \t]+"
        r"(?P<name>luax::core)\b"
    )
    for match in closing.finditer(source):
        if code[match.start("brace")] == "}":
            edits.append((match.start("name"), match.end("name"), "Lua"))
    previous = 0
    parts: list[str] = []
    for first, last, replacement in sorted(edits):
        parts.extend((source[previous:first], replacement))
        previous = last
    parts.append(source[previous:])
    return "".join(parts)


def normalize_runtime_scalar_spelling(source: str) -> str:
    """Restore only the reviewed code lines, leaving literal payloads intact."""

    code = erase_non_code(source)
    edits: list[tuple[int, int, str]] = []
    for legacy in _REVIEWED_RUNTIME_SCALAR_LINES:
        migrated = _CORE_SCALAR_NAME.sub(lambda match: match.group().replace("Lua::", "luax::"), legacy)
        scalar_positions = list(re.finditer(r"\bluax::(?:u64|u8|i32|StrView)\b", migrated))
        for match in re.finditer(r"(?m)^" + re.escape(migrated) + r"$", source):
            if all(code[match.start() + scalar.start():match.start() + scalar.end()] == scalar.group()
                   for scalar in scalar_positions):
                edits.append((match.start(), match.end(), legacy))
                break
    previous = 0
    parts: list[str] = []
    for first, last, replacement in sorted(edits):
        parts.extend((source[previous:first], replacement))
        previous = last
    parts.append(source[previous:])
    return "".join(parts)


# Only these reviewed declarations used the retired UPtr forwarding alias.
# Existing LuaOwnedPtr spellings elsewhere remain source identity inputs.
_REVIEWED_OWNED_POINTER_LINES = {
    "src/vm/state/execution_state.cpp": (
        "UPtr<LuaState> LuaState::create() {",
        "UPtr<LuaState> LuaState::create(RuntimeServices& services) {",
        "    UPtr<LuaState> L = makeLuaOwned<LuaState>(&services.runtimeAllocator, CtorToken{}, services.globalState);",
        "        UPtr<LuaState> state = makeLuaOwned<LuaState>(&allocator, CtorToken{}, context.globalState());",
        "UPtr<LuaState> LuaState::create(EngineContext& context) {",
        "UPtr<LuaState> LuaState::createIsolated() {",
        "    UPtr<EngineContext> context = makeLuaOwned<EngineContext>(nullptr);",
        "    UPtr<LuaState> L = makeLuaOwned<LuaState>(&stateAllocator, CtorToken{}, std::move(context));",
        "    UPtr<LuaState> owner(state);",
        "        UPtr<LuaState> state = makeLuaOwned<LuaState>(allocator, CtorToken{}, globalState);",
        "LuaState::LuaState(CtorToken, UPtr<EngineContext> ownedContext)",
    ),
    "src/vm/state/lua_state.hpp": (
        "    LuaState(CtorToken, UPtr<EngineContext> ownedContext);",
        "    [[nodiscard]] static UPtr<LuaState> create();",
        "    [[nodiscard]] static UPtr<LuaState> create(RuntimeServices& services);",
        "    [[nodiscard]] static UPtr<LuaState> create(EngineContext& context);",
        "    [[nodiscard]] static UPtr<LuaState> createIsolated();",
        "    UPtr<EngineContext> ownedContext_;",
    ),
}


def normalize_owned_type_spelling(source: str, path: pathlib.Path) -> str:
    """Restore reviewed owning type names in code, preserving other payloads."""

    comments: list[tuple[int, int]] = []
    code = erase_non_code(source, comment_ranges=comments)
    pattern = re.compile(r"(?<![\w:])(?P<prefix>(?:::)?(?:Lua::)?)(?P<name>Owned(?:Str|Vec|HashMap|HashSet|Map|Set))\b")
    edits: list[tuple[int, int, str]] = []
    for match in pattern.finditer(code):
        edits.append((match.start("name"), match.end("name"), match.group("name").removeprefix("Owned")))
    for relative, legacy_lines in _REVIEWED_OWNED_POINTER_LINES.items():
        relative_parts = pathlib.PurePosixPath(relative).parts
        if path.parts[-len(relative_parts):] != relative_parts:
            continue
        for legacy in legacy_lines:
            migrated = re.sub(r"(?<![\w:])UPtr\b", "LuaOwnedPtr", legacy)
            pointers = list(re.finditer(r"\bLuaOwnedPtr\b", migrated))
            for match in re.finditer(r"(?m)^" + re.escape(migrated) + r"$", source):
                if all(code[match.start() + pointer.start():match.start() + pointer.end()] == pointer.group()
                       for pointer in pointers):
                    edits.extend((match.start() + pointer.start(), match.start() + pointer.end(), "UPtr")
                                 for pointer in pointers)
                    break
    # Keep the sole reviewed Doxygen example consistent with the real return
    # type. Only an actual comment in this header qualifies, never literal text.
    if path.parts[-4:] == ("src", "vm", "state", "lua_state.hpp"):
        migrated_example = " * LuaOwnedPtr<LuaState> L = LuaState::create();"
        for match in re.finditer(r"(?m)^" + re.escape(migrated_example) + r"$", source):
            if any(first <= match.start() < last for first, last in comments):
                pointer = match.start() + len(" * ")
                edits.append((pointer, pointer + len("LuaOwnedPtr"), "UPtr"))
                break
    previous = 0
    parts: list[str] = []
    for first, last, replacement in sorted(edits):
        parts.extend((source[previous:first], replacement))
        previous = last
    parts.append(source[previous:])
    return "".join(parts)


# These frozen sources directly included the renamed private header. The exact
# directive rename is a spelling change; other dependency edits remain inputs.
_REVIEWED_LUA_TYPES_INCLUDE_SOURCES = {
    "src/common/lua_error.hpp",
    "src/common/number_conversion.hpp",
    "src/compiler/parser/parser.hpp",
    "src/core/function.hpp",
    "src/core/table.hpp",
    "src/gc/garbage_collector.hpp",
    "src/runtime/compilation_policy.hpp",
    "src/runtime/execution_policy.hpp",
    "src/runtime/language_version.hpp",
    "src/runtime/resource_policy.hpp",
    "src/runtime/runtime_random.hpp",
    "src/runtime/sandbox_policy.hpp",
    "src/runtime/standard_service_access.hpp",
    "src/stdlib/native_call.hpp",
    "src/stdlib/utf8_utils.hpp",
    "src/vm/runtime_diagnostics.hpp",
    "src/vm/state/lua_state.hpp",
    "src/vm/vm_internal.hpp",
}


def normalize_lua_types_include(source: str, path: pathlib.Path) -> str:
    """Restore the exact reviewed include directive only when it is code."""

    if not any(path.parts[-len(parts):] == parts for parts in (
        pathlib.PurePosixPath(relative).parts for relative in _REVIEWED_LUA_TYPES_INCLUDE_SOURCES
    )):
        return source
    code = erase_non_code(source)
    pattern = re.compile(r'(?m)^#include "common/(?P<name>lua_types)\.hpp"$')
    parts: list[str] = []
    previous = 0
    for match in pattern.finditer(source):
        # The quoted header is masked like a literal; the directive prefix must
        # remain visible. This rejects comments and every string-literal form.
        if code[match.start():match.start() + len("#include")] != "#include":
            continue
        parts.extend((source[previous:match.start("name")], "types"))
        previous = match.end("name")
    parts.append(source[previous:])
    return "".join(parts)


def normalized_source_bytes(path: pathlib.Path) -> bytes:
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as exc:
        raise VerificationError(f"cannot read cost-model source {path}: {exc}") from exc
    normalized = normalize_core_namespace_spelling(text.replace("\r\n", "\n").replace("\r", "\n"))
    if path.parts[-3:] == ("src", "luax", "runtime.cpp"):
        normalized = normalize_runtime_scalar_spelling(normalized)
    normalized = normalize_owned_type_spelling(normalized, path)
    normalized = normalize_lua_types_include(normalized, path)
    normalized = canonicalize_public_type_aliases(normalized)
    # DevelopmentServices 的公开接口不传递包含 Types.hpp；显式使用同型
    # 短别名只补充此声明依赖，不改变原生工作量。仅忽略此已评审位置的
    # 单条 include，其他依赖、重复 include 和源码修改仍参与身份校验。
    if (path.parts[-3:] == ("src", "luax", "development_services.cpp")
            and normalized.startswith("#include <luax/DevelopmentServices.hpp>\n")):
        normalized = normalized.replace(
            "#include <luax/DevelopmentServices.hpp>\n#include <luax/Types.hpp>\n",
            "#include <luax/DevelopmentServices.hpp>\n",
            1,
        )
    # 可移植的 Luax 可调用对象保留冻结成本源码中使用的不带限定符的
    # 仅可移动回调语义。具体拼写不作为计价输入；
    # V2 保留此前规定的可移植拼写规范化。
    normalized = normalized.replace("luax::MoveOnlyFunction", "std::move_only_function")
    normalized = re.sub(
        r"(?<![:\w])MoveOnlyFunction\b",
        "std::move_only_function",
        normalized,
    )
    normalized = normalized.replace(
        "    using resolver_type = std::move_only_function<"
        "Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;\n",
        "    using resolver_type =\n"
        "        std::move_only_function<"
        "Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;\n",
    )
    return normalized.encode("utf-8")


def sha256_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def require_equal(actual: Any, expected: Any, field: str) -> None:
    if actual != expected:
        raise VerificationError(f"{field} mismatch: expected {expected!r}, got {actual!r}")


def validate_cost_semantics(descriptor: dict[str, Any]) -> None:
    require_equal(descriptor.get("schema"), "luax.cost-model", "cost-model schema")
    require_equal(descriptor.get("identity"), "CostModelV2", "cost-model identity")
    require_equal(descriptor.get("version"), CURRENT_VERSION, "cost-model version")

    budget = descriptor.get("budget_semantics")
    if not isinstance(budget, dict):
        raise VerificationError("cost-model budget_semantics must be an object")
    required_budget = {
        "instruction_exhaustion": "reject-before-execution",
        "native_work_exhaustion": "consume-remaining-then-stop",
        "overflow": "saturate-never-wrap",
        "suspend_resume": "inherit-without-refill",
    }
    require_equal(budget, required_budget, "cost-model budget semantics")

    charges = descriptor.get("charges")
    if not isinstance(charges, dict):
        raise VerificationError("cost-model charges must be an object")
    required_charges = {
        "bind_argument_decode": {"units_per_value": 1},
        "bind_return_encode": {"units_per_value": 1},
        "host_function_base": {
            "minimum_units": 1,
            "units_source": "HostFunctionDescriptor.baseNativeWork",
        },
        "stdlib_and_vm_native": {
            "formula": "source-defined-v2",
            "source_inventory": "source_sha256",
        },
        "vm_instruction": {"timing": "before-execution", "units": 1},
    }
    require_equal(charges, required_charges, "cost-model charges")


def discover_native_work_sources(root: pathlib.Path) -> set[str]:
    discovered: set[str] = set()
    for base in (root / "include" / "luax" / "bind", root / "src"):
        if not base.is_dir():
            raise VerificationError(f"cost-model source root is missing: {base}")
        for path in base.rglob("*"):
            if path.suffix not in {".cpp", ".hpp"} or not path.is_file():
                continue
            try:
                text = path.read_text(encoding="utf-8")
            except (OSError, UnicodeError) as exc:
                raise VerificationError(f"cannot inspect native-work source {path}: {exc}") from exc
            if "consumeNativeWork(" in text:
                discovered.add(path.relative_to(root).as_posix())
    return discovered


def validate_cost_sources(root: pathlib.Path, descriptor: dict[str, Any]) -> None:
    inventory = descriptor.get("source_sha256")
    if not isinstance(inventory, dict):
        raise VerificationError("cost-model source_sha256 must be an object")
    source_paths = set(inventory)
    require_equal(source_paths, NATIVE_WORK_SOURCE_PATHS, "cost-model frozen source inventory")
    require_equal(
        discover_native_work_sources(root),
        NATIVE_WORK_SOURCE_PATHS,
        "native-work implementation inventory",
    )

    for relative, expected in sorted(inventory.items()):
        if not isinstance(expected, str) or SHA256_PATTERN.fullmatch(expected) is None:
            raise VerificationError(f"invalid source SHA-256 for {relative}: {expected!r}")
        path = root / relative
        actual = sha256_bytes(normalized_source_bytes(path))
        if actual != expected:
            raise VerificationError(
                f"cost-model source drifted without identity update: {relative} ({actual} != {expected})"
            )

    execution_policy = normalized_source_bytes(root / "src/runtime/execution_policy.hpp").decode("utf-8")
    for token in (
        "case ExecutionSafepointKind::Instruction:",
        "--remainingInstructions_",
        "case ExecutionSafepointKind::NativeWork:",
        "consumedNativeWork_ = saturatingAdd",
    ):
        if token not in execution_policy:
            raise VerificationError(f"execution cost authority is missing semantic token: {token}")
    host = normalized_source_bytes(root / "src/luax/host_internal.hpp").decode("utf-8")
    if "meter.consumeNativeWork(function.descriptor_.baseNativeWork)" not in host:
        raise VerificationError("HostFunction base native-work charge is missing")
    for relative in ("include/luax/bind/Class.hpp", "include/luax/bind/ValueCodec.hpp"):
        text = normalized_source_bytes(root / relative).decode("utf-8")
        if "consumeNativeWork" not in text:
            raise VerificationError(f"Bind cost source no longer charges native work: {relative}")


def cost_model_hash(root: pathlib.Path, descriptor_path: pathlib.Path) -> str:
    descriptor = read_json(descriptor_path)
    validate_cost_semantics(descriptor)
    validate_cost_sources(root, descriptor)
    return sha256_bytes(canonical_json(descriptor))


def verify_frozen_v1(root: pathlib.Path) -> None:
    for relative, expected in FROZEN_V1_SHA256.items():
        descriptor = read_json(root / relative)
        require_equal(sha256_bytes(canonical_json(descriptor)), expected, f"frozen V1 archive {relative}")


def standard_library_sources(root: pathlib.Path) -> set[str]:
    directory = root / "src/stdlib"
    if not directory.is_dir():
        raise VerificationError("standard-library source directory is missing")
    return STANDARD_LIBRARY_ADDITIONAL_SOURCES | {
        path.relative_to(root).as_posix()
        for path in directory.iterdir()
        if path.is_file() and path.suffix in {".cpp", ".hpp"}
    }


def validate_standard_library_semantics(descriptor: dict[str, Any]) -> None:
    require_equal(descriptor.get("schema"), "luax.standard-library", "standard-library schema")
    require_equal(descriptor.get("identity"), "StandardLibraryV2", "standard-library identity")
    require_equal(descriptor.get("version"), CURRENT_VERSION, "standard-library version")
    require_equal(descriptor.get("extensions"), STANDARD_LIBRARY_EXTENSIONS, "standard-library extensions")
    require_equal(descriptor.get("installation"), {
        "language_version": 1,
        "libraries": "readonly-per-module",
        "external_services": "configure-once-before-execution",
        "unconfigured_time_and_log": "capability-error",
    }, "standard-library installation")


def validate_standard_library_sources(root: pathlib.Path, descriptor: dict[str, Any]) -> None:
    inventory = descriptor.get("source_sha256")
    if not isinstance(inventory, dict):
        raise VerificationError("standard-library source_sha256 must be an object")
    require_equal(set(inventory), standard_library_sources(root), "standard-library source inventory")
    for relative, expected in sorted(inventory.items()):
        if not isinstance(expected, str) or SHA256_PATTERN.fullmatch(expected) is None:
            raise VerificationError(f"invalid standard-library source SHA-256 for {relative}")
        actual = sha256_bytes(normalized_source_bytes(root / relative))
        require_equal(actual, expected, f"standard-library source drifted: {relative}")


def require_runtime_version(root: pathlib.Path) -> None:
    try:
        text = (root / "include/luax/Bundle.hpp").read_text(encoding="utf-8")
    except (OSError, UnicodeError) as exc:
        raise VerificationError(f"cannot read Runtime compatibility version: {exc}") from exc
    if not re.search(r"currentRuntimeCompatibilityVersion\s*=\s*2\s*;", text):
        raise VerificationError("Bundle.hpp must select Runtime compatibility version 2")


def verify_identities(
    root: pathlib.Path,
    cost_path: pathlib.Path,
    runtime_path: pathlib.Path,
    standard_library_path: pathlib.Path | None = None,
) -> IdentityEvidence:
    verify_frozen_v1(root)
    require_runtime_version(root)
    cost = read_json(cost_path)
    validate_cost_semantics(cost)
    validate_cost_sources(root, cost)
    cost_hash = sha256_bytes(canonical_json(cost))

    library_path = standard_library_path or runtime_path.with_name("standard-library-v2.json")
    library = read_json(library_path)
    validate_standard_library_semantics(library)
    validate_standard_library_sources(root, library)
    library_hash = sha256_bytes(canonical_json(library))

    runtime = read_json(runtime_path)
    require_equal(runtime.get("schema"), "luax.runtime-compatibility", "runtime schema")
    require_equal(runtime.get("identity"), "RuntimeV2", "runtime identity")
    require_equal(runtime.get("version"), CURRENT_VERSION, "runtime version")
    require_equal(runtime.get("bundle_field"), "BundleCompatibility.runtime", "runtime Bundle field")
    expected_cost = {
        "identity": "CostModelV2",
        "sha256": cost_hash,
        "version": CURRENT_VERSION,
    }
    require_equal(runtime.get("cost_model"), expected_cost, "runtime cost-model composition")
    require_equal(runtime.get("standard_library"), {
        "identity": "StandardLibraryV2", "sha256": library_hash, "version": CURRENT_VERSION,
    }, "runtime standard-library composition")
    runtime_hash = sha256_bytes(canonical_json(runtime))
    return IdentityEvidence(CURRENT_VERSION, cost_hash, CURRENT_VERSION, runtime_hash, CURRENT_VERSION, library_hash)


def refresh_v2(root: pathlib.Path) -> IdentityEvidence:
    """显式发布维护操作；绝不写入任何 V1 描述符。"""
    verify_frozen_v1(root)
    require_runtime_version(root)
    directory = root / "docs/compatibility"
    cost_path = directory / "cost-model-v2.json"
    library_path = directory / "standard-library-v2.json"
    runtime_path = directory / "runtime-v2.json"
    cost = read_json(cost_path)
    library = read_json(library_path)
    runtime = read_json(runtime_path)
    validate_cost_semantics(cost)
    validate_standard_library_semantics(library)
    require_equal(discover_native_work_sources(root), NATIVE_WORK_SOURCE_PATHS, "native-work implementation inventory")
    # 写入任何输出前先计算全部输入，确保缺少源码时不修改文件。
    cost["source_sha256"] = {relative: sha256_bytes(normalized_source_bytes(root / relative))
                             for relative in sorted(NATIVE_WORK_SOURCE_PATHS)}
    library["source_sha256"] = {relative: sha256_bytes(normalized_source_bytes(root / relative))
                                for relative in sorted(standard_library_sources(root))}
    runtime.update({
        "schema": "luax.runtime-compatibility", "identity": "RuntimeV2", "version": CURRENT_VERSION,
        "bundle_field": "BundleCompatibility.runtime",
        "cost_model": {"identity": "CostModelV2", "version": CURRENT_VERSION,
                       "sha256": sha256_bytes(canonical_json(cost))},
        "standard_library": {"identity": "StandardLibraryV2", "version": CURRENT_VERSION,
                             "sha256": sha256_bytes(canonical_json(library))},
    })
    for path, descriptor in ((cost_path, cost), (library_path, library), (runtime_path, runtime)):
        path.write_text(json.dumps(descriptor, ensure_ascii=False, sort_keys=True, indent=2) + "\n", encoding="utf-8")
    return verify_identities(root, cost_path, runtime_path, library_path)


def resolve(root: pathlib.Path, value: pathlib.Path) -> pathlib.Path:
    return value if value.is_absolute() else root / value


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=pathlib.Path, required=True)
    parser.add_argument(
        "--cost-model",
        type=pathlib.Path,
        default=pathlib.Path("docs/compatibility/cost-model-v2.json"),
    )
    parser.add_argument(
        "--runtime",
        type=pathlib.Path,
        default=pathlib.Path("docs/compatibility/runtime-v2.json"),
    )
    parser.add_argument("--cost-only", action="store_true")
    parser.add_argument("--print-json", action="store_true")
    parser.add_argument("--archive-only", action="store_true", help="verify frozen V1 JSON without comparing current sources")
    parser.add_argument("--refresh-v2", action="store_true", help="explicitly regenerate only current V2 source snapshots and composition")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    root = args.root.resolve()
    cost_path = resolve(root, args.cost_model)
    runtime_path = resolve(root, args.runtime)
    try:
        if args.archive_only:
            if args.refresh_v2 or args.cost_only:
                raise VerificationError("--archive-only cannot be combined with refresh or cost-only")
            verify_frozen_v1(root)
            print("Frozen CostModelV1 and RuntimeV1 archive hashes are unchanged.")
            return 0
        if args.refresh_v2:
            if args.cost_only or args.cost_model != pathlib.Path("docs/compatibility/cost-model-v2.json") or args.runtime != pathlib.Path("docs/compatibility/runtime-v2.json"):
                raise VerificationError("--refresh-v2 uses only the canonical V2 descriptor paths")
            value = dataclasses.asdict(refresh_v2(root))
        elif args.cost_only:
            verify_frozen_v1(root)
            value: dict[str, Any] = {
                "cost_model_sha256": cost_model_hash(root, cost_path),
                "cost_model_version": CURRENT_VERSION,
            }
        else:
            evidence = verify_identities(root, cost_path, runtime_path)
            value = dataclasses.asdict(evidence)
    except VerificationError as exc:
        print(f"Cost-model identity verification failed: {exc}", file=sys.stderr)
        return 1
    if args.print_json or args.cost_only:
        print(json.dumps(value, sort_keys=True, separators=(",", ":")))
    else:
        print(
            "CostModelV2, StandardLibraryV2 and RuntimeV2 identities are canonical; V1 archive unchanged: "
            f"cost={value['cost_model_sha256']} runtime={value['runtime_sha256']}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
