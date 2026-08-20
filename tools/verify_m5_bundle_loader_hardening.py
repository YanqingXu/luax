#!/usr/bin/env python3
"""Verify the LUX-507 production Bundle/LUX3 loader hardening boundary."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


FUZZ_TARGETS = (
    "undump",
    "bytecode_verifier",
    "parser",
    "stdlib_numeric_arguments",
    "gc_lifecycle",
    "bundle_loader",
)


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"required LUX-507 evidence is missing: {relative}")
    return path.read_text(encoding="utf-8", errors="replace")


def verify_public_work_limit(root: Path) -> None:
    public = read(root, "include/luax/Runtime.hpp")
    policy = read(root, "src/runtime/resource_policy.hpp")
    reader = read(root, "src/runtime/chunk_reader_limits.hpp")
    runtime = read(root, "src/luax/runtime.cpp")
    for text, token, label in (
        (public, "maxBytecodeVerificationWork = 4'100'000", "public default"),
        (policy, "maxBytecodeVerificationWork = 4'100'000", "internal policy default"),
        (reader, "limits.maxVerificationWork = policy.maxBytecodeVerificationWork", "reader propagation"),
        (runtime, "result.resources.maxBytecodeVerificationWork = config.maxBytecodeVerificationWork", "façade propagation"),
        (runtime, "constexpr std::size_t maxBytecodeVerificationWork = 64 * 1024 * 1024", "configuration cap"),
        (runtime, "config.maxBytecodeVerificationWork == 0", "zero rejection"),
        (runtime, "config.maxBytecodeVerificationWork > maxBytecodeVerificationWork", "cap rejection"),
    ):
        require(token in text, f"LUX-507 {label} omits {token!r}")


def verify_loader_order(root: Path) -> None:
    source = read(root, "src/luax/runtime.cpp")
    start = source.find("Result<ModuleHandle> Isolate::loadBundle(SourceProvider")
    require(start >= 0, "production SourceProvider Bundle loader is missing")
    end = source.find("Status Isolate::writeBytecode", start)
    require(end > start, "could not isolate the production Bundle loader")
    loader = source[start:end]
    ordered = (
        "collectProviderBytes",
        "verifySignedBundle",
        "checkBundleCompatibility",
        "prepareModuleLoad",
        "installBytecode",
    )
    positions = [loader.find(token) for token in ordered]
    require(all(position >= 0 for position in positions) and positions == sorted(positions),
            "production loader must collect, authenticate, check compatibility, reserve module, then verify/install")
    for token in (
        "maxBytecodeBytes + bundleManifestEncodedBytes",
        "runtime->config.maxBytecodePieces",
        "subspan(bundleManifestEncodedBytes)",
    ):
        require(token in loader, f"production loader bound omits {token!r}")


def verify_dynamic_contract(root: Path) -> None:
    contract = read(root, "tests/internal/luax_bundle_loader_hardening_contract.cpp")
    for token in (
        "verifyAuthenticatedMutationCorpus", "offset < valid.size()", "bundle_rejected",
        "verifyResignedPayloadMutationCorpus", "signBundle", "accepted != 0 && rejected != 0",
        "verifier_rejection", "hardLimitBytes = 0", "module allocation ran before Bundle authentication",
        "maxBytecodePieces = 4", "reads == 5", "maxBytecodeBytes = fixture.payload.size() - 1",
        "maxBytecodeVerificationWork = 2", "verification work limit exceeded",
        "zero.maxBytecodeVerificationWork = 0", "64 * 1024 * 1024 + 1",
    ):
        require(token in contract, f"LUX-507 dynamic contract omits {token!r}")


def verify_fuzzer(root: Path) -> None:
    fuzzer = read(root, "tests/fuzz/fuzz_bundle_loader.cpp")
    for token in (
        "maxInputBytes = 64 * 1024", "config.maxBytecodePieces = 256",
        "config.maxBytecodeVerificationWork = maxInputBytes", "data[0] & 3U",
        "signBundle", "mutatePayload", "mutateCompatibility", "chunkedProvider",
        "loadBundle(bytes", "loadBundle(candidate", "unload(*loaded)",
    ):
        require(token in fuzzer, f"production Bundle fuzzer omits {token!r}")

    corpus = root / "tests/fuzz/corpus/bundle_loader"
    expected = {
        "direct-short", "signed-arbitrary", "signed-valid", "signed-mutated",
        "compatibility-valid", "compatibility-mutated",
    }
    observed = {path.name for path in corpus.iterdir() if path.is_file() and path.stat().st_size > 0}
    require(observed == expected, f"Bundle loader corpus mismatch: {sorted(observed)}")


def verify_build_and_workflows(root: Path) -> None:
    cmake = read(root, "CMakeLists.txt")
    declared = re.search(r"set\(LUA_FUZZ_TARGETS ([^)]+)\)", cmake)
    require(declared is not None and tuple(declared.group(1).split()) == FUZZ_TARGETS,
            "CMake fuzz target list is not the exact six-target LUX-507 set")
    for token in (
        'if(fuzzer_name STREQUAL "bundle_loader")',
        "PRIVATE Luax::Runtime Luax::VM Luax::Host Luax::Bundle",
        "luax_bundle_loader_hardening_contract",
        "luax_m5_bundle_loader_hardening_architecture_contract",
        "tools/verify_m5_bundle_loader_hardening.py",
    ):
        require(token in cmake, f"CMake LUX-507 graph omits {token!r}")

    target_line = "undump bytecode_verifier parser stdlib_numeric_arguments gc_lifecycle bundle_loader"
    target_json = '["undump","bytecode_verifier","parser","stdlib_numeric_arguments","gc_lifecycle","bundle_loader"]'
    ci = read(root, ".github/workflows/ci.yml")
    nightly = read(root, ".github/workflows/nightly.yml")
    release_writer = read(root, "tools/write_workflow_evidence.py")
    release_verifier = read(root, "tools/verify_release_evidence.py")
    checklist = read(root, "docs/release/release-checklist.md")
    require("fuzz_bundle_loader" in ci and target_line in ci,
            "CI does not build and smoke the production Bundle fuzzer")
    require('mkdir -p build/fuzz-artifacts build/fuzz-corpus' in ci
            and 'cp -R "tests/fuzz/corpus/${target}" "build/fuzz-corpus/${target}"' in ci
            and '"build/fuzz/fuzz_${target}" "build/fuzz-corpus/${target}"' in ci,
            "CI fuzz smoke must mutate a copied build corpus instead of reviewed source seeds")
    require("fuzz_bundle_loader" in nightly and target_line in nightly and target_json in nightly,
            "nightly does not run and attest the production Bundle fuzzer")
    for text, label in ((release_writer, "workflow evidence"), (release_verifier, "release evidence")):
        require('"bundle_loader"' in text, f"{label} exact target set omits bundle_loader")
    require("bundle_loader" in checklist and "六个纯 C++ fuzz target" in checklist,
            "release checklist does not require the six-target fuzz set")


def verify_documentation(root: Path) -> None:
    architecture = read(root, "docs/architecture/bundle-loader-hardening.md")
    for token in (
        "owner: LUX-507", "pre-authentication", "maxBytecodeVerificationWork",
        "4,100,000", "67,108,864", "mutation", "libFuzzer", "bundle_loader",
        "Luax::Runtime", "Luax::DevelopmentRuntime",
    ):
        require(token in architecture, f"LUX-507 architecture record omits {token!r}")
    plan = read(root, "plan.md")
    require("`LUX-507`（已完成）" in plan, "plan does not close LUX-507")
    require("`fuzz: harden bundle and bytecode loaders`（已完成" in plan,
            "plan history does not record the LUX-507 delivery")
    require("`LUX-600`（已完成）" in plan,
            "plan no longer records the completed LUX-600 successor")
    require("`LUX-601`（已完成）" in plan,
            "plan no longer records the completed LUX-601 successor")
    require("`LUX-602`（已完成）" in plan,
            "plan no longer records the completed LUX-602 successor")
    require("`LUX-603`（已完成）" in plan,
            "plan no longer records the completed LUX-603 successor")
    require("`LUX-604`（已完成）" in plan,
            "plan no longer records the completed LUX-604 successor")
    require("`LUX-605`（已完成）" in plan,
            "plan no longer records the completed LUX-605 successor")
    require("`BIND-401`（已完成）" in plan and "`BIND-402`（已完成）" in plan,
            "plan no longer records the completed structured-async Bind lowering")
    require("`BIND-403`（已完成）" in plan,
            "plan no longer records the completed detached Bind completion boundary")
    require("`integration: unify script binding registry`（LUX-703）" in plan,
            "plan queue does not advance to LUX-703")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    verify_public_work_limit(root)
    verify_loader_order(root)
    verify_dynamic_contract(root)
    verify_fuzzer(root)
    verify_build_and_workflows(root)
    verify_documentation(root)
    print(
        "Luax LUX-507 architecture contract passed: production Bundle input is authenticated "
        "before module allocation, bounded before execution, mutation-tested, and covered by "
        "the exact six-target CI/nightly/release fuzz set."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
