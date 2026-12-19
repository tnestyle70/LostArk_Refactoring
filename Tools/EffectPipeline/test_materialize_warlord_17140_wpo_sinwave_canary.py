#!/usr/bin/env python3

from __future__ import annotations

import copy
import hashlib
import json
import tempfile
import unittest
from pathlib import Path

try:
    from . import materialize_warlord_17140_wpo_sinwave_canary as canary
except ImportError:
    import materialize_warlord_17140_wpo_sinwave_canary as canary


class WarlordWpoSinWaveCanaryTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 canary.read_json도 호출한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.product = canary.read_json(canary.PRODUCT)
        cls.candidate = canary.build_candidate(copy.deepcopy(cls.product))

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 canary.raw_sha256 호출 경로를 검사한다.
    def test_product_is_byte_frozen_at_56_rows(self) -> None:
        self.assertEqual(canary.raw_sha256(canary.PRODUCT), canary.PRODUCT_BYTE_SHA256)
        self.assertEqual(len(self.product["elements"]), 56)

    # unittest가 이 테스트 메서드를 실행한다. receipt['provenance']의 기댓값은 'PROJECT_RECONSTRUCTED'이다.
    def test_tracked_candidate_and_receipt_are_current(self) -> None:
        canary.run("check")
        self.assertEqual(canary.read_json(canary.CANDIDATE), self.candidate)
        receipt = canary.read_json(canary.RECEIPT)
        sealed = copy.deepcopy(receipt)
        claimed = sealed.pop("receiptSha256")
        self.assertEqual(claimed, canary.canonical_sha256(sealed))
        self.assertEqual(receipt["provenance"], "PROJECT_RECONSTRUCTED")
        self.assertFalse(receipt["admission"]["productCue"])
        self.assertFalse(receipt["admission"]["visual"])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 original.get 호출 경로를 검사한다.
    def test_only_material_execution_side_differs_from_product_rows(self) -> None:
        product_by_id = {row["id"]: row for row in self.product["elements"]}
        for row in self.candidate["elements"]:
            original = product_by_id[row["id"]]
            for key in set(original) | set(row):
                if key != "material":
                    self.assertEqual(original.get(key), row.get(key), f"{row['id']}/{key}")
            self.assertEqual(row["material"]["sourceMaterialPath"], canary.CHILD)
            self.assertEqual(row["material"]["sourceProfile"]["parentMaterialPath"], canary.PARENT)

    # unittest가 이 테스트 메서드를 실행한다. first['material']['execution']['opcode']의 기댓값은 22이다.
    def test_second_occurrence_is_data_only_packet_reuse(self) -> None:
        first, second = self.candidate["elements"]
        self.assertEqual(first["material"]["execution"], second["material"]["execution"])
        self.assertEqual(first["material"]["execution"]["opcode"], 22)
        receipt = canary.read_json(canary.RECEIPT)
        self.assertEqual(receipt["packet"]["secondOccurrenceCppChanges"], 0)
        self.assertEqual(receipt["packet"]["secondOccurrenceHlslChanges"], 0)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 canary.read_json 호출 경로를 검사한다.
    def test_only_two_proven_lanes_are_consumed(self) -> None:
        execution = self.candidate["elements"][0]["material"]["execution"]
        self.assertEqual(
            [(row["role"], row["assetId"], row["sourceChannel"])
             for row in execution["textureLanes"]],
            [
                ("alpha_mask_21_map_c", canary.THUNDER, "R"),
                ("emission_02_map_e", canary.EMISSION, "RGB"),
            ],
        )
        receipt = canary.read_json(canary.RECEIPT)
        pending = receipt["family"]["pendingEvidence"]
        self.assertEqual([row["sourceParameter"] for row in pending[:3]],
                         list(canary.PENDING_TEXTURES))
        self.assertTrue(all(row["status"] == "PENDING_EVIDENCE" for row in pending))

    # unittest가 이 테스트 메서드를 실행한다. matches[0]['payloadKind']의 기댓값은 'DIRECT_AUTHORED_DOCUMENT_V13'이다.
    def test_candidate_is_cataloged_but_has_no_product_cue(self) -> None:
        catalog = canary.read_json(canary.CATALOG)
        matches = [row for row in catalog["effects"]
                   if row["effectAssetId"] == canary.CANDIDATE_EFFECT_ID]
        self.assertEqual(len(matches), 1)
        self.assertEqual(matches[0]["payloadKind"], "DIRECT_AUTHORED_DOCUMENT_V13")
        animevents = (canary.ROOT / "Data/Animation/Authored/Warlord/Warlord.animevents").read_text(
            encoding="utf-8-sig"
        )
        self.assertNotIn(canary.CANDIDATE_EFFECT_ID, animevents)
        self.assertIn(canary.PRODUCT_EFFECT_ID, animevents)

    # unittest가 이 테스트 메서드를 실행한다. disposition['reviewState']의 기댓값은 'USER_REVIEW_PENDING'이다.
    def test_disposition_waits_for_user_review(self) -> None:
        disposition = canary.read_json(canary.RECEIPT)["disposition"]
        self.assertIsNone(disposition["carrierDisposition"])
        self.assertEqual(disposition["reviewState"], "USER_REVIEW_PENDING")
        self.assertEqual(disposition["candidateAction"], "ADD_OR_REPLACE_PENDING")
        self.assertFalse(disposition["terminalKeepReplaceAddRetireAssigned"])

    # unittest가 이 테스트 메서드를 실행한다. RuntimeError 예외를 기대하는 경로를 확인한다.
    def test_candidate_validation_rejects_carrier_child_and_packet_drift(self) -> None:
        mutations = []
        forged = copy.deepcopy(self.candidate)
        forged["elements"][0]["resources"][0]["assetId"] = "forged.wmodel"
        mutations.append(forged)
        forged = copy.deepcopy(self.candidate)
        forged["elements"][0]["material"]["sourceMaterialPath"] = "forged.child"
        mutations.append(forged)
        forged = copy.deepcopy(self.candidate)
        forged["elements"][1]["material"]["execution"]["opcode"] = 17
        mutations.append(forged)
        for mutation in mutations:
            with self.assertRaises(RuntimeError):
                canary.validate_candidate(mutation, self.product)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 canary.build_candidate 호출 경로를 검사한다.
    def test_write_is_deterministic_in_memory(self) -> None:
        rebuilt = canary.build_candidate(copy.deepcopy(self.product))
        self.assertEqual(canary.pretty_bytes(rebuilt), canary.pretty_bytes(self.candidate))
        self.assertEqual(
            hashlib.sha256(canary.pretty_bytes(rebuilt)).hexdigest(),
            hashlib.sha256(canary.pretty_bytes(self.candidate)).hexdigest(),
        )

    # unittest가 이 테스트 메서드를 실행한다. descriptor['identityNormalization']의 기댓값은 'CRLF_TO_LF'이다.
    def test_implementation_identity_normalizes_windows_newlines(self) -> None:
        path = (
            canary.ROOT
            / "Client/Bin/ShaderFiles/Shader_EffectUe3MaterialFamilies.hlsli"
        )
        payload = path.read_bytes().replace(b"\r\n", b"\n")
        descriptor = canary.descriptor(path, "test")
        self.assertEqual(descriptor["identityNormalization"], "CRLF_TO_LF")
        self.assertEqual(descriptor["byteSize"], len(payload))
        self.assertEqual(
            descriptor["sha256"], hashlib.sha256(payload).hexdigest()
        )


if __name__ == "__main__":
    unittest.main()
