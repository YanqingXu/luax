#!/usr/bin/env python3
"""验证 LUX-407 失败注入、竞争、终结器及模糊测试证据。"""

from __future__ import annotations

from cmake_evidence import read_cmake_evidence

import argparse
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


FUZZ_TARGETS = (
    "undump",
    "bytecode_verifier",
    "parser",
    "stdlib_numeric_arguments",
    "gc_lifecycle",
)


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    if relative == "CMakeLists.txt":
        return read_cmake_evidence(root)
    path = root / relative
    require(path.is_file(), f"missing LUX-407 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def require_tokens(text: str, tokens: tuple[str, ...], label: str) -> None:
    for token in tokens:
        require(token in text, f"{label} is missing: {token}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    public_execution = read(root, "include/luax/Execution.hpp")
    policy = read(root, "src/runtime/execution_policy.hpp")
    runtime = read_runtime_facade(root, read)
    race = read(root, "tests/contract/luax_m4_failure_race_contract.cpp")
    memory = read(root, "tests/contract/luax_memory_resource_contract.cpp")
    domain = read(root, "tests/internal/luax_domain_owned_allocator_contract.cpp")
    gc = read(root, "tests/internal/luax_gc_allocation_transaction_contract.cpp")
    gc_fuzzer = read(root, "tests/fuzz/fuzz_gc_lifecycle.cpp")
    cmake = read(root, "CMakeLists.txt")
    ci = read(root, ".github/workflows/ci.yml")
    nightly = read(root, ".github/workflows/nightly.yml")
    release_verifier = read(root, "tools/verify_release_evidence.py")
    evidence_writer = read(root, "tools/write_workflow_evidence.py")
    architecture = read(root, "docs/architecture/m4-failure-race-fuzz-evidence.md")
    typed_execution = read(root, "docs/architecture/typed-execution-control.md")
    release_checklist = read(root, "docs/release/release-checklist.md")
    consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    plan = read(root, "plan.md")

    require_tokens(public_execution, (
        "std::uint64_t finalizerBudgetPerDrain = unlimited",
        "std::uint64_t instructionBudget = unlimited",
        "std::uint64_t nativeWorkBudget = unlimited",
    ), "public execution limits")
    require_tokens(policy, (
        "FinalizerCount finalizerBudgetPerDrain = UnlimitedFinalizers",
        "finalizerBudgetPerDrain_ = limits.finalizerBudgetPerDrain",
        "finalizerBudgetPerDrain() const noexcept",
    ), "internal finalizer policy")
    require_tokens(runtime, (
        "context.gc().finalizeAll(state.get())",
        "result.finalizerBudgetPerDrain = limits.finalizerBudgetPerDrain",
        "context.globalState().setHostObjectAccess(nullptr)",
    ), "Runtime close and limit mapping")
    require(runtime.index("context.gc().finalizeAll(state.get())") <
            runtime.index("context.globalState().setHostObjectAccess(nullptr)"),
            "Runtime must drain finalizers before detaching Host object access")
    require("finalizerBudgetPerDrain" in consumer and "finalizerBudgetPerDrain" in typed_execution,
            "installed SDK or public execution documentation omits the finalizer limit")

    require_tokens(memory, (
        "liveBytes <= hardLimit", "failed growth is transactional",
        "upstream allocation exceptions normalize", "bounded control-plane slot reusable",
    ), "public hard-limit evidence")
    require_tokens(domain, (
        "failAfter", "failed cancellation-request allocation publishes no handle",
        "failed Host bridge temporaries", "failed HostFunction environment publication",
    ), "domain-owned fail-on-N evidence")
    require_tokens(gc, (
        "verifyFinalizerBudgetSlices", "verifyFinalizerCloseBudget",
        "one finalizer drain enters no more than its configured callback budget",
        "state close enters at most the configured finalizer callback count",
        "close finalizer budget skips excess callbacks without leaking allocator-backed storage",
    ), "GC and finalizer failure evidence")

    require_tokens(race, (
        "workerCount = 8", "requestsPerWorker = 2048",
        "multi-thread cancellation storm has one stable cancelled outcome",
        "every mutable Isolate API remains owner-only",
        "a cancelled Isolate starts a fresh execution window and remains reusable",
        "owner close wins safely against late cancellation requests",
        "cancellation handle expires after concurrent close",
    ), "cancellation and owner race evidence")
    require_tokens(ci, (
        "sanitizer: [address, undefined, thread]",
        "TSAN_OPTIONS: halt_on_error=1:history_size=7",
        "allocator-failure-contract:",
        "luax_memory_resource_contract",
        "luax_domain_owned_allocator_contract",
        "luax_gc_allocation_transaction_contract",
    ), "CI sanitizer and fail-on-N matrix")

    declared_cmake = cmake[cmake.index("set(LUA_FUZZ_TARGETS "):].split(")", 1)[0]
    for target in FUZZ_TARGETS:
        require(target in declared_cmake, f"CMake dropped original M4 fuzzer {target}")
    for target in FUZZ_TARGETS:
        require((root / "tests" / "fuzz" / f"fuzz_{target}.cpp").is_file(),
                f"missing fuzzer source: {target}")
        corpus = root / "tests" / "fuzz" / "corpus" / target
        require(corpus.is_dir() and any(path.is_file() for path in corpus.iterdir()),
                f"missing seed corpus: {target}")
        for text, label in (
            (ci, "CI fuzz smoke"),
            (nightly, "nightly long fuzz"),
            (release_verifier, "release evidence verifier"),
            (evidence_writer, "workflow evidence writer"),
        ):
            require(f'"{target}"' in text or target in text, f"{label} omits {target}")
    require_tokens(gc_fuzzer, (
        "kMaxInput = 4096", "kMaxRoots = 32", "collectAutomatic",
        "gc.collect", "gc.step", "useStrategy", "noOpFinalizer",
    ), "bounded GC lifecycle fuzzer")
    require("-max_total_time=30" in ci and "FUZZ_SECONDS_PER_TARGET" in nightly,
            "bounded CI smoke or configurable nightly duration is missing")
    for target in FUZZ_TARGETS:
        require(target in release_checklist, f"release checklist dropped original M4 fuzzer {target}")

    require_tokens(cmake, (
        "luax_m4_failure_race_architecture_contract",
        "verify_m4_failure_race_contract.py",
        "luax_m4_failure_race_contract",
        "lux-407",
    ), "CTest registration")
    require_tokens(architecture, (
        "LUX-407", "allocator-backed hard heap limit", "fail-on-N",
        "finalizerBudgetPerDrain", "wrong_thread", "TSan", "gc_lifecycle",
        "liveBytes <= hardLimit", "M4 可以关闭",
    ), "M4 exit architecture")
    require("| M0–M6 Luax Core | 已验证 |" in plan,
            "plan does not preserve the verified Core milestone")

    print("Luax LUX-407 contract passed: M4 OOM, finalizer, owner-race, and fuzz evidence is closed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
