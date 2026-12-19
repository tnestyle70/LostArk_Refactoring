import copy
import json
from pathlib import Path
import unittest

from Tools.KoukuSaydonPipeline import project_kouku_saydon_composition as subject


ROOT = Path(__file__).resolve().parents[2]


class JokerManualBindingTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 json.loads도 호출한다.
    @classmethod
    def setUpClass(cls):
        cls.saved = json.loads((ROOT / "Data/KoukuSaydon/KoukuSaydonComposition.json").read_text(encoding="utf-8-sig"))

    # 대표 호출 위치 · JokerManualBindingTests.test_unconnected_draft_saves_but_cannot_project
    # document, pattern, logic 값을 이 순서의 튜플로 돌려준다.
    def candidate(self):
        document = copy.deepcopy(self.saved)
        logic = copy.deepcopy(next(row for row in document["logics"] if row["logicId"] == "koukusaydon.g1.logic.557"))
        logic["logicId"] = f"koukusaydon.g1.logic.{document['nextLogicOrdinal']}"
        document["nextLogicOrdinal"] += 1
        logic["trackingPresentationOccurrenceId"] = ""
        document["logics"].append(logic)
        identity = f"KOUKUSAYDON_G1_PATTERN_{document['nextPatternOrdinal']}"
        document["nextPatternOrdinal"] += 1
        pattern = dict(patternId=identity, actorProfileId="MN_RPCT_06", gateId="GATE2",
                       targetBossPlacementId="boss.koukusaydon.g2.big-saydon", durationMs=3000,
                       displayName="Manual Joker binding", authoringStatus="DRAFT", category="MECHANIC",
                       nextStageOrdinal=1, nextAnimationOrdinal=1, nextLogicOccurrenceOrdinal=2,
                       nextSummonOccurrenceOrdinal=1, nextWorldOccurrenceOrdinal=1, nextSceneProfileOccurrenceOrdinal=1,
                       nextPresentationOccurrenceOrdinal=1, stages=[], presentationOccurrences=[],
                       logicOccurrences=[dict(occurrenceId=identity + ".logic.1", logicId=logic["logicId"],
                                              startMs=0, durationMs=1000, enabled=True,
                                              onSuccessLogicIds=[], onFailLogicIds=[], onTimeoutLogicIds=[])],
                       summonOccurrences=[], worldOccurrences=[], sceneProfileOccurrences=[])
        document["patterns"].append(pattern)
        return document, pattern, logic

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_unconnected_draft_saves_but_cannot_project(self):
        document, pattern, _ = self.candidate()
        draft = subject._publication_candidate(document, {pattern["patternId"]})
        draft["patterns"][0]["authoringStatus"] = "DRAFT"
        draft["playAllPatternIds"] = []
        before = copy.deepcopy(draft)
        subject.validate_document(draft, ROOT)
        self.assertEqual(before, draft)
        self.assertEqual([], subject._random_target_windows(draft, draft["patterns"][0], allow_unconnected_draft=True))
        with self.assertRaises(subject.CompositionError):
            subject._project_pattern_presentation(draft, draft["patterns"][0])
        with self.assertRaises(subject.CompositionError):
            subject.validate_document(subject._publication_candidate(document, {pattern["patternId"]}), ROOT)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 pending.pop 호출 경로를 검사한다.
    def test_unconnected_definition_does_not_block_existing_joker(self):
        document, _, _ = self.candidate()
        by_id = {p["patternId"]: p for p in document["patterns"]}
        closure, pending = set(), ["KOUKUSAYDON_G1_PATTERN_13"]
        while pending:
            identity = pending.pop()
            if identity in closure:
                continue
            closure.add(identity)
            pending.extend(subject._pattern_dependencies(document, by_id[identity]) - closure)
        product = subject._publication_candidate(document, closure)
        subject.validate_document(product, ROOT)
        original = next(p for p in product["patterns"] if p["patternId"] == "KOUKUSAYDON_G1_PATTERN_13")
        windows = subject._random_target_windows(product, original)
        self.assertEqual(3, len(windows))
        self.assertTrue(all(row["trackingPresentationOccurrenceId"] == "KOUKUSAYDON_G1_PATTERN_13.presentation.55" for row in windows))

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_manual_effect_binding_restores_strict_product(self):
        document, pattern, logic = self.candidate()
        source = next(p for p in document["patterns"] if p["patternId"] == "KOUKUSAYDON_G1_PATTERN_13")
        effect = copy.deepcopy(next(b for b in source["presentationOccurrences"] if b["occurrenceId"].endswith(".55")))
        effect.update(occurrenceId=pattern["patternId"] + ".presentation.1", durationMs=3000)
        pattern["presentationOccurrences"].append(effect)
        pattern["nextPresentationOccurrenceOrdinal"] = 2
        logic["trackingPresentationOccurrenceId"] = effect["occurrenceId"]
        product = subject._publication_candidate(document, {pattern["patternId"]})
        subject.validate_document(product, ROOT)
        result = subject._project_pattern_presentation(product, product["patterns"][0])
        self.assertEqual(effect["occurrenceId"], result["randomTargetWindows"][0]["trackingPresentationOccurrenceId"])
        self.assertEqual("KOUKUSAYDON_G1_PATTERN_13.presentation.55",
                         next(l for l in document["logics"] if l["logicId"] == "koukusaydon.g1.logic.557")["trackingPresentationOccurrenceId"])

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_bad_explicit_reference_and_overlap_still_rejected(self):
        document, pattern, logic = self.candidate()
        logic["trackingPresentationOccurrenceId"] = "missing.explicit.effect"
        with self.assertRaises(subject.CompositionError):
            subject._random_target_windows(document, pattern, allow_unconnected_draft=True)
        logic["trackingPresentationOccurrenceId"] = ""
        pattern["logicOccurrences"].append(dict(pattern["logicOccurrences"][0], occurrenceId=pattern["patternId"] + ".logic.2"))
        with self.assertRaises(subject.CompositionError):
            subject._random_target_windows(document, pattern, allow_unconnected_draft=True)

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_malformed_definition_reference_is_not_unconnected(self):
        document, _, logic = self.candidate()
        for invalid in (None, 1, "../bad"):
            with self.subTest(invalid=invalid):
                logic["trackingPresentationOccurrenceId"] = invalid
                with self.assertRaises(subject.CompositionError):
                    subject._validate_logic_definition(logic, "Joker", document["nextLogicOrdinal"])


if __name__ == "__main__":
    unittest.main()
