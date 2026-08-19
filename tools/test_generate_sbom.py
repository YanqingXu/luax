#!/usr/bin/env python3
"""Contract test for the repository SPDX generator."""

from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path


def main() -> int:
    script = Path(__file__).with_name("generate_sbom.py")
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary) / "package"
        root.mkdir()
        (root / "include").mkdir()
        (root / "include" / "lua.h").write_text("/* fixture */\n", encoding="utf-8")
        (root / "LICENSE").write_text("MIT\n", encoding="utf-8")
        output = Path(temporary) / "fixture.spdx.json"
        subprocess.run(
            [
                sys.executable,
                str(script),
                "--root",
                str(root),
                "--output",
                str(output),
                "--name",
                "lua-cpp-fixture",
                "--version",
                "0.1.0-rc.1",
                "--commit",
                "0123456789abcdef",
            ],
            check=True,
        )
        payload = json.loads(output.read_text(encoding="utf-8"))
        assert payload["spdxVersion"] == "SPDX-2.3"
        assert payload["dataLicense"] == "CC0-1.0"
        assert len(payload["packages"]) == 2
        packages = {package["SPDXID"]: package for package in payload["packages"]}
        assert packages["SPDXRef-Package-Luax"]["licenseDeclared"] == "MIT"
        assert packages["SPDXRef-Package-Monocypher"]["versionInfo"] == "4.0.3"
        assert packages["SPDXRef-Package-Monocypher"]["licenseConcluded"] == "BSD-2-Clause"
        assert packages["SPDXRef-Package-Monocypher"]["licenseDeclared"] == "BSD-2-Clause OR CC0-1.0"
        assert len(payload["files"]) == 2
        for entry in payload["files"]:
            relative = entry["fileName"].removeprefix("./")
            expected = hashlib.sha256((root / relative).read_bytes()).hexdigest()
            assert entry["checksums"] == [{"algorithm": "SHA256", "checksumValue": expected}]
        file_sha1_values = sorted(
            hashlib.sha1(path.read_bytes(), usedforsecurity=False).hexdigest()
            for path in root.rglob("*")
            if path.is_file()
        )
        expected_verification = hashlib.sha1(
            "".join(file_sha1_values).encode("ascii"),
            usedforsecurity=False,
        ).hexdigest()
        assert packages["SPDXRef-Package-Luax"]["packageVerificationCode"] == {
            "packageVerificationCodeValue": expected_verification
        }
        contains = [
            relationship
            for relationship in payload["relationships"]
            if relationship["relationshipType"] == "CONTAINS"
        ]
        assert len(contains) == 2
        depends = [
            relationship
            for relationship in payload["relationships"]
            if relationship["relationshipType"] == "DEPENDS_ON"
        ]
        assert depends == [{
            "spdxElementId": "SPDXRef-Package-Luax",
            "relationshipType": "DEPENDS_ON",
            "relatedSpdxElement": "SPDXRef-Package-Monocypher",
        }]
    print("SPDX SBOM generator contract passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
