#!/usr/bin/env python3
"""Verify the LUX-505 signed Bundle pipeline, crypto provenance, and private-key boundary."""

from __future__ import annotations

import argparse
import hashlib
import re
from pathlib import Path


MONOCYPHER_FILES = {
    "src/third_party/monocypher/monocypher.hpp":
        "eaf2b62009d2b9cd44508bc007a5d6b165f7d85cc4b4dacdc67439533867ddb7",
    "src/third_party/monocypher/monocypher.cpp":
        "5c325be1b41619e7e8e1c7979e8494f19e32c8a012f283c5d3e5a71a0433d235",
    "src/third_party/monocypher/monocypher-ed25519.hpp":
        "ae5926c5b88b62766b723eb61d41d14bf31eb64f2b65c6298101bc315d97d49c",
    "src/third_party/monocypher/monocypher-ed25519.cpp":
        "985bbc7d59a82f6629dcd2d74f8aaa084a5ad761dca98a0847fb4baf69e0ac6a",
}
MONOCYPHER_UPSTREAM_SHA = {
    "src/third_party/monocypher/monocypher.hpp":
        "fcaf6ed771358bb4f40fba016f6518ae86ec02b1b877d2cc35ad92d3a26fd7b3",
    "src/third_party/monocypher/monocypher.cpp":
        "f1f838cdd483bdebe0df0ff5c5ed60535e496f769c6a2f933ac4c0b114207123",
    "src/third_party/monocypher/monocypher-ed25519.hpp":
        "3a3035181f991a158d0e1c7567258f0bae8ba0f1f23c5512b4a1db1b3c9730ce",
    "src/third_party/monocypher/monocypher-ed25519.cpp":
        "ce0d2f8e32ca8f66398ba5b3456cc74327c3eff14e7b950ce7d57be9025cc453",
}
MONOCYPHER_COMMIT = "ab2b16dd619ad5f6979a4fbe69cfa324a6fcc35f"


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-505 evidence: {relative}")
    return path.read_text(encoding="utf-8", errors="strict")


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def reconstruct_upstream(relative: str, adapted: str) -> bytes:
    source = re.sub(
        r"// Monocypher version 4\.0\.3 \(commit [0-9a-f]{40}\)\n"
        r"// Luax adaptation:[^\n]+\n",
        "// Monocypher version __git__\n",
        adapted,
        count=1,
    )
    source = source.replace('#include "monocypher.hpp"', '#include "monocypher.h"')
    source = source.replace('#include "monocypher-ed25519.hpp"', '#include "monocypher-ed25519.h"')
    if relative.endswith(".hpp"):
        source = source.replace(
            "namespace Lua::Crypto::Monocypher {",
            '#ifdef MONOCYPHER_CPP_NAMESPACE\nnamespace MONOCYPHER_CPP_NAMESPACE {\n'
            '#elif defined(__cplusplus)\nextern "C" {\n#endif',
            1,
        )
        source = source.replace(
            "} // namespace Lua::Crypto::Monocypher\n\n#endif",
            "#ifdef __cplusplus\n}\n#endif\n\n#endif",
            1,
        )
    else:
        source = source.replace(
            "namespace Lua::Crypto::Monocypher {",
            "#ifdef MONOCYPHER_CPP_NAMESPACE\nnamespace MONOCYPHER_CPP_NAMESPACE {\n#endif",
            1,
        )
        source = source.replace(
            "} // namespace Lua::Crypto::Monocypher",
            "#ifdef MONOCYPHER_CPP_NAMESPACE\n}\n#endif",
            1,
        )
    return source.encode("utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    public = read(root, "include/luax/Bundle.hpp")
    require_tokens(public, (
        "bundlePublicKeyBytes = 32", "BundlePublicKey", "bundleDigest", "bundleKeyId",
        "verifySignedBundle", "missing_payload", "bytecode_digest_mismatch", "key_id_mismatch",
        "invalid_signature",
    ), "public signed-Bundle API")
    for forbidden in ("SecretKey", "PrivateKey", "Ed25519Seed", "signBundle"):
        require(forbidden not in public, f"installed Bundle API exposes offline signing material: {forbidden}")

    artifact = read(root, "src/bundle/artifact.cpp")
    require_tokens(artifact, (
        "Lua::sha256", "bundleManifestEncodedBytes", "validateBundleManifest", "bundleDigest",
        "bundleKeyId(publicKey)", "ed25519Verify", "bytecode_digest_mismatch", "key_id_mismatch",
        "invalid_signature",
    ), "public-key verification implementation")
    require(artifact.index("bytecode_digest_mismatch") < artifact.index("key_id_mismatch") <
            artifact.index("invalid_signature"), "verification gate order no longer binds payload and key before Ed25519")

    wrapper = read(root, "src/bundle/ed25519.cpp")
    require_tokens(wrapper, (
        "crypto_ed25519_key_pair", "crypto_ed25519_sign", "crypto_ed25519_check", "crypto_wipe",
        "secureWipe", "Crypto::Monocypher",
    ), "private Ed25519 wrapper")
    require(wrapper.count("crypto_wipe(mutableSeed.data(), mutableSeed.size())") == 2,
            "derived-key helpers do not wipe every mutable seed copy")
    require(wrapper.count("crypto_wipe(secretKey.data(), secretKey.size())") == 2,
            "derived-key helpers do not wipe every expanded secret key")

    for relative, expected_sha in MONOCYPHER_FILES.items():
        path = root / relative
        require(path.is_file(), f"pinned Monocypher file is missing: {relative}")
        payload = path.read_bytes()
        require(hashlib.sha256(payload).hexdigest() == expected_sha,
                f"adapted Monocypher file drifted without a provenance update: {relative}")
        text = payload.decode("utf-8")
        require("SPDX-License-Identifier: BSD-2-Clause OR CC0-1.0" in text,
                f"Monocypher license notice is missing: {relative}")
        require(MONOCYPHER_COMMIT in text and "namespace Lua::Crypto::Monocypher" in text,
                f"Monocypher pin or private namespace is missing: {relative}")
        require('extern "C"' not in text and "MONOCYPHER_CPP_NAMESPACE" not in text,
                f"Monocypher adaptation reintroduced conditional C linkage: {relative}")
        require(hashlib.sha256(reconstruct_upstream(relative, text)).hexdigest() ==
                MONOCYPHER_UPSTREAM_SHA[relative],
                f"Monocypher adaptation changed more than namespace/include mechanics: {relative}")
    attributes = read(root, ".gitattributes")
    require("src/third_party/monocypher/* text eol=lf" in attributes,
            "Monocypher adapted-file hashes are not line-ending stable")

    tool = read(root, "src/tools/luax_bundle_main.cpp")
    require_tokens(tool, (
        "Command { none, build, inspect, sign, verify }", "--source", "--bytecode", "--public-key",
        "--secret-key", "require_unsigned", "signed-unverified", "validateLux3", "BytecodeVerifier::verify",
        "outer language profile does not match", "writeNewFile", "secureWipe(seed.bytes)",
        "verifySignedBundle", "maxBundleBytes", "outputExitCode = 73",
    ), "luax-bundle CLI")
    require("getenv" not in tool and "std::getenv" not in tool,
            "luax-bundle accepts signing material from the environment")

    rfc = read(root, "tests/internal/luax_ed25519_bundle_contract.cpp")
    require_tokens(rfc, (
        "9d61b19deffd5a60", "e5564300c360ac72", "4ccd089b28ff96da", "92a009a9f0d4cab8",
        "forged RFC signature was accepted", "tampered payload", "tampered signature", "wrong public key",
    ), "RFC 8032 and public verification contract")
    dynamic = read(root, "tests/contract/verify_luax_bundle_tool.py")
    require_tokens(dynamic, (
        "unsigned Bundle changed across paths", "Ed25519 signing is not deterministic across paths",
        "EXPECTED_SIGNED_SHA256", "ddfe711332ce2471cf484a3d5d8d59275eac4795dbe30b140cf46c1e2d18d560",
        "bytecode_digest_mismatch:bytecode_digest", "invalid_signature:signature", "key_id_mismatch:key_id",
        "create-new sign overwrote", "a command exposed private key material",
    ), "end-to-end Bundle tool contract")

    cmake = read(root, "CMakeLists.txt")
    require_tokens(cmake, (
        "src/bundle/artifact.cpp", "src/bundle/ed25519.cpp", "src/third_party/monocypher/monocypher.cpp",
        "src/third_party/monocypher/monocypher-ed25519.cpp",
        "add_executable(luax_bundle_tool src/tools/luax_bundle_main.cpp)",
        "PRIVATE luax_tool_support Luax::Bundle Luax::VM", "OUTPUT_NAME luax-bundle",
        "luax_signed_bundle_tools_contract", "luax_ed25519_bundle_contract",
        "--artifact bundle-tool=$<TARGET_FILE:luax_bundle_tool>",
        "PROPERTIES COMPILE_OPTIONS -Wno-conversion",
        "luax_m5_signed_bundle_tools_architecture_contract", "sanitizer-contract",
    ), "CMake product and test graph")
    tool_link = re.search(r"target_link_libraries\(luax_bundle_tool ([^)]+)\)", cmake)
    require(tool_link is not None and all(name not in tool_link.group(1)
                                           for name in ("Compiler", "Runtime", "Ast")),
            "luax-bundle pulls source compilation into the VM-only packaging/signing tool")

    installed = read(root, "tools/verify_luax_installed_sdk.py")
    release = read(root, "tools/validate_release_artifacts.py")
    package = read(root, "tests/packaging/verify_package.cmake")
    require('(\"luax-bundle\", \"bundle-tool\")' in installed, "installed SDK symbol gate omits luax-bundle")
    require('(\"luaxc\", \"luax-bytecode\", \"luax-bundle\")' in release,
            "release validator omits luax-bundle")
    require("luax_bundle_tool" in package, "installed package probe omits luax-bundle")

    notices = read(root, "THIRD_PARTY_NOTICES.md")
    ledger = read(root, "upstream/porting-ledger.md")
    sbom = read(root, "tools/generate_sbom.py")
    for text, label in ((notices, "third-party notices"), (ledger, "porting ledger"), (sbom, "SBOM")):
        require("Monocypher" in text and "4.0.3" in text and MONOCYPHER_COMMIT in text,
                f"{label} omits the pinned Monocypher identity")
    for upstream_sha in (
        "fcaf6ed771358bb4f40fba016f6518ae86ec02b1b877d2cc35ad92d3a26fd7b3",
        "f1f838cdd483bdebe0df0ff5c5ed60535e496f769c6a2f933ac4c0b114207123",
        "3a3035181f991a158d0e1c7567258f0bae8ba0f1f23c5512b4a1db1b3c9730ce",
        "ce0d2f8e32ca8f66398ba5b3456cc74327c3eff14e7b950ce7d57be9025cc453",
    ):
        require(upstream_sha in ledger, f"porting ledger omits upstream source hash: {upstream_sha}")
    require("SPDXRef-Package-Monocypher" in sbom and '\"relationshipType\": \"DEPENDS_ON\"' in sbom,
            "release SBOM does not model the embedded crypto dependency")

    architecture = read(root, "docs/architecture/signed-bundle-tools.md")
    require_tokens(architecture, (
        "LUX-505", "build → inspect → sign → verify", "signed-unverified", "32-byte Ed25519 seed",
        "[0,424)", "create-new", "Runtime", "LUX-506", "RFC 8032", "timing-leak",
    ), "signed Bundle architecture record")
    plan = read(root, "plan.md")
    require("`LUX-505`（已完成）" in plan and "下一步执行 `LUX-507`" in plan,
            "plan does not preserve LUX-505 and advance beyond the completed LUX-506 gate")

    print("Luax LUX-505 architecture contract passed: offline signing and public-key verification are pinned.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
