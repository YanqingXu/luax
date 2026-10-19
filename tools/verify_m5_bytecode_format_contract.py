#!/usr/bin/env python3
"""验证 LUX-500 冻结的 LUX3 字节码及整数、缓冲区常量合同。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    require(path.is_file(), f"missing LUX-500 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    public_io = read(root, "include/luax/ByteIo.hpp")
    format_header = read(root, "src/runtime/binary_chunk_format.hpp")
    codec_header = read(root, "src/runtime/binary_chunk.hpp")
    reader_limits = read(root, "src/runtime/chunk_reader_limits.hpp")
    codec = read(root, "src/runtime/binary_chunk.cpp")
    verifier = read(root, "src/runtime/bytecode_verifier.cpp")
    runtime = read_runtime_facade(root, read)
    dynamic_contract = read(root, "tests/internal/luax_bytecode_format_contract.cpp")
    typed_contract = read(root, "tests/contract/luax_typed_byte_io_contract.cpp")
    fuzzer = read(root, "tests/fuzz/fuzz_bytecode_verifier.cpp")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    architecture = read(root, "docs/architecture/frozen-bytecode-format.md")
    typed_architecture = read(root, "docs/architecture/typed-byte-io.md")
    language_semantics = read(root, "docs/architecture/language-semantics.md")
    ledger = read(root, "upstream/porting-ledger.md")
    plan = read(root, "plan.md")
    cmake = read(root, "CMakeLists.txt")

    require_tokens(public_io, (
        "BytecodeFormatVersion", "lux3 = 3", "BytecodeEndianness", "little = 1",
        'bytecodeFormatMarker = "LUX3"', "bytecodeIntegerBytes = 8", "bytecodeWordBytes = 4",
        "bytecodeInstructionBytes = 4", "bytecodeNumberBytes = 8", "bytecodeRequiredFeatures",
        "bytecodeIntegerConstantTag = 9", "bytecodeBufferConstantTag = 11",
    ), "public frozen format")
    require_tokens(format_header, (
        "LuaxPortableV3", "PortableV3Marker", "LittleEndian", "IntegerBytes", "WordBytes",
        "InstructionBytes", "NumberBytes", "RequiredFeatures", "IntegerConstantTag", "BufferConstantTag",
    ), "internal frozen format")
    require("LuaxPortableV2" not in format_header and "PortableV2Marker" not in format_header,
            "internal codec still exposes the superseded LUX2 format as current")

    require_tokens(codec_header, ("maxBufferBytes", "maxOutputBytes"), "writer limits")
    require_tokens(reader_limits, ("maxBufferBytes", "maxInputBytes"), "reader limits")
    require_tokens(codec, (
        "LuaxPortableV3", "PortableV3Marker", "LittleEndian", "WordBytes", "RequiredFeatures",
        "std::bit_cast<u64>(value.asInteger())", "std::bit_cast<LuaInteger>(readU64())",
        "BufferConstantTag", "isBuffer(value.asUserdata())", "initializeBuffer(*buffer)",
        "binary chunk buffer-byte limit exceeded", "binary chunk has trailing data",
    ), "LUX3 codec")
    require("sizeof(usize)" not in codec and "std::endian::native" not in codec,
            "codec depends on host word size or native endianness")
    require_tokens(verifier, (
        '#include "core/buffer.hpp"', "value.isUserdata() && isBuffer(value.asUserdata())",
        "unsupported constant type",
    ), "verifier buffer identity")
    require_tokens(runtime, (
        "readerLimits.maxBufferBytes = runtime.config.maxBytecodeBytes",
        "limits.maxBufferBytes = runtime->config.maxBytecodeBytes",
    ), "public Runtime buffer-constant limits")

    require_tokens(dynamic_contract, (
        "expectedHeader", "exact two's-complement 64-bit payload", "built-in tagged buffer constant",
        "byte-for-byte deterministic", "unfrozen LUX2 bytecode is never silently migrated",
        "oversized buffer constant", "generic userdata constants", "INT64_MIN", "INT64_MAX",
    ), "dynamic LUX-500 evidence")
    require_tokens(typed_contract, (
        "BytecodeFormatVersion::lux3", "bytecodeIntegerBytes == 8", "bytecodeWordBytes == 4",
        "bytecodeBufferConstantTag == 11", "portable bytecode version, endian, word widths, and feature bits",
    ), "typed public format evidence")
    require_tokens(fuzzer, ("luax::core::LuaInteger", "initializeBuffer", "appendConstantSlot"),
                   "verifier fuzz constant coverage")
    require_tokens(consumer, ("currentBytecodeFormat", "BytecodeFormatVersion::lux3", "bytecodeBufferConstantTag"),
                   "installed SDK format evidence")

    require_tokens(architecture, (
        "LUX-500", "20 bytes", "LUX3", "little-endian", "two's-complement", "IEEE 754",
        "BufferTypeTag", "BufferCapability", "generic/Host userdata", "maxBufferBytes",
        "LUX2", "没有 byte-level 自动迁移", "不是签名 Bundle",
    ), "frozen-format architecture")
    require("LUX3" in typed_architecture and "LUX3" in language_semantics,
            "active byte-I/O/language documentation does not name LUX3")
    require_tokens(ledger, ("`src/runtime/binary_chunk_format.hpp`", "`LUX3`", "buffer tag `11`"),
                   "upstream provenance")
    require("| M0–M6 Luax Core | 已验证 |" in plan,
            "plan does not preserve the verified Core milestone")
    require_tokens(cmake, (
        "luax_m5_bytecode_format_architecture_contract", "verify_m5_bytecode_format_contract.py",
        "luax_bytecode_format_contract", "lux-500", "sanitizer-contract",
    ), "CTest LUX-500 registration")

    print("Luax LUX-500 contract passed: LUX3 is portable, versioned, bounded, and exact for integers/buffers.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
