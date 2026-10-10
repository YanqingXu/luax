#!/usr/bin/env python3
"""验证确定性的 LUXB 构建、签名、检查与验证流水线。"""

from __future__ import annotations

import argparse
import hashlib
import os
import subprocess
import tempfile
from pathlib import Path


SEED = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
PUBLIC_KEY = bytes.fromhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
WRONG_SEED = bytes.fromhex("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb")
WRONG_PUBLIC_KEY = bytes.fromhex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c")
EXPECTED_RUNTIME_V1_SIGNED_SHA256 = "deb5f39f3dfdcd1ca9b7318d44e6717fbca20d7a6fa53e51708b89ffaaba339d"
EXPECTED_SIGNED_SHA256 = "b6a640788aa57f4e3a2e48e12e767cb99adc781ea90ae3eb70977fd5fc1e8fce"


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def run(arguments: list[str | Path], *, cwd: Path, expected: int = 0) -> subprocess.CompletedProcess[str]:
    command = [str(argument) for argument in arguments]
    result = subprocess.run(command, cwd=cwd, text=True, capture_output=True, check=False)
    require(
        result.returncode == expected,
        f"command exit mismatch ({result.returncode} != {expected}): {command}\nstdout={result.stdout}\nstderr={result.stderr}",
    )
    return result


def hash_text(label: str) -> str:
    return hashlib.sha256(label.encode("ascii")).hexdigest()


def build_arguments(bundle: Path, source: Path, bytecode: Path, public_key: Path, output: Path) -> list[str | Path]:
    return [
        bundle,
        "build",
        "--source",
        source,
        "--bytecode",
        bytecode,
        "--public-key",
        public_key,
        "--epoch",
        "42",
        "--bundle-hash",
        hash_text("bundle-v1"),
        "--bytecode-hash",
        hash_text("lux3-v3"),
        "--compiler-hash",
        hash_text("compiler-v1"),
        "--runtime-hash",
        hash_text("runtime-v2"),
        "--language-hash",
        hash_text("luax-language-v1"),
        "--host-api-hash",
        hash_text("host-api-v1"),
        "--capability-hash",
        hash_text("capabilities-v1"),
        "--state-hash",
        hash_text("state-v1"),
        "--effect-hash",
        hash_text("effect-v1"),
        "-o",
        output,
    ]


