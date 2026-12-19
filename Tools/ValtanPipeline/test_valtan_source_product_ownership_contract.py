#!/usr/bin/env python3
"""Executable ownership contract for Valtan presentation Products.

The split presentation document is the only writable animation/Effect
invocation owner.  The flat binding/cue documents are deterministic projector
outputs, and Product runtime presentation must not reopen split authoring.
"""

from __future__ import annotations
import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import read_source_text


import copy
import json
from pathlib import Path
import sys
import unittest


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools" / "ValtanPipeline"))

import valtan_tuning_pipeline as pipeline  # noqa: E402


# 대표 호출 위치 · ValtanSourceProductOwnershipContractTests.test_generated_documents_expose_read_only_loaders
# 이 단계에서 read_source_text에 전달하고 그 결과를 반환한다.
def read(relative: str) -> str:
    return read_source_text(ROOT / relative, encoding="utf-8")


# 대표 호출 위치 · ValtanSourceProductOwnershipContractTests.test_generated_documents_expose_read_only_loaders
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
    raise AssertionError(f"unterminated function body: {signature}")


class ValtanSourceProductOwnershipContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 pipeline.build_repository_product_projection도 호출한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.docs, cls.joined, cls.outputs = (
            pipeline.build_repository_product_projection(ROOT)
        )

    # unittest가 이 테스트 메서드를 실행한다. self.outputs[relative]에 들어 있는 JSON 텍스트나 바이트를 해석한다.
    def test_checked_in_flat_products_equal_current_source_projection(self) -> None:
        for relative in (pipeline.BINDINGS_REL, pipeline.CUES_REL):
            self.assertEqual(
                json.loads(read(relative)),
                json.loads(self.outputs[relative]),
                f"generated Product is stale against {pipeline.PRESENTATION_AUTHORING_REL}: {relative}",
            )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_presentation_edit_projects_to_cue_without_mutating_product(self) -> None:
        edited = copy.deepcopy(self.joined)
        cue = next(
            cue
            for pattern in edited["patterns"]
            for stage in pattern["stages"]
            for cue in stage["effectCues"]
        )
        cue_id = cue["cueId"]
        before_bytes = (ROOT / pipeline.CUES_REL).read_bytes()
        cue["localTransform"]["rotationDegrees"][1] = 17.0

        projected = pipeline.project_v2_products(ROOT, self.docs, edited)
        projected_cues = json.loads(projected[pipeline.CUES_REL])["cues"]
        projected_cue = next(
            row for row in projected_cues if row["bindingId"] == cue_id
        )
        self.assertEqual(
            17.0, projected_cue["localTransform"]["rotationDegrees"][1]
        )
        self.assertEqual(before_bytes, (ROOT / pipeline.CUES_REL).read_bytes())

    # unittest가 발견해 실행하는 계약 검사다. save에서 'Data/Valtan/Valtan.presentation.json'의 존재를 확인한다.
    def test_generated_documents_expose_read_only_loaders(self) -> None:
        binding_cpp = read("Client/Private/Loading_BossValtanAnimationBinding.cpp")
        save = function_body(
            binding_cpp,
            "bool_t CValtanPatternAnimationBindingDocument::Save_Atomic(",
        ).split("#if 0", 1)[0]
        self.assertIn("outCommittedSourceBytes.clear()", save)
        self.assertIn("read-only generated Product", save)
        self.assertIn("Data/Valtan/Valtan.presentation.json", save)
        for forbidden in (
            "Read_BinaryText(",
            "Make_BossPatternTemporaryPath(",
            "Commit_BossPatternTemporary(",
        ):
            self.assertNotIn(forbidden, save)

        effect_h = read("Client/Public/ValtanPatternEffectCueDocument.h")
        effect_cpp = read("Client/Private/ValtanPatternEffectCueDocument.cpp")
        self.assertIn("Load_ReadOnlyProduct", effect_h)
        self.assertIn("Load_ReadOnlyProduct", effect_cpp)
        self.assertNotIn("static bool_t Save", effect_h)

    # unittest가 발견해 실행하는 계약 검사다. reload_effects에서 'CEncounterPatternReference'의 존재를 확인한다.
    def test_product_valtan_runtime_does_not_load_split_authoring_tree(self) -> None:
        valtan_cpp = read("Client/Private/Valtan.cpp")
        reload_effects = function_body(
            valtan_cpp,
            "bool_t CValtan::Reload_PatternEffectCues_WhileAdmitted(",
        )
        self.assertIn("CEncounterPatternReference", reload_effects)
        self.assertIn("pattern.serverMotion", reload_effects)
        for forbidden in (
            "CValtanPatternTree::Load(",
            "Valtan.gameplay.json",
            "Valtan.presentation.json",
        ):
            self.assertNotIn(forbidden, reload_effects)

    # unittest가 이 테스트 메서드를 실행한다. admission 안에 token가 있는지 확인한다.
    def test_stale_preserved_workbench_is_diagnostic_only(self) -> None:
        tool = read("Client/Private/Animation_Tool.cpp")
        admission = read("Client/Public/Loading_BossValtanView.h")
        for token in (
            "enum class VALTAN_VIEW_ADMISSION",
            "Can_DisplayValtanView(",
            "Can_MutateValtanView(",
        ):
            self.assertIn(token, admission)
        master = function_body(
            tool, "void Client::CAnimation_Tool::Render_ValtanPatternMaster("
        )
        for token in (
            "bMutationAdmitted",
            "Can_MutateValtanView(m_eValtanPatternMasterAdmission)",
            "READ-ONLY: Pattern data is %s",
            "nullptr == m_pValtanBossTool || !bMutationAdmitted",
            "nullptr == m_pBalanceTool || !bMutationAdmitted",
            'ImGui::Button("Complete Play (Server/Arena)")',
            "ImGui::BeginDisabled(!bMutationAdmitted)",
        ):
            self.assertIn(token, master)

        create = function_body(
            tool,
            "bool_t Client::CAnimation_Tool::Start_ValtanPatternCreateCommand(",
        )
        self.assertIn(
            "!Can_MutateValtanView(m_eValtanPatternMasterAdmission)", create
        )
        self.assertIn("Create stopped before writing", create)

    # unittest가 이 테스트 메서드를 실행한다. poll 안에 token가 있는지 확인한다.
    def test_create_apply_reports_incomplete_reload_closure_as_failure(self) -> None:
        poll = function_body(
            read("Client/Private/Animation_Tool.cpp"),
            "void Client::CAnimation_Tool::Poll_ValtanPatternCreateCommand()",
        )
        for token in (
            "bReloadClosureAdmitted",
            "bAnimationAdmitted",
            "local Product/canonical reload is INCOMPLETE",
            "Boss canonical graph/inventory reload",
        ):
            self.assertIn(token, poll)


if __name__ == "__main__":
    unittest.main()
