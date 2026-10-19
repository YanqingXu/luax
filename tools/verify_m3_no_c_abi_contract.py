#!/usr/bin/env python3
"""验证 LUX-307 最终的全仓库零 C ABI 门禁。"""

from __future__ import annotations

from cpp_namespace_boundary import INTERNAL_NAMESPACE_PATTERN, LEGACY_CORE_NAMESPACE_PATTERN

from cmake_evidence import read_cmake_evidence

import argparse
import re
from pathlib import Path


SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".h", ".hpp"}
CODE_ROOTS = ("include", "src", "examples", "benchmarks", "tests", "lua_test")
PURE_C_FIXTURE = Path("tests/packaging/pure_c_consumer/main.c")

FORBIDDEN_CODE_PATTERNS = {
    "legacy interpreter namespace": LEGACY_CORE_NAMESPACE_PATTERN,
    "raw Lua C ABI type": (
        r"\b(?:lua_State|lua_Debug|lua_CFunction|lua_Reader|lua_Writer|lua_Hook|"
        r"lua_Alloc|ApiCFunction|CFunction)\b"
    ),
    "Lua C API header": (
        r"#[ \t]*include[ \t]*[<\"](?:lua|lauxlib|lualib|lua_runtime)\.h[>\"]"
    ),
    "Lua C API call": r"\b(?:lua|luaL|luaopen|luau)_[A-Za-z0-9_]+[ \t]*\(",
    "legacy ABI feature switch": r"\bLUA_CPP_LEGACY_C_ABI\b",
}

FORBIDDEN_PUBLIC_PATTERNS = {
    **FORBIDDEN_CODE_PATTERNS,
    "C linkage": r"extern[ \t]+\"C\"",
    "YanLua internal namespace": INTERNAL_NAMESPACE_PATTERN,
    "internal include": r"#[ \t]*include[ \t]*[<\"](?:common|compiler|core|gc|runtime|vm)/",
}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str | Path) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    require(path.is_file(), f"required LUX-307 evidence is missing: {relative}")
    return path.read_text(encoding="utf-8")


def source_files(root: Path) -> list[Path]:
    result: list[Path] = []
    for relative in CODE_ROOTS:
        directory = root / relative
        if directory.is_dir():
            result.extend(
                path for path in directory.rglob("*")
                if path.is_file() and path.suffix.lower() in SOURCE_SUFFIXES
            )
    return sorted(result)


def verify_code_surface(root: Path) -> None:
    files = source_files(root)
    require(files, "repository code surface is empty")
    for path in files:
        relative = path.relative_to(root)
        text = path.read_text(encoding="utf-8")
        for label, pattern in FORBIDDEN_CODE_PATTERNS.items():
            require(re.search(pattern, text) is None,
                    f"{relative} retains {label}")

        c_linkages = list(re.finditer(r"extern[ \t]+\"C\"", text))
        if c_linkages:
            require(relative.parts[:2] == ("tests", "fuzz"),
                    f"{relative} retains non-fuzzer C linkage")
            require(len(c_linkages) == 1 and "LLVMFuzzerTestOneInput" in text,
                    f"{relative} C linkage is not the libFuzzer entrypoint")

    c_sources = sorted(path.relative_to(root) for path in files if path.suffix.lower() == ".c")
    c_headers = sorted(path.relative_to(root) for path in files if path.suffix.lower() == ".h")
    require(c_sources == [PURE_C_FIXTURE],
            f"repository C sources must contain only the negative consumer; found={c_sources}")
    require(not c_headers, f"repository retains C headers: {c_headers}")


def verify_public_headers(root: Path) -> None:
    include = root / "include" / "luax"
    headers = sorted(include.rglob("*.hpp"))
    require(headers and not list(include.rglob("*.h")),
            "public include/luax must be a C++-only .hpp boundary")
    directories = {
        path.relative_to(include).as_posix()
        for path in include.rglob("*") if path.is_dir()
    }
    require(directories == {"bind"},
            f"public include/luax permits only the optional bind subtree; found={sorted(directories)}")
    for path in headers:
        text = path.read_text(encoding="utf-8")
        for label, pattern in FORBIDDEN_PUBLIC_PATTERNS.items():
            require(re.search(pattern, text) is None,
                    f"{path.relative_to(root)} exposes {label}")


