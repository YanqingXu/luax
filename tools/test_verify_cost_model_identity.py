#!/usr/bin/env python3

from __future__ import annotations

import copy
import hashlib
import json
import pathlib
import tempfile
import unittest

import verify_cost_model_identity as verifier


class CostModelIdentityVerifierTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.temp.name)
        self.cost_path = self.root / "docs/compatibility/cost-model-v1.json"
        self.runtime_path = self.root / "docs/compatibility/runtime-v1.json"
        self.cost = self.make_cost_fixture()
        self.write_descriptors()

    def tearDown(self) -> None:
        self.temp.cleanup()

    def write(self, relative: str, text: str) -> None:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def make_cost_fixture(self) -> dict[str, object]:
        inventory: dict[str, str] = {}
        for relative in sorted(verifier.NATIVE_WORK_SOURCE_PATHS):
            text = "void probe() { consumeNativeWork(1); }\n"
            if relative == "src/runtime/execution_policy.hpp":
                text += (
                    "case ExecutionSafepointKind::Instruction:\n"
                    "--remainingInstructions_;\n"
                    "case ExecutionSafepointKind::NativeWork:\n"
                    "consumedNativeWork_ = saturatingAdd(consumedNativeWork_, workUnits);\n"
                )
            if relative == "src/luax/host_internal.hpp":
                text += "meter.consumeNativeWork(function.descriptor_.baseNativeWork);\n"
            self.write(relative, text)
            inventory[relative] = hashlib.sha256(text.encode("utf-8")).hexdigest()
        return {
            "budget_semantics": {
                "instruction_exhaustion": "reject-before-execution",
                "native_work_exhaustion": "consume-remaining-then-stop",
                "overflow": "saturate-never-wrap",
                "suspend_resume": "inherit-without-refill",
            },
            "charges": {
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
            },
            "identity": "CostModelV1",
            "schema": "luax.cost-model",
            "source_sha256": inventory,
            "version": 1,
        }

    def write_descriptors(self) -> None:
        self.cost_path.parent.mkdir(parents=True, exist_ok=True)
        self.cost_path.write_text(json.dumps(self.cost), encoding="utf-8")
        cost_hash = hashlib.sha256(verifier.canonical_json(self.cost)).hexdigest()
        runtime = {
            "bundle_field": "BundleCompatibility.runtime",
            "cost_model": {
                "identity": "CostModelV1",
                "sha256": cost_hash,
                "version": 1,
            },
            "identity": "RuntimeV1",
            "schema": "luax.runtime-compatibility",
            "version": 1,
        }
        self.runtime_path.write_text(json.dumps(runtime), encoding="utf-8")

    def test_accepts_canonical_composition(self) -> None:
        evidence = verifier.verify_identities(
            self.root, self.cost_path, self.runtime_path
        )
        self.assertEqual(evidence.cost_model_version, 1)
        self.assertRegex(evidence.runtime_sha256, r"^[0-9a-f]{64}$")

    def test_rejects_source_drift(self) -> None:
        path = self.root / "src/stdlib/string_library.cpp"
        path.write_text(path.read_text(encoding="utf-8") + "// drift\n", encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "source drifted"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_portable_move_only_callable_spelling_preserves_identity(self) -> None:
        path = self.root / "include/luax/bind/Class.hpp"
        original = path.read_text(encoding="utf-8")
        standard = (
            "    using resolver_type =\n"
            "        std::move_only_function<"
            "Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;\n"
            + original
        )
        portable = (
            "    using resolver_type = MoveOnlyFunction<"
            "Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;\n"
            + original
        )
        path.write_text(portable, encoding="utf-8")
        self.cost["source_sha256"][path.relative_to(self.root).as_posix()] = hashlib.sha256(
            standard.encode("utf-8")
        ).hexdigest()
        self.write_descriptors()

        evidence = verifier.verify_identities(self.root, self.cost_path, self.runtime_path)
        self.assertEqual(evidence.cost_model_version, 1)

    def test_rejects_untracked_native_work_source(self) -> None:
        self.write("src/stdlib/new_library.cpp", "void f() { consumeNativeWork(2); }\n")
        with self.assertRaisesRegex(verifier.VerificationError, "implementation inventory"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_rejects_semantic_repricing_without_version(self) -> None:
        changed = copy.deepcopy(self.cost)
        changed["charges"]["bind_argument_decode"]["units_per_value"] = 2
        self.cost_path.write_text(json.dumps(changed), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "cost-model charges"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)

    def test_rejects_runtime_with_stale_cost_hash(self) -> None:
        runtime = json.loads(self.runtime_path.read_text(encoding="utf-8"))
        runtime["cost_model"]["sha256"] = "0" * 64
        self.runtime_path.write_text(json.dumps(runtime), encoding="utf-8")
        with self.assertRaisesRegex(verifier.VerificationError, "runtime cost-model composition"):
            verifier.verify_identities(self.root, self.cost_path, self.runtime_path)


if __name__ == "__main__":
    unittest.main()
