from __future__ import annotations

import copy
import datetime as dt
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

import verify_rc_observation_evidence as verifier


LUAX_REPOSITORY = "YanqingXu/luax"
YANGAME_REPOSITORY = "YanqingXu/YanGameServer"
LUAX_SHA = "a" * 40
YANGAME_SHA = "b" * 40
GAME_NET_SHA = "c" * 40
TAG = "v0.1.0-rc.1"
START = dt.datetime(2026, 8, 20, tzinfo=dt.timezone.utc)
END = dt.datetime(2026, 8, 23, tzinfo=dt.timezone.utc)
NOW = dt.datetime(2026, 8, 23, 1, tzinfo=dt.timezone.utc)


def stamp(value: dt.datetime) -> str:
    return value.strftime("%Y-%m-%dT%H:%M:%SZ")


def run(
    run_id: int,
    repository: str,
    sha: str,
    path: str,
    created: dt.datetime,
    completed: dt.datetime,
    event: str = "workflow_dispatch",
) -> dict[str, object]:
    return {
        "id": run_id,
        "head_sha": sha,
        "path": path,
        "event": event,
        "status": "completed",
        "conclusion": "success",
        "created_at": stamp(created),
        "updated_at": stamp(completed),
        "repository": {"full_name": repository},
    }


class FakeApi:
    def __init__(self, responses: dict[str, dict[str, object]]) -> None:
        self.responses = responses

    def get_json(self, path: str) -> dict[str, object]:
        if path not in self.responses:
            raise AssertionError(f"unexpected API path: {path}")
        return copy.deepcopy(self.responses[path])


class ObservationEvidenceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        self.release = self.root / "release"
        self.release.mkdir()

        self.integration = {
            "schema_version": 1,
            "evidence_class": verifier.INTEGRATION_CLASS,
            "verified_at_utc": "2026-08-19T22:00:00+00:00",
            "sources": {
                "luax": {"repository": LUAX_REPOSITORY, "sha": LUAX_SHA},
                "yangame_server": {
                    "repository": YANGAME_REPOSITORY,
                    "sha": YANGAME_SHA,
                },
                "game_net_core": {
                    "repository": "YanqingXu/game-net-core",
                    "sha": GAME_NET_SHA,
                },
            },
            "workflow": {"run_id": "901"},
            "governance": {
                "candidate_sha": YANGAME_SHA,
                "required_checks": ["Luax exact-SHA / clean remote checkout"],
                "controls": {"pull_request_required": True},
                "observed_at": "2026-08-19T22:00:00+00:00",
            },
            "github_artifact": {"id": 500, "sha256": "f" * 64},
            "tests": [{"name": "yangame-luax-runtime", "status": "passed"}],
            "milestones": {
                "M7": {"status": "verified"},
                "M8": {
                    "status": "verified",
                    "generation_report": {
                        "evidence_class": "yangame-luax-m8-generation",
                        "shutdown": {
                            "commitResidentGenerationCount": 0,
                            "commitReferenceCount": 0,
                        },
                    },
                    "effect_replay_report": {
                        "evidence_class": "yangame-luax-m8-effect-replay",
                        "shutdown": {
                            "heapLiveBytes": 0,
                            "activeBatchCount": 0,
                        },
                    },
                },
                "M9": {
                    "status": "verified",
                    "scenario_report": {
                        "evidence_class": "yangame-luax-m9-scenario",
                        "shutdown": {
                            "heapLiveBytes": 0,
                            "activeContinuationCount": 0,
                        },
                    },
                },
            },
            "signing_assets": {
                "authorization": {"decision": "production-authorized"}
            },
            "production_service": {
                "archive": {"name": "yangame-game-service.tar.gz"}
            },
        }
        self.performance = {
            "schema_version": 1,
            "evidence_class": verifier.PERFORMANCE_CLASS,
            "workflow": {"run_id": 301},
            "head": {
                "luax_sha": LUAX_SHA,
                "yangame_sha": YANGAME_SHA,
                "game_net_core_sha": GAME_NET_SHA,
            },
            "metrics": {
                "language_throughput": {"passed": True},
                "host_p99": {"passed": True},
                "tcp_p99": {"passed": True},
            },
        }
        self.endurance = {
            "schema_version": 1,
            "evidence_class": verifier.ENDURANCE_CLASS,
            "workflow": {"run_id": 302},
            "sources": {
                "luax": {"repository": LUAX_REPOSITORY, "sha": LUAX_SHA},
                "yangame_server": {
                    "repository": YANGAME_REPOSITORY,
                    "sha": YANGAME_SHA,
                },
                "game_net_core": {
                    "repository": "YanqingXu/game-net-core",
                    "sha": GAME_NET_SHA,
                },
            },
            "authoritative_step_duration_seconds": 259200,
            "endurance": {
                "requested_duration_seconds": 259200,
                "actual_duration_milliseconds": 259200000,
                "checkpoint_interval_seconds": 600,
                "completed_profiles": 1000000,
                "checkpoint_count": 433,
                "initial_heap_live_bytes": 200000,
                "maximum_heap_live_bytes": 220000,
                "maximum_heap_peak_bytes": 240000,
                "final_heap_live_bytes": 200000,
                "shutdown_zero": True,
            },
        }
        self.manifest = {
            "schema": verifier.RELEASE_MANIFEST_SCHEMA,
            "repository": LUAX_REPOSITORY,
            "candidate_sha": LUAX_SHA,
            "version": "0.1.0-rc.1",
            "cross_repository_evidence": {
                "sources": {
                    "luax": {"repository": LUAX_REPOSITORY, "sha": LUAX_SHA},
                    "yangame_server": {
                        "repository": YANGAME_REPOSITORY,
                        "sha": YANGAME_SHA,
                    },
                    "game_net_core": {
                        "repository": "YanqingXu/game-net-core",
                        "sha": GAME_NET_SHA,
                    },
                },
                "runs": {"integration": 901, "performance": 902, "endurance": 903},
                "artifacts": {},
            },
        }

        self.integration_path = self.root / "integration.json"
        self.performance_path = self.root / "performance.json"
        self.endurance_path = self.root / "endurance.json"
        self._write_inputs()
        self._write_release()

        luax_prefix = f"/repos/YanqingXu/luax/actions/runs/"
        self.luax_responses = {
            f"{luax_prefix}100": run(
                100,
                LUAX_REPOSITORY,
                LUAX_SHA,
                verifier.RELEASE_WORKFLOW_PATH,
                START - dt.timedelta(hours=2),
                START - dt.timedelta(hours=1),
                "push",
            ),
            f"{luax_prefix}201": run(
                201,
                LUAX_REPOSITORY,
                LUAX_SHA,
                verifier.NIGHTLY_WORKFLOW_PATH,
                START + dt.timedelta(hours=1),
                START + dt.timedelta(hours=2),
                "schedule",
            ),
            f"{luax_prefix}202": run(
                202,
                LUAX_REPOSITORY,
                LUAX_SHA,
                verifier.NIGHTLY_WORKFLOW_PATH,
                START + dt.timedelta(hours=25),
                START + dt.timedelta(hours=26),
                "schedule",
            ),
            f"{luax_prefix}203": run(
                203,
                LUAX_REPOSITORY,
                LUAX_SHA,
                verifier.NIGHTLY_WORKFLOW_PATH,
                START + dt.timedelta(hours=49),
                START + dt.timedelta(hours=50),
                "schedule",
            ),
        }
        self.yangame_responses = {
            "/repos/YanqingXu/YanGameServer/actions/runs/301": run(
                301,
                YANGAME_REPOSITORY,
                YANGAME_SHA,
                verifier.PERFORMANCE_WORKFLOW_PATH,
                START + dt.timedelta(hours=52),
                START + dt.timedelta(hours=53),
            ),
            "/repos/YanqingXu/YanGameServer/actions/runs/302": run(
                302,
                YANGAME_REPOSITORY,
                YANGAME_SHA,
                verifier.ENDURANCE_WORKFLOW_PATH,
                START,
                END,
            ),
        }
        self._refresh_release_api()

    def tearDown(self) -> None:
        self.temporary.cleanup()

    def _json_bytes(self, value: object) -> bytes:
        return (json.dumps(value, sort_keys=True) + "\n").encode()

    def _write_inputs(self) -> None:
        self.integration_path.write_bytes(self._json_bytes(self.integration))
        self.performance_path.write_bytes(self._json_bytes(self.performance))
        self.endurance_path.write_bytes(self._json_bytes(self.endurance))

    def _write_release(self) -> None:
        for child in self.release.iterdir():
            child.unlink()
        (self.release / "release-evidence.json").write_bytes(
            self._json_bytes(self.manifest)
        )
        (self.release / "yangame-integration-evidence.json").write_bytes(
            self._json_bytes(self.integration)
        )
        (self.release / "yangame-game-service.tar.gz").write_bytes(b"service")
        entries = []
        for path in sorted(self.release.iterdir(), key=lambda item: item.name):
            entries.append(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}")
        (self.release / "SHA256SUMS").write_text("\n".join(entries) + "\n")

    def _refresh_release_api(self) -> None:
        self.luax_responses[
            "/repos/YanqingXu/luax/releases/tags/v0.1.0-rc.1"
        ] = {
            "tag_name": TAG,
            "draft": False,
            "prerelease": True,
            "published_at": stamp(START - dt.timedelta(hours=1)),
            "assets": [
                {"name": path.name, "size": path.stat().st_size}
                for path in sorted(self.release.iterdir(), key=lambda item: item.name)
            ],
        }

    def _attestation(self) -> str:
        return json.dumps(
            {
                "schema": verifier.ATTESTATION_SCHEMA,
                "repository": LUAX_REPOSITORY,
                "candidate_sha": LUAX_SHA,
                "yangame_sha": YANGAME_SHA,
                "game_net_core_sha": GAME_NET_SHA,
                "tag": TAG,
                "version": "0.1.0-rc.1",
                "window_started_at_utc": stamp(START),
                "window_ended_at_utc": stamp(END),
                "decision": "accepted",
                "approved_by": "release-owner",
                "independent_reviewer": "operations-reviewer",
                "approved_at_utc": stamp(END + dt.timedelta(minutes=30)),
                "defects": {
                    "p0_opened": 0,
                    "p1_opened": 0,
                    "safety_boundary_regressions": 0,
                    "silent_corruption_events": 0,
                    "record_url": "https://github.com/YanqingXu/luax/issues/100",
                },
                "rollback": {
                    "performed": True,
                    "performed_at_utc": stamp(START + dt.timedelta(hours=48)),
                    "target": "previous-verified-service-artifact",
                    "record_url": "https://github.com/YanqingXu/luax/issues/101",
                },
                "slo_input": {
                    "ready_for_v1_review": True,
                    "metrics_record_url": "https://github.com/YanqingXu/luax/issues/102",
                },
            },
            separators=(",", ":"),
            sort_keys=True,
        )

    def _verify(self, attestation: str | None = None) -> dict[str, object]:
        return verifier.verify_observation_evidence(
            luax_api=FakeApi(self.luax_responses),
            yangame_api=FakeApi(self.yangame_responses),
            release_directory=self.release,
            integration_path=self.integration_path,
            performance_path=self.performance_path,
            endurance_path=self.endurance_path,
            repository=LUAX_REPOSITORY,
            yangame_repository=YANGAME_REPOSITORY,
            candidate_sha=LUAX_SHA,
            yangame_sha=YANGAME_SHA,
            tag=TAG,
            release_run_id=100,
            nightly_run_ids=[201, 202, 203],
            attestation_json=attestation or self._attestation(),
            now=NOW,
        )

    def test_accepts_exact_post_release_observation(self) -> None:
        evidence = self._verify()
        self.assertEqual(evidence["evidence_class"], verifier.EVIDENCE_CLASS)
        self.assertEqual(evidence["window"]["duration_seconds"], 259200)
        self.assertEqual(len(evidence["runs"]["nightly"]), 3)
        self.assertTrue(evidence["resources"]["shutdown_zero"])

    def test_accepts_only_volatile_integration_reverification_drift(self) -> None:
        self.integration["verified_at_utc"] = "2026-08-23T00:30:00+00:00"
        self.integration["governance"]["observed_at"] = "2026-08-23T00:30:00+00:00"
        self._write_inputs()
        evidence = self._verify()
        self.assertEqual(evidence["decision"], "accepted")

    def test_rejects_window_shorter_than_three_days(self) -> None:
        value = json.loads(self._attestation())
        value["window_ended_at_utc"] = stamp(END - dt.timedelta(seconds=1))
        with self.assertRaisesRegex(verifier.ObservationError, "duration"):
            self._verify(json.dumps(value, separators=(",", ":")))

    def test_rejects_p1_defect(self) -> None:
        value = json.loads(self._attestation())
        value["defects"]["p1_opened"] = 1
        with self.assertRaisesRegex(verifier.ObservationError, "release-blocking"):
            self._verify(json.dumps(value, separators=(",", ":")))

    def test_rejects_missing_independent_approval(self) -> None:
        value = json.loads(self._attestation())
        value["independent_reviewer"] = value["approved_by"]
        with self.assertRaisesRegex(verifier.ObservationError, "approval"):
            self._verify(json.dumps(value, separators=(",", ":")))

    def test_rejects_nightly_gap(self) -> None:
        self.luax_responses[
            "/repos/YanqingXu/luax/actions/runs/202"
        ]["created_at"] = stamp(START + dt.timedelta(hours=40))
        self.luax_responses[
            "/repos/YanqingXu/luax/actions/runs/202"
        ]["updated_at"] = stamp(START + dt.timedelta(hours=41))
        with self.assertRaisesRegex(verifier.ObservationError, "nightly coverage"):
            self._verify()

    def test_rejects_resource_growth(self) -> None:
        self.endurance["endurance"]["final_heap_live_bytes"] = 200001
        self._write_inputs()
        with self.assertRaisesRegex(verifier.ObservationError, "stable resources"):
            self._verify()

    def test_rejects_cross_repository_revision_drift(self) -> None:
        self.performance["head"]["game_net_core_sha"] = "d" * 40
        self._write_inputs()
        with self.assertRaisesRegex(verifier.ObservationError, "revision"):
            self._verify()

    def test_rejects_release_asset_mutation(self) -> None:
        (self.release / "yangame-game-service.tar.gz").write_bytes(b"tampered")
        with self.assertRaisesRegex(verifier.ObservationError, "checksum"):
            self._verify()

    def test_rejects_non_regular_release_entry(self) -> None:
        (self.release / "unexpected-directory").mkdir()
        with self.assertRaisesRegex(verifier.ObservationError, "non-regular"):
            self._verify()

    def test_observation_workflow_is_protected_and_fail_closed(self) -> None:
        workflow = (
            Path(__file__).resolve().parents[1]
            / ".github"
            / "workflows"
            / "rc-observation.yml"
        ).read_text(encoding="utf-8")
        for required in (
            "name: RC three-day observation evidence",
            "environment: release",
            "LUA_RC_OBSERVATION_ATTESTATION",
            "YANGAME_INTEGRATION_EVIDENCE_TOKEN",
            "tools/verify_release_tag.py",
            "gh release download",
            "sha256sum --check --strict SHA256SUMS",
            "tools/verify_yangame_integration_evidence.py",
            "tools/verify_yangame_performance_evidence.py",
            "tools/verify_yangame_endurance_evidence.py",
            "tools/verify_rc_observation_evidence.py",
            "rc-observation-evidence-",
        ):
            self.assertIn(required, workflow)


if __name__ == "__main__":
    unittest.main()