def verify_cmake_and_package(root: Path) -> None:
    cmake = read(root, "CMakeLists.txt")
    require(re.search(r"project\(luax[\s\S]*?LANGUAGES[ \t]+CXX\)", cmake) is not None,
            "product project is not declared LANGUAGES CXX only")
    require(re.search(r"enable_language\([ \t]*C(?:[ \t\)]|$)", cmake) is None,
            "product build graph enables the C language")
    require(re.search(r"(?<![A-Za-z0-9_.])[^\s\";()]+\.c(?:[\s\";()]|$)", cmake) is None,
            "product build graph contains a .c source")
    for token in ("dumpbin.exe", "_luax_llvm_nm", "llvm-nm", "CMAKE_NM"):
        require(token in cmake, f"cross-platform symbol gate omits {token!r}")
    for artifact in (
        "common", "ast", "bytecode", "bundle", "vm", "compiler", "host", "runtime",
        "development-runtime", "bind", "cli",
        "luaxc", "bytecode-tool", "bundle-tool", "api-gen-tool", "lint-tool", "embedding"
    ):
        require(f"--artifact {artifact}=$<TARGET_FILE:" in cmake,
                f"build-tree symbol gate omits {artifact!r}")
    require("debt-manifest" not in cmake and "luax_product_symbol_debt" not in cmake,
            "final symbol gate retains a debt allowlist")

    expected_fuzzers = {
        "undump", "bytecode_verifier", "parser", "stdlib_numeric_arguments", "gc_lifecycle", "bundle_loader"
    }
    observed_fuzzers = {
        path.stem.removeprefix("fuzz_") for path in (root / "tests/fuzz").glob("fuzz_*.cpp")
    }
    declared_fuzzers_match = re.search(r"set\(LUA_FUZZ_TARGETS ([^)]+)\)", cmake)
    require(declared_fuzzers_match is not None, "CMake does not declare the fuzzer source set")
    declared_fuzzers = set(declared_fuzzers_match.group(1).split())
    require(observed_fuzzers == expected_fuzzers == declared_fuzzers,
            "fuzz sources and CMake must equal the active C++ boundaries: "
            f"sources={sorted(observed_fuzzers)}, CMake={sorted(declared_fuzzers)}")

    symbol_verifier = read(root, "tools/verify_luax_product_symbols.py")
    require("debt_manifest" not in symbol_verifier and "load_expected_debt" not in symbol_verifier,
            "symbol verifier retains an acknowledged-debt path")
    require("require(not observed" in symbol_verifier,
            "symbol verifier does not require absolute zero")
    require(not (root / "tests/contract/luax_product_symbol_debt.json").exists(),
            "zero-C-ABI gate retains the deleted symbol debt manifest")

    installed_verifier = read(root, "tools/verify_luax_installed_sdk.py")
    for token in (
        "EXPECTED_HEADERS", "EXPECTED_BIND_HEADERS", 'rglob("*.h")', 'rglob("*.c")', "cxx_std_23",
        'Artifact("cli"', '"Luax::Bind"', "verify_artifacts",
    ):
        require(token in installed_verifier,
                f"installed SDK gate omits {token!r}")

    package = read(root, "tests/packaging/verify_package.cmake")
    for token in (
        "verify_luax_installed_sdk.py", "pure_c_consumer", "pure_c_build_result EQUAL 0",
        "pure_c_failure MATCHES", "Installed SDK consumer build failed", "luax_bind_package_consumer",
    ):
        require(token in package, f"installed package gate omits {token!r}")

    pure_c_cmake = read(root, "tests/packaging/pure_c_consumer/CMakeLists.txt")
    pure_c_source = read(root, PURE_C_FIXTURE)
    require("project(luax_pure_c_consumer LANGUAGES C)" in pure_c_cmake,
            "negative consumer is not a pure C project")
    require("find_package(" in pure_c_cmake and "Luax CONFIG REQUIRED" in pure_c_cmake,
            "negative consumer does not discover the installed Luax package")
    require("#include <luax/luax.hpp>" in pure_c_source and "#error" not in pure_c_source,
            "negative consumer does not fail by compiling the real public C++ header")


