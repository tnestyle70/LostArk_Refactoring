#!/usr/bin/env python3

from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

from build_class_skill_effect_inventory import build_inventory


class ClassSkillEffectInventoryTests(unittest.TestCase):
    # 대표 호출 위치 · ClassSkillEffectInventoryTests.test_duplicate_skill_fails
    # bindings 경로에 텍스트를 기록한다.
    def write_inputs(self, root: Path, *, duplicate: bool = False) -> tuple[Path, Path]:
        bindings = root / "bindings.json"
        animnotify = root / "source.animnotify"
        rows = [
            {"skillId": 10, "clips": ["clip_a", "clip_b"]},
            {"skillId": 10 if duplicate else 20, "clips": ["clip_c"]},
        ]
        bindings.write_text(
            json.dumps(
                {
                    "animationAssetId": "Test",
                    "characterClass": "TEST",
                    "bindings": rows,
                }
            ),
            encoding="utf-8",
        )
        animnotify.write_text(
            '\n'.join(
                [
                    '"clip_a" skill=10 len=1.0000 name="A"',
                    '  n t=0.2500 d=0.0000 kind=EFFECT src=PlayParticleEffect asset="FX_A.Par_A" label="" win=NONE',
                    '"clip_b" skill=10 len=2.0000 name="B"',
                    '  n t=0.5000 d=0.1000 kind=EFFECT src=TrailGhostEffect asset="" label="" win=NONE',
                    '"clip_c" skill=20 len=0.5000 name="C"',
                    '  n t=0.1000 d=0.2000 kind=SHAKE src=ViewShake asset="" label="" win=NONE',
                ]
            ) + '\n',
            encoding="utf-8",
        )
        return bindings, animnotify

    # unittest가 이 테스트 메서드를 실행한다. 2와 result['summary']['skillCount']의 일치를 확인한다.
    def test_builds_global_timeline_and_exact_package_inventory(self) -> None:
        with tempfile.TemporaryDirectory() as raw_root:
            bindings, animnotify = self.write_inputs(Path(raw_root))
            result = build_inventory(bindings, animnotify)

        self.assertEqual(2, result["summary"]["skillCount"])
        self.assertEqual(["FX_A"], result["logicalPackages"])
        self.assertEqual(["FX_A.Par_A"], result["particleSystems"])
        self.assertEqual(3.0, result["skills"][0]["durationSeconds"])
        self.assertEqual(
            "UNSUPPORTED_SOURCE_NOTIFY",
            result["skills"][0]["sourceEvents"][1]["extractionStatus"],
        )
        self.assertFalse(result["ownership"]["reconstructCombinedMeshAsEffectElement"])

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_missing_bound_clip_fails(self) -> None:
        with tempfile.TemporaryDirectory() as raw_root:
            bindings, animnotify = self.write_inputs(Path(raw_root))
            document = json.loads(bindings.read_text(encoding="utf-8"))
            document["bindings"][0]["clips"] = ["absent"]
            bindings.write_text(json.dumps(document), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "absent from animnotify"):
                build_inventory(bindings, animnotify)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_duplicate_skill_fails(self) -> None:
        with tempfile.TemporaryDirectory() as raw_root:
            bindings, animnotify = self.write_inputs(Path(raw_root), duplicate=True)
            with self.assertRaisesRegex(ValueError, "duplicate skillId"):
                build_inventory(bindings, animnotify)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 bindings.read_text 호출 경로를 검사한다.
    def test_combo_stage_binding_is_admitted_in_stage_order(self) -> None:
        with tempfile.TemporaryDirectory() as raw_root:
            root = Path(raw_root)
            bindings, animnotify = self.write_inputs(root)
            document = json.loads(bindings.read_text(encoding="utf-8"))
            document["bindings"][0]["clips"] = [
                ["clip_a"],
                [{"clip": "clip_b", "playRate": 1.1}],
            ]
            bindings.write_text(json.dumps(document), encoding="utf-8")

            result = build_inventory(bindings, animnotify)

        self.assertEqual(3.0, result["skills"][0]["durationSeconds"])
        self.assertEqual(
            ["clip_a", "clip_b"],
            [row["clip"] for row in result["skills"][0]["clips"]],
        )


if __name__ == "__main__":
    unittest.main()
