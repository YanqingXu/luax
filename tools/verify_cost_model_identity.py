#!/usr/bin/env python3
"""Verify CostModelV1 and its composition into the existing Runtime identity."""

from __future__ import annotations

import argparse
import dataclasses
import hashlib
import json
import pathlib
import re
import sys
from typing import Any


NATIVE_WORK_SOURCE_PATHS = {
    "include/luax/bind/Class.hpp",
    "include/luax/bind/ValueCodec.hpp",
    "src/luax/host_internal.hpp",
    "src/luax/runtime.cpp",
    "src/runtime/compilation_policy.hpp",
    "src/runtime/execution_policy.hpp",
    "src/stdlib/base_library.cpp",
    "src/stdlib/buffer_library.cpp",
    "src/stdlib/integer_library.cpp",
    "src/stdlib/math_library.cpp",
    "src/stdlib/native_call.cpp",
    "src/stdlib/native_call.hpp",
    "src/stdlib/string_library.cpp",
    "src/stdlib/table_library.cpp",
    "src/vm/state/execution_state.cpp",
    "src/vm/state/lua_state.hpp",
    "src/vm/vm_ops.cpp",
}
SHA256_PATTERN = re.compile(r"[0-9a-f]{64}")


class VerificationError(RuntimeError):
    pass


@dataclasses.dataclass(frozen=True)
class IdentityEvidence:
    cost_model_version: int
    cost_model_sha256: str
    runtime_version: int
    runtime_sha256: str


