#!/usr/bin/env python3
"""验证Luax 自身语言语义表及其直接证据链接。"""

from __future__ import annotations

import argparse
import pathlib
import re
import sys


ALLOWED_STATUSES = {"Supported", "Rejected", "Deferred"}
VAGUE_TERMS = ("基本支持", "大致兼容", "接近 Lua 5.1")
TABLE_HEADER = "| 语义面 | 状态 | Luax 合同 | 直接证据 |"


class VerificationError(RuntimeError):
    pass


def read_text(path: pathlib.Path) -> str:
    try:
        return path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as exc:
        raise VerificationError(f"cannot read {path}: {exc}") from exc


def parse_rows(text: str) -> list[tuple[str, str, str, str]]:
    lines = text.splitlines()
    try:
        start = lines.index(TABLE_HEADER)
    except ValueError as exc:
        raise VerificationError("Luax language semantics table header is missing") from exc

    rows: list[tuple[str, str, str, str]] = []
    for line in lines[start + 2 :]:
        if not line.startswith("|"):
            break
        cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
        if len(cells) != 4:
            raise VerificationError(f"language semantics row must have four columns: {line}")
        status_match = re.fullmatch(r"`([A-Za-z]+)`", cells[1])
        if not status_match:
            raise VerificationError(f"language semantics status must be one backticked token: {cells[1]}")
        rows.append((cells[0], status_match.group(1), cells[2], cells[3]))
    if not rows:
        raise VerificationError("Luax language semantics table has no data rows")
    return rows


def evidence_paths(evidence: str) -> list[str]:
    return [
        token
        for token in re.findall(r"`([^`]+)`", evidence)
        if token.endswith((".cpp", ".py", ".hpp"))
    ]


def verify_table(root: pathlib.Path, document: pathlib.Path) -> None:
    text = read_text(document)
    rows = parse_rows(text)
    statuses = {row[1] for row in rows}
    if statuses != ALLOWED_STATUSES:
        raise VerificationError(
            f"language semantics table status set mismatch; missing={sorted(ALLOWED_STATUSES - statuses)}, "
            f"extra={sorted(statuses - ALLOWED_STATUSES)}"
        )
    if len(rows) < 12:
        raise VerificationError(f"language semantics table is unexpectedly small: {len(rows)} rows")

    for area, status, contract, evidence in rows:
        if status not in ALLOWED_STATUSES:
            raise VerificationError(f"{area} uses unknown language semantics status {status}")
        if not contract:
            raise VerificationError(f"{area} has an empty language contract")
        paths = evidence_paths(evidence)
        if not paths:
            raise VerificationError(f"{area} has no machine-resolvable direct evidence path")
        missing = [path for path in paths if not (root / path).is_file()]
        if missing:
            raise VerificationError(f"{area} references missing evidence: {missing}")
        if status in {"Supported"} and not any(
            path.startswith("tests/contract/") and path.endswith(".cpp") for path in paths
        ):
            raise VerificationError(f"{area} {status} declaration lacks a direct executable contract")

    for term in VAGUE_TERMS:
        occurrences = text.count(term)
        if occurrences > 1:
            raise VerificationError(f"compatibility document contains an undeclared vague term: {term}")

    required_identity_tokens = (
        "`luax::currentLanguageVersion = 1`",
        "`LUX3` / version `3`",
        "`LUXB` encoding `1`, compatibility `1`",
        "`CostModelV1`",
        "10db39ea399f5ee45d0b2038fccf24af58a3db25befa6eaff7d1ac548b342745",
        "`RuntimeV1`",
        "ca3f5185c8563d10a25ec08b4b3fdf838bc7e764cfc774b5f09d09babe8dde30",
        "`CostModelV2`",
        "`StandardLibraryV2`",
        "`RuntimeV2`",
        "docs/compatibility/cost-model-v2.json",
        "docs/compatibility/standard-library-v2.json",
        "docs/compatibility/runtime-v2.json",
    )
    for token in required_identity_tokens:
        if token not in text:
            raise VerificationError(f"compatibility identity section is missing: {token}")

    language_header = read_text(root / "include/luax/Language.hpp")
    for token in ("currentLanguageVersion = 1",):
        if token not in language_header:
            raise VerificationError(f"Language.hpp does not contain frozen identity {token}")
    byte_io_header = read_text(root / "include/luax/ByteIo.hpp")
    for token in ("lux3 = 3", 'bytecodeFormatMarker = "LUX3"'):
        if token not in byte_io_header:
            raise VerificationError(f"ByteIo.hpp does not contain frozen bytecode identity {token}")


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=pathlib.Path, required=True)
    parser.add_argument(
        "--document",
        type=pathlib.Path,
        default=pathlib.Path("docs/architecture/language-semantics.md"),
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    root = args.root.resolve()
    document = args.document if args.document.is_absolute() else root / args.document
    try:
        verify_table(root, document)
    except VerificationError as exc:
        print(f"Luax language semantics verification failed: {exc}", file=sys.stderr)
        return 1
    print("Luax language semantics table and Luax language version are consistent.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
