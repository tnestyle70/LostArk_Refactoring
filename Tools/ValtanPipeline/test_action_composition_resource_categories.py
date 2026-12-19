#!/usr/bin/env python3
"""Focused catalog and Valtan workbench animation-resource isolation contract."""

from __future__ import annotations
import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import read_source_text


import json
import pathlib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
ANIMATION_CPP = ROOT / "Client/Private/Animation_Tool.cpp"
ANIMATION_HEADER = ROOT / "Client/Public/Animation_Tool.h"
WORKBENCH_CPP = ROOT / "Client/Private/ValtanActionWorkbench.cpp"
WORKBENCH_HEADER = ROOT / "Client/Public/ValtanActionWorkbench.h"
PROFILES = (
    "MN_RPCT_05",
    "MN_RPCT_06",
    "MN_RPCT_07",
    "MN_RPCZ_00",
)


# 대표 호출 위치 · ValtanActionWorkbenchResourceIsolationTests.test_generic_catalog_retains_fixed_kouku_sources (source에 self.animation 전달)
# depth == 0 조건에 해당하면 source[opening:cursor + 1]를 즉시 반환한다.
def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 0
    for cursor in range(opening, len(source)):
        if source[cursor] == "{":
            depth += 1
        elif source[cursor] == "}":
            depth -= 1
            if depth == 0:
                return source[opening : cursor + 1]
    raise AssertionError(f"unterminated function: {signature}")


# 호출 위치 · ValtanActionWorkbenchResourceIsolationTests.test_fixed_typed_documents_supply_meaningful_designer_rows
# profile in ('MN_RPCZ_00', 'MN_RPCT_07') 조건에 해당하면 'Kouku'를 즉시 반환한다.
def category(profile: str, display_name: str) -> str:
    if profile == "MN_RPCZ_00" and display_name.startswith("대형 쿠크_"):
        return "Large Kouku"
    if profile in ("MN_RPCZ_00", "MN_RPCT_07"):
        return "Kouku"
    return "Saydon"


# 호출 위치 · ValtanActionWorkbenchResourceIsolationTests.test_fixed_typed_documents_supply_meaningful_designer_rows
# document['actions']의 원소를 action로 순회해 action 값을 모은다.
def effective_rows(document: dict) -> list[dict]:
    return [
        action
        for action in document["actions"]
        if action["reviewStatus"] == "REVIEW_CANDIDATE"
        and any(stage["slots"] for stage in action["stages"])
    ]


class ValtanActionWorkbenchResourceIsolationTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 read_source_text도 호출한다.
    # ANIMATION_HEADER 경로에서 텍스트를 읽어 입력으로 사용한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.animation = read_source_text(ANIMATION_CPP, encoding="utf-8")
        cls.animation_header = ANIMATION_HEADER.read_text(encoding="utf-8")
        cls.workbench = read_source_text(WORKBENCH_CPP, encoding="utf-8")
        cls.workbench_header = WORKBENCH_HEADER.read_text(encoding="utf-8")
        cls.documents: dict[str, dict] = {}
        cls.authored_documents: dict[str, dict] = {}
        for profile in PROFILES:
            folder = (
                ROOT
                / "Data/Animation/Reference/KoukuSaydon"
            )
            cls.documents[profile] = json.loads(
                (folder / f"{profile}.actionreference.json").read_text(
                    encoding="utf-8"
                )
            )
            authored_path = (
                ROOT
                / "Data/Animation/Authored/KoukuSaydon"
                / f"{profile}.actionbindings.json"
            )
            cls.authored_documents[profile] = json.loads(
                authored_path.read_text(encoding="utf-8")
            )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 display_name.strip 호출 경로를 검사한다.
    def test_fixed_typed_documents_supply_meaningful_designer_rows(self) -> None:
        names: set[str] = set()
        counts = {"Kouku": 0, "Large Kouku": 0, "Saydon": 0}
        for profile in PROFILES:
            document = self.documents[profile]
            authored = self.authored_documents[profile]
            self.assertEqual(profile, document["profileId"])
            self.assertEqual(profile, authored["profileId"])
            self.assertEqual(
                document["referenceRevision"], authored["referenceRevision"]
            )
            rows = effective_rows(document)
            self.assertTrue(rows, profile)
            for action in rows:
                display_name = action["displayName"]
                self.assertTrue(display_name.strip())
                self.assertTrue(
                    any("가" <= character <= "힣" for character in display_name),
                    display_name,
                )
                names.add(display_name)
                counts[category(profile, display_name)] += 1

        for expected in ("Kouku", "Large Kouku", "Saydon"):
            self.assertGreater(counts[expected], 0, expected)
        for expected_name in (
            "세이튼_불뿜기 쇼",
            "대형 세이튼_내려찍기",
            "쿠크세이튼_슬라이딩 태클 후 내려찍기",
            "대형 쿠크_순간이동",
        ):
            self.assertIn(expected_name, names)

    # unittest가 이 테스트 메서드를 실행한다. loader에서 'recursive_directory_iterator'의 부재를 확인한다.
    def test_generic_catalog_retains_fixed_kouku_sources(self) -> None:
        loader = function_body(
            self.animation,
            "bool_t Load_KoukuSaydonCompositionSequenceLibrary(",
        )
        generic_catalog = function_body(
            self.animation,
            "bool_t Client::CAnimation_Tool::Get_ActionCompositionSequenceCatalog(",
        )
        for profile in PROFILES:
            self.assertIn(f'"{profile}"', self.animation)
        for token in (
            "Resolve_ReferencePath",
            "Resolve_AuthoredPath",
            "Parse_ReferenceText",
            "Parse_AuthoredText",
            '"REVIEW_CANDIDATE" != Action.strReviewStatus',
            "if (!Sequence.Clips.empty())",
        ):
            self.assertIn(token, loader)
        self.assertNotIn("recursive_directory_iterator", loader)
        self.assertNotIn("directory_iterator", loader)
        self.assertIn("Load_KoukuSaydonCompositionSequenceLibrary(", generic_catalog)
        for token in (
            "Open_KoukuSaydonProfile(",
            "Open_KoukuSaydonAction(",
            "Get_ActionCompositionSequenceCatalog(",
        ):
            self.assertIn(token, self.animation_header)

    # unittest가 이 테스트 메서드를 실행한다. browser에서 'Parse_ReferenceText'의 부재를 확인한다.
    def test_valtan_workbench_uses_only_valtan_sequence_catalog(self) -> None:
        reload_sequences = function_body(
            self.workbench,
            "bool_t Client::CValtanActionWorkbench::Reload_AnimationSequences()",
        )
        browser = function_body(
            self.workbench,
            "void Client::CValtanActionWorkbench::Render_SequenceBrowser(",
        )
        apply = function_body(
            self.workbench,
            "bool_t Client::CValtanActionWorkbench::Apply_SelectedSequenceToStage(",
        )
        self.assertIn("Get_ValtanCompositionSequences(", reload_sequences)
        self.assertNotIn("Get_ActionCompositionSequenceCatalog(", reload_sequences)
        self.assertNotIn("Parse_ReferenceText", browser)
        self.assertNotIn("Resolve_ReferencePath", browser)
        for token in (
            "Sequence.strProfileId",
            "m_AnimationPanel.selectedStableId",
            "Apply_SelectedSequenceToStage(*pPattern, *pStage, false)",
            "Apply_SelectedSequenceToStage(*pPattern, *pStage, true)",
            "Stage_ValtanCompositionIntakeSequence(",
        ):
            self.assertIn(token, browser)
        for forbidden in (
            "Kouku",
            "Kakul",
            "Saydon",
            "Data/Animation/Reference/KoukuSaydon",
            "Data/Animation/Authored/KoukuSaydon",
            "Character/KoukuSaton",
            "ACTION_COMPOSITION_SEQUENCE_CATEGORIES",
            "m_iAnimationSequenceCategory",
            '"All Categories"',
            "Get_ActionCompositionSequenceCatalog(",
            "Open_KoukuSaydonAction(",
            "bValtanPatternCompatible",
        ):
            self.assertNotIn(forbidden, self.workbench)
            self.assertNotIn(forbidden, self.workbench_header)
        self.assertNotIn("bValtanPatternCompatible", apply)


if __name__ == "__main__":
    unittest.main()
