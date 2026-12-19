#!/usr/bin/env python3
"""Static UI/process boundary for Anim Workbench Create New Pattern."""

from __future__ import annotations
import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import read_source_text, cpp_function_body


from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]


# 대표 호출 위치 · ValtanAnimationPatternCreateWorkbenchContractTests.setUpClass
# 이 단계에서 read_source_text에 전달하고 그 결과를 반환한다.
def read(relative: str) -> str:
    return read_source_text(ROOT / relative, encoding="utf-8")


# 대표 호출 위치 · ValtanAnimationPatternCreateWorkbenchContractTests.test_request_builder_uses_only_strict_backend_fields (source에 self.animation_cpp 전달)
# source, signature 인자를 cpp_function_body에 전달하고 그 결과를 반환한다.
def function_body(source: str, signature: str) -> str:
    return cpp_function_body(source, signature)


class ValtanAnimationPatternCreateWorkbenchContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.animation_h = read("Client/Public/Animation_Tool.h")
        cls.animation_cpp = read("Client/Private/Animation_Tool.cpp")
        cls.boss_h = read("Client/Public/ValtanBossTool.h")
        cls.boss_cpp = read("Client/Private/ValtanBossTool.cpp")
        cls.backend = read(
            "Tools/ValtanPipeline/promote_valtan_animation_chains.py"
        )

    # unittest가 이 테스트 메서드를 실행한다. panel 안에 token가 있는지 확인한다.
    def test_ui_exposes_current_saved_validate_and_explicit_apply(self) -> None:
        panel = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternCreatePanel()",
        )
        for token in (
            'ImGui::SeparatorText("Create New Pattern")',
            '"Current assembled chain"',
            '"Saved intake chain"',
            '"Stable patternId"',
            '"Display name"',
            '"Authoring phase"',
            '"Target policy"',
            '"Aim policy"',
            '"Validate Create Request"',
            '"Apply Create Pattern"',
            "m_strValtanPatternCreateValidatedRequestSha256",
        ):
            self.assertIn(token, panel)

    # unittest가 이 테스트 메서드를 실행한다. builder 안에 token가 있는지 확인한다.
    def test_request_builder_uses_only_strict_backend_fields(self) -> None:
        builder = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Build_ValtanPatternCreateRequest(",
        )
        for token in (
            "lostark.valtan-animation-pattern-create-request",
            '"expectedSourceSha256"',
            '"patternId"',
            '"displayName"',
            '"authoringPhase"',
            '"targetPolicy"',
            '"aimPolicy"',
            '"SAVED_INTAKE_CHAIN"',
            '"CURRENT_CHAIN"',
            '"sourceActionId"',
            '"sourceSequenceIndex"',
            '"NATIVE_CLIP_LENGTHS"',
            '"PROJECT_AUTHORED"',
        ):
            self.assertIn(token, builder)
        for forbidden in (
            '"hit"',
            '"motion"',
            '"events"',
            '"branches"',
            '"reactions"',
        ):
            self.assertNotIn(forbidden, builder)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_data_only_create_resolves_the_fixed_valtan_intake_source(self) -> None:
        builder = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Build_ValtanPatternCreateRequest(",
        )
        self.assertIn('L"Valtan.presentation.debug.json"', builder)
        self.assertIn("CProjectDataRoot::Resolve", builder)
        self.assertNotIn("Get_CustomChainFilePath()", builder)
        self.assertIn("SourcePath.empty()", builder)

    # unittest가 발견해 실행하는 계약 검사다. builder에서 'm_iValtanPatternCreateSourceActionId'의 존재를 확인한다.
    def test_selected_sequence_identity_survives_create_request(self) -> None:
        stage = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Stage_ValtanCompositionIntakeSequence(",
        )
        builder = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Build_ValtanPatternCreateRequest(",
        )
        self.assertIn(
            "m_iValtanPatternCreateSourceActionId = iSkillId", stage
        )
        self.assertIn(
            "m_iValtanPatternCreateSourceSequenceIndex = iSequenceIndex", stage
        )
        self.assertIn("m_iValtanPatternCreateSourceActionId", builder)
        self.assertIn("m_iValtanPatternCreateSourceSequenceIndex", builder)
        self.assertNotIn('"sourceSequenceIndex": 1', self.backend)

    # unittest가 발견해 실행하는 계약 검사다. runner에서 'CREATE_NO_WINDOW'의 존재를 확인한다.
    def test_process_boundary_uses_request_file_without_a_shell(self) -> None:
        start = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Start_ValtanPatternCreateCommand(",
        )
        for token in (
            "Resolve_PythonExecutable",
            "runner.Start(",
            "Python.c_str()",
            "--request-file",
            "--mode",
            "m_ValtanPatternCreateRequestPath",
            "m_ValtanPatternCreateDiagnosticPath",
        ):
            self.assertIn(token, start)
        runner = read("Client/Private/Tools/Developer/ToolProcessRunner.cpp")
        self.assertIn("runner.Start(Command, ProjectRoot.c_str(), Python.c_str(), true)", start)
        self.assertIn("CreateProcessW(pExecutable, command.data()", runner)
        self.assertIn("CREATE_NO_WINDOW", runner)
        for forbidden in ("system(", "_popen(", "popen(", "ShellExecute"):
            self.assertNotIn(forbidden, start)
            self.assertNotIn(forbidden, runner)

    # unittest가 이 테스트 메서드를 실행한다. resolver 안에 token가 있는지 확인한다.
    def test_python_resolver_accepts_windows_app_execution_alias(self) -> None:
        resolver = function_body(
            self.animation_cpp,
            "bool_t Resolve_PythonExecutable(",
        )
        for token in (
            "SearchPathW",
            "lexically_normal",
            "GetFileAttributesW",
            "INVALID_FILE_ATTRIBUTES",
            "FILE_ATTRIBUTE_DIRECTORY",
            "App Execution Alias",
        ):
            self.assertIn(token, resolver)
        self.assertNotIn("!std::filesystem::is_regular_file", resolver)
        self.assertNotIn("std::filesystem::weakly_canonical(", resolver)

    # unittest가 발견해 실행하는 계약 검사다. poll에서 'Parse_ValtanPatternCreateResult'의 존재를 확인한다.
    def test_success_reloads_joined_master_and_typed_boss_inventory(self) -> None:
        poll = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Poll_ValtanPatternCreateCommand()",
        )
        self.assertIn("Parse_ValtanPatternCreateResult", poll)
        self.assertIn("m_pBalanceTool->Reload_ValtanSource", poll)
        self.assertNotIn("m_pBalanceTool->Save_ValtanProduct", poll)
        self.assertIn("Reload_ValtanPatternMaster()", poll)
        self.assertIn("m_pValtanBossTool->Reload_CanonicalGraph", poll)
        self.assertIn("bReloadClosureAdmitted", poll)
        self.assertIn("m_bValtanCompositionPatternCreatedPending = true", poll)
        self.assertIn("m_strValtanPatternCreateValidatedRequestSha256", poll)
        self.assertLess(
            poll.index("m_pBalanceTool->Reload_ValtanSource"),
            poll.index("Reload_ValtanPatternMaster()"),
        )
        self.assertLess(
            poll.index("Reload_ValtanPatternMaster()"),
            poll.index("m_pValtanBossTool->Reload_CanonicalGraph"),
        )

        consume = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Consume_ValtanCompositionPatternCreated(",
        )
        self.assertIn("m_bValtanCompositionPatternCreatedPending = false", consume)
        self.assertIn("m_strValtanCompositionPatternCreatedId.clear()", consume)

        self.assertIn(
            "bool_t Reload_CanonicalGraph(std::string& strOutStatus);",
            self.boss_h,
        )
        reload_graph = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Reload_CanonicalGraph(",
        )
        self.assertIn("Reload_Graph()", reload_graph)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 start.index 호출 경로를 검사한다.
    def test_apply_blocks_dirty_typed_owners_before_process_mutation(self) -> None:
        start = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Start_ValtanPatternCreateCommand(",
        )
        process_start = start.index("runner.Start(")
        for token in (
            "m_pBalanceTool->Is_ValtanDraftDirty()",
            "Is_ValtanDocumentDirty()",
        ):
            self.assertIn(token, start)
            self.assertLess(start.index(token), process_start)

    # unittest가 이 테스트 메서드를 실행한다. self.backend 안에 token가 있는지 확인한다.
    def test_backend_result_and_safe_defaults_remain_authoritative(self) -> None:
        for token in (
            'CREATE_RESULT_SCHEMA = "lostark.valtan-animation-pattern-create-result"',
            '"admissionState": "MANUAL_SERVER_AUDITION"',
            '"selectionMode": "AUDITION_ONLY"',
            '"hit": {"shape": {"kind": "NONE"}}',
            '"motion": None',
            '"events": []',
            '"branches": []',
        ):
            self.assertIn(token, self.backend)


if __name__ == "__main__":
    unittest.main()
