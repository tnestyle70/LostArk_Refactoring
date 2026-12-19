#!/usr/bin/env python3
"""Tests for reviewed Valtan source-family machine proof sealing."""

from __future__ import annotations

from copy import deepcopy
import json
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import sys
import tempfile
import unittest

import build_valtan_reviewed_source_family_drawable_proof as sut
import validate_boss_pattern_effects as schema_validator


SOURCE_ROOT = Path(__file__).resolve().parents[2]
SCRIPT_PATH = Path(__file__).with_name(
    "build_valtan_reviewed_source_family_drawable_proof.py"
)
PROOF_SCHEMA_PATH = Path(__file__).parent / "Schemas" / (
    "lostark.valtan-reviewed-source-family-drawable-proof.schema.json"
)


# 대표 호출 위치 · RepositoryFixture.__init__ (value에 self.sweep 전달)
# path 경로에 텍스트를 기록한다.
def _write_json(path: Path, value: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n",
        encoding="utf-8",
        newline="\n",
    )


class RepositoryFixture:
    # RepositoryFixture 인스턴스 생성 시 Python이 호출한다. source_receipt_path 경로에서 텍스트를 읽어 입력으로 사용한다.
    def __init__(self) -> None:
        self._temporary = tempfile.TemporaryDirectory(
            prefix="valtan-reviewed-proof-test."
        )
        self.root = Path(self._temporary.name)
        self.resource_root = self.root / "Client" / "Bin" / "Resources"
        self.resource_root.mkdir(parents=True)
        self.receipt_relative = sut.DEFAULT_CANDIDATE_RECEIPT
        self.sweep_relative = sut.DEFAULT_DRAWABLE_SWEEP
        self.proof_relative = sut.DEFAULT_DRAWABLE_PROOF
        source_receipt_path = SOURCE_ROOT.joinpath(*self.receipt_relative.parts)
        self.receipt = json.loads(source_receipt_path.read_text(encoding="utf-8"))
        self.candidates = list(self.receipt["documents"])
        receipt_path = self.root.joinpath(*self.receipt_relative.parts)
        receipt_path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source_receipt_path, receipt_path)
        for candidate in self.candidates:
            relative = PurePosixPath(candidate["candidateDocumentPath"])
            source = SOURCE_ROOT.joinpath(*relative.parts)
            target = self.root.joinpath(*relative.parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)
        self.sweep = self._build_sweep()
        _write_json(self.root.joinpath(*self.sweep_relative.parts), self.sweep)

    # 테스트가 소유한 임시 디렉터리를 정리한다.
    # 정적 호출 미확정 · 조사한 Python 본문에서 이 정의로 해소되는 호출 식이나 함수 참조를 확인하지 못했다.
    def close(self) -> None:
        self._temporary.cleanup()

    # 호출 위치 · RepositoryFixture.__init__
    # path 경로에서 텍스트를 읽어 입력으로 사용한다.
    def _build_sweep(self) -> dict:
        documents = []
        for candidate in self.candidates:
            relative = PurePosixPath(candidate["candidateDocumentPath"])
            path = self.root.joinpath(*relative.parts).resolve()
            document = json.loads(path.read_text(encoding="utf-8"))
            elements = [
                {
                    "elementId": element["id"],
                    "disposition": "DRAWABLE_PROOF_PASS",
                    "preparedSamples": 2,
                    "attemptedSamples": 2,
                    "submittedDraws": 2,
                    "suppressedDraws": 0,
                    "failedDraws": 0,
                    "committedDraws": 2,
                }
                for element in document["elements"]
            ]
            documents.append(
                {
                    "documentPath": path.as_posix(),
                    "effectAssetId": candidate["effectAssetId"],
                    "durationSeconds": 1.0,
                    "sampleCount": 2,
                    "visibleElementCount": len(elements),
                    "preparedElementCount": len(elements),
                    "drawnElementCount": len(elements),
                    "disposition": "DRAWABLE_PROOF_PASS",
                    "elements": elements,
                }
            )
        return {
            "schema": sut.SWEEP_SCHEMA,
            "formatVersion": 1,
            "resourceRoot": self.resource_root.resolve().as_posix(),
            "sampleRateHz": 60,
            "documents": documents,
        }

    # 테스트 루트에 sweep 입력 JSON을 작성한다.
    # 정적 호출 미확정 · 조사한 Python 본문에서 이 정의로 해소되는 호출 식이나 함수 참조를 확인하지 못했다.
    def write_sweep(self, value: dict) -> None:
        _write_json(self.root.joinpath(*self.sweep_relative.parts), value)

    # sut.build_drawable_proof에 넘긴 결과를 호출자에게 반환한다.
    # 정적 호출 미확정 · 조사한 Python 본문에서 이 정의로 해소되는 호출 식이나 함수 참조를 확인하지 못했다.
    def build(self) -> dict:
        return sut.build_drawable_proof(
            self.root,
            candidate_receipt=self.receipt_relative,
            drawable_sweep=self.sweep_relative,
            expected_resource_root=self.resource_root,
        )


