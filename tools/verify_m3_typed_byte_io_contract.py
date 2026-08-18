#!/usr/bin/env python3
"""Verify the LUX-302 typed source-provider and binary-sink boundary."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-302 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    public_io = read(root, "include/luax/ByteIo.hpp")
    public_isolate = read(root, "include/luax/Isolate.hpp")
    public_runtime = read(root, "include/luax/Runtime.hpp")
    runtime = read(root, "src/luax/runtime.cpp")
    codec = read(root, "src/runtime/binary_chunk.cpp")
    cmake = read(root, "CMakeLists.txt")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")

    for token in ("class SourceChunk", "class SourceProvider", "class BinarySink", "std::span<const std::byte>",
                  "std::move_only_function", "Result<SourceChunk>()", "Status(std::span<const std::byte>)"):
        require(token in public_io, f"typed byte-I/O public contract is missing: {token}")
    for token in ("SourceProvider(const SourceProvider&) = delete", "BinarySink(const BinarySink&) = delete",
                  "snapshots every fragment", "borrowed for the duration"):
        require(token in public_io, f"byte-I/O ownership/lifetime contract is missing: {token}")
    for forbidden in (r"\blua_Reader\b", r"\blua_Writer\b", r"\blua_State\b", r"\bLuaState\b",
                      r"\bvoid\s*\*", r"extern\s+\"C\"", r"\bLua::"):
        require(re.search(forbidden, public_io) is None,
                f"ByteIo.hpp exposes a forbidden legacy boundary: {forbidden}")

    for signature in ("compile(SourceProvider source", "loadBytecode(std::span<const std::byte> bytecode",
                      "loadBytecode(SourceProvider bytecode", "writeBytecode(ModuleHandle module, BinarySink sink"):
        require(signature in public_isolate, f"Isolate typed byte-I/O operation is missing: {signature}")
    for bound in ("maxSourcePieces", "maxBytecodeBytes", "maxBytecodePieces"):
        require(bound in public_runtime and bound in runtime, f"byte-I/O resource bound is missing: {bound}")

    for token in ("collectProviderBytes", "publishBinaryBytes", "ByteIoCallbackScope", "callbackActive()",
                  "readBinaryChunk", "writeBinaryChunk", "BytecodeVerifier::verify", "bytecode_rejected",
                  "verifier_rejection"):
        require(token in runtime, f"runtime typed byte-I/O implementation is missing: {token}")
    for forbidden in (r"\blua_Reader\b", r"\blua_Writer\b", r"\blua_load\b", r"\blua_dump\b"):
        require(re.search(forbidden, runtime) is None,
                f"product runtime uses a legacy reader/writer path: {forbidden}")

    for token in ("LuaxProfiledV2", "ProfiledV2Marker", "languageProfileWireId", "languageProfileFromWireId",
                  "maxInputBytes", "maxOutputBytes", "maxProtoDepth", "trailing data"):
        require(token in codec, f"typed binary codec is missing fail-closed behavior: {token}")
    require("src/runtime/binary_chunk.cpp" in cmake, "Luax::VM does not own the typed binary codec")
    require("luax_typed_byte_io_contract" in cmake and "luax_byte_io_differential" in cmake,
            "typed byte-I/O runtime/differential targets are missing")
    require(all(token in compile_fail_cmake for token in ("unsafe_byte_io.cpp", "unsafe_binary_sink.cpp")) and
            all(token in cmake for token in ("LUAX_UNSAFE_BYTE_IO_COMPILES", "LUAX_UNSAFE_BINARY_SINK_COMPILES")),
            "independent raw-pointer provider/sink negative compile contracts are missing")
    for token in ("SourceProvider::fromBytes", "writeBytecode", "BinarySink", "loadBytecode"):
        require(token in consumer, f"installed SDK consumer omits typed byte-I/O operation: {token}")

    for legacy_source in ("src/api/lapi.cpp", "src/lib/baselib.cpp", "src/lib/stringlib.cpp"):
        require(legacy_source in cmake, f"legacy differential oracle disappeared before LUX-305: {legacy_source}")
    require("set(LUA_LEGACY_HOST_SOURCES" in cmake,
            "legacy byte-I/O oracle ownership is not explicit")

    print("Luax LUX-302 contract passed: source and bytecode I/O are typed, bounded, profiled, and verified.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
