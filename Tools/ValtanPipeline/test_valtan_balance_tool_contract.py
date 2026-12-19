#!/usr/bin/env python3
"""Static admission for Balance authoring and the shared Valtan replay seam."""

from __future__ import annotations

import fnmatch
import hashlib
import json
import ntpath
import pathlib
import re
import xml.etree.ElementTree as ET
import unittest

import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
import data_solution
from cpp_source_domains import _cpp_code_mask, cpp_function_body as function_body, read_source_text


ROOT = pathlib.Path(__file__).resolve().parents[2]
BALANCE_CPP = ROOT / "Client/Private/BalanceTool.cpp"
BALANCE_H = ROOT / "Client/Public/BalanceTool.h"
AUDITION_CPP = ROOT / "Client/Private/ValtanPatternTestService.cpp"
AUDITION_H = ROOT / "Client/Public/ValtanPatternTestService.h"
TUNING_COMMAND_CPP = ROOT / "Client/Private/ValtanTuningCommandService.cpp"
EFFECT_CPP = ROOT / "Client/Private/Effect_Tool.cpp"
BOSS_CPP = ROOT / "Client/Private/ValtanBossTool.cpp"
PROJECT = ROOT / "Client/Default/Client.vcxproj"
FILTERS = ROOT / "Client/Default/Client.vcxproj.filters"
NETWORK_CPP = ROOT / "Client/Private/NetworkManager.cpp"
NETWORK_H = ROOT / "Client/Public/NetworkManager.h"
PRESENTATION_ADMISSION_CPP = (
    ROOT / "Client/Private/Loading_BossValtanGeneration.cpp"
)
PRESENTATION_ADMISSION_NATIVE_TESTS = (
    ROOT
    / "Tools/BossToolTests/Private/"
    "ValtanPresentationGenerationAdmissionContractTests.cpp"
)
MAIN_APP_CPP = ROOT / "Client/Private/MainApp.cpp"
SERVER_GAME_ROOM_CPP = ROOT / "Server/Private/GameRoom.cpp"
SERVER_PROJECT = ROOT / "Server/Default/Server.vcxproj"
GAMEPLAY_PUBLISHER = ROOT / "Tools/GameplayPipeline/Publish-GameplayBalance.ps1"
FULL_PIPELINE_RUNNER = ROOT / "Tools/Build/Run-FullPipeline.ps1"
VALTAN_ASYNC_SAVE_RUNNER = (
    ROOT / "Tools/ValtanPipeline/Run-ValtanAuthoringSaveJob.ps1"
)
VALTAN_PROJECTOR = ROOT / "Tools/ValtanPipeline/Project-ValtanPatternMaster.ps1"
BUILD_DOMAINS = ROOT / "Tools/Build/BuildDomains.json"
GAMEPLAY_RUNTIME = ROOT / "Server/Bin/DataFiles/Gameplay"


class ValtanBalanceToolContractTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다.
    def test_optional_root_motion_scale_is_preserved_and_validated(self) -> None:
        self.assertIn("std::optional<double> rootMotionScale", self.balance_h)
        reload_body = function_body(self.balance_cpp, "bool Client::CBalanceTool::Reload()")
        self.assertIn('{ "rootMotionScale" })', reload_body)
        self.assertIn('ReadDouble(value, "rootMotionScale", scale)', reload_body)
        self.assertIn("scale <= 0.0 || scale > 8.0 || scale == 1.0", reload_body)
        self.assertIn("row.rootMotionScale = scale", reload_body)
        self.assertIn("if (s.rootMotionScale.has_value())", self.balance_cpp)
        self.assertIn("FormatJsonNumber(*s.rootMotionScale)", self.balance_cpp)
        self.assertIn("hasRootMotionScale != expected.rootMotionScale.has_value()", self.balance_cpp)
        validate = function_body(self.balance_cpp, "bool Client::CBalanceTool::ValidateDraft(std::string& status) const")
        self.assertIn("!std::isfinite(*skill.rootMotionScale)", validate)
        self.assertIn("*skill.rootMotionScale > 8.0 || *skill.rootMotionScale == 1.0", validate)

    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 BALANCE_CPP.read_text도 호출한다.
    # BALANCE_CPP 경로에서 텍스트를 읽어 입력으로 사용한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.balance_cpp = BALANCE_CPP.read_text(encoding="utf-8")
        cls.balance_h = BALANCE_H.read_text(encoding="utf-8")
        cls.audition_cpp = AUDITION_CPP.read_text(encoding="utf-8")
        cls.audition_h = AUDITION_H.read_text(encoding="utf-8")
        cls.tuning_command_cpp = TUNING_COMMAND_CPP.read_text(encoding="utf-8")
        cls.effect_cpp = read_source_text(EFFECT_CPP, encoding="utf-8")
        cls.boss_cpp = BOSS_CPP.read_text(encoding="utf-8")
        cls.solution = (ROOT / "Framework.sln").read_text(encoding="utf-8-sig")
        cls.project = PROJECT.read_text(encoding="utf-8")
        cls.filters = FILTERS.read_text(encoding="utf-8")
        cls.network_cpp = read_source_text(NETWORK_CPP, encoding="utf-8")
        cls.network_h = NETWORK_H.read_text(encoding="utf-8")
        cls.presentation_admission_cpp = PRESENTATION_ADMISSION_CPP.read_text(
            encoding="utf-8"
        )
        cls.presentation_admission_native_tests = (
            PRESENTATION_ADMISSION_NATIVE_TESTS.read_text(encoding="utf-8")
        )
        cls.main_app_cpp = read_source_text(MAIN_APP_CPP, encoding="utf-8")
        cls.level_manager_cpp = read_source_text(
            ROOT / "Client/Private/Presentation/ClientLevel_Manager.cpp", encoding="utf-8"
        )
        cls.world_frame_cpp = read_source_text(
            ROOT / "Client/Private/Presentation/ClientWorldFrame.cpp", encoding="utf-8"
        )
        cls.server_game_room_cpp = read_source_text(SERVER_GAME_ROOM_CPP, encoding="utf-8")
        cls.server_project = SERVER_PROJECT.read_text(encoding="utf-8")
        cls.gameplay_publisher = GAMEPLAY_PUBLISHER.read_text(encoding="utf-8")
        cls.full_pipeline_runner = FULL_PIPELINE_RUNNER.read_text(encoding="utf-8")
        cls.valtan_async_save_runner = VALTAN_ASYNC_SAVE_RUNNER.read_text(
            encoding="utf-8"
        )
        cls.valtan_projector = VALTAN_PROJECTOR.read_text(encoding="utf-8")
        cls.build_domains = json.loads(BUILD_DOMAINS.read_text(encoding="utf-8"))

    # 대표 호출 위치 · ValtanBalanceToolContractTests.test_revision_stage_survives_overlap_and_stale_commit
    # 이 단계에서 function_body에 전달하고 그 결과를 반환한다.
    def packet_handler(self, packet: str, handler: str) -> str:
        dispatch = function_body(self.network_cpp, "void CNetworkManager::Handle_Frame(")
        self.assertRegex(dispatch, rf"case PACKET_TYPE::{packet}:\s*{handler}\(reader\);\s*break;")
        return function_body(self.network_cpp, f"void CNetworkManager::{handler}(")

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 render_body.index 호출 경로를 검사한다.
    def test_balance_tool_selection_reopens_and_focuses_existing_window(self) -> None:
        open_body = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::Open()",
        )
        self.assertIn("m_open = true", open_body)
        self.assertIn("m_focusPending = true", open_body)
        render_body = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::Render()",
        )
        collapsed = render_body.index("ImGui::SetNextWindowCollapsed(false")
        focused = render_body.index("ImGui::SetNextWindowFocus()")
        for begin in (render_body.index("m_commonPanel->Render(m_open)"),
                      render_body.index('ImGui::Begin("Valtan Authoring"')):
            self.assertLess(collapsed, begin)
            self.assertLess(focused, begin)
        ensure_body = function_body(
            self.main_app_cpp,
            "static HRESULT Balance(CDevTool_Manager&",
        )
        self.assertIn("m_ActionWorkbenches.Balance()->Open();", ensure_body)

    # unittest가 발견해 실행하는 계약 검사다. self.balance_cpp에서 'Request_RevivePlayer'의 부재를 확인한다.
    def test_valtan_revive_restores_immediate_boss_target_admission(self) -> None:
        self.assertNotIn("Request_RevivePlayer", self.balance_cpp)
        self.assertIn('ImGui::Button("Revive Player")', self.boss_cpp)
        self.assertIn("Request_RevivePlayer", self.boss_cpp)
        revive_body = function_body(
            self.server_game_room_cpp,
            "void LostArk::Server::CGameRoom::Handle_RevivePlayer(",
        )
        self.assertIn("player.isCombatReady = true", revive_body)
        self.assertLess(
            revive_body.index("player.isCombatReady = true"),
            revive_body.index("m_ServerTriggerSystem.Remove_Player"),
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_generated_encounter_v4_is_read_only(self) -> None:
        self.assertIn('encounterFormatVersion != 4u', self.balance_cpp)
        self.assertIn('Generated Encounter v4 is read-only', self.balance_cpp)
        save = self.balance_cpp.index("bool Client::CBalanceTool::Save(")
        block = self.balance_cpp.index("Save blocked:", save)
        writes = self.balance_cpp.index("const std::vector<WRITE> writes", save)
        self.assertLess(block, writes)
        self.assertIn("if (nullptr == readOnlyCapture)", self.balance_cpp[save:block])

    # unittest가 이 테스트 메서드를 실행한다.
    def test_authoritative_master_and_legacy_product_are_separated(self) -> None:
        self.assertIn("managedPatternIds.contains(row.patternId)", self.balance_cpp)
        self.assertIn("Legacy Product patterns (read-only until Promote)", self.balance_cpp)
        self.assertIn("VALTAN_PATTERN_TREE_VIEW m_valtanPatternTree", self.balance_h)
        self.assertIn("std::vector<LEGACY_PATTERN_SUMMARY>", self.balance_h)

        reload_authoring = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::ReloadValtanPatternAuthoring(",
        )
        self.assertIn("CValtanPatternTree::Load_Authoring_WhileAdmitted(", reload_authoring)
        self.assertNotIn("CValtanPatternTree::Load_WhileAdmitted(", reload_authoring)
        boss_reload = function_body(self.boss_cpp, "bool_t Client::CValtanBossTool::Reload_Graph(")
        effect_reload = function_body(self.effect_cpp, "bool_t Client::CEffect_Tool::Refresh_ValtanPatternTree(")
        for product_reader in (boss_reload, effect_reload):
            self.assertIn("CValtanPatternTree::Load_WhileAdmitted(", product_reader)
        self.assertIn("canonicalAdmission, stagedTree", reload_authoring)
        self.assertIn("if (pattern.bAuthoringMasterManaged)", reload_authoring)
        self.assertIn("CountManagedValtanPatterns(patternTree)", reload_authoring)

        restore_authoring = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::RestoreValtanSavedAuthoring(",
        )
        self.assertIn("!targetPattern->bAuthoringMasterManaged", restore_authoring)
        self.assertIn("CountManagedValtanPatterns(patternTree)", restore_authoring)

        render_authoring = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::RenderValtanPatternAuthoring()",
        )
        self.assertIn("Managed manual Server tests", render_authoring)
        self.assertIn("!pattern.bAuthoringMasterManaged", render_authoring)
        self.assertIn('pattern, "MANUAL TEST", index', render_authoring)

        live_verification = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::RenderLiveVerification()",
        )
        self.assertIn(
            "nullptr != selected && selected->bAuthoringMasterManaged",
            live_verification,
        )
        self.assertIn("Selected legacy pattern", live_verification)

        draft = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::BuildValtanDraftPatch(",
        )
        self.assertIn("if (!pattern.bAuthoringMasterManaged)", draft)

    # unittest가 이 테스트 메서드를 실행한다. managed_render 안에 marker가 있는지 확인한다.
    def test_manual_test_locks_selection_but_exposes_typed_composition_clock(self) -> None:
        managed_render = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::RenderValtanManagedPattern(",
        )
        for marker in (
            "const bool_t bManualTest = pattern.bManualServerTest",
            "Manual Server test | phase %u | source chain %s",
            "automatic selection disabled",
            "TEST_ONLY keeps selection, repeat, and target range read-only",
            "edit Stage kind, Sequence slots, and gap in Valtan Action Workbench",
            "Server replay is available in Valtan Boss Tool and Effect Tool; Repeat and Revive remain in Valtan Boss Tool",
            "Collider geometry, timing, response, and damage are written only through Valtan Action Workbench typed Details",
            "Pattern Presentation references (read-only)",
        ):
            self.assertIn(marker, managed_render)
        self.assertNotIn('EditFloat("Hit outer radius m"', managed_render)
        self.assertNotIn('EditU32("Hit count"', managed_render)

        draft = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::BuildValtanDraftPatch(",
        )
        for marker in (
            "Manual Server test selection/repeat/range is locked",
            "SET_STAGE_KIND",
            "SET_STAGE_DURATION",
            "SET_STAGE_ANIMATION",
            "SET_STAGE_HIT",
        ):
            self.assertIn(marker, draft)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_gameplay_and_presentation_source_roles_are_explicit_and_fail_closed(self) -> None:
        for marker in (
            "Data/Valtan/Valtan.gameplay.json",
            "Data/Valtan/Valtan.presentation.json",
            "Server Gameplay canonical (editable)",
            "Pattern Presentation references (read-only)",
            "patternId + stageId + actionId",
            "SPLIT_SOURCE_INCOMPLETE",
            "SPLIT_SOURCE_UNVERIFIED",
            "JOINED_VALIDATED",
            "splitJoinValidated",
            "No joined revision is claimed",
        ):
            self.assertIn(marker, self.balance_cpp + self.balance_h)
        self.assertNotIn(
            "Valtan.pattern.json is the authoring master",
            self.balance_cpp,
        )
        self.assertIn(
            "VALTAN_SOURCE_JOIN_STATUS m_valtanSourceJoin",
            self.balance_h,
        )
        self.assertIn(
            "Command blocked: Server Gameplay and Pattern Presentation split",
            self.balance_cpp,
        )
        self.assertIn("The draft remains ", self.balance_cpp)
        self.assertIn('"unadmitted."', self.balance_cpp)

    # unittest가 발견해 실행하는 계약 검사다. self.balance_cpp에서 'boss.phaseTwoHpPercent'의 부재를 확인한다.
    def test_pattern_detail_lanes_and_phase_contract_are_visible(self) -> None:
        for marker in (
            "Server Gameplay canonical stage timeline (editable)",
            "Pattern Presentation references (read-only)",
            "Animation %s",
            "Effect %s",
            "Server combat-object spawn %s",
            "Combat-object presentation %s",
            "Camera cues:",
            "World event projection (read-only before G09)",
            "109 IMPACT/ENTER event",
        ):
            self.assertIn(marker, self.balance_cpp)
        self.assertIn('phasePolicyKind == "AUTHORED_PATTERN_EVENT"', self.balance_cpp)
        self.assertNotIn("boss.phaseTwoHpPercent", self.balance_cpp)

    # unittest가 발견해 실행하는 계약 검사다. self.audition_cpp에서 'Try_Consume_ValtanPatternTestByIdResult'의 존재를 확인한다.
    def test_single_test_service_is_submitted_only_by_shared_boss_owner(self) -> None:
        self.assertIn("class CValtanPatternTestService", self.audition_h)
        self.assertIn("Try_Consume_ValtanPatternTestByIdResult", self.audition_cpp)
        self.assertIn('"Valtan Boss Tool"', self.boss_cpp)
        self.assertIn("CValtanPatternTestService::Get().Submit", self.boss_cpp)
        self.assertIn("CClientDeveloperTools::Get().Find_PlaybackCommands()", self.effect_cpp)
        self.assertNotIn("CValtanPatternTestService::Get().Submit", self.effect_cpp)
        self.assertIn("Debug_SelectCompletePlayPattern", self.effect_cpp)
        self.assertIn("Debug_CompletePlaySelected", self.effect_cpp)
        self.assertIn("m_ActionWorkbenches.ValtanBoss()->Play_ServerPattern", self.main_app_cpp)
        self.assertNotIn("CValtanPatternTestService", self.balance_cpp)
        self.assertNotIn("Request_RevivePlayer", self.balance_cpp)
        self.assertNotIn("Request_RevivePlayer", self.effect_cpp)
        self.assertNotIn("Try_Consume_ValtanPatternTestByIdResult", self.effect_cpp)
        self.assertNotIn("m_PendingValtanServerPatternRequest", self.effect_cpp)
        for state in ("REQUEST_PENDING", "QUEUED", "ACTIVE", "COMPLETED", "ABORTED"):
            self.assertIn(state, self.audition_h)

    # 같은 프레임의 수신 결과가 레벨과 연출에 반영되고 마지막 카메라로 HUD를 투영해야 한다.
    def test_main_app_owns_frame_order(self) -> None:
        frame = function_body(self.main_app_cpp, "void CMainApp::Update(")
        code = "".join(_cpp_code_mask(frame).split())
        steps = (
            "m_Levels->Update_LevelTransition(*m_FrameHost);",
            "Update_Input(fTimeDelta);",
            "Update_Network();",
            "scene.Update_RaidRequests();",
            "m_FrameHost->Update_RaidPreparation();",
            "CGameInstance::Get().Update_Engine(fTimeDelta);",
            "scene.Update_World(fTimeDelta, m_pDevice, m_pContext, m_Levels->Presentation(), "
            "m_FrameHost->ScenePreviewTools());",
            "m_FrameHost->Update_PublishJobs();",
            "m_FrameHost->Update_AuthoringPreviews(fTimeDelta);",
            "m_Levels->Presentation().Update_Presentation(fTimeDelta);",
        )
        previous = -1
        for step in steps:
            call = "".join(step.split())
            self.assertEqual(1, code.count(call), step)
            current = code.index(call)
            self.assertGreater(current, previous, step)
            previous = current

        self.assertNotIn("m_Levels->Update(", code)
        self.assertNotRegex(
            _cpp_code_mask(self.level_manager_cpp),
            r"CClientLevel_Manager::Update(?:_Level|_Network|_Input|_Presentation)?\s*\(",
        )
        header = _cpp_code_mask((ROOT / "Client/Public/MainApp.h").read_text(encoding="utf-8"))
        for name in ("Update_Input", "Update_Network"):
            declaration = re.search(rf"\bvoid\s+{name}\s*\(", header)
            self.assertIsNotNone(declaration, name)
            access = re.findall(r"\b(public|protected|private)\s*:", header[:declaration.start()])
            self.assertEqual("private", access[-1], name)

    # 장치 표본을 UI와 도구가 먼저 읽고, 소비한 입력만 차단한 뒤 같은 표본을 엔진에 넘긴다.
    def test_main_app_routes_one_input_sample_before_gameplay(self) -> None:
        body = _cpp_code_mask(function_body(self.main_app_cpp, "void CMainApp::Update_Input("))
        calls = re.findall(
            r"\b(?:game\.|ui\.|m_FrameHost->)(?:Begin_InputFrame|Update_FrameShortcuts|"
            r"Update_ProductInput|Update_FrameInput|SetInputBlocked|SetMouseButtonBlocked)(?=\s*\()", body
        )
        self.assertEqual(calls, [
            "game.Begin_InputFrame", "ui.Begin_InputFrame", "m_FrameHost->Update_FrameShortcuts",
            "ui.Update_ProductInput", "m_FrameHost->Update_FrameInput", "game.SetInputBlocked",
            "game.SetMouseButtonBlocked", "game.SetMouseButtonBlocked",
        ])
        for condition in ("Is_TextInputActive", "Is_CinematicSuppressed", "Is_MouseClaimedThisFrame",
                          "Was_MouseClaimedLastFrame", "captured.keyboard", "captured.mouse"):
            self.assertIn(condition, body)
        for button, field in (("LB", "leftButton"), ("RB", "rightButton")):
            self.assertIn(f"game.SetMouseButtonBlocked(DIM::{button}, captured.{field})", body)

        engine = read_source_text(ROOT / "Engine/Private/GameInstance.cpp", encoding="utf-8")
        begin = _cpp_code_mask(function_body(engine, "void CGameInstance::Begin_InputFrame("))
        tick = _cpp_code_mask(function_body(engine, "void CGameInstance::Update_Engine("))
        self.assertRegex(begin, r"if\s*\(m_bInputFramePrepared\)\s*\{?\s*return;")
        self.assertEqual(1, begin.count("m_pInput_Device->Update()"))
        self.assertLess(begin.index("m_pInput_Device->Update()"), begin.index("m_bInputFramePrepared = true"))
        self.assertRegex(tick, r"if\s*\(!m_bInputFramePrepared\)\s*\{?\s*Begin_InputFrame\(\);")
        self.assertLess(tick.index("Begin_InputFrame()"), tick.index("m_bInputFramePrepared = false"))
        self.assertNotIn("m_pInput_Device->Update()", tick)

    # 레벨 전환을 맡은 객체가 렌더 순서까지 조정하면 입력 해제와 UI 제출 시점이 다시 갈라진다.
    def test_main_app_owns_render_order(self) -> None:
        render = _cpp_code_mask(function_body(self.main_app_cpp, "HRESULT CMainApp::Render("))
        calls = re.findall(r"\b(Render_Begin|Render_Level|Render_UI|Render_End)\s*\(", render)
        self.assertEqual(["Render_Begin", "Render_Level", "Render_UI", "Render_End"], calls)
        self.assertLess(render.index("Render_Level("), render.index("m_FrameHost->Render()"))
        self.assertLess(render.index("m_FrameHost->Render()"), render.index("Render_UI("))
        self.assertNotIn("m_Levels->Render_", render)
        self.assertRegex(render, r"return\s+Render_End\(result\);\s*\}$")
        for name in calls:
            self.assertTrue(function_body(self.main_app_cpp, f"CMainApp::{name}("))
        self.assertNotRegex(
            _cpp_code_mask(self.level_manager_cpp),
            r"CClientLevel_Manager::Render_(?:Begin|Level|UI|End)\s*\(",
        )

    def test_frame_updates_active_test_after_network_before_engine(self) -> None:
        network = function_body(self.main_app_cpp, "void CMainApp::Update_Network(")
        self.assertIn("auto& network = CNetworkManager::Get();", network)
        socket_guard = "if (!network.Has_ServerSocket())"
        self.assertRegex(network, r"if \(!network\.Has_ServerSocket\(\)\)\s*(?:\{\s*)?return;")
        self.assertLess(network.index(socket_guard), network.index("network.Update();"))
        requests = function_body(self.world_frame_cpp, "void CScenePresentation::Update_RaidRequests(")
        self.assertIn("auto& valtan = CValtanPatternTestService::Get();", requests)
        self.assertRegex(
            requests,
            r"if \(network\.Has_ValtanPatternTestEvents\(\) \|\| "
            r"valtan\.Needs_FrameUpdate\(network\.Is_Connected\(\), generation\)\)\s*"
            r"(?:\{\s*)?valtan\.Update\(\);",
        )
        self.assertEqual(1, requests.count("valtan.Update();"))
        managed_render = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::RenderValtanManagedPattern(",
        )
        pattern_render = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::RenderValtanPatternAuthoring()",
        )
        self.assertNotIn("auditionService.Update()", managed_render)
        self.assertNotIn("service.Update()", pattern_render)
        self.assertNotIn(
            "CValtanPatternTestService::Get().Update();",
            self.effect_cpp,
        )

    # unittest가 이 테스트 메서드를 실행한다. self.server_game_room_cpp 안에 marker가 있는지 확인한다.
    def test_play_server_pattern_uses_actual_stable_id_server_path(self) -> None:
        self.assertIn(
            "VALTAN_TEST_OPERATION::PLAY_PATTERN_ID",
            self.network_cpp,
        )
        for marker in (
            "VALTAN_TEST_OPERATION::PLAY_PATTERN_ID == request.eOperation",
            "boss->PendingPatternIds.push_back(request.strPatternId)",
            "m_GameplayCatalog.Get_ActiveRevision()",
        ):
            self.assertIn(marker, self.server_game_room_cpp)

    # unittest가 발견해 실행하는 계약 검사다. self.balance_h에서 'm_reloadConfirmationOpen'의 존재를 확인한다.
    def test_unsaved_reload_requires_explicit_discard(self) -> None:
        self.assertIn("Discard unsaved Balance draft?", self.balance_cpp)
        self.assertIn("m_reloadConfirmationOpen", self.balance_h)

    # unittest가 발견해 실행하는 계약 검사다. text에서 'ValtanPatternTestService.h'의 존재를 확인한다.
    def test_new_service_is_registered(self) -> None:
        for text in (self.project, self.filters):
            self.assertIn("ValtanPatternTestService.h", text)
            self.assertIn("ValtanPatternTestService.cpp", text)

    # unittest가 발견해 실행하는 계약 검사다. self.balance_cpp에서 'lostark.valtan-tuning-draft-patch'의 존재를 확인한다.
    def test_valtan_draft_uses_revision_guarded_stable_id_operations(self) -> None:
        self.assertIn("lostark.valtan-tuning-draft-patch", self.balance_cpp)
        self.assertIn("sourceRevision", self.balance_cpp)
        for operation in (
            "SET_BOSS_BASE_FIELD",
            "SET_DAMAGE_RATE",
            "SET_PATTERN_WEIGHT",
            "SET_PATTERN_REPEAT_LIMIT",
            "SET_PATTERN_RANGE",
            "SET_STAGE_DURATION",
            "SET_STAGE_HIT",
            "SET_AXE_VOLLEY",
        ):
            self.assertIn(operation, self.balance_cpp)
        self.assertIn("BuildValtanDraftPatch", self.balance_h)
        self.assertIn("m_valtanSourceRevision", self.balance_h)

    # unittest가 발견해 실행하는 계약 검사다. save_command에서 'result.hasOperationCountField'의 존재를 확인한다.
    def test_pattern_validation_and_round_trip_do_not_require_a_fixed_inventory_size(self) -> None:
        validate = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::ValidateDraft(std::string& status) const",
        )
        for forbidden in (
            "m_players.size() != 6u",
            "m_skills.size() != 94u",
            "m_damageProfiles.size() != 108u",
            "m_bosses.size() != 1u",
            "livePatternCount",
            "33u",
        ):
            self.assertNotIn(forbidden, validate)
        for required in (
            "m_players.empty()",
            "m_skills.empty()",
            "m_damageProfiles.empty()",
            "m_bosses.empty()",
            "m_patterns.empty()",
            "playerClasses.insert(player.characterClass)",
            "playerClasses.contains(skill.characterClass)",
            "damageProfileIds.insert(damage.damageProfileId)",
            "bossArchetypeIds.insert(boss.archetypeId)",
            "m_bosses.end() == encounterBoss",
        ):
            self.assertIn(required, validate)
        self.assertIn("patternIds.insert(pattern.patternId)", validate)
        round_trip = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Run_ReadOnlyRoundTripContractTest(",
        )
        for forbidden in ("26u != safetyTool.m_legacyPatterns.size()", "33u != livePatternCount"):
            self.assertNotIn(forbidden, round_trip)
        self.assertIn(
            "CValtanPatternTree::Build_PlayablePatternInventory(",
            round_trip,
        )
        self.assertIn("playableInventory.Get_PatternCount()", round_trip)
        self.assertNotIn(
            "NormalSelection.PatternIds.size() +",
            round_trip,
        )
        self.assertIn(
            "managedPatternCount + safetyTool.m_legacyPatterns.size()",
            round_trip,
        )
        self.assertIn(
            "patterns->Get_Array().size() != tool.m_patterns.size()",
            round_trip,
        )
        for dynamic_collection in (
            "players->Get_Array().size() != tool.m_players.size()",
            "skills->Get_Array().size() != tool.m_skills.size()",
            "damageProfiles->Get_Array().size() != tool.m_damageProfiles.size()",
            "bosses->Get_Array().size() != tool.m_bosses.size()",
        ):
            self.assertIn(dynamic_collection, round_trip)
        self.assertNotIn("players->Get_Array().size() != 6u", round_trip)
        self.assertNotIn("skills->Get_Array().size() != 94u", round_trip)

        save_command = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::RunValtanDraftCommand(",
        )
        self.assertNotIn("result.artifactCount < 9u", save_command)
        self.assertNotIn("!result.hasArtifactCountField", save_command)
        self.assertIn("result.hasOperationCountField", save_command)
        self.assertIn("result.hasChangedCountField", save_command)

    # unittest가 발견해 실행하는 계약 검사다. save_product에서 'Save_ValtanAuthoring'의 부재를 확인한다.
    def test_authoring_candidate_and_typed_hot_reload_are_distinct(self) -> None:
        for command in ("ValidateDraft", "SaveAuthoring", "PublishCandidate"):
            self.assertIn(command, self.balance_cpp)
        save_product = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Save_ValtanProduct(std::string& status)",
        )
        for command in (
            "Validate_ValtanDraft",
            "Save_ValtanCanonicalProduct",
            "Publish_ValtanCandidate",
            "Apply_ValtanRevision",
        ):
            self.assertIn(command, save_product)
        self.assertNotIn("Save_ValtanAuthoring", save_product)
        self.assertNotIn('ImGui::Button("Apply Hot Reload")', self.balance_cpp)

    # unittest가 발견해 실행하는 계약 검사다. reopen_failure에서 'COMMIT_SUCCEEDED_REOPEN_FAILED'의 존재를 확인한다.
    def test_canonical_commit_receipt_is_not_reclassified_as_nothing_saved(self) -> None:
        command = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::RunValtanDraftCommand(",
        )
        commit = command[command.index('if (0 == std::wcscmp(mode, L"CommitCanonicalDraft"))') :]
        reopen_failure = commit[
            commit.index("if (!Reload())") :
            commit.index("if (m_valtanSourceRevision != committedRevision")
        ]
        self.assertIn("COMMIT_SUCCEEDED_REOPEN_FAILED", reopen_failure)
        self.assertIn("return true;", reopen_failure)
        self.assertNotIn("return false;", reopen_failure)
        revision_mismatch = commit[
            commit.index("if (m_valtanSourceRevision != committedRevision") :
            commit.index('status = "COMMITTED_AND_RELOADED')
        ]
        self.assertIn("COMMIT_SUCCEEDED_REOPEN_FAILED", revision_mismatch)
        self.assertIn("return true;", revision_mismatch)
        self.assertIn("COMMITTED_AND_RELOADED", commit)

    # unittest가 발견해 실행하는 계약 검사다. retry에서 'm_valtanCommittedRevisionPendingReopen'의 존재를 확인한다.
    def test_clean_saved_source_has_typed_publish_apply_retry_without_recommit(self) -> None:
        retry = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Retry_ValtanProductPublishApply(",
        )
        self.assertIn("m_valtanCommittedRevisionPendingReopen", retry)
        self.assertIn("m_valtanCommittedReopenDraftGeneration", retry)
        self.assertLess(
            retry.index("m_valtanDraftGeneration !="),
            retry.index("Reload()"),
        )
        self.assertIn("else if (m_dirty)", retry)
        self.assertIn("Save_ValtanProduct(RetryStatus)", retry)
        self.assertIn("without another canonical commit", retry)
        self.assertNotIn("Save_ValtanCanonicalProduct", retry)
        self.assertNotIn("RunValtanDraftCommand", retry)

        command = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::RunValtanDraftCommand(",
        )
        commit = command[
            command.index('if (0 == std::wcscmp(mode, L"CommitCanonicalDraft"))') :
        ]
        self.assertLess(
            commit.index("m_valtanCommittedRevisionPendingReopen = committedRevision"),
            commit.index("if (!Reload())"),
        )
        self.assertLess(
            commit.index("Record_GameplaySourceActivationExpectation"),
            commit.index("if (!Reload())"),
        )
        self.assertIn('{}, "NOT_ACTIVATED"', commit)
        reload_body = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Reload()",
        )
        self.assertIn("m_valtanCommittedRevisionPendingReopen.clear()", reload_body)
        self.assertIn("m_valtanCommittedReopenDraftGeneration = 0u", reload_body)

        save_product = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Save_ValtanProduct(std::string& status)",
        )
        self.assertIn(
            "m_dirty && !m_valtanCommittedRevisionPendingReopen.empty()",
            save_product,
        )
        self.assertIn("will not repeat an already committed", save_product)
        self.assertIn("COMMIT_SUCCEEDED_REOPEN_FAILED:", save_product)
        render = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::Render()",
        )
        self.assertIn(
            'ImGui::Button("Retry Product Publish / Apply##ValtanBalance")',
            render,
        )
        self.assertIn("canRetryProduct", render)

    # unittest가 발견해 실행하는 계약 검사다. publish에서 'expectedValtanSourceRevision'의 존재를 확인한다.
    def test_runtime_publish_is_bound_to_one_exact_canonical_source_receipt(self) -> None:
        publish = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Publish_ServerRuntimeSet(",
        )
        self.assertIn("expectedValtanSourceRevision", publish)
        self.assertIn("Get_ValtanPublishSourceRevision", publish)
        self.assertIn("publishableRevision != expectedValtanSourceRevision", publish)
        self.assertIn("-DataOnly -ExpectedValtanSourceRevision", publish)
        self.assertIn('Build\\\\Run-FullPipeline.ps1', publish)
        self.assertNotIn("Publish-BalanceRuntimeSet.ps1", publish)
        self.assertIn("m_publishJobExpectedRevision =", publish)

        poll = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::Update_ServerRuntimeSetPublishJob()",
        )
        self.assertIn("FULL_PIPELINE_SOURCE_REVISION\\t", poll)
        self.assertIn("m_publishJobExpectedRevision", poll)
        self.assertIn("OBSERVATION_LOST", poll)
        observation_failure = poll[poll.index("if (WAIT_FAILED == wait)") :]
        self.assertIn("CloseHandle(process)", observation_failure)
        self.assertIn("will not start a duplicate transaction", observation_failure)
        self.assertNotIn("TerminateProcess", observation_failure)
        self.assertNotIn(
            "std::filesystem::remove(m_publishJobOutputPath", poll
        )

        publishable = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Get_ValtanPublishSourceRevision(",
        )
        self.assertIn("m_valtanCommittedRevisionPendingReopen", publishable)
        self.assertIn("m_valtanCommittedReopenDraftGeneration", publishable)
        self.assertIn("if (m_dirty)", publishable)

        destructor = function_body(
            self.balance_cpp,
            "Client::CBalanceTool::~CBalanceTool()",
        )
        self.assertIn("CloseHandle", destructor)
        self.assertNotIn("TerminateProcess", destructor)
        self.assertNotIn("std::filesystem::remove", destructor)

        script = self.full_pipeline_runner
        self.assertIn("[switch]$DataOnly", script)
        self.assertIn("ExpectedValtanSourceRevision", script)
        pinned_revision = script.index(
            "$pinnedValtanSourceRevision = Get-ValtanRepositorySourceRevision"
        )
        first_publish_guard = script.index(
            "Assert-ValtanSourceRevision $pinnedValtanSourceRevision 'PublishV2 start'"
        )
        first_publish = script.index("Project-ValtanPatternMaster.ps1")
        completion_guard = script.index(
            "Assert-ValtanSourceRevision $pinnedValtanSourceRevision 'PublishV2 completion'"
        )
        receipt_guard = script.index("'full pipeline receipt'")
        receipt = script.index("FULL_PIPELINE_SOURCE_REVISION")
        self.assertLess(pinned_revision, first_publish_guard)
        self.assertLess(first_publish_guard, first_publish)
        self.assertLess(first_publish, completion_guard)
        self.assertLess(completion_guard, receipt_guard)
        self.assertLess(receipt_guard, receipt)

    # unittest가 발견해 실행하는 계약 검사다. begin에서 'PUBLISH_BUSY'의 존재를 확인한다.
    def test_valtan_save_has_one_nonblocking_exact_receipt_state_machine(self) -> None:
        for api in (
            "Begin_ValtanProductSave",
            "Begin_ValtanCompositionSave",
            "Begin_ValtanProductPublishRetry",
            "Update_ValtanSaveJob",
            "Get_ValtanSaveJobState",
            "Consume_ValtanSaveJobReceipt",
        ):
            self.assertIn(api, self.balance_h)

        begin = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Begin_ValtanSaveJob(",
        )
        self.assertIn("PUBLISH_BUSY", begin)
        self.assertIn("BuildValtanDraftPatch", self.balance_cpp)
        self.assertIn("DurableWrite", self.balance_cpp)
        self.assertIn("Run-ValtanAuthoringSaveJob.ps1", self.balance_cpp)
        self.assertNotIn("RunPipeline(", begin)
        self.assertNotIn("WaitForSingleObject", begin)

        update = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::Update_ValtanSaveJob()",
        )
        self.assertIn("WaitForSingleObject(process, 0u)", update)
        self.assertIn("ParseValtanSaveCommandResult", update)
        self.assertIn("ParseValtanPipelineResult", update)
        self.assertIn("m_valtanSaveJobReadAdmission", update)
        self.assertIn("m_valtanVerifiedReloadSourceRevision", update)
        self.assertIn("const bool reloaded = Reload()", update)
        publishable = update.index("Get_ValtanPublishSourceRevision")
        activation = update.index("Complete_ValtanCandidateActivation")
        self.assertLess(publishable, activation)
        self.assertNotIn("Publish_ServerRuntimeSet", update)
        self.assertIn("runtimePublishRequested", self.balance_h)
        self.assertIn("m_valtanSaveJobCommittedSourceRevision", update)
        self.assertNotIn("RunPipeline(", update)
        self.assertNotIn("TerminateProcess", update)

        consume = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Consume_ValtanSaveJobReceipt(",
        )
        self.assertIn("jobId != m_valtanSaveJobId", consume)
        self.assertIn("OBSERVATION_LOST", consume)
        self.assertIn("Reset_ValtanSaveJob", consume)

        script = self.valtan_async_save_runner
        for token in (
            "ExpectedSourceRevision",
            "previousSourceRevision",
            "COMMIT_CANONICAL_DRAFT",
            "SourceManifestPath",
            "PUBLISH_CANDIDATE",
            "canonicalCommitted",
            "candidateRevision",
            "CommitOnly",
        ):
            self.assertIn(token, script)
        commit = script.index("$canonicalCommitted = $true")
        durable_commit = script.index(
            "Canonical commit succeeded; candidate publication is pending."
        )
        candidate = script.index("'PUBLISH_CANDIDATE'")
        self.assertLess(commit, durable_commit)
        self.assertLess(durable_commit, candidate)

    # unittest가 발견해 실행하는 계약 검사다. publish에서 'SAVE_BUSY'의 존재를 확인한다.
    def test_valtan_save_and_full_data_publish_are_mutually_exclusive(self) -> None:
        publish = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Publish_ServerRuntimeSet(",
        )
        command = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::RunValtanDraftCommand(",
        )
        admission = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Require_ValtanAuthoringAdmission(",
        )
        reload_body = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Reload()",
        )
        self.assertIn("SAVE_BUSY", publish)
        self.assertIn("PUBLISH_BUSY", command)
        self.assertIn("SAVE_BUSY", command)
        self.assertIn("Is_ServerRuntimeSetPublishRunning", admission)
        self.assertIn("PUBLISH_BUSY", reload_body)
        self.assertIn("m_valtanVerifiedReloadSourceRevision", reload_body)

    # unittest가 발견해 실행하는 계약 검사다. apply_committed에서 'Retry_ValtanProductPublishApply'의 존재를 확인한다.
    def test_balance_post_commit_retry_and_runtime_publish_do_not_conflate_success(self) -> None:
        apply_committed = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Apply_CommittedValtanProduct(",
        )
        self.assertIn("Retry_ValtanProductPublishApply", apply_committed)
        self.assertNotIn("return Save_ValtanProduct", apply_committed)

        render = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::Render()",
        )
        self.assertIn(
            "applied && m_valtanCommittedRevisionPendingReopen.empty()", render
        )
        retry_button = render[render.index(
            'ImGui::Button("Retry Product Publish / Apply##ValtanBalance")'
        ) :]
        self.assertIn("Retry_ValtanProductPublishApply", retry_button)
        self.assertIn("Get_ValtanPublishSourceRevision", retry_button)
        self.assertIn("Publish_ServerRuntimeSet(", retry_button)

    # unittest가 발견해 실행하는 계약 검사다. self.balance_h에서 'm_valtanCandidateApplyClass'의 존재를 확인한다.
    def test_candidate_apply_class_is_strict_and_blocks_hot_reload(self) -> None:
        self.assertIn("std::string applyClass;", self.balance_cpp)
        self.assertIn("bool hasApplyClassField = false;", self.balance_cpp)
        self.assertIn('payload->Find("applyClass")', self.balance_cpp)
        self.assertIn(
            'output.command != "PUBLISH_CANDIDATE"', self.balance_cpp
        )
        request_body = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::RequestValtanHotReload(",
        )
        self.assertIn("CValtanTuningCommandService::Get().ApplyCandidate(", request_body)
        self.assertIn("m_valtanCandidateRevision, m_valtanCandidateApplyClass", request_body)
        apply_body = function_body(
            self.tuning_command_cpp,
            "bool Client::CValtanTuningCommandService::ApplyCandidate(",
        )
        self.assertIn('ApplyClass != "HOT_RELOAD"', apply_body)
        self.assertIn('m_Snapshot.strApplyClass != "HOT_RELOAD"', self.tuning_command_cpp)
        self.assertIn(
            'm_valtanCandidateApplyClass == "HOT_RELOAD"', self.balance_cpp
        )
        self.assertIn("m_valtanCandidateApplyClass.clear();", self.balance_cpp)
        self.assertIn("Runtime activation: %s", self.balance_cpp)
        self.assertIn("m_valtanCandidateApplyClass", self.balance_h)
        self.assertIn("RequestValtanHotReload", self.balance_cpp)
        self.assertNotIn("Send_DataRevisionPrepareRequest", request_body)
        self.assertIn("Send_DataRevisionPrepareRequest", self.tuning_command_cpp)
        self.assertIn("GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK", self.tuning_command_cpp)
        self.assertIn("Has_PendingCommand()", self.balance_cpp)
        self.assertIn("!m_dirty", self.balance_cpp)
        self.assertIn("ServerActiveRevision.Is_Valid()", self.balance_cpp)

    # unittest가 발견해 실행하는 계약 검사다. save_product에서 'hadDirtyDraft'의 존재를 확인한다.
    def test_saved_gameplay_source_blocks_replay_until_exact_server_candidate(self) -> None:
        save_product = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Save_ValtanProduct(std::string& status)",
        )
        replay_gate = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Get_ServerActivePatternRevision(",
        )
        activation_gate = function_body(
            self.tuning_command_cpp,
            "Is_LatestGameplaySourceServerActive(std::string& strOutStatus) const",
        )
        exact_activation_gate = function_body(
            self.tuning_command_cpp,
            "Try_GetLatestGameplaySourceServerActiveRevision(",
        )
        reload_balance = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Reload()",
        )
        construct_balance = function_body(
            self.balance_cpp,
            "Client::CBalanceTool::CBalanceTool(const bool loadImmediately)",
        )

        self.assertEqual(
            3,
            save_product.count("Record_GameplaySourceActivationExpectation"),
            "publish failure, candidate publication, and apply preflight failure must each refresh the exact activation expectation",
        )
        self.assertIn("hadDirtyDraft", save_product)
        self.assertIn("m_valtanCandidateRevision", save_product)
        self.assertIn("m_valtanCandidateApplyClass", save_product)
        self.assertNotIn("Is_LatestGameplaySourceServerActive", replay_gate)
        self.assertIn("ServerActiveRevision", replay_gate)
        self.assertIn("activeRevision.Is_Valid()", replay_gate)
        self.assertIn(
            "Try_GetLatestGameplaySourceServerActiveRevision", activation_gate
        )
        self.assertIn("Read_RevisionObservation", exact_activation_gate)
        self.assertIn(
            "Observation.ServerActiveRevision == CandidateRevision",
            exact_activation_gate,
        )
        self.assertIn("outRevision = CandidateRevision", exact_activation_gate)
        self.assertIn("no admitted Product candidate", exact_activation_gate)
        self.assertIn("Has_GameplaySourceActivationExpectation", reload_balance)
        self.assertIn("A saved Valtan authoring head was resumed", reload_balance)
        self.assertIn("if (loadImmediately)", construct_balance)
        self.assertIn("Ensure_Initialized()", construct_balance)
        self.assertNotIn("Reload()", construct_balance)
        initialize_balance = function_body(
            self.balance_cpp, "bool Client::CBalanceTool::Ensure_Initialized()")
        self.assertIn("if (!Reload()", initialize_balance)
        self.assertIn("Record_GameplaySourceActivationExpectation", initialize_balance)
        self.assertIn("Runtime active pointer is unchanged", self.balance_cpp)
        self.assertIn("m_valtanAuthoringRevision", self.balance_h)
        self.assertIn("m_valtanCandidateRevision", self.balance_h)

    # unittest가 발견해 실행하는 계약 검사다. self.balance_h에서 'm_eValtanViewAdmission'의 존재를 확인한다.
    def test_balance_reload_preserves_rows_but_revokes_mutation_until_commit(self) -> None:
        reload_balance = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Reload()",
        )
        admission_gate = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Require_ValtanAuthoringAdmission(",
        )
        self.assertIn('#include "Loading_BossValtanView.h"', self.balance_h)
        self.assertIn("m_eValtanViewAdmission", self.balance_h)
        revoke = (
            "m_eValtanViewAdmission = bHadDisplayableValtanView ?"
        )
        self.assertIn(revoke, reload_balance)
        self.assertLess(
            reload_balance.index(revoke),
            reload_balance.index("CanonicalAdmission.Acquire("),
        )
        self.assertIn(
            "m_eValtanViewAdmission =\n\t\tVALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED",
            reload_balance,
        )
        self.assertIn(
            "Can_MutateValtanView(m_eValtanViewAdmission)", admission_gate
        )
        self.assertIn("m_valtanSourceJoin.state", admission_gate)
        self.assertIn("m_valtanSourceRevision.empty()", admission_gate)

    # unittest가 발견해 실행하는 계약 검사다. render에서 'Set_ValtanHighJumpAxeCountDraft'의 존재를 확인한다.
    def test_high_jump_axe_count_has_one_typed_normalization_boundary(self) -> None:
        getter = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Get_ValtanHighJumpAxeCountDraft(",
        )
        setter = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Set_ValtanHighJumpAxeCountDraft(",
        )
        for token in (
            '"VALTAN_HIGH_JUMP"',
            '"AIRBORNE"',
            '"event.valtan.high-jump.airborne.spawn-target-axe"',
            "m_valtanSourceRevision.empty()",
        ):
            self.assertIn(token, getter)
        for token in (
            "countPerAlivePlayer < 1u || countPerAlivePlayer > 8u",
            'candidate.layoutKind = "TARGET_CENTER"',
            'candidate.layoutKind = "RADIAL_AROUND_TARGET"',
            "360.0 /",
            "candidate.arenaRandomCount",
            "requiredCapacity > 64u",
            "MarkDirty(true)",
        ):
            self.assertIn(token, setter)
        render = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::RenderValtanManagedPattern(",
        )
        self.assertIn("Set_ValtanHighJumpAxeCountDraft", render)
        self.assertIn("SET_AXE_VOLLEY", self.balance_cpp)

        reload_body = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Reload()",
        )
        for token in (
            "object->iVolleyMaximumTotalObjects",
            "object->iSpawnScheduleCount",
            "object->iSpawnIntervalMs",
            "object->strArenaRandomKind",
            "object->iArenaRandomCount",
            "object->fArenaRandomRadiusM",
            "object->fArenaHeightToleranceM",
        ):
            self.assertIn(token, reload_body)
        restore = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::RestoreValtanSavedAuthoring(",
        )
        self.assertNotIn("3u != spawnCount", restore)
        self.assertNotIn("1333u != spawnIntervalMs", restore)
        self.assertNotIn("4u != arenaRandomCount", restore)
        self.assertIn("noArenaSupplement", restore)
        self.assertIn("hasArenaSupplement", restore)
        self.assertIn("countPerResolvedTarget = 0u", self.balance_h)
        self.assertNotIn("maximumTotalObjects = 36u", self.balance_h)

    # unittest가 발견해 실행하는 계약 검사다. self.network_cpp에서 'ValidateCurrentCandidatePresentationGeneration'의 존재를 확인한다.
    def test_client_current_generation_requires_exact_all_lane_artifacts(self) -> None:
        self.assertIn("ValidateCurrentCandidatePresentationGeneration", self.network_cpp)
        self.assertIn('"BYTE_IDENTICAL_TO_ACTIVE"', self.network_cpp)
        for lane in (
            "ANIMATION",
            "EFFECT",
            "COMBAT_VISUAL",
            "CAMERA",
            "WORLD_EVENT_SET",
        ):
            self.assertIn(f'"{lane}"', self.network_cpp)
        for field in (
            'artifact.Find("sha256")',
            'artifact.Find("repositorySourceSha256")',
            'ReadExactUnsigned(artifact, "bytes"',
        ):
            self.assertIn(field, self.network_cpp)
        self.assertIn("candidateSha != shaValue->Get_String()", self.network_cpp)
        self.assertIn(
            "baseline->second->strSha256 != sourceShaValue->Get_String()",
            self.network_cpp,
        )
        self.assertIn("response.strReason = staged ? std::string{}", self.network_cpp)
        self.assertIn("MAX_PRESENTATION_ALIAS_GENERATIONS", self.network_h)

    # unittest가 발견해 실행하는 계약 검사다. validator에서 'requiresReentry'의 부재를 확인한다.
    def test_live_apply_preflights_current_saved_generation_before_prepare(self) -> None:
        for token in (
            "PRESENTATION_CANDIDATE_PREFLIGHT_RESULT",
            "CURRENT_GENERATION_READY",
            "Preflight_PresentationCandidate",
        ):
            self.assertIn(token, self.network_h)
        validator = function_body(
            self.network_cpp,
            "bool ValidateCurrentCandidatePresentationGeneration(",
        )
        self.assertNotIn("requiresReentry", validator)
        self.assertIn("firstCurrentMismatch", validator)
        self.assertNotIn('"REENTRY_REQUIRED:', validator)
        self.assertIn("current saved typed", validator)
        self.assertLess(
            validator.index("candidateSha != shaValue->Get_String()"),
            validator.index("firstCurrentMismatch = relative"),
        )
        preflight = function_body(
            self.network_cpp,
            "CNetworkManager::Preflight_PresentationCandidate(",
        )
        self.assertIn("CapturePresentationArtifactBaseline(", preflight)
        self.assertIn("ValidateCurrentCandidatePresentationGeneration(", preflight)
        self.assertNotIn(
            "m_GameplayRevisionState.PresentationArtifactBaseline", preflight
        )

        submit = function_body(
            self.tuning_command_cpp,
            "bool Client::CValtanTuningCommandService::Submit_Candidate(",
        )
        self.assertIn("Preflight_PresentationCandidate(", submit)
        self.assertIn("return Reject(std::move(strOutStatus));", submit)
        self.assertLess(
            submit.index("Preflight_PresentationCandidate("),
            submit.index("Send_PrepareRequest(Request)"),
        )

    # unittest가 이 테스트 메서드를 실행한다. self.balance_cpp 안에 marker가 있는지 확인한다.
    def test_server_decision_trace_is_typed_bounded_and_visible(self) -> None:
        for marker in (
            "Send_ValtanDecisionTraceQuery",
            "S2C_VALTAN_DECISION_TRACE_RESPONSE",
            "m_ValtanDecisionTraceState",
            "iSubmittedAfterTraceSequence",
        ):
            self.assertIn(marker, self.network_cpp + self.network_h)
        for marker in (
            'SeparatorText("Server decision trace")',
            "DescribeValtanDecisionExclusions",
            "iAuthoredWeight",
            "iEffectiveWeight",
            "iCooldownRemainingTicks",
            "iRandomTicket",
            "LatestDefinitionRevision",
        ):
            self.assertIn(marker, self.balance_cpp)

    # unittest가 발견해 실행하는 계약 검사다. self.network_cpp에서 'AdmitDebugPresentationRevisionAtWorldEntry'의 부재를 확인한다.
    def test_world_entry_pins_server_revisions_without_physical_receipt_gate(self) -> None:
        self.assertNotIn("AdmitDebugPresentationRevisionAtWorldEntry", self.network_cpp)
        self.assertNotIn("retainedAliases", self.network_cpp)
        entry = self.packet_handler("S2C_ENTER_ACCEPTED", "Handle_EnterAccepted")
        self.assertIn("CapturePresentationArtifactBaseline(", entry)
        baseline_capture = function_body(
            entry, "if (!hasPresentationArtifactBaseline)"
        )
        self.assertNotIn("Fail_Protocol(", baseline_capture)
        self.assertNotIn("return;", baseline_capture)
        self.assertNotIn("CLIENT_ENTRY_PRESENTATION_BASELINE_FAILED", entry)
        self.assertIn('"presentation.baseline-unavailable"', baseline_capture)
        self.assertIn("stagedPresentationArtifactBaseline.clear()", baseline_capture)
        self.assertIn("stagedPresentationReceipt = {}", baseline_capture)
        decode_failure = function_body(entry, "if (!Read_Message(reader, accepted)")
        self.assertIn("Fail_Protocol(", decode_failure)
        self.assertIn("CLIENT_MESSAGE_DECODE_FAILED", decode_failure)
        self.assertIn("return;", decode_failure)
        self.assertIn("stagedPresentationAliases", entry)
        self.assertIn("const auto admitEntryRevision", entry)
        self.assertIn("if (!admitEntryRevision", entry)
        self.assertIn("if (!revision.Is_Valid())", entry)
        self.assertNotIn("ValidateCurrentCandidatePresentationGeneration", entry)
        self.assertNotIn("PresentationGenerationId", entry)
        self.assertNotIn("strSha256", entry)
        self.assertNotIn("iBytes", entry)
        self.assertNotIn("Gameplay.bootstrap", entry)
        self.assertNotIn(
            "Release Client received pinned presentation revisions", entry
        )
        self.assertNotIn(
            "Release world-entry revision does not match packaged", entry
        )
        self.assertIn(
            "stagedPresentationReceipt.ServerGameplayRevision =", entry
        )
        self.assertRegex(
            entry,
            r"m_GameplayRevisionState\.hasPresentationArtifactBaseline\s*=\s*"
            r"hasPresentationArtifactBaseline;",
        )
        self.assertIn("m_GameplayRevisionState.isPresentationIsolated = true", entry)
        self.assertIn("Reload the presentation sources", entry)
        self.assertIn(
            "hasPendingEntryPresentationBaselineRecovery", entry
        )
        self.assertIn(
            "stagedPresentationDiagnostic.Is_AutomaticRetryable()", entry
        )
        self.assertNotIn("status.find(\"Win32 33\")", self.network_cpp)
        self.assertIn(
            "ENTRY_PRESENTATION_BASELINE_RETRY_MILLISECONDS", entry
        )
        self.assertLess(
            entry.index("if (!admitEntryRevision"),
            entry.index("Reset_WorldInboundState();"),
        )
        admission_failure = function_body(entry, "if (!admitEntryRevision(")
        self.assertIn("Fail_Protocol(", admission_failure)
        self.assertIn("WSAEINVAL", admission_failure)
        self.assertIn("CLIENT_ENTRY_PRESENTATION_REVISION_FAILED", admission_failure)
        self.assertIn("entryAdmissionFailure", admission_failure)
        self.assertIn("return;", admission_failure)
        self.assertLess(
            entry.index("CLIENT_ENTRY_PRESENTATION_REVISION_FAILED"),
            entry.index("m_hasPendingEnterAccepted = true;"),
        )
        self.assertIn("hasOutstandingPrepareRequest", self.network_h)
        self.assertIn("const bool matchesStaged", self.network_cpp)
        self.assertIn("const bool matchesOutstanding", self.network_cpp)
        self.assertIn("if (matchesStaged)", self.network_cpp)
        self.assertIn(
            "result.ActiveRevision !=\n\t\t\t\tm_GameplayRevisionState.ServerActiveRevision",
            self.network_cpp,
        )
        self.assertIn("Prune_PresentationAliases", self.network_cpp)
        self.assertIn("ManifestMatchesRevisionIdentity", self.network_cpp)
        self.assertIn("HashBytesSha256(identityText", self.network_cpp)
        snapshot = self.packet_handler("S2C_WORLD_SNAPSHOT", "Handle_WorldSnapshot")
        revision_failure = function_body(snapshot, "if (snapshot.ActiveGameplayRevision !=")
        self.assertIn("Fail_Protocol(", revision_failure)
        self.assertIn("CLIENT_INVALID_SERVER_RESPONSE", revision_failure)
        self.assertIn("return;", revision_failure)
        self.assertLess(
            snapshot.index("if (snapshot.ActiveGameplayRevision !="),
            snapshot.index("Record_WorldRevisionSet("),
        )

    # unittest가 발견해 실행하는 계약 검사다. validate에서 'GENERATION_CHANGED'의 존재를 확인한다.
    def test_presentation_reopen_uses_current_typed_closure_and_transaction_guard(self) -> None:
        acquire = function_body(
            self.presentation_admission_cpp,
            "bool Client::CValtanPresentationGenerationReadAdmission::Acquire_ReceiptFromRoot(",
        )
        self.assertIn("if (!ExpectedServerRevision.Is_Valid())", acquire)
        self.assertIn("(void)ExpectedReceipt", acquire)
        self.assertIn(
            "physical.ServerGameplayRevision = ExpectedServerRevision", acquire
        )
        self.assertIn("m_pState->Receipt = physical", acquire)
        for stale_gate in (
            "ExpectedReceipt.Is_Valid()",
            "ExpectedReceipt.ServerGameplayRevision",
            "ExpectedReceipt.PresentationGenerationId",
            "sameInventory",
            "current.strRelativePath == expected.strRelativePath",
        ):
            self.assertNotIn(stale_gate, acquire)

        validate_wrapper = function_body(
            self.presentation_admission_cpp,
            "Validate_StillCurrent(std::string& strOutStatus) const",
        )
        self.assertIn("Validate_StillCurrent(Diagnostic)", validate_wrapper)
        validate = function_body(
            self.presentation_admission_cpp,
            "Validate_StillCurrent(\n"
            "\t\tVALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic) const",
        )
        self.assertIn(
            "m_pState->CanonicalAdmission->Validate_StillCurrent", validate
        )
        self.assertIn("physical != m_pState->Receipt", validate)
        self.assertIn("GENERATION_CHANGED", validate)

        exact = function_body(
            self.presentation_admission_cpp,
            "bool Client::CValtanPresentationGenerationReadAdmission::\n"
            "\tAcquire_ExactReceiptFromRoot(",
        )
        self.assertIn("ExpectedReceipt.Is_Valid()", exact)
        self.assertIn(
            "ExpectedReceipt.ServerGameplayRevision != ExpectedServerRevision",
            exact,
        )
        self.assertIn("physical != ExpectedReceipt", exact)
        self.assertIn("m_pState.reset()", exact)

        native = self.presentation_admission_native_tests
        for marker in (
            "stale world-entry generation/inventory blocked the current typed closure",
            "changed local presentation bytes were compared with the world-entry receipt",
            "concurrent presentation write passed the transactional currentness check",
        ):
            self.assertIn(marker, native)

    # unittest가 발견해 실행하는 계약 검사다. stage에서 'Discard_StagedPresentationAlias'의 부재를 확인한다.
    def test_revision_stage_survives_overlap_and_stale_commit(self) -> None:
        stage = function_body(
            self.network_cpp,
            "bool CNetworkManager::Stage_ByteIdenticalPresentationAlias(",
        )
        self.assertNotIn("Discard_StagedPresentationAlias", stage)
        self.assertIn("const bool isExactRetransmit", stage)
        self.assertIn("Exact revision prepare retransmit is already staged", stage)
        self.assertIn("Overlapping or stale revision prepare was rejected", stage)
        self.assertLess(
            stage.index("if (m_GameplayRevisionState.hasStagedPresentationAlias)"),
            stage.index("ValidateCurrentCandidatePresentationGeneration"),
        )
        self.assertIn("StagedPresentationReceipt", stage)
        self.assertIn("m_pStagedPresentationAdmission", stage)

        commit = function_body(
            self.network_cpp,
            "bool CNetworkManager::Commit_StagedPresentationAlias(",
        )
        stale_commit = commit[
            commit.index("if (!isAlreadyActiveIdempotentCommit &&") :
            commit.index("if (!isAlreadyActiveIdempotentCommit &&\n\t\t!Is_PresentationRevisionAvailable")
        ]
        self.assertIn("return false;", stale_commit)
        self.assertNotIn("Discard_StagedPresentationAlias", stale_commit)
        self.assertIn("AvailablePresentationReceipts.push_back", commit)
        discard = function_body(
            self.network_cpp,
            "void CNetworkManager::Discard_StagedPresentationAlias() noexcept",
        )
        self.assertIn("StagedPresentationReceipt = {}", discard)
        self.assertIn("m_pStagedPresentationAdmission.reset()", discard)

        self.assertIn("const bool matchesRejectedPrepare", commit)
        self.assertIn("hasRejectedPrepareAwaitingAbort", commit)
        self.assertIn("RejectedPrepareBaseRevision ==", commit)
        self.assertIn("RejectedPrepareCandidateRevision ==", commit)
        self.assertIn(
            "!matchesStaged && !matchesOutstanding && !matchesRejectedPrepare",
            commit,
        )
        self.assertIn(
            "m_GameplayRevisionState.hasRejectedPrepareAwaitingAbort = false;",
            commit,
        )

        handler = self.packet_handler("S2C_DATA_REVISION_RESULT", "Handle_DataRevisionResult")
        failure = handler.index("if (!presentationCommitted)")
        fail_close = handler.index("Fail_Protocol(WSAEINVAL);", failure)
        active_write = handler.index("if (DATA_REVISION_RESULT::COMMITTED")
        self.assertLess(failure, fail_close)
        self.assertLess(fail_close, active_write)

    # unittest가 이 테스트 메서드를 실행한다. self.balance_cpp 안에 field가 있는지 확인한다.
    def test_pipeline_result_is_parsed_as_a_structured_contract(self) -> None:
        self.assertIn('"lostark.valtan-tuning-command-result"', self.balance_cpp)
        for field in (
            'ReadString(root, "command", output.command)',
            'root.Find("sourceRevision")',
            'root.Find("candidateRevision")',
            'Field(root, "errors", DATA_JSON_TYPE::ARRAY)',
            'Field(root, "payload", DATA_JSON_TYPE::OBJECT)',
        ):
            self.assertIn(field, self.balance_cpp)

    # unittest가 발견해 실행하는 계약 검사다. self.balance_cpp에서 'Data/Valtan/Valtan.pattern.v2.json'의 부재를 확인한다.
    def test_saved_authoring_head_is_resumed_through_strict_pipeline_admission(self) -> None:
        for marker in (
            "QueryValtanSourceRevision",
            "RestoreValtanSavedAuthoring",
            "Intermediate/ValtanTuningAuthoring/current-authoring.json",
            "lostark.valtan-tuning-authoring-pointer",
            "Data/Valtan/Valtan.gameplay.json",
            "Data/Valtan/Valtan.presentation.json",
            "Load_FromAuthoringPaths",
            "VALTAN_PATTERN_TREE_LOAD_POLICY::RESTORE_AUTHORING_SNAPSHOT",
            "lostark.valtan-gameplay-authoring",
            "Data/Balance/BossProfiles.json",
            "Data/Balance/DamageProfiles.json",
            'L"-Mode ValidateDraft -DraftPatchPath',
            '\\"operations\\": []',
            'validationResult.command != "VALIDATE_DRAFT"',
            "ResolveFixedValtanAuthoringPath",
            "FILE_ATTRIBUTE_REPARSE_POINT",
        ):
            self.assertIn(marker, self.balance_cpp)
        self.assertNotIn("Data/Valtan/Valtan.pattern.v2.json", self.balance_cpp)
        self.assertIn("m_valtanAuthoringRevision = std::move(valtanAuthoringRevision)", self.balance_cpp)
        self.assertIn("m_loadedValtanPatternTree = m_valtanPatternTree", self.balance_cpp)

    # unittest가 발견해 실행하는 계약 검사다. restore_body에서 'Valtan.pattern.v2.json'의 부재를 확인한다.
    def test_saved_authoring_overlay_commits_only_after_every_staged_check(self) -> None:
        reload_body = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Reload()",
        )
        query = reload_body.index("QueryValtanSourceRevision")
        restore = reload_body.index("RestoreValtanSavedAuthoring")
        commit = reload_body.index("m_players = std::move(players)")
        self.assertLess(query, restore)
        self.assertLess(restore, commit)
        restore_body = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::RestoreValtanSavedAuthoring(",
        )
        for marker in (
            "savedBossIds.insert",
            "savedDamageIds.insert",
            "patternTree = std::move(savedPatternTree)",
            "typed sets/windows/mechanics",
            "savedPatternIds.insert",
            "savedStageIds.insert",
            "FindValtanPattern(patternTree, patternId)",
            "FindValtanStage(*targetPattern, stageId)",
            "ReadTextFile(pointerPath) != admittedPointerBytes",
        ):
            self.assertIn(marker, restore_body)
        strict_join = restore_body.index("Load_FromAuthoringPaths(")
        stage_joined_tree = restore_body.index(
            "patternTree = std::move(savedPatternTree)", strict_join
        )
        gameplay_restore = restore_body.index(
            "ReadAbsoluteJsonObject(gameplayPath", stage_joined_tree
        )
        pointer_cas = restore_body.index(
            "ReadTextFile(pointerPath) != admittedPointerBytes", gameplay_restore
        )
        self.assertLess(strict_join, stage_joined_tree)
        self.assertLess(stage_joined_tree, gameplay_restore)
        self.assertLess(gameplay_restore, pointer_cas)
        self.assertIn("gameplayPath, presentationPath", restore_body)
        self.assertIn(
            "VALTAN_PATTERN_TREE_LOAD_POLICY::RESTORE_AUTHORING_SNAPSHOT",
            restore_body,
        )
        self.assertNotIn("ReadAbsoluteJsonObject(presentationPath", restore_body)
        self.assertNotIn("Valtan.pattern.v2.json", restore_body)

    # unittest가 이 테스트 메서드를 실행한다. self.balance_cpp 안에 marker가 있는지 확인한다.
    def test_per_window_weight_enabled_and_mechanic_ops_are_typed(self) -> None:
        for marker in (
            "Managed selection windows (next Server decision)",
            "Post-109 legacy rotations (read-only)",
            "SET_PATTERN_WEIGHT",
            "SET_PATTERN_ENABLED",
            "SET_MECHANIC_TRIGGER",
            "selectionSet.strSelectionSetId",
            "mechanic.strMechanicId",
            "Same-bar trigger order",
            "Compatibility fallback is read-only",
            "Phase boundary health is read-only until windows and legacy rotation topology can change atomically.",
            '"VALTAN_ARENA_BREAK_109" == mechanic.strPatternId',
        ):
            self.assertIn(marker, self.balance_cpp)
        draft = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::BuildValtanDraftPatch(",
        )
        self.assertNotIn(
            "for (const VALTAN_NORMAL_SELECTION_RANGE_VIEW& range", draft
        )
        self.assertIn("candidate.iWeight != loadedCandidate->iWeight", draft)
        self.assertIn("candidate.bEnabled != loadedCandidate->bEnabled", draft)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_ordinary_branch_retarget_is_forward_and_has_one_mutable_field(self) -> None:
        getter = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Get_ValtanStageBranchDrafts(",
        )
        setter = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Set_ValtanStageBranchDraft(",
        )
        draft = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::BuildValtanDraftPatch(",
        )
        self.assertIn("auto candidate = source", getter)
        self.assertIn("for (++candidate; candidate != pattern->Stages.end()", getter)
        self.assertIn("IsForwardValtanStageActionTarget(", setter)
        self.assertIn("forward same-pattern Stage action", setter)
        self.assertIn('"COUNTER_HIT" == branch.outcome', setter)
        self.assertIn('"TIMEOUT" == branch.outcome', setter)
        self.assertIn('operation << "    { \\"op\\": \\"SET_STAGE_BRANCH\\"', draft)
        self.assertIn("IsForwardValtanStageActionTarget(", draft)
        self.assertIn(
            "branch.strNextPatternId != loadedBranch.strNextPatternId",
            draft,
        )
        self.assertNotIn(
            "branches[branchIndex]->strNextActionId !=",
            draft,
            "the branch target is mutable; Stage/outcome remain the stable identity",
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 data_solution._folder_guid 호출 경로를 검사한다.
    def test_valtan_sources_are_unique_data_solution_items(self) -> None:
        solution = self.solution
        blocks = list(data_solution._PROJECT.finditer(solution))
        data_id = data_solution._folder_guid(pathlib.PurePosixPath("Data"))
        valtan_id = data_solution._folder_guid(pathlib.PurePosixPath("Data/Valtan"))
        folders = {block["guid"]: block for block in blocks if block["kind"] == data_solution._FOLDER_TYPE}
        for guid, name in ((data_id, "Data"), (valtan_id, "Valtan")):
            self.assertEqual((name, name), (folders[guid]["name"], folders[guid]["path"]))
        nested = data_solution._NESTED.search(solution)
        self.assertIsNotNone(nested)
        parents = {}
        for line in nested["body"].splitlines():
            if not line.strip():
                continue
            edge = data_solution._PARENT.fullmatch(line.strip())
            self.assertIsNotNone(edge, line)
            self.assertNotIn(edge[1], parents, line)
            parents[edge[1]] = edge[2]
        self.assertNotIn(data_id, parents)
        self.assertEqual(data_id, parents[valtan_id])

        # SolutionItems의 표시 경로와 실제 대상 양쪽을 확인해 별칭과 다른 폴더의 중복도 찾는다.
        items = []
        for block in blocks:
            section = re.search(r"ProjectSection\(SolutionItems\) = preProject\s*\n(.*?)EndProjectSection",
                                block.group(), re.DOTALL)
            if section:
                for line in section[1].splitlines():
                    if line.strip():
                        display, target = line.strip().split(" = ", 1)
                        items.append((block["guid"], display, target))

        # 두 MSBuild 문서의 Include는 프로젝트 디렉터리 기준이다.
        client_includes = []
        for document in (self.project, self.filters):
            for element in ET.fromstring(document).iter():
                include = element.get("Include")
                if not include or element.tag.endswith("}Filter"):
                    continue
                include = include.replace("$(ProjectDir)", "").replace("$(SolutionDir)", "..\\..\\")
                include = include.replace("$(MSBuildProjectDirectory)\\", "")
                for part in include.split(";"):
                    client_includes.append(ntpath.normcase(ntpath.normpath(ntpath.join("Client\\Default", part))))

        for suffix in ("pattern", "gameplay", "presentation", "combatobjects", "worldeventsets", "legacy-compatibility"):
            relative = f"Data\\Valtan\\Valtan.{suffix}.json"
            key = ntpath.normcase(relative)
            with self.subTest(source=relative):
                self.assertTrue((ROOT / pathlib.PureWindowsPath(relative).as_posix()).is_file())
                links = [(owner, label, target) for owner, label, target in items
                         if key in (ntpath.normcase(ntpath.normpath(label)), ntpath.normcase(ntpath.normpath(target)))]
                self.assertEqual([(valtan_id, relative, relative)], links)
                self.assertFalse(any(fnmatch.fnmatchcase(key, pattern) for pattern in client_includes), relative)

    # unittest가 발견해 실행하는 계약 검사다. self.valtan_projector에서 'project-products'의 존재를 확인한다.
    def test_split_products_drive_client_and_server_builds(self) -> None:
        valtan_domain = next(
            row for row in self.build_domains["domains"]
            if row["id"] == "valtan.product"
        )
        self.assertEqual("validation", valtan_domain["kind"])
        self.assertCountEqual(["Core", "FullDiagnostic"], valtan_domain["profiles"])
        self.assertIn("Data/Valtan/**", valtan_domain["inputs"])
        self.assertEqual([], valtan_domain["outputs"])
        self.assertEqual([], valtan_domain["requiredOutputPatterns"])
        self.assertIn(
            "Tools/ValtanPipeline/Project-ValtanPatternMaster.ps1",
            valtan_domain["action"]["arguments"],
        )
        self.assertIn("Validate", valtan_domain["action"]["arguments"])
        gameplay_domain = next(
            row for row in self.build_domains["domains"]
            if row["id"] == "gameplay.balance"
        )
        self.assertEqual("publisher", gameplay_domain["kind"])
        self.assertCountEqual(["Core", "FullDiagnostic"], gameplay_domain["profiles"])
        for source in ("Data/Valtan/**", "Data/Encounters/Valtan/**",
                       "Data/Animation/Authored/Valtan/Valtan.patternbindings.json"):
            self.assertIn(source, gameplay_domain["inputs"])
        for output in ("Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap",
                       "Server/Bin/DataFiles/Gameplay/ValtanPresentationGenerations/*.json"):
            self.assertIn(output, gameplay_domain["outputs"])
            self.assertIn(output, gameplay_domain["requiredOutputPatterns"])
        action = gameplay_domain["action"]["arguments"]
        self.assertEqual("Publish", action[action.index("-Mode") + 1])
        self.assertIn(
            "Tools/GameplayPipeline/Publish-GameplayBalance.ps1",
            gameplay_domain["action"]["arguments"],
        )
        self.assertIn("-SkipValtanSplitProjection", gameplay_domain["action"]["arguments"])
        self.assertIn("-Mode Validate", self.gameplay_publisher)
        self.assertNotIn("if ($Mode -eq 'Publish') { 'PublishV2' }", self.gameplay_publisher)
        self.assertIn('project-products', self.valtan_projector)
        self.assertNotIn('ValtanChargeImpactActions.json', self.gameplay_publisher)
        self.assertIn("[string]$_.outcome -ceq 'WALL_CONTACT'", self.gameplay_publisher)
        self.assertIn("[string]$motion.kind -cne 'FORWARD'", self.gameplay_publisher)
        self.assertIn("stageKind -cne 'GROGGY'", self.gameplay_publisher)

        # 현재 설치된 bootstrap이 가리키는 불변 영수증을 읽는다. 이전 세대나 새 초안은 이 판정의 입력이 아니다.
        with (GAMEPLAY_RUNTIME / "Gameplay.bootstrap").open(encoding="utf-8") as source:
            generations = [line.rstrip("\r\n").split("\t") for line in source
                           if line.startswith("PATTERNPRESENTATIONGENERATION\tENCOUNTER_VALTAN\t")]
        self.assertEqual(1, len(generations))
        self.assertEqual(3, len(generations[0]))
        generation = generations[0][2]
        self.assertRegex(generation, r"^[0-9a-f]{64}$")
        receipt = (GAMEPLAY_RUNTIME / "ValtanPresentationGenerations" / (generation + ".json")).read_bytes()
        self.assertEqual(generation, hashlib.sha256(receipt).hexdigest())
        manifest = json.loads(receipt)
        self.assertEqual("lostark.valtan-presentation-generation", manifest["schema"])
        self.assertEqual(1, manifest["formatVersion"])
        paths = {row["path"] for row in manifest["artifacts"]}
        self.assertIn("Data/Animation/Authored/Valtan/Valtan.patternbindings.json", paths)
        self.assertIn("Data/Animation/Authored/Valtan/Valtan.patterneffectcues.json", paths)


if __name__ == "__main__":
    unittest.main(verbosity=2)
