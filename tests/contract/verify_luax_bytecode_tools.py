#!/usr/bin/env python3
"""Exercise deterministic luaxc output and the VM-only luax-bytecode reader."""

from __future__ import annotations

import argparse
import hashlib
import re
import shutil
import subprocess
import tempfile
from pathlib import Path


def run(command: list[str], expected: int = 0, cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(command, cwd=cwd, text=True, capture_output=True, check=False)
    if result.returncode != expected:
        raise RuntimeError(
            f"command returned {result.returncode}, expected {expected}: {command}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result


def digest_from_compiler(output: str) -> str:
    match = re.fullmatch(r"sha256:([0-9a-f]{64})  .+\n?", output)
    if not match:
        raise RuntimeError(f"luaxc emitted a non-canonical digest line: {output!r}")
    return match.group(1)


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--luaxc", type=Path, required=True)
    parser.add_argument("--bytecode", type=Path, required=True)
    parser.add_argument("--fixture", type=Path, required=True)
    args = parser.parse_args()
    luaxc = str(args.luaxc.resolve())
    bytecode = str(args.bytecode.resolve())
    fixture = args.fixture.resolve()

    with tempfile.TemporaryDirectory(prefix="luax-bytecode-tools-") as temporary:
        root = Path(temporary)
        (root / "a").mkdir()
        (root / "b").mkdir()
        source_a = root / "a" / "input.lua"
        source_b = root / "b" / "renamed.lua"
        shutil.copyfile(fixture, source_a)
        shutil.copyfile(fixture, source_b)

        first = root / "first.lux"
        second = root / "second.lux"
        first_run = run([luaxc, "-o", str(first), str(source_a)], cwd=root / "a")
        second_run = run([luaxc, "-o", str(second), str(source_b)], cwd=root / "b")
        require(first.read_bytes() == second.read_bytes(),
                "default chunk identity depends on source path or working directory")
        expected_digest = hashlib.sha256(first.read_bytes()).hexdigest()
        require(digest_from_compiler(first_run.stdout) == expected_digest and
                digest_from_compiler(second_run.stdout) == expected_digest,
                "luaxc digest does not match exact output bytes")

        lua51 = root / "lua51.lux"
        run([luaxc, "--profile", "lua51", "-o", str(lua51), str(source_a)])
        require(lua51.read_bytes() != first.read_bytes(), "profile is missing from deterministic configuration")

        named = root / "named.lux"
        run([luaxc, "--chunk-name", "@explicit", "-o", str(named), str(source_a)])
        require(named.read_bytes() != first.read_bytes(), "explicit chunk name is missing from compiler output")

        before = first.read_bytes()
        run([luaxc, "-o", str(first), str(source_a)], expected=73)
        require(first.read_bytes() == before, "luaxc replaced an existing output file")
        invalid = root / "invalid.lua"
        invalid.write_text("local =\n", encoding="utf-8")
        invalid_output = root / "invalid.lux"
        run([luaxc, "-o", str(invalid_output), str(invalid)], expected=65)
        require(not invalid_output.exists(), "failed compilation published a partial output")

        summary = run([bytecode, str(first)]).stdout
        required_summary = {
            "format": "LUX3",
            "profile": "YanGameStrictV1",
            "sha256": expected_digest,
        }
        parsed = dict(line.split("=", 1) for line in summary.splitlines())
        for key, value in required_summary.items():
            require(parsed.get(key) == value, f"summary field {key!r} mismatch: {parsed.get(key)!r}")
        for key in ("bytes", "protos", "instruction_words", "executable_instructions", "pseudo_words",
                    "constants", "debug_entries", "max_proto_depth", "max_stack_slots"):
            require(key in parsed and parsed[key].isdigit(), f"missing numeric summary field: {key}")

        digest_only = run([bytecode, "--digest-only", str(first)]).stdout
        require(digest_only == f"sha256:{expected_digest}\n", "digest-only output is not canonical")
        verified = run([bytecode, "--verify-only", str(first)]).stdout
        require(verified == f"verified=LUX3 profile=YanGameStrictV1 sha256={expected_digest}\n",
                "verify-only output is not canonical")
        disassembly_a = run([bytecode, "--disassemble", str(first)]).stdout
        disassembly_b = run([bytecode, "--disassemble", str(first)]).stdout
        require(disassembly_a == disassembly_b, "disassembly changed across identical invocations")
        require("proto=0" in disassembly_a and "RETURN" in disassembly_a and "CLOSURE" in disassembly_a,
                "disassembly omits stable Proto/opcode records")

        capture_source = root / "capture.lua"
        capture_source.write_text(
            "local captured = 7\nfunction exported(value) return captured + value end\nreturn captured\n",
            encoding="utf-8",
        )
        capture_chunk = root / "capture.lux"
        run([luaxc, "-o", str(capture_chunk), str(capture_source)])
        capture_disassembly = run([bytecode, "--disassemble", str(capture_chunk)]).stdout
        require("pseudo_words=1" in capture_disassembly and "=capture:0x" in capture_disassembly,
                "closure capture pseudo word is not identified as data")

        truncated = root / "truncated.lux"
        truncated.write_bytes(first.read_bytes()[:19])
        run([bytecode, str(truncated)], expected=65)

        vector = root / "sha256-vector.bin"
        vector.write_bytes(b"abc")
        require(run([bytecode, "--digest-only", str(vector)]).stdout ==
                "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n",
                "SHA-256 implementation fails the abc test vector")
        for size in (0, 1, 55, 56, 63, 64, 65, 127, 128, 129, 4097):
            payload = bytes((index * 131 + 17) & 0xFF for index in range(size))
            vector.write_bytes(payload)
            expected = hashlib.sha256(payload).hexdigest()
            require(run([bytecode, "--digest-only", str(vector)]).stdout == f"sha256:{expected}\n",
                    f"SHA-256 implementation fails the {size}-byte boundary vector")

    run([luaxc, "--help"])
    run([luaxc, "--version"])
    run([bytecode, "--help"])
    run([bytecode, "--version"])
    print("Luax LUX-503 deterministic bytecode tool contract passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
