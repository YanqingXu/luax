#!/usr/bin/env python3
"""Verify the LUX-506 compiler-free signed-Bundle production Runtime boundary."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"required LUX-506 evidence is missing: {relative}")
    return path.read_text(encoding="utf-8", errors="replace")


def verify_public_contract(root: Path) -> None:
    runtime = read(root, "include/luax/Runtime.hpp")
    isolate = read(root, "include/luax/Isolate.hpp")
    error = read(root, "include/luax/Error.hpp")
    for token in (
        "enum class RuntimeMode", "production", "development", "linkedRuntimeMode",
        "struct ProductionBundlePolicy", "BundlePublicKey publicKey", "BundleCompatibility compatibility",
        "std::uint64_t epoch", "std::optional<ProductionBundlePolicy> bundlePolicy",
    ):
        require(token in runtime, f"public Runtime policy omits {token!r}")
    for token in (
        "loadBundle(std::span<const std::byte>", "loadBundle(SourceProvider bundle",
    ):
        require(token in isolate, f"public production loader omits {token!r}")
    for token in ("bundle_rejected", "bundle_rejection"):
        require(token in error, f"stable Bundle rejection contract omits {token!r}")


def verify_runtime_gate(root: Path) -> None:
    source = read(root, "src/luax/runtime.cpp")
    for token in (
        "LUAX_PRODUCTION_RUNTIME", "LUAX_DEVELOPMENT_RUNTIME",
        "Luax production Runtime accepts signed Bundle input", "raw bytecode",
        "verifySignedBundle", "checkBundleCompatibility", "verified->epoch != policy.epoch",
        "bundleManifestEncodedBytes", "maxBytecodeBytes", "prepareModuleLoad", "installBytecode",
        "currentBundleCompatibilityVersion", "currentBytecodeCompatibilityVersion",
        "currentCompilerCompatibilityVersion", "currentRuntimeCompatibilityVersion",
        "currentHostApiCompatibilityVersion", "currentCapabilityManifestVersion",
        "currentStateSchemaVersion", "currentEffectSchemaVersion",
    ):
        require(token in source, f"production Runtime gate omits {token!r}")
    load = source.find("Result<ModuleHandle> Isolate::loadBundle(SourceProvider")
    require(load >= 0, "production SourceProvider Bundle loader is missing")
    gate = source[load:]
    signature = gate.find("verifySignedBundle")
    compatibility = gate.find("checkBundleCompatibility")
    install = gate.find("installBytecode")
    require(0 <= signature < compatibility < install,
            "production loader must verify signature, compatibility and bounded LUX3 before publication")
    compiler_include = source.find('#include "compiler/codegen/codegen.hpp"')
    development_guard = source.find("#if defined(LUAX_DEVELOPMENT_RUNTIME)")
    require(0 <= development_guard < compiler_include,
            "compiler implementation include is not isolated behind DevelopmentRuntime")


def verify_product_graph(root: Path) -> None:
    cmake = read(root, "CMakeLists.txt")
    production = re.search(
        r"target_link_libraries\(luax_runtime\s+PUBLIC\s+luax_host\s+luax_bundle\s+PRIVATE\s+luax_vm\)",
        cmake,
    )
    require(production is not None, "Luax::Runtime is not the compiler-free Host/Bundle/VM graph")
    require("target_compile_definitions(luax_runtime PRIVATE LUAX_PRODUCTION_RUNTIME=1)" in cmake,
            "production Runtime does not select the production implementation")
    require(
        "target_link_libraries(luax_development_runtime PUBLIC luax_host luax_bundle PRIVATE luax_compiler)"
        in cmake,
        "DevelopmentRuntime does not explicitly own trusted source compilation",
    )
    require("target_compile_definitions(luax_development_runtime PUBLIC LUAX_DEVELOPMENT_RUNTIME=1)" in cmake,
            "DevelopmentRuntime mode is not propagated to its consumers")
    exact_consumer = re.search(
        r"target_link_libraries\(luax_production_bundle_contract\s+"
        r"PRIVATE Luax::Runtime Luax::VM Luax::Host Luax::Bundle\s+\)", cmake,
    )
    require(exact_consumer is not None,
            "production contract does not link exactly Runtime/VM/Host/Bundle")
    require("--artifact development-runtime=$<TARGET_FILE:luax_development_runtime>" in cmake,
            "DevelopmentRuntime is absent from the product symbol gate")


def verify_negative_matrix(root: Path) -> None:
    contract = read(root, "tests/internal/luax_production_bundle_contract.cpp")
    fixture = read(root, "tests/support/production_bundle_fixture.hpp")
    for token in (
        "sourceReads == 0", "bytecodeReads == 0", "missing_signature:signature",
        "bytecode_digest_mismatch:bytecode_digest", "invalid_signature:signature",
        "compatibility_mismatch:compiler", "compatibility_mismatch:language",
        "compatibility_mismatch:capabilities", "compatibility_mismatch:epoch",
        "signed malformed LUX3", "key_id_mismatch:key_id", "compatibility_mismatch:runtime",
        "validReads == 2", "9007199254740993LL",
    ):
        require(token in contract, f"production rejection/execution matrix omits {token!r}")
    require("maxModulesPerIsolate = 1" in fixture,
            "production fixture does not preserve the one-slot transactional-publication proof")


def verify_install_boundary(root: Path) -> None:
    config = read(root, "cmake/LuaxConfig.cmake.in")
    consumer = read(root, "tests/packaging/consumer/CMakeLists.txt")
    installed = read(root, "tools/verify_luax_installed_sdk.py")
    production_consumer = read(root, "tests/packaging/consumer/production_main.cpp")
    for text, token, label in (
        (config, "Runtime DevelopmentRuntime Bind", "installed target list"),
        (consumer, "Luax::DevelopmentRuntime Luax::Bind", "development installed consumer"),
        (consumer, "PRIVATE Luax::Runtime Luax::VM Luax::Host Luax::Bundle", "production installed consumer"),
        (installed, '"development_runtime"', "installed static artifact scan"),
        (installed, '"Luax::DevelopmentRuntime"', "installed target scan"),
        (production_consumer, "loadBundle", "installed signed-Bundle execution"),
        (production_consumer, "9007199254740993LL", "installed exact execution result"),
    ):
        require(token in text, f"{label} omits {token!r}")


def verify_link_map(link_map: Path) -> None:
    require(link_map.is_file(), f"production linker map is missing: {link_map}")
    text = link_map.read_text(encoding="utf-8", errors="replace").lower()
    for required in ("luax_runtime", "luax_bundle", "luax_vm"):
        require(required in text, f"production linker map does not contain {required}")
    for forbidden in ("luax_compiler", "luax_ast", "luax_development_runtime"):
        require(forbidden not in text, f"production linker map contains forbidden archive {forbidden}")


def verify_documentation(root: Path) -> None:
    architecture = read(root, "docs/architecture/production-bundle-runtime.md")
    for token in (
        "owner: LUX-506", "Luax::DevelopmentRuntime", "Luax::Runtime",
        "verifySignedBundle", "checkBundleCompatibility", "bounded LUX3",
        "transactional publication", "LUX-507",
    ):
        require(token in architecture, f"LUX-506 architecture record omits {token!r}")
    plan = read(root, "plan.md")
    require("`LUX-506`（已完成）" in plan, "plan does not close LUX-506")
    require("`runtime: enforce signed bundle production gate`（已完成" in plan,
            "plan history does not record the LUX-506 delivery")
    require("`fuzz: harden bundle and bytecode loaders`（已完成" in plan,
            "plan history does not close LUX-507")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--link-map", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    verify_public_contract(root)
    verify_runtime_gate(root)
    verify_product_graph(root)
    verify_negative_matrix(root)
    verify_install_boundary(root)
    verify_link_map(args.link_map.resolve())
    verify_documentation(root)
    print(
        "Luax LUX-506 architecture contract passed: production Runtime is compiler-free, "
        "accepts only verified compatible signed Bundles before transactional publication, "
        "and is proven by source/install consumers plus the final linker map."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