def verify_runtime_consumers(root: Path) -> None:
    cmake = read(root, "CMakeLists.txt")
    consumers = sorted((root / "tests/contract").glob("*.cpp"))
    consumers.extend(sorted((root / "examples").glob("*.cpp")))
    require(consumers, "no public Runtime consumers found")
    for path in consumers:
        relative = path.relative_to(root).as_posix()
        headers = consumer_header_closure(root, path)
        require(any(re.search(r"#[ \t]*include[ \t]*<luax/", text) for _, text in headers),
                f"{relative} does not consume the Luax public C++ API")
        for header, text in headers:
            for label, pattern in FORBIDDEN_PUBLIC_PATTERNS.items():
                require(re.search(pattern, text) is None,
                        f"{relative} crosses the public boundary through {header.relative_to(root)}: {label}")
        require(path.name in cmake,
                f"public Runtime consumer is not registered in CMake: {relative}")


def consumer_header_closure(root: Path, consumer: Path) -> list[tuple[Path, str]]:
    """跟踪本地使用方辅助代码，同时拒绝访问私有 src/ 头文件。"""
    root = root.resolve()
    allowed = tuple(root / directory for directory in ("include", "examples", "tests"))
    # 参考宿主目标导出此仅供示例使用的包含目录。
    include_directories = (root / "examples/game_reference", root / "include")
    pending = [consumer.resolve()]
    visited: set[Path] = set()
    result: list[tuple[Path, str]] = []
    while pending:
        path = pending.pop()
        if path in visited:
            continue
        require(any(path.is_relative_to(directory) for directory in allowed),
                f"{consumer.relative_to(root)} includes a private source-tree header: {path}")
        visited.add(path)
        text = path.read_text(encoding="utf-8")
        result.append((path, text))
        for name in re.findall(r'#[ \t]*include[ \t]*"([^"\r\n]+)"', text):
            candidates = (path.parent / name, *(directory / name for directory in include_directories))
            header = next((candidate.resolve() for candidate in candidates if candidate.is_file()), None)
            require(header is not None,
                    f"{path.relative_to(root)} includes an unresolved local header: {name}")
            pending.append(header)
    return result


def verify_retired_graph(root: Path) -> None:
    retired = (
        "benchmarks/runtime_bench.cpp",
        "benchmarks/debugger_bench.cpp",
        "tests/soak/runtime_soak.cpp",
        "tests/unit/stdlib/test_lib_catalog.cpp",
        "tests/unit/metamethod/test_metamethod_arith.cpp",
        "tests/unit/metamethod/test_metamethod_complete.cpp",
        "tests/unit/vm/opcode_coverage_contract.json",
        "tests/unit/vm/opcode_coverage_matrix.md",
        "tests/fuzz/fuzz_debugger_expression.cpp",
        "tests/fuzz/fuzz_remote_protocol.cpp",
        "tests/compatibility/runtime-benchmark-regression-policy.json",
        "tests/contract/luax_product_symbol_debt.json",
        "tests/lua/official/etc/ltests.c",
        "tests/lua/official/etc/ltests.h",
        "tests/lua/official/libs/lib1.c",
        "tests/lua/official/libs/lib11.c",
        "tests/lua/official/libs/lib2.c",
        "tests/lua/official/libs/lib21.c",
        "tests/lua/official/libs/makefile",
        "tests/lua/official/libs/P1/.gitkeep",
        "tools/add_source.ps1",
        "tools/c_style_allowlist.json",
        "tools/check_c_style_patterns.ps1",
        "tools/check_doc_drift.ps1",
        "tools/check_opcode_coverage_matrix.ps1",
        "tools/check_runtime_bench.ps1",
        "tools/check_runtime_bench_comparison.ps1",
        "tools/check_runtime_bench_sha.py",
        "tools/check_test_selection_contract.py",
        "tools/check_value_result_variant_only.ps1",
        "tools/run_runtime_bench_comparison.ps1",
        "tools/run_lua51_c_api_differential.ps1",
        "tools/run_lua51_differential.ps1",
        "tools/run_lua51_official_slow.ps1",
        "tools/run_lua51_official_strict.ps1",
        "tools/run_quality_gate.ps1",
        "tools/test_quality_gate.ps1",
        "lua_test/include/test_framework/test_framework.hpp",
    )
    remaining = [relative for relative in retired if (root / relative).exists()]
    require(not remaining, f"retired C-ABI test/tool graph remains: {remaining}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    verify_code_surface(root)
    verify_public_headers(root)
    verify_cmake_and_package(root)
    verify_runtime_consumers(root)
    verify_retired_graph(root)

    print(
        "Luax LUX-307 contract passed: repository, public/install SDK, symbols, "
        "CMake, tests, examples, and pure C negative consumption enforce zero C ABI."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