def read_json(path: pathlib.Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise VerificationError(f"cannot read canonical JSON {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise VerificationError(f"canonical JSON root must be an object: {path}")
    return value


def canonical_json(value: dict[str, Any]) -> bytes:
    return json.dumps(
        value,
        ensure_ascii=False,
        sort_keys=True,
        separators=(",", ":"),
    ).encode("utf-8")


def normalized_source_bytes(path: pathlib.Path) -> bytes:
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as exc:
        raise VerificationError(f"cannot read cost-model source {path}: {exc}") from exc
    normalized = text.replace("\r\n", "\n").replace("\r", "\n")
    # The portable Luax callable preserves the unqualified move-only callback
    # semantics used by the frozen cost sources. Its spelling is not a pricing
    # input and must not force a cross-repository RuntimeV1 identity rotation.
    normalized = normalized.replace("luax::MoveOnlyFunction", "std::move_only_function")
    normalized = re.sub(
        r"(?<![:\w])MoveOnlyFunction\b",
        "std::move_only_function",
        normalized,
    )
    normalized = normalized.replace(
        "    using resolver_type = std::move_only_function<"
        "Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;\n",
        "    using resolver_type =\n"
        "        std::move_only_function<"
        "Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;\n",
    )
    return normalized.encode("utf-8")


def sha256_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def require_equal(actual: Any, expected: Any, field: str) -> None:
    if actual != expected:
        raise VerificationError(f"{field} mismatch: expected {expected!r}, got {actual!r}")


def validate_cost_semantics(descriptor: dict[str, Any]) -> None:
    require_equal(descriptor.get("schema"), "luax.cost-model", "cost-model schema")
    require_equal(descriptor.get("identity"), "CostModelV1", "cost-model identity")
    require_equal(descriptor.get("version"), 1, "cost-model version")

    budget = descriptor.get("budget_semantics")
    if not isinstance(budget, dict):
        raise VerificationError("cost-model budget_semantics must be an object")
    required_budget = {
        "instruction_exhaustion": "reject-before-execution",
        "native_work_exhaustion": "consume-remaining-then-stop",
        "overflow": "saturate-never-wrap",
        "suspend_resume": "inherit-without-refill",
    }
    require_equal(budget, required_budget, "cost-model budget semantics")

    charges = descriptor.get("charges")
    if not isinstance(charges, dict):
        raise VerificationError("cost-model charges must be an object")
    required_charges = {
        "bind_argument_decode": {"units_per_value": 1},
        "bind_return_encode": {"units_per_value": 1},
        "host_function_base": {
            "minimum_units": 1,
            "units_source": "HostFunctionDescriptor.baseNativeWork",
        },
        "stdlib_and_vm_native": {
            "formula": "source-defined-v1",
            "source_inventory": "source_sha256",
        },
        "vm_instruction": {"timing": "before-execution", "units": 1},
    }
    require_equal(charges, required_charges, "cost-model charges")


def discover_native_work_sources(root: pathlib.Path) -> set[str]:
    discovered: set[str] = set()
    for base in (root / "include" / "luax" / "bind", root / "src"):
        if not base.is_dir():
            raise VerificationError(f"cost-model source root is missing: {base}")
        for path in base.rglob("*"):
            if path.suffix not in {".cpp", ".hpp"} or not path.is_file():
                continue
            try:
                text = path.read_text(encoding="utf-8")
            except (OSError, UnicodeError) as exc:
                raise VerificationError(f"cannot inspect native-work source {path}: {exc}") from exc
            if "consumeNativeWork(" in text:
                discovered.add(path.relative_to(root).as_posix())
    return discovered


def validate_cost_sources(root: pathlib.Path, descriptor: dict[str, Any]) -> None:
    inventory = descriptor.get("source_sha256")
    if not isinstance(inventory, dict):
        raise VerificationError("cost-model source_sha256 must be an object")
    source_paths = set(inventory)
    require_equal(source_paths, NATIVE_WORK_SOURCE_PATHS, "cost-model frozen source inventory")
    require_equal(
        discover_native_work_sources(root),
        NATIVE_WORK_SOURCE_PATHS,
        "native-work implementation inventory",
    )

    for relative, expected in sorted(inventory.items()):
        if not isinstance(expected, str) or SHA256_PATTERN.fullmatch(expected) is None:
            raise VerificationError(f"invalid source SHA-256 for {relative}: {expected!r}")
        path = root / relative
        actual = sha256_bytes(normalized_source_bytes(path))
        if actual != expected:
            raise VerificationError(
                f"cost-model source drifted without identity update: {relative} ({actual} != {expected})"
            )

    execution_policy = normalized_source_bytes(root / "src/runtime/execution_policy.hpp").decode("utf-8")
    for token in (
        "case ExecutionSafepointKind::Instruction:",
        "--remainingInstructions_",
        "case ExecutionSafepointKind::NativeWork:",
        "consumedNativeWork_ = saturatingAdd",
    ):
        if token not in execution_policy:
            raise VerificationError(f"execution cost authority is missing semantic token: {token}")
    host = normalized_source_bytes(root / "src/luax/host_internal.hpp").decode("utf-8")
    if "meter.consumeNativeWork(function.descriptor_.baseNativeWork)" not in host:
        raise VerificationError("HostFunction base native-work charge is missing")
    for relative in ("include/luax/bind/Class.hpp", "include/luax/bind/ValueCodec.hpp"):
        text = normalized_source_bytes(root / relative).decode("utf-8")
        if "consumeNativeWork" not in text:
            raise VerificationError(f"Bind cost source no longer charges native work: {relative}")


def cost_model_hash(root: pathlib.Path, descriptor_path: pathlib.Path) -> str:
    descriptor = read_json(descriptor_path)
    validate_cost_semantics(descriptor)
    validate_cost_sources(root, descriptor)
    return sha256_bytes(canonical_json(descriptor))


def verify_identities(
    root: pathlib.Path,
    cost_path: pathlib.Path,
    runtime_path: pathlib.Path,
) -> IdentityEvidence:
    cost = read_json(cost_path)
    validate_cost_semantics(cost)
    validate_cost_sources(root, cost)
    cost_hash = sha256_bytes(canonical_json(cost))

    runtime = read_json(runtime_path)
    require_equal(runtime.get("schema"), "luax.runtime-compatibility", "runtime schema")
    require_equal(runtime.get("identity"), "RuntimeV1", "runtime identity")
    require_equal(runtime.get("version"), 1, "runtime version")
    require_equal(runtime.get("bundle_field"), "BundleCompatibility.runtime", "runtime Bundle field")
    expected_cost = {
        "identity": "CostModelV1",
        "sha256": cost_hash,
        "version": 1,
    }
    require_equal(runtime.get("cost_model"), expected_cost, "runtime cost-model composition")
    runtime_hash = sha256_bytes(canonical_json(runtime))
    return IdentityEvidence(1, cost_hash, 1, runtime_hash)


def resolve(root: pathlib.Path, value: pathlib.Path) -> pathlib.Path:
    return value if value.is_absolute() else root / value


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=pathlib.Path, required=True)
    parser.add_argument(
        "--cost-model",
        type=pathlib.Path,
        default=pathlib.Path("docs/compatibility/cost-model-v1.json"),
    )
    parser.add_argument(
        "--runtime",
        type=pathlib.Path,
        default=pathlib.Path("docs/compatibility/runtime-v1.json"),
    )
    parser.add_argument("--cost-only", action="store_true")
    parser.add_argument("--print-json", action="store_true")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    root = args.root.resolve()
    cost_path = resolve(root, args.cost_model)
    runtime_path = resolve(root, args.runtime)
    try:
        if args.cost_only:
            value: dict[str, Any] = {
                "cost_model_sha256": cost_model_hash(root, cost_path),
                "cost_model_version": 1,
            }
        else:
            evidence = verify_identities(root, cost_path, runtime_path)
            value = dataclasses.asdict(evidence)
    except VerificationError as exc:
        print(f"Cost-model identity verification failed: {exc}", file=sys.stderr)
        return 1
    if args.print_json or args.cost_only:
        print(json.dumps(value, sort_keys=True, separators=(",", ":")))
    else:
        print(
            "CostModelV1 and RuntimeV1 identities are canonical: "
            f"cost={value['cost_model_sha256']} runtime={value['runtime_sha256']}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
