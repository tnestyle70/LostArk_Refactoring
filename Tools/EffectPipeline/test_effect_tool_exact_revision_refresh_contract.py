"""Resource-independent contracts for Composition -> All Effects refresh."""

from __future__ import annotations
import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import read_source_text


import unittest
from pathlib import Path


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
WORKBENCH_HEADER = REPOSITORY_ROOT / "Client/Public/ValtanActionWorkbench.h"
WORKBENCH_SOURCE = REPOSITORY_ROOT / "Client/Private/ValtanActionWorkbench.cpp"
EFFECT_HEADER = REPOSITORY_ROOT / "Client/Public/Effect_Tool.h"
EFFECT_SOURCE = REPOSITORY_ROOT / "Client/Private/Effect_Tool.cpp"
MAIN_SOURCE = REPOSITORY_ROOT / "Client/Private/MainApp.cpp"


# 대표 호출 위치 · EffectToolExactRevisionRefreshContractTests.test_committed_save_queues_its_exact_receipt (source에 self.workbench_source 전달)
# 입력 순회 중 pair == '//' 조건의 항목은 건너뛴다.
def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    brace = source.index("{", start)
    depth = 0
    state = "code"
    index = brace
    while index < len(source):
        char = source[index]
        pair = source[index : index + 2]
        if state == "code":
            if pair == "//":
                state = "line-comment"
                index += 2
                continue
            if pair == "/*":
                state = "block-comment"
                index += 2
                continue
            if char in {'"', "'"}:
                state = "string" if char == '"' else "character"
            elif char == "{":
                depth += 1
            elif char == "}":
                depth -= 1
                if depth == 0:
                    return source[start : index + 1]
        elif state == "line-comment":
            if char == "\n":
                state = "code"
        elif state == "block-comment":
            if pair == "*/":
                state = "code"
                index += 2
                continue
        else:
            if char == "\\":
                index += 2
                continue
            terminator = '"' if state == "string" else "'"
            if char == terminator:
                state = "code"
        index += 1
    raise AssertionError(f"unterminated C++ function: {signature}")


class EffectToolExactRevisionRefreshContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 WORKBENCH_HEADER.read_text도 호출한다.
    # WORKBENCH_HEADER 경로에서 텍스트를 읽어 입력으로 사용한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.workbench_header = WORKBENCH_HEADER.read_text(encoding="utf-8")
        cls.workbench_source = read_source_text(WORKBENCH_SOURCE, encoding="utf-8")
        cls.effect_header = EFFECT_HEADER.read_text(encoding="utf-8")
        cls.effect_source = read_source_text(EFFECT_SOURCE, encoding="utf-8")
        cls.main_source = read_source_text(MAIN_SOURCE, encoding="utf-8")

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 mark.index 호출 경로를 검사한다.
    def test_committed_save_queues_its_exact_receipt(self) -> None:
        mark = function_body(
            self.workbench_source,
            "void Client::CValtanActionWorkbench::Mark_SourceCommitted(\n",
        )
        self.assertIn("const std::string& strExactSourceRevision", mark)
        self.assertIn(
            "m_Publish.sourceRevision = strExactSourceRevision;", mark
        )
        self.assertNotIn("Get_ValtanPublishSourceRevision(", mark)
        self.assertIn(
            "m_strEffectGraphRefreshRevision = m_Publish.sourceRevision;", mark
        )
        self.assertLess(
            mark.index("m_strEffectGraphRefreshRevision ="),
            mark.index("m_bEffectGraphRefreshRequested = true;"),
        )
        self.assertIn(
            "Consume_EffectGraphRefreshRequest(\n"
            "\t\tstd::string& strOutExpectedSourceRevision)",
            self.workbench_header,
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 update.index 호출 경로를 검사한다.
    def test_mainapp_delivers_without_a_composition_render_dependency(self) -> None:
        update = function_body(self.main_source, "void CMainApp::Update(")
        render = function_body(self.main_source, "HRESULT CMainApp::Render()")
        self.assertLess(update.index("m_FrameHost->Update_PublishJobs()"),
                        update.index("m_FrameHost->Update_AuthoringPreviews(fTimeDelta)"))
        jobs = function_body(self.main_source, "void CDevTool_Manager::Update_PublishJobs()")
        self.assertIn("Update_ValtanEffectGraphRefresh();", jobs)
        deliver = function_body(self.main_source, "void CDevTool_Manager::Update_ValtanEffectGraphRefresh()")
        self.assertLess(deliver.index("Consume_EffectGraphRefreshRequest(ExpectedValtanSourceRevision)"),
                        deliver.index("Request_ValtanGraphRefresh(ExpectedValtanSourceRevision)"))
        self.assertNotIn("IsWindowVisible(", deliver)
        self.assertNotIn("Consume_EffectGraphRefreshRequest(", render)
        self.assertNotIn("Request_ValtanGraphRefresh(", render)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 process.index 호출 경로를 검사한다.
    def test_pattern_tree_is_the_gate_before_related_indexes_refresh(self) -> None:
        process = function_body(
            self.effect_source,
            "void Client::CEffect_Tool::Process_PendingValtanGraphRefresh()",
        )
        ordered = (
            "Refresh_ValtanPatternTreeForRevision(ExpectedRevision)",
            "Refresh_AllEffects(true)",
            "Refresh_DataFiles()",
            "Refresh_ValtanEffectResourceSnapshot()",
        )
        positions = [process.index(token) for token in ordered]
        self.assertEqual(positions, sorted(positions))
        self.assertIn("if (!Refresh_ValtanPatternTreeForRevision", process)
        self.assertIn("return;", process)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 refresh.index 호출 경로를 검사한다.
    def test_exact_revision_is_rechecked_before_tree_commit(self) -> None:
        wrapper = function_body(
            self.effect_source,
            "bool_t Client::CEffect_Tool::Refresh_ValtanPatternTreeForRevision(",
        )
        self.assertIn("Observe_ExpectedValtanSourceRevision(", wrapper)
        self.assertIn('"before parse"', wrapper)

        refresh = function_body(
            self.effect_source,
            "bool_t Client::CEffect_Tool::Refresh_ValtanPatternTree()",
        )
        guard = refresh.index(
            "Verify_ValtanCanonicalSourceRevision_WhileAdmitted("
        )
        commit = refresh.index("m_ValtanPatternTree = std::move(Staged);")
        self.assertLess(guard, commit)
        self.assertIn('"before commit"', refresh[guard:commit])
        self.assertLess(
            refresh.index("CanonicalAdmission.Validate_StillCurrent("), guard
        )

    # unittest가 발견해 실행하는 계약 검사다. self.effect_header에서 'STALE_REVISION'의 존재를 확인한다.
    def test_revision_mismatch_has_typed_stale_state_and_preserves_tree(self) -> None:
        observe = function_body(
            self.effect_source,
            "bool_t Client::CEffect_Tool::Observe_ExpectedValtanSourceRevision(",
        )
        for token in (
            "Get_ValtanPublishSourceRevision(",
            "Preserve_ValtanGraphForStaleRevision(",
        ):
            self.assertIn(token, observe)
        preserve = function_body(
            self.effect_source,
            "void Client::CEffect_Tool::Preserve_ValtanGraphForStaleRevision(",
        )
        for token in (
            "VALTAN_GRAPH_REFRESH_STATE::STALE_REVISION",
            "VALTAN_VIEW_ADMISSION::STALE_PRESERVED",
            '"STALE_REVISION: All Effects refresh preserved the previous Pattern tree',
        ):
            self.assertIn(token, preserve)
        for forbidden in (
            "m_ValtanPatternTree =",
            "m_ValtanToolTestInventory =",
            "m_ValtanUnifiedEffectCaches.clear()",
            "Stage_ValtanProductFallback(",
        ):
            self.assertNotIn(forbidden, preserve)
        self.assertIn("STALE_REVISION", self.effect_header)

    # unittest가 이 테스트 메서드를 실행한다. render 안에 forbidden가 없는지 확인한다.
    def test_effect_update_consumes_pending_refresh_while_render_stays_lazy(self) -> None:
        update = function_body(
            self.effect_source, "void Client::CEffect_Tool::Update("
        )
        render = function_body(
            self.effect_source, "void Client::CEffect_Tool::Render("
        )
        self.assertIn("Process_PendingValtanGraphRefresh();", update)
        for forbidden in (
            "m_bValtanGraphRefreshRequested",
            "Refresh_AllEffects(true)",
            "Refresh_DataFiles()",
            "Refresh_ValtanEffectResourceSnapshot()",
        ):
            self.assertNotIn(forbidden, render)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 ensure.index 호출 경로를 검사한다.
    def test_first_effect_open_cannot_bypass_a_pending_exact_receipt(self) -> None:
        effect_case = function_body(self.main_source, "static HRESULT Effect(CDevTool_Manager&")
        self.assertIn("Connect_EffectWorkspace()", effect_case)
        workspace = function_body(self.main_source, "void CDevTool_Manager::Connect_EffectWorkspace()")
        self.assertLess(workspace.index("Consume_EffectGraphRefreshRequest("),
                        workspace.index("Request_ValtanGraphRefresh("))
        self.assertLess(workspace.index("Request_ValtanGraphRefresh("),
                        workspace.index("Configure_AuthoringWorkspace("))

        open_all = function_body(
            self.effect_source,
            "bool_t Client::CEffect_Tool::Open_ValtanAllEffectsWorkspace()",
        )
        self.assertIn("Process_PendingValtanGraphRefresh();", open_all)
        self.assertIn("bHadPendingExactRefresh ?", open_all)
        self.assertIn("m_strCommittedValtanGraphRevision ==", open_all)

        exact_wrapper = function_body(
            self.effect_source,
            "bool_t Client::CEffect_Tool::Refresh_ValtanPatternTreeForRevision(",
        )
        self.assertIn(
            "m_bValtanPatternTreeReloadRetryPending = false;", exact_wrapper
        )


if __name__ == "__main__":
    unittest.main()
