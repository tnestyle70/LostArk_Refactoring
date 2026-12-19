#!/usr/bin/env python3
"""Regression tests for family occurrence promotion."""

from __future__ import annotations

try:
    from Tools.EffectPipeline.effect_authoring_paths import glob_effect_paths
except ModuleNotFoundError:
    from effect_authoring_paths import glob_effect_paths

import importlib.util
import unittest
from pathlib import Path

SCRIPT_PATH = Path(__file__).resolve().with_name(
    "promote_effect_family_occurrences.py")
SPEC = importlib.util.spec_from_file_location(
    "promote_effect_family_occurrences", SCRIPT_PATH)
assert SPEC is not None and SPEC.loader is not None
promoter = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(promoter)

PARENT = "fx_mastermaterial.fx_mm.fx_mm_simple_01_ad"
TARGET = "effect.ue3.simple-01.v1"


# 대표 호출 위치 · PromotionRuleTests.test_other_parent_is_refused
# overrides에서 해당 원소를 꺼낸다.
def element(**overrides):
    base = {
        "id": "e0",
        "visible": True,
        "resources": [{"slotId": "base", "assetId": "Effect/x.dds"}],
        "material": {
            "renderProfile": "additive_one_sided_depth_read",
            "sourceProfile": {
                "enabled": True,
                "parentMaterialPath": PARENT,
                "runtimeShaderProfileId": promoter.GROUPED_PROFILE,
            },
        },
    }
    material = overrides.pop("material", None)
    base.update(overrides)
    if material:
        base["material"].update(material)
    return base


# 대표 호출 위치 · PromotionRuleTests.test_other_parent_is_refused
# candidate 인자를 promoter.evaluate에 전달하고 그 결과를 반환한다.
def evaluate(candidate, **kwargs):
    return promoter.evaluate(
        candidate, PARENT,
        kwargs.get("carriers", {"sprite"}),
        kwargs.get("roleSets", {("base",)}),
        kwargs.get("renderProfiles", {"additive_one_sided_depth_read"}),
        TARGET)


class PromotionRuleTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. ok의 참인 값을 기대한다.
    def test_matching_grouped_occurrence_promotes(self) -> None:
        ok, reasons = evaluate(element())
        self.assertTrue(ok)
        self.assertEqual(reasons, [])

    # unittest가 이 테스트 메서드를 실행한다. ok의 거짓 값을 기대한다.
    def test_existing_typed_profile_is_never_overwritten(self) -> None:
        # Authored work. Promoting over it would silently revert a decision.
        ok, reasons = evaluate(element(material={"sourceProfile": {
            "enabled": True, "parentMaterialPath": PARENT,
            "runtimeShaderProfileId": "effect.ue3.slice.v1"}}))
        self.assertFalse(ok)
        self.assertIn(
            "NON_GROUPED_CURRENT_PROFILE:effect.ue3.slice.v1", reasons)

    # unittest가 이 테스트 메서드를 실행한다. reasons에서 'ALREADY_PROMOTED'의 존재를 확인한다.
    def test_already_promoted_is_not_rewritten(self) -> None:
        ok, reasons = evaluate(element(material={"sourceProfile": {
            "enabled": True, "parentMaterialPath": PARENT,
            "runtimeShaderProfileId": TARGET}}))
        self.assertFalse(ok)
        self.assertIn("ALREADY_PROMOTED", reasons)

    # unittest가 이 테스트 메서드를 실행한다. ok의 거짓 값을 기대한다.
    def test_mesh_carrier_is_refused_for_a_sprite_only_family(self) -> None:
        ok, reasons = evaluate(element(resources=[
            {"slotId": "base"}, {"slotId": promoter.MESH_SLOT}]))
        self.assertFalse(ok)
        self.assertIn("CARRIER_NOT_ALLOWED:mesh", reasons)

    # unittest가 이 테스트 메서드를 실행한다. ok의 거짓 값을 기대한다.
    def test_extra_bound_slot_is_refused(self) -> None:
        ok, reasons = evaluate(element(resources=[
            {"slotId": "base"}, {"slotId": "mask"}]))
        self.assertFalse(ok)
        self.assertIn("ROLE_SET_NOT_ALLOWED:base+mask", reasons)

    # unittest가 이 테스트 메서드를 실행한다. ok의 거짓 값을 기대한다.
    def test_unlisted_render_profile_is_refused(self) -> None:
        ok, reasons = evaluate(element(material={
            "renderProfile": "alpha_one_sided_depth_read"}))
        self.assertFalse(ok)
        self.assertIn(
            "RENDER_PROFILE_NOT_ALLOWED:alpha_one_sided_depth_read", reasons)

    # unittest가 이 테스트 메서드를 실행한다. reasons에서 'EXECUTION_PACKET_OWNS_THIS_ELEMENT'의 존재를 확인한다.
    def test_execution_packet_owner_is_left_alone(self) -> None:
        ok, reasons = evaluate(element(material={
            "execution": {"enabled": True, "opcode": 15}}))
        self.assertFalse(ok)
        self.assertIn("EXECUTION_PACKET_OWNS_THIS_ELEMENT", reasons)

    # unittest가 이 테스트 메서드를 실행한다. reasons에서 'SOURCE_PROFILE_DISABLED'의 존재를 확인한다.
    def test_disabled_source_profile_is_refused(self) -> None:
        ok, reasons = evaluate(element(material={"sourceProfile": {
            "enabled": False, "parentMaterialPath": PARENT,
            "runtimeShaderProfileId": promoter.GROUPED_PROFILE}}))
        self.assertFalse(ok)
        self.assertIn("SOURCE_PROFILE_DISABLED", reasons)

    # unittest가 이 테스트 메서드를 실행한다. reasons에서 'PARENT_MISMATCH'의 존재를 확인한다.
    def test_other_parent_is_refused(self) -> None:
        ok, reasons = evaluate(element(material={"sourceProfile": {
            "enabled": True, "parentMaterialPath": "fx_m.other_01_tr",
            "runtimeShaderProfileId": promoter.GROUPED_PROFILE}}))
        self.assertFalse(ok)
        self.assertIn("PARENT_MISMATCH", reasons)


class CorpusReportTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 promoter.collect도 호출한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.result = promoter.collect(
            PARENT, TARGET, {"sprite"}, {("base",)},
            {"additive_one_sided_depth_read",
             "additive_two_sided_depth_read"}, set())

    # unittest가 이 테스트 메서드를 실행한다. row['reasons']의 참인 값을 기대한다.
    def test_every_occurrence_is_either_promoted_or_explained(self) -> None:
        for row in self.result["skip"]:
            self.assertTrue(
                row["reasons"], f"unexplained skip: {row['elementId']}")

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.read_bytes 호출 경로를 검사한다.
    def test_report_is_read_only(self) -> None:
        before = {
            path: path.read_bytes()
            for path in glob_effect_paths(promoter.AUTHORED_DIRECTORY, '*.effect.json')
        }
        promoter.collect(
            PARENT, TARGET, {"sprite"}, {("base",)},
            {"additive_one_sided_depth_read"}, set())
        for path, payload in before.items():
            self.assertEqual(
                path.read_bytes(), payload, f"report mutated {path.name}")

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 promoter.collect 호출 경로를 검사한다.
    def test_exclusion_removes_a_document_from_promotion(self) -> None:
        promoted = {row["effectAssetId"] for row in self.result["promote"]}
        self.assertTrue(promoted)
        victim = sorted(promoted)[0]
        guarded = promoter.collect(
            PARENT, TARGET, {"sprite"}, {("base",)},
            {"additive_one_sided_depth_read",
             "additive_two_sided_depth_read"}, {victim})
        self.assertNotIn(
            victim, {row["effectAssetId"] for row in guarded["promote"]})
        excluded = [row for row in guarded["skip"]
                    if row["effectAssetId"] == victim]
        self.assertTrue(excluded)
        for row in excluded:
            self.assertIn("EXCLUDED_BY_REQUEST", row["reasons"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
