import copy
import json
from pathlib import Path
import unittest

from Tools.KoukuSaydonPipeline import project_kouku_saydon_composition as subject


class DiceDurationReuseTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 json.loads도 호출한다.
    @classmethod
    def setUpClass(cls):
        cls.source = json.loads((subject.REPOSITORY_ROOT / subject.SOURCE_PATH).read_text(encoding="utf-8-sig"))

    # 대표 호출 위치 · DiceDurationReuseTests.test_unrelated_result_values_are_still_rejected
    # document, pattern, logic, box 값을 이 순서의 튜플로 돌려준다.
    def candidate(self):
        document = copy.deepcopy(self.source)
        definitions = {row["logicId"]: row for row in document["logics"]}
        logic = copy.deepcopy(definitions["koukusaydon.g1.logic.86"])
        for key in subject.PURSUIT_VALUE_KEYS:
            if key in definitions["koukusaydon.g1.logic.73"]:
                logic[key] = copy.deepcopy(definitions["koukusaydon.g1.logic.73"][key])
        logic["logicId"] = f"koukusaydon.g1.logic.{document['nextLogicOrdinal']}"
        document["nextLogicOrdinal"] += 1
        document["logics"].append(logic)
        pattern_id = "KOUKUSAYDON_G1_PATTERN_900001"
        box = dict(occurrenceId=pattern_id + ".logic.1", logicId=logic["logicId"], startMs=500, durationMs=16000)
        pattern = dict(patternId=pattern_id, actorProfileId="MN_RPCT_05", gateId="GATE1",
                       targetBossPlacementId="boss.koukusaydon.g1.saydon", durationMs=16500,
                       logicOccurrences=[box], presentationOccurrences=[])
        return document, pattern, logic, box

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_single_box_projects_bind_and_authored_pursuit_without_mutation(self):
        document, pattern, logic, box = self.candidate()
        before = copy.deepcopy((document, pattern))
        _, validated = subject._validate_logic_definition(logic, "dice", document["nextLogicOrdinal"])
        self.assertEqual("CARD_DICE_BIND", validated["kind"])
        windows = subject._project_logic_window(box, logic, {}, 0.)
        rows, templates = subject._project_pursuit_projectiles(document, pattern)
        self.assertEqual((box["occurrenceId"], 500, 16000, "CARD_DICE_BIND"),
                         tuple(windows[key] for key in ("windowId", "startMs", "durationMs", "kind")))
        self.assertEqual(1, len(rows))
        self.assertEqual((box["occurrenceId"] + ".dice-cards", 500, 16000, 4000, 1, 3, 600000, True),
                         tuple(rows[0][key] for key in ("occurrenceId", "startMs", "durationMs", "spawnIntervalMs",
                                                       "countPerWave", "speedMps", "lifetimeMs", "homing")))
        self.assertEqual(["HEART", "SPADE", "CLUB", "DIAMOND"], rows[0]["cardSymbols"])
        self.assertEqual(50, rows[0]["projectileHits"][0]["damagePercent"])
        self.assertEqual(4, len(templates))
        self.assertEqual(set(rows[0]["visualIds"]), set(templates))
        self.assertTrue(all(row["contactEffectAssetId"] and row["loop"] for row in templates.values()))
        self.assertEqual(before, (document, pattern))

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject._project_pursuit_projectiles 호출 경로를 검사한다.
    def test_legacy_bind_has_no_cards_and_original_pattern_still_has_four_manual_triggers(self):
        document, pattern, _, box = self.candidate()
        box["logicId"] = "koukusaydon.g1.logic.86"
        self.assertEqual(([], {}), subject._project_pursuit_projectiles(document, pattern))
        original = next(row for row in self.source["patterns"] if row["patternId"] == "KOUKUSAYDON_G1_PATTERN_78")
        rows, _ = subject._project_pursuit_projectiles(self.source, original)
        self.assertEqual([8447, 10937, 13604, 16270], [row["startMs"] for row in rows])
        self.assertEqual([90] * 4, [row["projectileHits"][0]["damagePercent"] for row in rows])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject._project_pursuit_projectiles 호출 경로를 검사한다.
    def test_disabled_compound_has_no_dynamic_or_bind_visual(self):
        document, pattern, _, box = self.candidate()
        box["enabled"] = False
        self.assertEqual(([], {}), subject._project_pursuit_projectiles(document, pattern))

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_partial_policy_and_missing_homing_or_symbols_are_rejected(self):
        document, _, logic, _ = self.candidate()
        legacy = next(row for row in document["logics"] if row["logicId"] == "koukusaydon.g1.logic.86")
        for key, value in (("spawnIntervalMs", 0), ("homing", False), ("projectileHits", []), ("visualIds", [])):
            with self.subTest(partial=key):
                partial = copy.deepcopy(legacy)
                partial[key] = value
                with self.assertRaises(subject.CompositionError):
                    subject._validate_logic_definition(partial, "dice", document["nextLogicOrdinal"])
        for key, value in (("homing", False), ("cardSymbols", []), ("cardSymbols", ["HEART"])):
            with self.subTest(policy=key, value=value):
                invalid = copy.deepcopy(logic)
                invalid[key] = value
                with self.assertRaises(subject.CompositionError):
                    subject._validate_logic_definition(invalid, "dice", document["nextLogicOrdinal"])

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_each_required_dice_policy_key_must_be_explicit(self):
        document, _, logic, _ = self.candidate()
        for key in ("visualIds", "contactVisualId", "speedMps", "contactRadiusM", "spawnRadiusM", "lifetimeMs", "homing", "cardSymbols"):
            with self.subTest(missing=key):
                invalid = copy.deepcopy(logic)
                del invalid[key]
                with self.assertRaises(subject.CompositionError):
                    subject._validate_logic_definition(invalid, "dice", document["nextLogicOrdinal"])

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_missing_or_non_effect_resource_rejects_without_mutation(self):
        for mutation in ("missing", "sound"):
            with self.subTest(mutation=mutation):
                document, pattern, logic, _ = self.candidate()
                resource = next(row for row in document["presentationResources"] if row["resourceId"] == logic["visualIds"][0])
                if mutation == "missing":
                    document["presentationResources"].remove(resource)
                else:
                    resource["kind"] = "SOUND"
                before = copy.deepcopy(document)
                with self.assertRaises(subject.CompositionError):
                    subject._project_pursuit_projectiles(document, pattern)
                self.assertEqual(before, document)

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_hit_window_must_fit_saved_projectile_lifetime(self):
        document, pattern, logic, _ = self.candidate()
        logic["lifetimeMs"] = 1000
        with self.assertRaises(subject.CompositionError):
            subject._project_pursuit_projectiles(document, pattern)

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_unrelated_result_values_are_still_rejected(self):
        document, _, logic, _ = self.candidate()
        logic["damageAmount"] = 10
        with self.assertRaises(subject.CompositionError):
            subject._validate_logic_definition(logic, "dice", document["nextLogicOrdinal"])


if __name__ == "__main__":
    unittest.main()