class ValtanReviewedSourceFamilyDrawableProofTests(unittest.TestCase):
    # 대표 호출 위치 · ValtanReviewedSourceFamilyDrawableProofTests.test_write_and_check_are_deterministic
    # 검토된 발탄 원본 계열의 그리기 증거를 시험할 임시 저장소를 만들고 테스트 종료 시 정리를 등록한다.
    def make_fixture(self) -> RepositoryFixture:
        fixture = RepositoryFixture()
        self.addCleanup(fixture.close)
        return fixture

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 fixture.build 호출 경로를 검사한다.
    def test_build_binds_exact_36_documents_and_all_279_elements(self) -> None:
        fixture = self.make_fixture()
        proof = fixture.build()
        self.assertEqual(36, len(proof["targets"]))
        self.assertEqual(
            279, sum(len(target["elements"]) for target in proof["targets"])
        )
        self.assertEqual(
            [row["effectAssetId"] for row in fixture.candidates],
            [row["effectAssetId"] for row in proof["targets"]],
        )
        for candidate, target in zip(
            fixture.candidates, proof["targets"], strict=True
        ):
            self.assertEqual(
                candidate["candidateDocumentSha256"],
                target["candidateDocumentSha256"],
            )
            self.assertTrue(
                all(row["failedDraws"] == 0 for row in target["elements"])
            )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 proof_path.read_bytes 호출 경로를 검사한다.
    def test_write_and_check_are_deterministic(self) -> None:
        fixture = self.make_fixture()
        base = [
            sys.executable,
            str(SCRIPT_PATH),
            "--repo-root",
            str(fixture.root),
            "--expected-resource-root",
            str(fixture.resource_root),
        ]
        written = subprocess.run(
            [*base, "--write"], capture_output=True, text=True, check=False
        )
        self.assertEqual(0, written.returncode, written.stderr)
        proof_path = fixture.root.joinpath(*fixture.proof_relative.parts)
        first = proof_path.read_bytes()
        checked = subprocess.run(
            [*base, "--check"], capture_output=True, text=True, check=False
        )
        self.assertEqual(0, checked.returncode, checked.stderr)
        rewritten = subprocess.run(
            [*base, "--write"], capture_output=True, text=True, check=False
        )
        self.assertEqual(0, rewritten.returncode, rewritten.stderr)
        self.assertEqual(first, proof_path.read_bytes())

    # unittest가 이 테스트 메서드를 실행한다. sut.DrawableProofError 예외를 기대하는 경로를 확인한다.
    def test_wrong_path_counter_or_resource_root_fails_closed(self) -> None:
        fixture = self.make_fixture()
        bad_path = deepcopy(fixture.sweep)
        bad_path["documents"][0]["documentPath"] = bad_path["documents"][1][
            "documentPath"
        ]
        fixture.write_sweep(bad_path)
        with self.assertRaises(sut.DrawableProofError):
            fixture.build()

        fixture.write_sweep(fixture.sweep)
        bad_counter = deepcopy(fixture.sweep)
        bad_counter["documents"][0]["elements"][0]["failedDraws"] = 1
        fixture.write_sweep(bad_counter)
        with self.assertRaises(sut.DrawableProofError):
            fixture.build()

        fixture.write_sweep(fixture.sweep)
        wrong_root = fixture.root / "wrong-resources"
        wrong_root.mkdir()
        with self.assertRaises(sut.DrawableProofError):
            sut.build_drawable_proof(
                fixture.root,
                candidate_receipt=fixture.receipt_relative,
                drawable_sweep=fixture.sweep_relative,
                expected_resource_root=wrong_root,
            )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 PROOF_SCHEMA_PATH.read_text 호출 경로를 검사한다.
    def test_proof_validates_against_strict_schema(self) -> None:
        fixture = self.make_fixture()
        schema = json.loads(PROOF_SCHEMA_PATH.read_text(encoding="utf-8"))
        schema_validator.validate_schema_instance(fixture.build(), schema)
        self.assertFalse(schema["additionalProperties"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
