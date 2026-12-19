"""Editor selection groups preserve authoring identity without changing runtime bytes."""
import copy
import json
from pathlib import Path
import sys
import unittest

from Tools.KoukuSaydonPipeline import project_kouku_saydon_composition as subject
from Tools.KoukuSaydonPipeline import prepare_kouku_draft_play as draft

ROOT = Path(__file__).resolve().parents[2]


class TimelineSelectionGroupTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 sys.path.insert도 호출한다.
    @classmethod
    def setUpClass(cls):
        sys.path.insert(0, str(ROOT / "Tools/KoukuSaydonPipeline"))

    # unittest가 이 클래스의 마지막 테스트 후에 실행한다. 여기서 sys.path.pop도 호출한다.
    @classmethod
    def tearDownClass(cls):
        sys.path.pop(0)

    # 대표 호출 위치 · TimelineSelectionGroupTests.test_runtime_copy_strips_only_editor_metadata
    # members 목록 뒤에 원소를 추가한다.
    def pattern(self):
        identity = "KOUKUSAYDON_G1_PATTERN_1"
        pattern = {"patternId": identity, "stages": [{"stageId": "STAGE_1", "animationOccurrences": [
            {"occurrenceId": identity + ".animation.1"}]}], "nextTimelineSelectionGroupOrdinal": 2}
        members = [identity + ".animation.1"]
        for lane, suffix in (("logicOccurrences", "logic"), ("summonOccurrences", "summon"),
                ("worldOccurrences", "world"), ("sceneProfileOccurrences", "sceneprofile"),
                ("presentationOccurrences", "presentation"), ("patternOccurrences", "pattern")):
            member = identity + "." + suffix + ".1"
            pattern[lane] = [{"occurrenceId": member}]
            members.append(member)
        pattern["timelineSelectionGroups"] = [{"groupId": identity + ".timelinegroup.1", "occurrenceIds": members}]
        return pattern

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_all_lanes_and_more_than_one_hundred_members(self):
        pattern = self.pattern()
        for index in range(2, 132):
            identity = pattern["patternId"] + ".presentation." + str(index)
            pattern["presentationOccurrences"].append({"occurrenceId": identity})
            pattern["timelineSelectionGroups"][0]["occurrenceIds"].append(identity)
        before = copy.deepcopy(pattern)
        subject._validate_timeline_selection_groups(pattern)
        self.assertEqual(before, pattern)
        self.assertGreater(len(pattern["timelineSelectionGroups"][0]["occurrenceIds"]), 100)

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_invalid_reference_membership_identity_and_watermark_reject(self):
        for case in ("absent", "stage", "duplicate", "shared", "singleton", "foreign", "leading_zero",
                     "next_equal", "next_zero", "next_type", "extra", "legacy_collision", "duplicate_group"):
            with self.subTest(case=case):
                pattern = self.pattern()
                group = pattern["timelineSelectionGroups"][0]
                if case == "absent": group["occurrenceIds"][0] = "other.pattern.animation.1"
                if case == "stage": group["occurrenceIds"][0] = "STAGE_1"
                if case == "duplicate": group["occurrenceIds"].append(group["occurrenceIds"][0])
                if case == "shared":
                    pattern["nextTimelineSelectionGroupOrdinal"] = 3
                    pattern["timelineSelectionGroups"].append(dict(group, groupId=pattern["patternId"] + ".timelinegroup.2"))
                if case == "singleton": group["occurrenceIds"] = group["occurrenceIds"][:1]
                if case == "foreign": group["groupId"] = "another.timelinegroup.1"
                if case == "leading_zero": group["groupId"] = pattern["patternId"] + ".timelinegroup.01"
                if case == "next_equal": pattern["nextTimelineSelectionGroupOrdinal"] = 1
                if case == "next_zero": pattern["nextTimelineSelectionGroupOrdinal"] = 0
                if case == "next_type": pattern["nextTimelineSelectionGroupOrdinal"] = True
                if case == "extra": group["gameplayFlag"] = True
                if case == "legacy_collision": pattern["presentationOccurrences"][0]["selectionGroupId"] = group["groupId"]
                if case == "duplicate_group": pattern["timelineSelectionGroups"].append(copy.deepcopy(group))
                before = copy.deepcopy(pattern)
                with self.assertRaises(subject.CompositionError):
                    subject._validate_timeline_selection_groups(pattern)
                self.assertEqual(before, pattern)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_runtime_copy_strips_only_editor_metadata(self):
        pattern = self.pattern()
        pattern["presentationOccurrences"][0]["selectionGroupId"] = "showtime.authored.group"
        source = {"patterns": [pattern]}
        before = copy.deepcopy(source)
        runtime = subject._without_timeline_selection_groups(source)
        self.assertEqual(before, source)
        self.assertNotIn("timelineSelectionGroups", runtime["patterns"][0])
        self.assertNotIn("nextTimelineSelectionGroupOrdinal", runtime["patterns"][0])
        self.assertEqual("showtime.authored.group", runtime["patterns"][0]["presentationOccurrences"][0]["selectionGroupId"])
        self.assertIs(runtime, subject._without_timeline_selection_groups(runtime))

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.load_json 호출 경로를 검사한다.
    def test_actual_draft_projection_and_expansion_preserve_runtime_bytes(self):
        source = subject.load_json(ROOT / subject.SOURCE_PATH)
        identity = "KOUKUSAYDON_G1_PATTERN_2"
        grouped = copy.deepcopy(source)
        pattern = next(p for p in grouped["patterns"] if p["patternId"] == identity)
        members = [pattern["stages"][0]["animationOccurrences"][0]["occurrenceId"], pattern["logicOccurrences"][0]["occurrenceId"]]
        pattern["nextTimelineSelectionGroupOrdinal"] = 2
        pattern["timelineSelectionGroups"] = [{"groupId": identity + ".timelinegroup.1", "occurrenceIds": members}]
        before = copy.deepcopy(grouped)
        baseline_meta, baseline = draft.prepare(source, ROOT, pattern_id=identity)
        grouped_meta, projected = draft.prepare(grouped, ROOT, pattern_id=identity)
        self.assertEqual(baseline, projected)
        self.assertEqual(baseline_meta, grouped_meta)
        self.assertEqual(before, grouped)
        expanded = subject.expand_pattern_document(grouped, identity)
        self.assertTrue(all("timelineSelectionGroups" not in p for p in expanded["patterns"]))
        self.assertEqual(before, grouped)
        self.assertNotIn(b"timelineSelectionGroups", projected[Path("encounter.json")])
        self.assertNotIn(b"timelineSelectionGroups", projected[Path("presentation.json")])


if __name__ == "__main__":
    unittest.main()
