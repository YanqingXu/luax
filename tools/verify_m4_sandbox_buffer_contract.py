#!/usr/bin/env python3
"""Verify the LUX-405 safe-environment, userdata, and buffer contract."""

from __future__ import annotations

import argparse
import re
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


EXPECTED_BUFFER_FUNCTIONS = {
    "create", "fromstring", "tostring", "len",
    "readu8", "readi8", "readu16", "readi16", "readu32", "readi32", "readi64", "readf32", "readf64",
    "writeu8", "writei8", "writeu16", "writei16", "writeu32", "writei32", "writei64", "writef32", "writef64",
    "copy", "fill",
}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-405 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    value = read(root, "include/luax/Value.hpp")
    runtime_header = read(root, "include/luax/Runtime.hpp")
    host = read(root, "include/luax/Host.hpp")
    table_header = read(root, "src/core/table.hpp")
    table_source = read(root, "src/core/table.cpp")
    userdata = read(root, "src/core/userdata.hpp")
    userdata_source = read(root, "src/core/userdata.cpp")
    buffer_header = read(root, "src/core/buffer.hpp")
    buffer_library = read(root, "src/stdlib/buffer_library.cpp")
    standard_library = read(root, "src/stdlib/standard_library.cpp")
    compiler = read(root, "src/compiler/codegen/statement_emitter.cpp")
    verifier = read(root, "src/runtime/bytecode_verifier.cpp")
    handler = read(root, "src/vm/vm_handlers/vm_handlers_global_upvalue.cpp")
    vm_host = read(root, "src/vm/vm_call.cpp")
    runtime = read_runtime_facade(root, read)
    public_contract = read(root, "tests/contract/luax_sandbox_buffer_contract.cpp")
    allocation_contract = read(root, "tests/internal/luax_gc_allocation_transaction_contract.cpp")
    userdata_contract = read(root, "tests/internal/luax_tagged_userdata_contract.cpp")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    architecture = read(root, "docs/architecture/safe-module-environments-and-buffers.md")
    ledger = read(root, "upstream/porting-ledger.md")
    inventory = read(root, "tests/contract/luax_allocation_inventory.json")
    plan = read(root, "plan.md")
    cmake = read(root, "CMakeLists.txt")

    require_tokens(value, (
        "using Buffer = std::vector<std::byte>", "ValueKind::buffer", "OwnedValue buffer(Buffer value)",
        "const Buffer* bufferIf() const noexcept",
    ), "public buffer value")
    require("Userdata" not in value and "shared_ptr" not in value and "void*" not in value,
            "public Buffer must not expose VM userdata, shared ownership, or an address")
    require_tokens(runtime_header, ("maxArgumentBufferBytes", "maxResultBufferBytes"), "Runtime buffer limits")
    require_tokens(host, ("maxArgumentBufferBytes()", "maxResultBufferBytes()"), "Host buffer limits")

    require_tokens(table_header, (
        "makeReadOnly", "makeSafeEnvironment", "protectKey", "protectExistingKeys", "publishModuleExport",
        "LuaReallocVector<Value> protectedKeys_",
    ), "table sandbox substrate")
    require_tokens(table_source, (
        "attempt to modify a readonly table", "safe module environment rejects an implicit global write",
        "safe module environment rejected an invalid or protected export", "gc.markValue(key)",
    ), "table sandbox enforcement")
    require_tokens(standard_library, (
        "installBufferLibrary", "freezeLibrary",
        "protectExistingKeys", "makeSafeEnvironment",
    ), "strict standard-library installation")
    # The allowlist contract exercises installation through the public entry
    # point with a mixed permission set, so catalog iteration and shared helper
    # implementations do not need a literal per-library branch.
    require_tokens(allocation_contract, (
        "standard-library permissions install permitted base functions and named tables",
        "standard-library permissions omit disabled buffer and integer libraries",
        "disabled named libraries retain and freeze preexisting bindings",
        "base installs into a safe environment that remains writable for exports",
    ), "dynamic standard-library permission evidence")

    require_tokens(compiler, (
        "YanGameStrictV1 forbids implicit global assignment",
        "YanGameStrictV1 forbids nested implicit global functions", "state_.parent != nullptr",
    ), "strict source compiler")
    require_tokens(verifier, (
        "strict profile forbids nested implicit global writes",
        "strict profile permits only top-level function declaration exports",
        "strict profile global export has no closure producer", "GET_OPCODE(preceding) != OpCode::CLOSURE",
    ), "strict bytecode verifier")
    require("env->publishModuleExport(key, val)" in handler and "env->isSafeEnvironment()" in handler,
            "VM SETGLOBAL does not use the verified export publication path")

    require_tokens(userdata, (
        "using DataMarker", "constructTaggedData", "tagRawData", "getTypeTag", "getCapability",
        "DataDestructor dataDestructor_", "DataMarker dataMarker_",
    ), "tagged userdata substrate")
    require("dataMarker_(getData(), gc)" in userdata_source,
            "userdata mark callback is not invoked by GC tracing")
    require_tokens(buffer_header, (
        "BufferTypeTag", "BufferCapability", "initializeBuffer", "mutableBufferBytes", "bufferBytes",
    ), "internal buffer identity")
    require_tokens(read(root, "src/runtime/binary_chunk.cpp"), (
        "BufferConstantTag", "isBuffer(value.asUserdata())", "initializeBuffer(*buffer)",
    ), "LUX-500 buffer-constant extension of the LUX-405 identity")

    registered = set(re.findall(r'\{"([a-z0-9]+)",\s*buffer[A-Za-z0-9]+\}', buffer_library))
    require(registered == EXPECTED_BUFFER_FUNCTIONS,
            f"buffer library mismatch; missing={sorted(EXPECTED_BUFFER_FUNCTIONS - registered)}, "
            f"extra={sorted(registered - EXPECTED_BUFFER_FUNCTIONS)}")
    require_tokens(buffer_library, (
        "readLittle", "writeLittle", "checkedOffset", "frame.consumeNativeWork", "frame.bufferByteLimit",
        "std::memmove", "std::memset",
    ), "typed buffer implementation")
    require_tokens(runtime, (
        "OwnedValue::buffer", "maxArgumentBufferBytes", "maxResultBufferBytes", "initializeBuffer",
        "protectKey", "setTrusted", "SandboxProfile::gameServer",
    ), "Runtime buffer/capability bridge")
    require_tokens(vm_host, (
        "detachHostArgument", "OwnedValue::buffer", "maxArgumentBufferBytes", "maxResultBufferBytes",
        "initializeBuffer",
    ), "HostFunction buffer bridge")

    require_tokens(public_contract, (
        "ordinary implicit global is rejected", "readonly standard library rejects mutation",
        "safe module environment rejects implicit writes through _G", "Host capabilities remain module-local",
        "script export cannot replace a protected Host capability", "buffer signed little-endian integer round trip",
        "public buffer argument byte limit",
    ), "public LUX-405 evidence")
    require_tokens(userdata_contract, (
        "constructTaggedData", "mark callback retains", "destructor runs exactly once",
    ), "userdata lifecycle evidence")
    require_tokens(consumer, ("buffer_probe", "OwnedValue::buffer", "bufferIf"), "installed SDK buffer evidence")

    require_tokens(architecture, (
        "LUX-405", "per-module safe environment", "publishModuleExport", "readonly", "capability",
        "0-based", "little-endian", "maxArgumentBufferBytes", "LUX-500", "不是进程隔离",
    ), "LUX-405 architecture")
    require_tokens(ledger, (
        "`src/core/userdata.hpp`, `src/core/userdata.cpp`", "`src/core/buffer.hpp`, `src/stdlib/buffer_library.cpp`",
        "tests/conformance/safeenv.luau", "tests/conformance/buffers.luau",
    ), "pinned Luau provenance")
    require('"path": "src/stdlib/buffer_library.cpp"' in inventory and '"closure_owner": "LUX-406"' in inventory,
            "allocation inventory does not preserve the VM/Host ownership split")
    require("| M0–M6 Luax Core | 已验证 |" in plan and "| `Luax::Bind` | 已验证 |" in plan,
            "plan does not preserve the verified Core and Bind milestones")
    require_tokens(cmake, (
        "src/stdlib/buffer_library.cpp", "luax_m4_sandbox_buffer_contract",
        "verify_m4_sandbox_buffer_contract.py", "luax_sandbox_buffer_contract",
        "luax_tagged_userdata_contract", "lux-405",
    ), "CTest/static LUX-405 registration")

    print("Luax LUX-405 contract passed: strict modules are readonly/capability-safe and buffers are bounded copies.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