def mutate(source: Path, destination: Path, offset: int) -> None:
    data = bytearray(source.read_bytes())
    data[offset] ^= 0x01
    destination.write_bytes(data)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--luaxc", type=Path, required=True)
    parser.add_argument("--bundle", type=Path, required=True)
    parser.add_argument("--fixture", type=Path, required=True)
    args = parser.parse_args()
    luaxc = args.luaxc.resolve()
    bundle_tool = args.bundle.resolve()
    fixture = args.fixture.resolve()

    with tempfile.TemporaryDirectory(prefix="luax-bundle-contract-") as temporary:
        root = Path(temporary)
        first_dir = root / "first"
        second_dir = root / "second"
        first_dir.mkdir()
        second_dir.mkdir()
        first_source = first_dir / "module.lua"
        second_source = second_dir / "renamed.lua"
        first_source.write_bytes(fixture.read_bytes())
        second_source.write_bytes(fixture.read_bytes())
        seed_file = root / "signing.seed"
        public_file = root / "signing.pub"
        wrong_seed_file = root / "wrong.seed"
        wrong_public_file = root / "wrong.pub"
        seed_file.write_bytes(SEED)
        public_file.write_bytes(PUBLIC_KEY)
        wrong_seed_file.write_bytes(WRONG_SEED)
        wrong_public_file.write_bytes(WRONG_PUBLIC_KEY)

        first_lux = first_dir / "module.lux"
        second_lux = second_dir / "renamed.lux"
        run([luaxc, "-o", first_lux, first_source], cwd=first_dir)
        run([luaxc, "-o", second_lux, second_source], cwd=second_dir)
        require(first_lux.read_bytes() == second_lux.read_bytes(), "luaxc input paths changed the LUX3 payload")

        unsigned_first = first_dir / "module.unsigned.luxb"
        unsigned_second = second_dir / "renamed.unsigned.luxb"
        first_build = run(
            build_arguments(bundle_tool, first_source, first_lux, public_file, unsigned_first), cwd=first_dir
        )
        second_build = run(
            build_arguments(bundle_tool, second_source, second_lux, public_file, unsigned_second), cwd=second_dir
        )
        unsigned = unsigned_first.read_bytes()
        require(unsigned == unsigned_second.read_bytes(), "unsigned Bundle changed across paths or working directories")
        require(unsigned[:4] == b"LUXB" and unsigned[424:488] == bytes(64), "build did not emit canonical unsigned LUXB")
        require(int.from_bytes(unsigned[120:124], "little") == 2, "build did not select RuntimeV2")
        unsigned_sha = hashlib.sha256(unsigned).hexdigest()
        require(first_build.stdout.startswith(f"sha256:{unsigned_sha}  "), "build printed the wrong whole-Bundle digest")
        require(second_build.stdout.startswith(f"sha256:{unsigned_sha}  "), "replayed build printed the wrong digest")

        inspect_first = run([bundle_tool, "inspect", unsigned_first], cwd=root).stdout
        inspect_second = run([bundle_tool, "inspect", unsigned_second], cwd=root).stdout
        require(inspect_first == inspect_second, "inspect output depends on Bundle path")
        expected_key_id = hashlib.sha256(PUBLIC_KEY).hexdigest()[:32]
        expected_payload = hashlib.sha256(first_lux.read_bytes()).hexdigest()
        expected_source = hashlib.sha256(first_source.read_bytes()).hexdigest()
        for token in (
            "format=LUXB\n",
            "signature_state=unsigned\n",
            "epoch=42\n",
            f"source_sha256={expected_source}\n",
            f"bytecode_sha256={expected_payload}\n",
            f"key_id={expected_key_id}\n",
            f"bundle_sha256={unsigned_sha}\n",
        ):
            require(token in inspect_first, f"unsigned inspect output is missing {token!r}")

        signed_first = first_dir / "module.signed.luxb"
        signed_second = second_dir / "renamed.signed.luxb"
        first_sign = run(
            [bundle_tool, "sign", "--secret-key", seed_file, "-o", signed_first, unsigned_first], cwd=first_dir
        )
        second_sign = run(
            [bundle_tool, "sign", "--secret-key", seed_file, "-o", signed_second, unsigned_second], cwd=second_dir
        )
        signed = signed_first.read_bytes()
        require(signed == signed_second.read_bytes(), "Ed25519 signing is not deterministic across paths")
        require(signed[:424] == unsigned[:424] and signed[488:] == unsigned[488:], "sign changed unsigned identity or payload")
        require(signed[424:488] != bytes(64), "sign left the signature empty")
        signed_sha = hashlib.sha256(signed).hexdigest()
        require(
            signed_sha == EXPECTED_SIGNED_SHA256,
            "signed Bundle bytes drifted from the cross-platform fixture: "
            f"expected {EXPECTED_SIGNED_SHA256}, observed {signed_sha}",
        )
        # 保留 V1 作为线协议和密码学历史；V2 Runtime 会拒绝其标识。
        historical = bytearray(unsigned)
        historical[120:124] = (1).to_bytes(4, "little")
        historical[124:156] = bytes.fromhex(hash_text("runtime-v1"))
        historical_unsigned = root / "runtime-v1.unsigned.luxb"
        historical_signed = root / "runtime-v1.signed.luxb"
        historical_unsigned.write_bytes(historical)
        run([bundle_tool, "sign", "--secret-key", seed_file, "-o", historical_signed, historical_unsigned], cwd=root)
        require(hashlib.sha256(historical_signed.read_bytes()).hexdigest() == EXPECTED_RUNTIME_V1_SIGNED_SHA256,
                f"historical RuntimeV1 signing evidence changed: {hashlib.sha256(historical_signed.read_bytes()).hexdigest()}")
        verified = run([bundle_tool, "verify", "--public-key", public_file, signed_first], cwd=root)
        require(
            verified.stdout == f"verified=LUXB key_id={expected_key_id} sha256={signed_sha}\n",
            "verify output is not canonical",
        )
        signed_inspect = run([bundle_tool, "inspect", signed_first], cwd=root).stdout
        require("signature_state=signed-unverified\n" in signed_inspect, "inspect overclaimed or omitted signature state")
        require(f"bundle_sha256={signed_sha}\n" in signed_inspect, "signed inspect digest mismatch")

        preserved = signed_first.read_bytes()
        existing = run(
            [bundle_tool, "sign", "--secret-key", seed_file, "-o", signed_first, unsigned_first],
            cwd=root,
            expected=73,
        )
        require(signed_first.read_bytes() == preserved, "create-new sign overwrote an existing artifact")
        require("already exist" in existing.stderr, "existing sign output did not explain the rejection")
        run([bundle_tool, "verify", "--public-key", public_file, unsigned_first], cwd=root, expected=65)
        run(
            [bundle_tool, "sign", "--secret-key", wrong_seed_file, "-o", root / "wrong-key.luxb", unsigned_first],
            cwd=root,
            expected=65,
        )
        wrong_key = run(
            [bundle_tool, "verify", "--public-key", wrong_public_file, signed_first], cwd=root, expected=65
        )
        require("key_id_mismatch:key_id" in wrong_key.stderr, "wrong public key did not fail at key id")

        tampered_payload = root / "tampered-payload.luxb"
        mutate(signed_first, tampered_payload, len(signed) - 1)
        payload_failure = run(
            [bundle_tool, "verify", "--public-key", public_file, tampered_payload], cwd=root, expected=65
        )
        require("bytecode_digest_mismatch:bytecode_digest" in payload_failure.stderr,
                "payload tamper did not fail at its digest")
        run([bundle_tool, "inspect", tampered_payload], cwd=root, expected=65)

        tampered_manifest = root / "tampered-manifest.luxb"
        mutate(signed_first, tampered_manifest, 336)
        manifest_failure = run(
            [bundle_tool, "verify", "--public-key", public_file, tampered_manifest], cwd=root, expected=65
        )
        require("invalid_signature:signature" in manifest_failure.stderr,
                "signed manifest tamper did not fail Ed25519 verification")

        tampered_signature = root / "tampered-signature.luxb"
        mutate(signed_first, tampered_signature, 424)
        signature_failure = run(
            [bundle_tool, "verify", "--public-key", public_file, tampered_signature], cwd=root, expected=65
        )
        require("invalid_signature:signature" in signature_failure.stderr, "signature tamper was accepted")

        bad_magic = root / "bad-magic.luxb"
        mutate(signed_first, bad_magic, 0)
        magic_failure = run(
            [bundle_tool, "verify", "--public-key", public_file, bad_magic], cwd=root, expected=65
        )
        require("invalid_magic:manifest" in magic_failure.stderr, "bad LUXB magic was not rejected")

        short_key = root / "short.key"
        short_key.write_bytes(PUBLIC_KEY[:-1])
        run([bundle_tool, "verify", "--public-key", short_key, signed_first], cwd=root, expected=66)
        private_hex = SEED.hex()
        require(
            private_hex
            not in first_build.stdout
            + first_build.stderr
            + first_sign.stdout
            + first_sign.stderr
            + second_sign.stdout
            + second_sign.stderr
            + inspect_first
            + signed_inspect
            + verified.stdout,
            "a command exposed private key material",
        )
        version = run([bundle_tool, "--version"], cwd=root).stdout
        require(version == "Luax Bundle 0.1.0 (LUXB v1, Ed25519)\n", "version output changed")
        run([bundle_tool, "build", "--profile", "strict"], cwd=root, expected=64)

    print(
        "Luax LUX-505 Bundle tool contract passed: "
        f"build/sign replay and fail-closed verification are stable (sha256={signed_sha})."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
