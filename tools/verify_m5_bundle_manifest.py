#!/usr/bin/env python3
"""验证 LUX-504 规范 Bundle 清单及独立组件边界。"""

from __future__ import annotations

import argparse
from pathlib import Path

import verify_luax_installed_sdk as installed_sdk
from configured_contracts import ConfiguredContracts, add_configuration_arguments
from cpp_type_spelling import canonicalize_public_type_aliases


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-504 evidence: {relative}")
    return canonicalize_public_type_aliases(path.read_text(encoding="utf-8", errors="replace"))


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def verify_installed_bundle_boundary() -> None:
    require("Bundle.hpp" in installed_sdk.EXPECTED_HEADERS,
            "installed SDK does not include the public Bundle header")
    require("bundle" in installed_sdk.COMPONENTS,
            "installed SDK does not include the Bundle component artifact")
    require("Luax::Bundle" in installed_sdk.EXPECTED_TARGETS,
            "installed SDK does not export the Bundle target")


def verify_configured_contracts(contracts: ConfiguredContracts) -> None:
    graph = contracts.graph
    bundle = graph.resolve("Luax::Bundle")
    target = graph.targets[bundle]
    require(target.get("TYPE") == "STATIC_LIBRARY" and target.get("EXPORT_NAME") == "Bundle",
            "Luax::Bundle must remain an exported static component")
    require((contracts.root / "src/bundle/manifest.cpp").resolve() in graph.sources(bundle),
            "Luax::Bundle does not compile its canonical manifest codec")
    require(graph.links(bundle) == {graph.resolve("Luax::Common")},
            "Luax::Bundle must link only to Common")
    forbidden = {graph.resolve(f"Luax::{role}") for role in ("VM", "Compiler", "Runtime", "DevelopmentRuntime", "Host", "Ast")}
    require(not graph.dependencies(bundle) & forbidden,
            "Luax::Bundle pulls execution or compilation into the manifest component")
    contracts.native("luax_bundle_manifest_contract", "tests/contract/luax_bundle_manifest_contract.cpp",
                     ("Luax::Bundle",), ("lux-504", "sanitizer-contract"))
    contracts.python("luax_m5_bundle_manifest_architecture_contract", "tools/verify_m5_bundle_manifest.py", ("lux-504",))
    contracts.symbols({"bundle": "Luax::Bundle"})
    contracts.packaging()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    add_configuration_arguments(parser)
    args = parser.parse_args()
    root = args.root.resolve()

    header = read(root, "include/luax/Bundle.hpp")
    require_tokens(header, (
        'bundleManifestMagic = "LUXB"', "bundleManifestEncodingVersion = 1",
        "bundleManifestSignatureOffset = 424", "bundleManifestEncodedBytes = 488",
        "bundleCompatibilityIdentityCount = 9", "BundleSignatureAlgorithm", "ed25519 = 1",
        "BundleCompatibilityIdentity", "BundleCompatibility", "BundleManifest",
        "bundle", "bytecode", "compiler", "runtime", "language", "hostApi", "capabilities",
        "stateSchema", "effectSchema", "sourceDigest", "bytecodeDigest", "keyId", "signature",
        "validateBundleManifest", "checkBundleCompatibility", "bundleManifestSigningBytes",
        "BundleSignatureRequirement::require_signed",
    ), "public Bundle contract")
    require("std::vector" not in header and "<vector>" not in header,
            "fixed Bundle manifest exposes a variable-length container")

    implementation = read(root, "src/bundle/manifest.cpp")
    require_tokens(implementation, (
        "writeU16", "writeU32", "writeU64", "readU16", "readU32", "readU64",
        "writeIdentity(output, position, manifest.compatibility.bundle)",
        "writeIdentity(output, position, manifest.compatibility.effectSchema)",
        "position = bundleManifestMagic.size()", "invalid_reserved", "knownLanguageVersion",
        "currentBundleCompatibilityVersion", "currentBytecodeCompatibilityVersion", "missing_hash",
        "missing_epoch", "missing_source_digest", "missing_bytecode_digest", "missing_key_id",
        "missing_signature", "unexpected_signature", "compatibility_mismatch",
    ), "canonical codec and field gate")
    for forbidden in ("reinterpret_cast", "memcpy", "sizeof(BundleManifest)", "std::endian::native"):
        require(forbidden not in implementation, f"manifest codec uses host-layout-dependent operation: {forbidden}")

    dynamic = read(root, "tests/contract/luax_bundle_manifest_contract.cpp")
    require_tokens(dynamic, (
        "verifyCanonicalWire", "verifyStructuralDecode", "verifyValidation", "verifyCompatibilityMatrix",
        "identityOffsets", "canonicalFingerprint", "0x5fb3'd788'b46c'9cf2ULL", "source digest offset changed",
        "signature bytes are included in their own signed message",
        "truncated manifest was accepted", "manifest trailing data was accepted", "zero compatibility hash was accepted",
        "unsigned manifest passed the secure default", "compatibility version mismatch was accepted",
    ), "field-level executable contract")

    verify_configured_contracts(ConfiguredContracts.from_arguments(root, args))
    verify_installed_bundle_boundary()
    consumer = read(root, "tests/packaging/consumer/bundle_main.cpp")
    require_tokens(consumer, ("<luax/Bundle.hpp>", "encodeBundleManifest", "decodeBundleManifest",
                              "require_unsigned", "checkBundleCompatibility"), "installed Bundle consumer")

    architecture = read(root, "docs/architecture/bundle-compatibility-manifest.md")
    require_tokens(architecture, (
        "LUX-504", "488-byte", "424-byte", "九组", "Ed25519", "first 16 bytes", "SHA-256",
        "Host API", "capabilities", "state schema", "Effect schema", "require_signed",
        "verifySignedBundle", "LUX-505", "LUX-506",
    ), "Bundle architecture record")
    ledger = read(root, "upstream/porting-ledger.md")
    require_tokens(ledger, ("`include/luax/Bundle.hpp`, `src/bundle/manifest.cpp`", "Luax-original", "LUX-504"),
                   "Bundle provenance")
    plan = read(root, "plan.md")
    require("| M0–M6 Luax Core | 已验证 |" in plan,
            "plan does not preserve the verified Core milestone")

    print("Luax LUX-504 architecture contract passed: LUXB manifest identity and signing bytes are frozen.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
