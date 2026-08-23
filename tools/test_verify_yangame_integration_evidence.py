from __future__ import annotations

import copy
import datetime as dt
import hashlib
import io
import json
from pathlib import Path
import tarfile
import tempfile
import unittest
import zipfile

import verify_yangame_integration_evidence as verifier


class FakeApi:
    def __init__(
        self,
        run: dict[str, object],
        artifact: dict[str, object],
        archive: bytes,
    ) -> None:
        self.run = run
        self.artifact = artifact
        self.archive = archive

    def get_json(self, path: str) -> dict[str, object]:
        if path.endswith("/actions/runs/123"):
            return copy.deepcopy(self.run)
        if path.endswith("/actions/runs/123/jobs?per_page=100"):
            return {
                "total_count": 1,
                "jobs": [
                    {
                        "name": verifier.PRODUCTION_AUTHORIZATION_JOB,
                        "status": "completed",
                        "conclusion": "success",
                    }
                ],
            }
        if path.endswith("/actions/runs/123/artifacts?per_page=100"):
            return {"total_count": 1, "artifacts": [copy.deepcopy(self.artifact)]}
        raise AssertionError(f"unexpected API path: {path}")

    def get_bytes(self, url: str) -> bytes:
        if url != self.artifact["archive_download_url"]:
            raise AssertionError(f"unexpected archive URL: {url}")
        return self.archive


class YanGameIntegrationEvidenceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.repository = "YanqingXu/YanGameServer"
        self.yangame_sha = "a" * 40
        self.luax_sha = "b" * 40
        self.game_net_sha = "c" * 40
        self.now = dt.datetime(2026, 8, 23, 12, 0, tzinfo=dt.timezone.utc)
        self.game_file = b"compiler-free-game"
        self.service_files = {
            "bin/yangame-game": self.game_file,
            "bin/luax/gameplay/player/login.capabilities": b"profile.read\n",
            "bin/luax/gameplay/player/login.luxb.hex": b"authorized-bundle\n",
            "bin/luax/trusted_public_key.hex": b"authorized-public-key\n",
        }
        self.service_archive = self._service_archive(self.service_files)
        self.inspection_files = {
            "yangame-game.map": b"LOAD libluax_runtime.a\nOUTPUT(yangame-game)\n",
            "production-symbols.txt": b"00000000 T main\n",
            "production-dynamic-dependencies.txt": (
                b"0x0000000000000001 (NEEDED) Shared library: [libc.so.6]\n"
            ),
        }
        build_graph = {
            "schema_version": 1,
            "producer": "ninja-dependency-database",
            "target": "apps/game/yangame-game",
            "input_count": 2,
            "object_count": 1,
            "include_count": 1,
            "inputs": ["apps/game/main.cpp", "apps/game/main.cpp.o"],
            "includes": ["include/luax/Runtime.hpp"],
        }
        self.inspection_files["production-build-graph.json"] = self._json(
            build_graph
        )
        self.scan = {
            "schema_version": 2,
            "artifact": "yangame-game-service",
            "sources": {
                "yangame_server": self.yangame_sha,
                "luax": self.luax_sha,
                "game_net_core": self.game_net_sha,
            },
            "compiler_free": True,
            "lua_c_abi_free": True,
            "source_free": True,
            "archive_members_scanned": True,
            "link_map_scanned": True,
            "include_graph_scanned": True,
            "dynamic_dependencies_scanned": True,
            "symbols_scanned": True,
            "build_graph": {
                "input_count": 2,
                "object_count": 1,
                "include_count": 1,
            },
            "inspection_inputs": {
                key: {
                    "name": filename,
                    "size": len(self.inspection_files[filename]),
                    "sha256": hashlib.sha256(
                        self.inspection_files[filename]
                    ).hexdigest(),
                }
                for key, filename in verifier.PRODUCTION_INSPECTION_FILES.items()
            },
            "files": [
                {
                    "path": path,
                    "size": len(payload),
                    "sha256": hashlib.sha256(payload).hexdigest(),
                }
                for path, payload in sorted(self.service_files.items())
            ],
        }
        self.scan_bytes = self._json(self.scan)
        self.m9_report = {
            "schemaVersion": 1,
            "success": True,
            "evidenceClass": "yangame-luax-m9-scenario",
            "yangameRevision": self.yangame_sha,
            "luaxRevision": self.luax_sha,
            "gameNetCoreRevision": self.game_net_sha,
            "chain": verifier.M9_CHAIN,
            "scenarios": verifier.M9_SCENARIOS,
            "generation": {
                "activationCount": 1,
                "rollbackCount": 1,
                "oldGenerationResumeCount": 1,
            },
            "shutdown": {
                "heapLiveBytes": 0,
                "activeContinuationCount": 0,
                "continuationRetainedBytes": 0,
                "suspendedCoroutineCount": 0,
                "suspendedCoroutineBytes": 0,
                "liveStateCount": 0,
                "reloadCandidateStateCount": 0,
            },
            "effect": {
                "appliedBatchCount": 1,
                "activeBatchCount": 0,
                "activeLogicalBytes": 0,
            },
        }
        self.m9_bytes = self._json(self.m9_report)
        self.m8_generation_report = {
            "schemaVersion": 1,
            "success": True,
            "evidenceClass": "yangame-luax-m8-generation",
            "yangameRevision": self.yangame_sha,
            "luaxRevision": self.luax_sha,
            "gameNetCoreRevision": self.game_net_sha,
            "scenarios": verifier.M8_GENERATION_SCENARIOS,
            "commitLifecycle": {
                "activeEpoch": 2,
                "residentGenerationCount": 1,
                "referenceCount": 0,
                "activationCount": 1,
                "commitCount": 1,
                "rollbackCount": 0,
                "releasedGenerationCount": 1,
            },
            "rollbackLifecycle": {
                "activeEpoch": 1,
                "residentGenerationCount": 1,
                "referenceCount": 0,
                "activationCount": 1,
                "commitCount": 0,
                "rollbackCount": 1,
                "releasedGenerationCount": 1,
            },
            "shutdown": {
                "commitResidentGenerationCount": 0,
                "commitReferenceCount": 0,
                "rollbackResidentGenerationCount": 0,
                "rollbackReferenceCount": 0,
            },
        }
        self.m8_generation_bytes = self._json(self.m8_generation_report)
        self.m8_effect_replay_report = {
            "schemaVersion": 1,
            "success": True,
            "evidenceClass": "yangame-luax-m8-effect-replay",
            "yangameRevision": self.yangame_sha,
            "luaxRevision": self.luax_sha,
            "gameNetCoreRevision": self.game_net_sha,
            "scenarios": verifier.M8_EFFECT_REPLAY_SCENARIOS,
            "metrics": {
                "authoritativeCalls": 1,
                "appliedBatchCount": 1,
                "replayMockCalls": 1,
                "staleMockCalls": 0,
            },
            "shutdown": {
                "heapLiveBytes": 0,
                "activeBatchCount": 0,
                "activeLogicalBytes": 0,
            },
        }
        self.m8_effect_replay_bytes = self._json(self.m8_effect_replay_report)
        self.junit = (
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<testsuite>"
            + "".join(
                f"<testcase name=\"{name}\"/>" for name in verifier.REQUIRED_TESTS
            )
            + "</testsuite>\n"
        ).encode()
        tests = [{"name": name, "status": "passed"} for name in verifier.REQUIRED_TESTS]
        self.test_log = ("\n".join(verifier.REQUIRED_TESTS) + "\n").encode()
        self.sbom_bytes = self._json(
            {
                "bomFormat": "CycloneDX",
                "specVersion": "1.6",
                "components": [{"name": f"component-{index}"} for index in range(13)],
            }
        )
        self.dependency_manifest = b'{"dependencies":[]}\n'
        self.release_manifest = b'[release]\nversion="0.1.0-rc.1"\n'
        self.aggregate = {
            "schema_version": 1,
            "evidence_class": verifier.REQUIRED_EQUIVALENT_CLASS,
            "candidate": {
                "repository": self.repository,
                "sha": self.yangame_sha,
                "branch": "main",
                "main_head_sha": self.yangame_sha,
                "main_merge_base_sha": self.yangame_sha,
            },
            "controls": {
                "branch_protection_observed": False,
                "direct_push_prevention": False,
                "enforcement": "evidence-only-not-branch-protection",
            },
            "required_checks": [
                {
                    "id": index,
                    "name": name,
                    "conclusion": "success",
                    "url": f"https://github.com/{self.repository}/actions/runs/{index}",
                }
                for index, name in enumerate(sorted(verifier.REQUIRED_YANGAME_CHECKS), 1)
            ],
            "all_required_checks_passed": True,
        }
        self.evidence = {
            "schema_version": 2,
            "evidence_class": verifier.EVIDENCE_CLASS,
            "generated_at_utc": self.now.isoformat(),
            "workflow": {
                "name": verifier.WORKFLOW_NAME,
                "run_id": "123",
                "run_attempt": "1",
                "event_name": "workflow_dispatch",
                "git_ref": "refs/heads/main",
                "ref_protected": False,
                "remote_completion_eligible": True,
                "promotion_requires_required_equivalent_ci": True,
            },
            "sources": {
                "yangame_server": {
                    "repository": self.repository,
                    "sha": self.yangame_sha,
                    "clean": True,
                    "remote_verified": True,
                },
                "luax": {
                    "repository": "YanqingXu/luax",
                    "sha": self.luax_sha,
                    "clean": True,
                    "remote_verified": True,
                },
                "game_net_core": {
                    "repository": "YanqingXu/game-net-core",
                    "sha": self.game_net_sha,
                    "clean": True,
                    "remote_verified": True,
                },
            },
            "source_override": False,
            "cache_restore": False,
            "dependencies": {
                "component_count": 12,
                "dependency_manifest": self._descriptor(
                    "third_party_manifest.json", self.dependency_manifest
                ),
                "release_manifest": self._descriptor(
                    "release-manifest.toml", self.release_manifest
                ),
                "openssl": copy.deepcopy(verifier.EXPECTED_OPENSSL),
                "mysql": copy.deepcopy(verifier.EXPECTED_MYSQL),
            },
            "tests": tests,
            "artifacts": {
                "junit": self._descriptor("luax-ctest.xml", self.junit),
                "test_log": {
                    **self._descriptor("luax-ctest.log", self.test_log),
                    "required_tests_observed": len(verifier.REQUIRED_TESTS),
                },
                "sbom_draft": {
                    **self._descriptor(
                        "luax-exact-sha-sbom.cdx.json", self.sbom_bytes
                    ),
                    "format": "CycloneDX",
                    "spec_version": "1.6",
                    "status": "integration-rc-draft",
                },
                "production_service_scan": {
                    "name": "production-service-scan.json",
                    "size": len(self.scan_bytes),
                    "sha256": hashlib.sha256(self.scan_bytes).hexdigest(),
                    "file_count": len(self.service_files),
                    "compiler_free": True,
                    "lua_c_abi_free": True,
                    "source_free": True,
                    "archive_members_scanned": True,
                    "link_map_scanned": True,
                    "include_graph_scanned": True,
                    "dynamic_dependencies_scanned": True,
                    "symbols_scanned": True,
                    "inspection_inputs": copy.deepcopy(
                        self.scan["inspection_inputs"]
                    ),
                },
                "production_service_archive": {
                    "name": "yangame-game-service.tar.gz",
                    "size": len(self.service_archive),
                    "sha256": hashlib.sha256(self.service_archive).hexdigest(),
                },
                "m9_scenario": {
                    "name": "m9-scenario-evidence.json",
                    "size": len(self.m9_bytes),
                    "sha256": hashlib.sha256(self.m9_bytes).hexdigest(),
                    "scenario_count": len(verifier.M9_SCENARIOS),
                    "full_chain_verified": True,
                    "shutdown_zero": True,
                },
                "m8_generation": {
                    "name": "m8-generation-evidence.json",
                    "size": len(self.m8_generation_bytes),
                    "sha256": hashlib.sha256(
                        self.m8_generation_bytes
                    ).hexdigest(),
                    "scenario_count": len(verifier.M8_GENERATION_SCENARIOS),
                    "lifecycle_verified": True,
                    "shutdown_zero": True,
                },
                "m8_effect_replay": {
                    "name": "m8-effect-replay-evidence.json",
                    "size": len(self.m8_effect_replay_bytes),
                    "sha256": hashlib.sha256(
                        self.m8_effect_replay_bytes
                    ).hexdigest(),
                    "scenario_count": len(verifier.M8_EFFECT_REPLAY_SCENARIOS),
                    "side_effect_free_replay": True,
                    "shutdown_zero": True,
                },
            },
            "package": {
                "checksum_algorithm": "SHA-256",
                "checksum_manifest": "SHA256SUMS",
                "checksum_covers": sorted(verifier.BASE_PACKAGE_FILES),
                "files": [],
            },
        }
        self.signing_evidence = {
            "schema_version": 1,
            "evidence_class": verifier.SIGNING_EVIDENCE_CLASS,
            "generated_at_utc": self.now.isoformat(),
            "sources": {
                "yangame_server": self.yangame_sha,
                "luax": self.luax_sha,
                "game_net_core": self.game_net_sha,
            },
            "release_version": verifier.RELEASE_VERSION,
            "authorization": {
                "decision": "production-authorized",
                "approved_by": "release-owner",
                "independent_reviewer": "security-reviewer",
                "approved_at_utc": "2026-08-23T10:00:00Z",
                "expires_at_utc": "2026-08-30T10:00:00Z",
                "record_url": (
                    "https://github.com/YanqingXu/YanGameServer/issues/123"
                ),
            },
            "workflow": {
                "name": verifier.WORKFLOW_NAME,
                "job": verifier.PRODUCTION_AUTHORIZATION_JOB,
                "run_id": "123",
                "run_attempt": "1",
                "environment": "release",
            },
            "governance": {},
            "assets": [
                {
                    "path": path,
                    "size": len(self.service_files[path]),
                    "sha256": hashlib.sha256(self.service_files[path]).hexdigest(),
                }
                for path in verifier.SIGNING_ASSET_PATHS
            ],
            "fixture_fingerprints_rejected": True,
        }
        self.run = {
            "id": 123,
            "head_sha": self.yangame_sha,
            "name": verifier.WORKFLOW_NAME,
            "path": verifier.WORKFLOW_PATH,
            "head_branch": "main",
            "event": "workflow_dispatch",
            "status": "completed",
            "conclusion": "success",
            "repository": {"full_name": self.repository},
        }
        self.governance = {
            "schema": "luax.remote-main-identity/v1",
            "repository": self.repository,
            "candidate_sha": self.yangame_sha,
            "default_branch": "main",
            "default_branch_sha": self.yangame_sha,
            "candidate_in_default_branch": True,
            "observed_at": self.now.isoformat(),
        }

    @staticmethod
    def _json(value: object) -> bytes:
        return (json.dumps(value, sort_keys=True) + "\n").encode()

    @staticmethod
    def _descriptor(name: str, payload: bytes) -> dict[str, object]:
        return {
            "name": name,
            "size": len(payload),
            "sha256": hashlib.sha256(payload).hexdigest(),
        }

    @staticmethod
    def _service_archive(files: dict[str, bytes]) -> bytes:
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w:gz") as archive:
            for path, payload in sorted(files.items()):
                file = tarfile.TarInfo(f"./{path}")
                file.size = len(payload)
                file.mode = 0o755 if path == "bin/yangame-game" else 0o644
                archive.addfile(file, io.BytesIO(payload))
        return stream.getvalue()

    def _archive(self, evidence: dict[str, object] | None = None) -> bytes:
        selected = copy.deepcopy(self.evidence if evidence is None else evidence)
        payloads = {
            "luax-ctest.log": self.test_log,
            "luax-ctest.xml": self.junit,
            "luax-exact-sha-sbom.cdx.json": self.sbom_bytes,
            "m9-scenario-evidence.json": self.m9_bytes,
            "m8-generation-evidence.json": self.m8_generation_bytes,
            "m8-effect-replay-evidence.json": self.m8_effect_replay_bytes,
            "production-service-scan.json": self.scan_bytes,
            "release-manifest.toml": self.release_manifest,
            "third_party_manifest.json": self.dependency_manifest,
            "yangame-game-service.tar.gz": self.service_archive,
            **self.inspection_files,
        }
        selected["package"]["files"] = [
            {
                **self._descriptor(name, payloads[name]),
                "role": verifier.PACKAGE_ROLES[name],
            }
            for name in sorted(verifier.PACKAGE_ROLES)
        ]
        evidence_bytes = self._json(selected)
        payloads["luax-exact-sha-evidence.json"] = evidence_bytes
        aggregate_bytes = self._json(self.aggregate)
        signing = copy.deepcopy(self.signing_evidence)
        signing["governance"] = {
            "evidence_class": verifier.REQUIRED_EQUIVALENT_CLASS,
            "size": len(aggregate_bytes),
            "sha256": hashlib.sha256(aggregate_bytes).hexdigest(),
            "enforcement": self.aggregate["controls"]["enforcement"],
            "direct_push_prevention": self.aggregate["controls"][
                "direct_push_prevention"
            ],
        }
        checksum_bytes = "".join(
            f"{hashlib.sha256(payloads[name]).hexdigest()}  {name}\n"
            for name in sorted(verifier.BASE_PACKAGE_FILES)
        ).encode()
        payloads.update(
            {
                "SHA256SUMS": checksum_bytes,
                "required-equivalent-ci.json": aggregate_bytes,
                "signing-asset-evidence.json": self._json(signing),
            }
        )
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, mode="w", compression=zipfile.ZIP_STORED) as archive:
            for name, payload in sorted(payloads.items()):
                archive.writestr(name, payload)
        return stream.getvalue()

    def _api(
        self,
        *,
        evidence: dict[str, object] | None = None,
        run: dict[str, object] | None = None,
    ) -> FakeApi:
        archive = self._archive(evidence)
        artifact = {
            "id": 456,
            "name": (
                f"{verifier.ARTIFACT_PREFIX}-{self.yangame_sha}-{self.luax_sha}-"
                f"{self.game_net_sha}"
            ),
            "expired": False,
            "size_in_bytes": len(archive),
            "digest": "sha256:" + hashlib.sha256(archive).hexdigest(),
            "archive_download_url": (
                "https://api.github.com/repos/YanqingXu/YanGameServer/"
                "actions/artifacts/456/zip"
            ),
        }
        return FakeApi(self.run if run is None else run, artifact, archive)

    def test_normalizes_exact_private_free_main_evidence(self) -> None:
        result = verifier.verify_integration_evidence(
            self._api(),
            self.repository,
            self.yangame_sha,
            self.luax_sha,
            self.game_net_sha,
            123,
            self.governance,
            self.now,
        )
        self.assertEqual(result["evidence_class"], verifier.NORMALIZED_CLASS)
        self.assertEqual(result["workflow"]["git_ref"], "refs/heads/main")
        self.assertFalse(result["governance"]["controls"]["direct_push_prevention"])
        self.assertEqual(len(result["tests"]), len(verifier.REQUIRED_TESTS))
        self.assertEqual(
            result["production_service"]["scan"]["file_count"],
            len(self.service_files),
        )
        self.assertEqual(
            result["signing_assets"]["authorization"]["decision"],
            "production-authorized",
        )
        self.assertEqual(result["milestones"]["M9"]["status"], "verified")
        self.assertEqual(result["milestones"]["M8"]["status"], "verified")
        self.assertTrue(
            result["milestones"]["M8"]["effect_replay_report"]["descriptor"][
                "side_effect_free_replay"
            ]
        )
        self.assertEqual(
            result["milestones"]["M9"]["scenario_report"]["shutdown"][
                "heapLiveBytes"
            ],
            0,
        )

    def test_extracts_only_the_verified_production_service_archive(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "yangame-game-service.tar.gz"
            verifier.verify_integration_evidence(
                self._api(),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
                service_output=output,
            )
            self.assertEqual(self.service_archive, output.read_bytes())

    def test_rejects_non_main_completion_evidence(self) -> None:
        evidence = copy.deepcopy(self.evidence)
        evidence["workflow"]["remote_completion_eligible"] = False
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "not exact-main promotion eligible",
        ):
            verifier.verify_integration_evidence(
                self._api(evidence=evidence),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_rejects_non_main_or_failed_run(self) -> None:
        run = copy.deepcopy(self.run)
        run["head_branch"] = "feature"
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "not an exact successful main run",
        ):
            verifier.verify_integration_evidence(
                self._api(run=run),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_rejects_service_archive_not_matching_scan(self) -> None:
        self.service_archive = self._service_archive(
            {**self.service_files, "bin/yangame-game": b"tampered-game"}
        )
        evidence = copy.deepcopy(self.evidence)
        archive_descriptor = evidence["artifacts"]["production_service_archive"]
        archive_descriptor["size"] = len(self.service_archive)
        archive_descriptor["sha256"] = hashlib.sha256(
            self.service_archive
        ).hexdigest()
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "tar does not match its scan",
        ):
            verifier.verify_integration_evidence(
                self._api(evidence=evidence),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_rejects_unapproved_or_fixture_signing_assets(self) -> None:
        self.signing_evidence["authorization"]["decision"] = "candidate-only"
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "signing authorization",
        ):
            verifier.verify_integration_evidence(
                self._api(),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_rejects_signing_asset_not_bound_to_service_scan(self) -> None:
        self.signing_evidence["assets"][0]["sha256"] = "0" * 64
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "does not match the production service scan",
        ):
            verifier.verify_integration_evidence(
                self._api(),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_rejects_main_without_exact_sha_required_check(self) -> None:
        self.aggregate["required_checks"] = self.aggregate["required_checks"][:-1]
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "check set mismatch",
        ):
            verifier.verify_integration_evidence(
                self._api(),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_rejects_private_free_aggregate_claiming_protection(self) -> None:
        self.aggregate["controls"] = {
            "branch_protection_observed": True,
            "direct_push_prevention": True,
            "enforcement": "github-branch-protection",
        }
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "control truth",
        ):
            verifier.verify_integration_evidence(
                self._api(),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_rejects_m9_scenario_revision_drift(self) -> None:
        self.m9_report["luaxRevision"] = "0" * 40
        self.m9_bytes = self._json(self.m9_report)
        evidence = copy.deepcopy(self.evidence)
        descriptor = evidence["artifacts"]["m9_scenario"]
        descriptor["size"] = len(self.m9_bytes)
        descriptor["sha256"] = hashlib.sha256(self.m9_bytes).hexdigest()
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "M9 scenario identity or result mismatch",
        ):
            verifier.verify_integration_evidence(
                self._api(evidence=evidence),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_rejects_m8_generation_retained_reference(self) -> None:
        self.m8_generation_report["shutdown"]["commitReferenceCount"] = 1
        self.m8_generation_bytes = self._json(self.m8_generation_report)
        evidence = copy.deepcopy(self.evidence)
        descriptor = evidence["artifacts"]["m8_generation"]
        descriptor["size"] = len(self.m8_generation_bytes)
        descriptor["sha256"] = hashlib.sha256(
            self.m8_generation_bytes
        ).hexdigest()
        with self.assertRaisesRegex(
            verifier.IntegrationEvidenceError,
            "M8 generation identity or result mismatch",
        ):
            verifier.verify_integration_evidence(
                self._api(evidence=evidence),
                self.repository,
                self.yangame_sha,
                self.luax_sha,
                self.game_net_sha,
                123,
                self.governance,
                self.now,
            )

    def test_release_workflow_requires_cross_repository_evidence(self) -> None:
        workflow = (
            Path(__file__).resolve().parents[1]
            / ".github"
            / "workflows"
            / "release.yml"
        ).read_text(encoding="utf-8")
        for required in (
            "tools/verify_yangame_integration_evidence.py",
            "tools/verify_yangame_performance_evidence.py",
            "tools/verify_yangame_endurance_evidence.py",
            "YANGAME_INTEGRATION_EVIDENCE_TOKEN",
            "YANGAME_INTEGRATION_SHA",
            "YANGAME_INTEGRATION_RUN_ID",
            "YANGAME_PERFORMANCE_RUN_ID",
            "YANGAME_ENDURANCE_RUN_ID",
            "--luax-sha \"$LUAX_SHA\"",
            "--game-net-sha \"$GAME_NET_SHA\"",
            "--service-output build/yangame-game-service.tar.gz",
            "--yangame-integration-evidence build/yangame-integration-evidence.json",
            "--yangame-performance-evidence build/yangame-performance-evidence.json",
            "--yangame-endurance-evidence build/yangame-endurance-evidence.json",
            "--yangame-game-service build/yangame-game-service.tar.gz",
            "build/yangame-integration-evidence.json",
            "release/yangame-integration-evidence.json",
            "release/yangame-performance-evidence.json",
            "release/yangame-endurance-evidence.json",
            "release/yangame-game-service.tar.gz",
            "post_publish_verify:",
            "gh release download \"$GITHUB_REF_NAME\"",
            "redownloaded-release/yangame-integration-evidence.json",
            "redownloaded-release/yangame-performance-evidence.json",
            "redownloaded-release/yangame-endurance-evidence.json",
            "redownloaded-release/yangame-game-service.tar.gz",
        ):
            self.assertIn(required, workflow)


if __name__ == "__main__":
    unittest.main()
