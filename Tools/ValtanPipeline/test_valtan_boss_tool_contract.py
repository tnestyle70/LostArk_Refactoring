#!/usr/bin/env python3
"""Static admission for the minimal Server-authoritative Valtan Boss Tool."""

from __future__ import annotations

import pathlib
import json
import re
import sys
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools/Build"))
from cpp_source_domains import read_cpp_domain, read_source_text

sys.path.insert(0, str(ROOT / "Tools/ValtanPipeline"))
import valtan_tuning_pipeline as tuning_pipeline  # noqa: E402
BOSS_CPP = ROOT / "Client/Private/ValtanBossTool.cpp"
BOSS_H = ROOT / "Client/Public/ValtanBossTool.h"
BALANCE_CPP = ROOT / "Client/Private/BalanceTool.cpp"
BALANCE_H = ROOT / "Client/Public/BalanceTool.h"
EFFECT_CPP = ROOT / "Client/Private/Effect_Tool.cpp"
EFFECT_H = ROOT / "Client/Public/Effect_Tool.h"
MAIN_CPP = ROOT / "Client/Private/MainApp.cpp"
MAIN_H = ROOT / "Client/Public/MainApp.h"
LEVEL_CPP = ROOT / "Client/Private/Level_ValtanArena.cpp"
TREE_CPP = ROOT / "Client/Private/ValtanPatternTree.cpp"
TREE_H = ROOT / "Client/Public/ValtanPatternTree.h"
HUD_H = ROOT / "Client/Public/CombatHUDViewModel.h"
NETWORK_CPP = ROOT / "Client/Private/NetworkManager.cpp"
NETWORK_H = ROOT / "Client/Public/NetworkManager.h"
SERVER_ROOM = ROOT / "Server/Private/GameRoom.cpp"
SERVER_TESTS = ROOT / "Server/Private/ServerGameplayContractTests.cpp"
PRESENTATION_ADMISSION_NATIVE_TESTS = (
    ROOT
    / "Tools/BossToolTests/Private/"
    "ValtanPresentationGenerationAdmissionContractTests.cpp"
)
PROJECT = ROOT / "Client/Default/Client.vcxproj"
FILTERS = ROOT / "Client/Default/Client.vcxproj.filters"
GAMEPLAY = ROOT / "Data/Valtan/Valtan.gameplay.json"

EXPECTED_TERRAIN_CORE_CONTRACTS = {
    "VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK": {
        "healthBar": 84,
        "impactActionId": "valtan.mechanic.terrain-destruction-3.impact",
        "worldEventSetId":
            "worldeventset.valtan.terrain-destruction-3.floor84",
    },
    "VALTAN_TERRAIN_DESTRUCTION_9_OCLOCK": {
        "healthBar": 30,
        "impactActionId": "valtan.mechanic.terrain-destruction-9.impact",
        "worldEventSetId":
            "worldeventset.valtan.terrain-destruction-9.floor30",
    },
}


# 대표 호출 위치 · ValtanValtanBossToolContractTests.test_project_and_f1_hub_register_one_boss_tool (source에 self.main_cpp 전달)
# depth == 0 조건에 해당하면 source[opening:cursor + 1]를 즉시 반환한다.
def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 0
    for cursor in range(opening, len(source)):
        token = source[cursor]
        if token == "{":
            depth += 1
        elif token == "}":
            depth -= 1
            if depth == 0:
                return source[opening : cursor + 1]
    raise AssertionError(f"unterminated function body: {signature}")


class ValtanValtanBossToolContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 BOSS_CPP.read_text도 호출한다.
    # BOSS_CPP 경로에서 텍스트를 읽어 입력으로 사용한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.boss_cpp = BOSS_CPP.read_text(encoding="utf-8")
        cls.boss_h = BOSS_H.read_text(encoding="utf-8")
        cls.balance_cpp = BALANCE_CPP.read_text(encoding="utf-8")
        cls.balance_h = BALANCE_H.read_text(encoding="utf-8")
        cls.effect_cpp = read_source_text(EFFECT_CPP, encoding="utf-8")
        cls.effect_h = EFFECT_H.read_text(encoding="utf-8")
        cls.main_cpp = read_source_text(MAIN_CPP, encoding="utf-8")
        cls.main_h = (ROOT / "Client/Public/DevTool_Manager.h").read_text(encoding="utf-8")
        cls.level_cpp = LEVEL_CPP.read_text(encoding="utf-8")
        cls.tree_cpp = TREE_CPP.read_text(encoding="utf-8")
        cls.tree_h = TREE_H.read_text(encoding="utf-8")
        cls.hud_h = HUD_H.read_text(encoding="utf-8")
        cls.network_cpp = read_source_text(NETWORK_CPP, encoding="utf-8")
        cls.network_h = NETWORK_H.read_text(encoding="utf-8")
        cls.server_room = read_source_text(SERVER_ROOM, encoding="utf-8")
        cls.server_tests = read_cpp_domain(ROOT / "Server", "ServerGameplayContractTests")
        cls.presentation_admission_native_tests = (
            PRESENTATION_ADMISSION_NATIVE_TESTS.read_text(encoding="utf-8")
        )
        cls.project = PROJECT.read_text(encoding="utf-8")
        cls.filters = FILTERS.read_text(encoding="utf-8")
        cls.gameplay = json.loads(GAMEPLAY.read_text(encoding="utf-8"))

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 source.count 호출 경로를 검사한다.
    def test_project_and_f1_hub_register_one_boss_tool(self) -> None:
        for source in (self.project, self.filters):
            self.assertEqual(1, source.count("ValtanBossTool.h"))
            self.assertEqual(1, source.count("ValtanBossTool.cpp"))
        hub = (ROOT / "Client/Private/Tools/Developer/DeveloperHubPanel.cpp").read_text(encoding="utf-8-sig")
        tool_ids = (ROOT / "Client/Public/DeveloperToolId.h").read_text(encoding="utf-8-sig")
        sessions = (ROOT / "Client/Public/ActionWorkbenchSessions.h").read_text(encoding="utf-8-sig")
        self.assertIn("VALTAN_BOSS,", tool_ids)
        self.assertIn("VALTAN_LOGIC_PATTERN,", tool_ids)
        self.assertIn("unique_ptr<CValtanBossTool>", sessions)
        self.assertNotIn("unique_ptr<CValtanBossTool>", self.main_h)
        registry = (ROOT / "Client/Private/Tools/Developer/DeveloperToolRegistry.cpp").read_text(encoding="utf-8-sig")
        self.assertIn("Render_ToolCell(entry.label, entry.tool)", hub)
        for tool, label, handler, call in (("VALTAN_BOSS", "Valtan Boss Tool", "ValtanBoss", "Open()"),
                                           ("VALTAN_LOGIC_PATTERN", "Valtan Logic Pattern", "ValtanLogic", "Open_LogicPattern()")):
            rows = [line for line in registry.splitlines() if f".tool = Tool::{tool}," in line]
            self.assertEqual(1, len(rows))
            self.assertIn(f'.label = "{label}"', rows[0])
            self.assertIn(f".activate = Action::{handler}", rows[0])
            self.assertIn(f"m_ActionWorkbenches.ValtanBoss()->{call}", function_body(registry, f"static HRESULT {handler}("))

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 source.count 호출 경로를 검사한다.
    def test_logic_pattern_is_a_large_live_read_only_sibling_window(self) -> None:
        for source in (self.project, self.filters):
            for file_name in (
                "BossLogicFlowView.h",
                "BossLogicFlowViewModel.cpp",
                "BossLogicFlowRenderer.cpp",
            ):
                self.assertEqual(1, source.count(file_name))
        self.assertIn('ImGui::BeginTabItem("Logic Flow")', self.boss_cpp)
        self.assertIn("void Render_LogicFlowTab();", self.boss_h)
        deep_link = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_LogicFlowTab()",
        )
        self.assertIn(
            'ImGui::Button("Open Large Valtan Logic Pattern Window")', deep_link
        )
        self.assertIn("Open_LogicPattern()", deep_link)
        window = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_LogicPatternWindow()",
        )
        self.assertIn('ImGui::Begin("Valtan Logic Pattern"', window)
        self.assertIn("Render_LogicPatternContent()", window)
        render = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_LogicPatternContent()",
        )
        for marker in (
            '"Current Flow: %s | Slot %u / %u | %s"',
            "FlowPlayback.iPatternSequence == Boss.iPatternSequence",
            "CBossLogicFlowRenderer::Render(",
            "Context.bAllowSelection = true",
            "Render_LogicPatternInspector",
        ):
            self.assertIn(marker, render)
        self.assertIn("CBossLogicFlowViewModel::Project(", self.boss_cpp)
        for forbidden in (
            "m_FlowDocument.Move_",
            "m_FlowDocument.Remove_",
            "m_FlowDocument.Connect_",
            "CValtanPatternFlowService::Get().Start(",
            "CValtanPatternTestService::Get().Submit(",
        ):
            self.assertNotIn(forbidden, render)

    # unittest가 발견해 실행하는 계약 검사다. query에서 'Pattern.Stages'의 존재를 확인한다.
    def test_counter_badge_is_data_driven_and_adjacent_to_sequence(self) -> None:
        flow_h = (ROOT / "Client/Public/BossLogicFlowView.h").read_text(
            encoding="utf-8"
        )
        flow_cpp = (
            ROOT / "Client/Private/BossLogicFlowViewModel.cpp"
        ).read_text(encoding="utf-8")
        query = function_body(
            flow_cpp,
            "bool Client::CBossLogicFlowViewModel::Has_CounterHitBranch(",
        )
        self.assertIn("Pattern.Stages", query)
        self.assertIn("Stage.Branches", query)
        self.assertIn('"COUNTER_HIT" == Branch.strOutcome', query)
        self.assertNotRegex(query, r'"VALTAN_[A-Z0-9_]+"')
        self.assertIn("bool bHasCounterHitBranch = false;", flow_h)

        projection = function_body(
            flow_cpp, "bool Client::CBossLogicFlowViewModel::Project("
        )
        self.assertIn(
            "Staged.bHasCounterHitBranch = Has_CounterHitBranch(Pattern);",
            projection,
        )

        logic_tab = function_body(
            self.boss_cpp, "void Client::CValtanBossTool::Render_LogicFlowTab()"
        )
        self.assertIn("Find_TestPattern(Boss.strPatternId)", logic_tab)
        self.assertIn('ImGui::Text("Server live: %s | Sequence %u"', logic_tab)
        self.assertIn("Render_LogicCounterBadge(bHasCounterHitBranch)", logic_tab)

        inspector = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_LogicPatternInspector(",
        )
        self.assertIn('ImGui::Text("Sequence %u"', inspector)
        self.assertIn(
            "Render_LogicCounterBadge(m_LogicFlowView.bHasCounterHitBranch)",
            inspector,
        )

    # unittest가 이 테스트 메서드를 실행한다. self.boss_cpp 안에 forbidden가 없는지 확인한다.
    def test_tool_reuses_product_views_and_typed_server_commands(self) -> None:
        for marker in (
            "CValtanPatternTree::Load",
            "CValtanPatternTestService::Get().Submit",
            "CCombatHUDViewModel::Get().Get_Boss",
            "CValtanCinematicCameraDocument",
            "CValtanPatternFlowDocument",
            "Request_RevivePlayer",
        ):
            self.assertIn(marker, self.boss_cpp + self.boss_h)
        for forbidden in (
            "Send_ValtanPattern",
            "PlayAnimation",
            "Play_Animation",
            "Spawn_Effect",
            "Create_Effect",
            "CDataJson::Parse",
        ):
            self.assertNotIn(forbidden, self.boss_cpp)

    # unittest가 발견해 실행하는 계약 검사다. render에서 'Stage.ProductCues'의 존재를 확인한다.
    def test_linked_effect_request_contains_only_exact_stable_identity(self) -> None:
        request = function_body(
            self.effect_h,
            "struct EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST final",
        )
        self.assertEqual(
            [
                "strPatternId", "strStageId", "strCueOccurrenceId",
                "strEffectAssetId",
            ],
            re.findall(r"std::string\s+(\w+)\s*;", request),
        )
        self.assertEqual(4, request.count(";"))
        render = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_ConnectionSummary(",
        )
        compact = re.sub(r"\s+", "", render)
        self.assertIn('ImGui::Button("EditLinkedEffect")', compact)
        for destination, source in (
            ("PatternId", "Pattern.strPatternId"),
            ("StageId", "Stage.strStageId"),
            ("CueOccurrenceId", "Cue.strOccurrenceId"),
            ("EffectAssetId", "Cue.strEffectAssetId"),
        ):
            assignment = f"m_strEffectToolOpen{destination}={source};"
            self.assertIn(assignment, compact)
            self.assertLess(
                compact.index(assignment),
                compact.index("m_hasEffectToolOpenRequest=true;"),
            )
        self.assertIn("Stage.ProductCues", render)
        self.assertNotIn("Open_ValtanProductEffect", render)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 compact.endswith 호출 경로를 검사한다.
    def test_linked_effect_request_is_consumed_exactly_once(self) -> None:
        consume = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Consume_EffectToolOpenRequest(",
        )
        compact = re.sub(r"\s+", "", consume)
        self.assertIn("if(!m_hasEffectToolOpenRequest)returnfalse;", compact)
        for field in (
            "PatternId", "StageId", "CueOccurrenceId", "EffectAssetId",
        ):
            self.assertIn(
                f"outRequest.str{field}=std::move(m_strEffectToolOpen{field});",
                compact,
            )
            self.assertIn(f"m_strEffectToolOpen{field}.clear();", compact)
        self.assertTrue(compact.endswith("m_hasEffectToolOpenRequest=false;returntrue;}"))

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 update.index 호출 경로를 검사한다.
    def test_main_app_routes_linked_effect_without_starting_gameplay(self) -> None:
        frame = function_body(self.main_cpp, "void CMainApp::Update(")
        self.assertIn("m_FrameHost->Update_AuthoringPreviews(fTimeDelta)", frame)
        previews = (ROOT / "Client/Private/Tools/Sequencer/AuthoringPreviewUpdate.cpp").read_text(encoding="utf-8")
        update = function_body(previews, "void CDevTool_Manager::Update_AuthoringPreviews(")
        self.assertIn("Update_ValtanWorkbenchRequests()", update)
        route = function_body(previews, "void CDevTool_Manager::Update_ValtanWorkbenchRequests(")
        self.assertEqual(2, route.count("Consume_EffectToolOpenRequest(effectRequest)"))
        self.assertLess(
            route.index("Open_DebugTool(DEBUG_TOOL::EFFECT)"),
            route.index("Open_ValtanProductEffect(effectRequest)"),
        )
        self.assertIn("nullptr != m_ToolWorkspace.Find_Effect()", route)
        self.assertIn("m_strToolStatus = bOpened ?", route)
        for forbidden in ("Try_Play", "Submit_SelectedPattern", "Spawn_Effect"):
            self.assertNotIn(forbidden, route)

    # unittest가 발견해 실행하는 계약 검사다. self.boss_cpp에서 'InputFloat'의 부재를 확인한다.
    def test_default_screen_keeps_only_the_user_workflow(self) -> None:
        render = function_body(self.boss_cpp, "void Client::CValtanBossTool::Render()")
        for marker in (
            '"Valtan Boss Tool"',
            'BeginTabBar("##bossToolTabs")',
            'BeginTabItem("Boss Verification")',
            'BeginTabItem("Pattern Flow"',
            "Render_BossVerificationTab()",
            "Render_PatternFlowTab()",
        ):
            self.assertIn(marker, render)
        self.assertLess(
            render.index('BeginTabItem("Boss Verification")'),
            render.index('BeginTabItem("Pattern Flow"'),
        )
        verification = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_BossVerificationTab()",
        )
        for marker in (
            "Render_LiveSummary()",
            "Render_ActionBar()",
            "Render_PatternList()",
            "Render_SelectedPattern()",
        ):
            self.assertIn(marker, verification)
        for marker in (
            'ImGui::Button("Play Selected Pattern (Keep Arena)")',
            'ImGui::Button("Restart Active Pattern (Keep Arena)")',
            'ImGui::Checkbox("Repeat"',
            'ImGui::Button("Stop After Current")',
            '"Animation"',
            '"Effect"',
            '"Camera"',
            '"Hit / Motion"',
            '"World"',
            '"Next"',
        ):
            self.assertIn(marker, self.boss_cpp)
        self.assertNotIn(
            'ImGui::CollapsingHeader("Why / Advanced diagnostics")',
            self.boss_cpp,
        )
        self.assertNotIn("InputFloat", self.boss_cpp)
        self.assertNotIn("SliderFloat", self.boss_cpp)

    # unittest가 발견해 실행하는 계약 검사다. find_live에서 'iPatternStageIndex'의 부재를 확인한다.
    def test_initial_selection_is_empty_and_live_follow_is_exact(self) -> None:
        reload_body = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Reload_Graph()",
        )
        self.assertNotIn("m_Graph.Gimmicks.front().strPatternId", reload_body)
        self.assertNotIn("m_Graph.Rotation.front().strPatternId", reload_body)
        sync = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Synchronize_LiveSelection()",
        )
        self.assertIn("Find_TestPattern(Boss.strPatternId)", sync)
        self.assertIn("Find_LiveStage(*pPattern)", sync)
        self.assertIn("m_strLivePatternId = pPattern->strPatternId", sync)
        self.assertIn("m_strLiveStageId =", sync)
        self.assertNotIn("m_strSelectedPatternId =", sync)
        self.assertNotIn("m_strSelectedStageId =", sync)
        pattern_list = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_PatternList()",
        )
        self.assertIn('Label += "  [LIVE]"', pattern_list)
        self.assertIn("ImGui::SetScrollHereY(0.5f)", pattern_list)
        self.assertIn("m_bFollowLive && Pattern.strPatternId == m_strLivePatternId", pattern_list)
        submit = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Submit_SelectedPattern()",
        )
        self.assertIn("m_bFollowLive = true", submit)
        find_live = function_body(
            self.boss_cpp,
            "const Client::VALTAN_STAGE_VIEW* Client::CValtanBossTool::Find_LiveStage(",
        )
        self.assertIn("Candidate.strActionId == Boss.strActionId", find_live)
        self.assertNotIn("iPatternStageIndex", find_live)
        self.assertIn("No pattern matches this search.", self.boss_cpp)

    # unittest가 이 테스트 메서드를 실행한다. inventory 안에 marker가 있는지 확인한다.
    def test_selector_uses_authored_definitions_without_fixed_group_counts(self) -> None:
        inventory = function_body(
            self.tree_cpp,
            "bool_t Client::CValtanPatternTree::Build_PlayablePatternInventory(",
        )
        for marker in (
            "View.ManualTests", "bAuthoringMasterManaged", "ManualByPattern",
            "CorePatternIds", "AnimatorPatternIds", "DerivedPatternIds",
            "IdentityCounts", "StageIds", "ActionIds",
        ):
            self.assertIn(marker, inventory)
        for retired in (
            "VALTAN_TOOL_TEST_CORE_PATTERN_IDS", "CORE_PATTERN_COUNT",
            "ANIMATOR_PATTERN_COUNT", "BASE_PATTERN_COUNT", "TOTAL_PATTERN_COUNT",
        ):
            self.assertNotIn(retired, self.tree_cpp + self.tree_h)
        authored_ids = [row["patternId"] for row in self.gameplay["patterns"]]
        manual_ids = [row["patternId"] for row in self.gameplay["decisionModel"]["manualAuditions"]]
        self.assertEqual(len(authored_ids), len(set(authored_ids)))
        self.assertLessEqual(set(manual_ids), set(authored_ids))
        for included in (
            "VALTAN_FIST_IN_OUT",
            "VALTAN_ENTRANCE_CINEMATIC",
            "VALTAN_GHOST_FINALE",
        ):
            self.assertIn(included, authored_ids)
        for ghost_wrapper in (
            "VALTAN_GHOST_RESPAWN_AUDITION",
            "VALTAN_GHOST_DEATH_AUDITION",
        ):
            self.assertIn(ghost_wrapper, manual_ids)
        for legacy_only in ("VALTAN_SWING", "VALTAN_ARMOR_BREAK_OPENING"):
            self.assertNotIn(legacy_only, authored_ids)

        pattern_list = function_body(
            self.boss_cpp, "void Client::CValtanBossTool::Render_PatternList()")
        for marker in (
            "m_TestInventory.CorePatternIds", "m_TestInventory.AnimatorPatternIds",
            "m_TestInventory.DerivedPatternIds", "CORE SERVER PATTERNS",
            "ANIMATOR PATTERNS", "Find_TestPattern",
        ):
            self.assertIn(marker, pattern_list)
        for forbidden in (
            "m_Graph.Gimmicks", "m_Graph.Rotation", "m_Graph.LegacyRotations",
            "CORE SERVER PATTERNS (8)", "ANIMATOR PATTERNS (20)",
        ):
            self.assertNotIn(forbidden, pattern_list)
        self.assertIn("CValtanPatternTree::Build_PlayablePatternInventory", self.effect_cpp)

    # unittest가 발견해 실행하는 계약 검사다. summary에서 'strDisplayName'의 부재를 확인한다.
    def test_selected_identity_reuses_the_shared_joined_pattern_summary(self) -> None:
        self.assertIn("static std::string Build_PatternIdentitySummary(", self.tree_h)
        summary = function_body(
            self.tree_cpp,
            "std::string Client::CValtanPatternTree::Build_PatternIdentitySummary(",
        )
        for field in (
            "Pattern.strPatternId", "Pattern.iAuthoringPhase",
            "Pattern.iMinimumPhase", "Pattern.iMaximumPhase",
            "Stage.ClipOccurrences", "Clip.iSourceStartMs", "Clip.iPlayMs",
            "Clip.fPlayRate", "Clip.iAuthoringWallMs",
        ):
            self.assertIn(field, summary)
        self.assertNotIn("strDisplayName", summary)
        self.assertNotIn("RuntimeClipNames", summary)
        self.assertNotIn("std::sort", summary)
        for signature in (
            "void Client::CValtanBossTool::Render_SelectedPattern()",
            "void Client::CValtanBossTool::Render_PatternList()",
        ):
            with self.subTest(signature=signature):
                selected = function_body(self.boss_cpp, signature)
                self.assertIn(
                    "CValtanPatternTree::Build_PatternIdentitySummary(*pPattern)",
                    selected,
                )
                self.assertIn("pPattern->strDisplayName", selected)

    # unittest가 발견해 실행하는 계약 검사다. boss_submit에서 'm_strSelectedPatternId'의 존재를 확인한다.
    def test_new_core_rows_keep_the_exact_server_test_tuples(self) -> None:
        patterns = {
            row["patternId"]: row for row in self.gameplay["patterns"]
        }
        mechanics = {
            row["patternId"]: row
            for row in self.gameplay["decisionModel"]["mechanics"]
        }

        for pattern_id, expected in EXPECTED_TERRAIN_CORE_CONTRACTS.items():
            with self.subTest(pattern_id=pattern_id):
                mechanic = mechanics[pattern_id]
                self.assertEqual(
                    {
                        "kind": "HEALTH_BAR_CROSSING",
                        "healthBar": expected["healthBar"],
                    },
                    mechanic["trigger"],
                )
                self.assertEqual(1, mechanic["triggerOrder"])
                self.assertTrue(mechanic["oncePerEncounter"])

                stages = patterns[pattern_id]["stages"]
                self.assertEqual(4, len(stages))
                impact = stages[3]
                self.assertEqual("IMPACT", impact["stageId"])
                self.assertEqual(
                    expected["impactActionId"], impact["actionId"]
                )
                self.assertEqual(
                    [
                        (
                            "ENTER",
                            "TRIGGER_WORLD_EVENT_SET",
                            expected["worldEventSetId"],
                        )
                    ],
                    [
                        (
                            event["trigger"],
                            event["kind"],
                            event["worldEventSetId"],
                        )
                        for event in impact["events"]
                    ],
                )


        boss_submit = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Submit_SelectedPattern()",
        )
        effect_submit = function_body(
            self.effect_cpp,
            "bool_t Client::CEffect_Tool::Try_PlayValtanServerPattern(",
        )
        self.assertIn("m_strSelectedPatternId", boss_submit)
        self.assertIn("Pattern.strPatternId", effect_submit)

    # unittest가 발견해 실행하는 계약 검사다. body에서 'Find_TestPattern'의 존재를 확인한다.
    def test_hidden_graph_patterns_cannot_reenter_selection_or_repeat(self) -> None:
        for signature in (
            "bool_t Client::CValtanBossTool::Submit_SelectedPattern()",
            "void Client::CValtanBossTool::Render_ActionBar()",
            "void Client::CValtanBossTool::Render_SelectedPattern()",
            "void Client::CValtanBossTool::Synchronize_LiveSelection()",
        ):
            body = function_body(self.boss_cpp, signature)
            self.assertIn("Find_TestPattern", body, signature)

        reload_body = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Reload_Graph()",
        )
        self.assertIn("Build_PlayablePatternInventory", reload_body)
        self.assertIn("StagedAdmittedPatternIds", reload_body)
        self.assertIn("CValtanPatternFlowDocument StagedFlowDocument", reload_body)
        self.assertIn("CanonicalFlowDocument.Load_CanonicalSequence", reload_body)
        self.assertIn("CanonicalAdmission.Validate_StillCurrent", reload_body)
        self.assertNotIn(
            "strSavedFlowSourceRevision", self.tree_h + self.tree_cpp
        )
        self.assertGreaterEqual(
            self.tree_cpp.count("CValtanPatternFlowDocument::MAX_SLOTS"), 2
        )
        self.assertIn("CValtanPatternFlowDocument::Validate(", reload_body)
        self.assertLess(
            reload_body.index("CValtanPatternFlowDocument::Validate("),
            reload_body.index("m_Graph = std::move(StagedGraph)"),
        )
        self.assertLess(
            reload_body.index("CanonicalAdmission.Validate_StillCurrent"),
            reload_body.index("m_Graph = std::move(StagedGraph)"),
        )
        self.assertLess(
            reload_body.index("m_FlowDocument = std::move(StagedFlowDocument)"),
            reload_body.index("m_bGraphReady = true"),
        )
        for marker in (
            "bSelectedIsEntry",
            "bFirstIsEntry",
            "bWouldCrossEntry",
        ):
            self.assertIn(marker, self.boss_cpp)
        self.assertIn("graph reload was not committed", reload_body)
        self.assertIn("m_strSelectedPatternId.clear()", reload_body)
        self.assertIn("m_strSelectedStageId.clear()", reload_body)
        self.assertIn("m_bRepeat = false", reload_body)
        self.assertIn("m_strRepeatPatternId.clear()", reload_body)

        update = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Update_PlayRepeat(",
        )
        self.assertLess(
            update.index("Find_TestPattern(m_strRepeatPatternId)"),
            update.rindex("Submit_SelectedPattern()"),
        )

        live_summary = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_LiveSummary()",
        )
        self.assertIn("Find_Pattern(Boss.strPatternId)", live_summary)
        self.assertNotIn("Find_TestPattern(Boss.strPatternId)", live_summary)
        self.assertIn("[live only; outside All Effects list]", live_summary)
        self.assertIn("pPattern->strDisplayName", live_summary)
        self.assertIn("ImGui::TextWrapped", live_summary)
        self.assertNotIn("ImGui::SameLine()", live_summary)

        pattern_list = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_PatternList()",
        )
        select_pattern = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Select_Pattern(",
        )
        self.assertIn("Select_Pattern(*pPattern)", pattern_list)
        self.assertIn("Repeat stopped after selecting a different Pattern", select_pattern)
        self.assertIn("m_strRepeatPatternId.clear()", select_pattern)

    # unittest가 발견해 실행하는 계약 검사다. update에서 'bLogicPatternVisible'의 존재를 확인한다.
    def test_repeat_stops_when_hidden_or_closed_and_waits_for_revive(self) -> None:
        update = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Update(",
        )
        self.assertIn("if (!bValtanBossToolVisible || !m_bOpen)", update)
        self.assertIn("bLogicPatternVisible", update)
        self.assertLess(
            update.index("Update_LogicFlowObservation()"),
            update.index("if (!bValtanBossToolVisible || !m_bOpen)"),
        )
        self.assertIn("m_strRepeatPatternId.clear()", update)
        self.assertLess(update.index("if (!bValtanBossToolVisible || !m_bOpen)"), update.index("Update_PlayRepeat()"))
        update = function_body(self.boss_cpp, "void Client::CValtanBossTool::Update_PlayRepeat(")
        self.assertIn("0u == Player.iCurrentHp", update)
        self.assertIn("Revive the player to continue Repeat", update)
        self.assertLess(
            update.index("0u == Player.iCurrentHp"),
            update.rindex("Submit_SelectedPattern()"),
        )

    # unittest가 발견해 실행하는 계약 검사다. action_bar에서 'm_strActionFeedback'의 존재를 확인한다.
    def test_context_actions_keep_immediate_feedback_visible(self) -> None:
        action_bar = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_ActionBar()",
        )
        self.assertIn("m_strActionFeedback", action_bar)
        self.assertIn("Repeat stopped.", action_bar)
        self.assertIn("Request_RevivePlayer(m_strActionFeedback)", action_bar)
        self.assertIn("if (m_strActionFeedback.empty())", action_bar)
        revive = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Request_RevivePlayer(",
        )
        self.assertIn("Revive requested.", revive)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_legacy_arena_panel_is_not_a_second_visible_replay_path(self) -> None:
        update = function_body(
            self.level_cpp,
            "void CLevel_ValtanArena::Update(f32_t fTimeDelta)",
        )
        self.assertNotIn("Render_AuditionPanel();", update)
        self.assertIn("Update_TestTransaction();", update)

    # unittest가 발견해 실행하는 계약 검사다. source에서 'Try_PlayValtanServerPattern'의 부재를 확인한다.
    def test_boss_and_effect_share_replay_through_main_app_selection(self) -> None:
        for source in (self.balance_cpp, self.balance_h):
            self.assertNotIn("Play Server Pattern", source)
            self.assertNotIn("Play Server", source)
            self.assertNotIn("Try_PlayValtanServerPattern", source)
            self.assertNotIn("CValtanPatternTestService", source)
            self.assertNotIn("Request_RevivePlayer", source)
        for marker in (
            "Debug_SelectCompletePlayPattern",
            "Debug_CompletePlaySelected",
            "CClientDeveloperTools::Get().Find_PlaybackCommands()",
            'ImGui::SmallButton("Complete Play")',
            'ImGui::SmallButton("Complete Play Owner")',
        ):
            self.assertIn(marker, self.effect_cpp)
        self.assertNotIn(
            "CValtanPatternTestService::Get().Submit",
            self.effect_cpp,
        )
        self.assertNotIn(
            "VALTAN_EFFECT_TOOL_TEST_CONSUMER_ID",
            self.effect_cpp,
        )
        self.assertIn("m_ActionWorkbenches.ValtanBoss()->Play_ServerPattern", self.main_cpp)
        for forbidden in (
            "Request_RevivePlayer",
            "Stop After Current",
            "Send_ValtanPatternTestById",
            "Try_Consume_ValtanPatternTestByIdResult",
        ):
            self.assertNotIn(forbidden, self.effect_cpp)
        self.assertIn("Repeat and Revive remain in Valtan Boss Tool", self.balance_cpp)
        action_bar = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_ActionBar()",
        )
        self.assertEqual(1, action_bar.count("Request_RevivePlayer"))

    # unittest가 이 테스트 메서드를 실행한다. self.boss_cpp 안에 marker가 있는지 확인한다.
    def test_camera_and_live_freshness_are_preserved_in_the_shared_view(self) -> None:
        for marker in (
            "VALTAN_CAMERA_INVOCATION_VIEW",
            "strCameraInvocationId",
            "strCameraCueId",
            "iStartOffsetMs",
            "strDurationPolicy",
            "CameraInvocations",
        ):
            self.assertIn(marker, self.tree_h + self.tree_cpp)
        for marker in (
            "Is_ExactCameraInvocation",
            '"Tuple mismatch: "',
            "BOSS_FACING",
            "PLAYER_BOSS_FRAME",
        ):
            self.assertIn(marker, self.boss_cpp)
        for marker in (
            "iServerTick",
            "iActionStartTick",
            "PinnedDefinitionRevision",
        ):
            self.assertIn(marker, self.hud_h)
            self.assertIn(marker, self.boss_cpp)
        self.assertIn("presentation UNAVAILABLE", self.boss_cpp)
        self.assertIn("Connections are unverified", self.boss_cpp)
        for marker in (
            "Is_CurrentPresentationBaselineIntact",
            "Acquire_Receipt",
            "Validate_StillCurrent",
        ):
            self.assertIn(marker, self.network_h + self.network_cpp)
        self.assertNotIn("workspace changed; restart/apply", self.boss_cpp)
        for marker in (
            "CEffectCatalog::Find_Loaded",
            "CEffectDocumentCodec::Serialize",
            "LOCAL UNVERIFIED",
            "NEXT-SPAWN MATCHED - replay required",
            "STALE: Effect source or next-spawn catalog changed.",
            "m_ResourceSearchDocumentGenerations",
        ):
            self.assertNotIn(marker, self.boss_cpp)
        self.assertIn(
            "Gameplay rows: LOCAL AUTHORING - Server parity unverified.",
            self.boss_cpp,
        )
        self.assertNotIn('"runtime matched"', self.boss_cpp)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 reload_graph.index 호출 경로를 검사한다.
    def test_graph_reload_holds_one_generation_through_final_commit(self) -> None:
        reload_graph = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Reload_Graph()",
        )
        acquire = reload_graph.index("CanonicalAdmission.Acquire")
        load = reload_graph.index("CValtanPatternTree::Load_WhileAdmitted")
        camera_stage = reload_graph.index("StagedCamera.Load")
        final_generation_check = reload_graph.rindex(
            "CanonicalAdmission.Validate_StillCurrent"
        )
        graph_commit = reload_graph.index("m_Graph =")
        mutation_admitted = reload_graph.index(
            "m_eGraphAdmission = VALTAN_VIEW_ADMISSION::ADMITTED"
        )
        self.assertLess(acquire, load)
        self.assertLess(load, camera_stage)
        self.assertLess(camera_stage, final_generation_check)
        self.assertLess(final_generation_check, graph_commit)
        self.assertLess(graph_commit, mutation_admitted)

    # unittest가 발견해 실행하는 계약 검사다. admission에서 'ServerActiveRevision'의 존재를 확인한다.
    def test_server_playback_recomputes_physical_world_entry_generation(self) -> None:
        admission = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Get_ServerActivePatternRevision(",
        )
        self.assertIn("ServerActiveRevision", admission)
        self.assertIn("Is_Connected()", admission)
        self.assertIn("activeRevision.Is_Valid()", admission)
        self.assertIn("OutRevision = activeRevision", admission)
        self.assertNotIn("Is_LatestGameplaySourceServerActive", admission)
        self.assertNotIn("Is_CurrentPresentationBaselineIntact", admission)

        native = self.presentation_admission_native_tests
        for marker in (
            "Acquire_PackagedBaselineFromRoot",
            "Acquire_ReceiptFromRoot",
            "changed local presentation bytes were compared with the world-entry receipt",
            "Acquire_ExactReceiptFromRoot",
        ):
            self.assertIn(marker, native)
        self.assertIn("std::ios::binary | std::ios::app", native)

    # unittest가 발견해 실행하는 계약 검사다. admitted에서 'm_NextPatternIds'의 부재를 확인한다.
    def test_next_picker_is_independent_of_saved_flow_and_turns_repeat_off(self) -> None:
        picker = function_body(self.boss_cpp, "void Client::CValtanBossTool::Render_NextPatternPicker()")
        for marker in (
            "m_NextPatternIds", "m_NextPatternSearch", "Contains_CaseInsensitive",
            "strDisplayName", "PatternId", "bAuthoringMasterManaged",
            "Queue_NextServerPattern", "compatibility manual",
        ):
            self.assertIn(marker, picker)
        for forbidden in ("Add_Slot", "m_FlowDocument", ".Submit(", "Send_", "CNetworkManager"):
            self.assertNotIn(forbidden, picker)
        queue_call = picker.index("(void)Queue_NextServerPattern")
        self.assertLess(
            picker.index("m_bRepeat = false"),
            queue_call,
        )
        self.assertLess(
            picker.index("m_strRepeatPatternId.clear()"),
            queue_call,
        )
        admitted = function_body(self.boss_cpp, "std::vector<std::string> Client::CValtanBossTool::Build_AdmittedPatternIds() const")
        self.assertNotIn("m_NextPatternIds", admitted)
        self.assertIn("m_TestInventory", admitted)

    # unittest가 발견해 실행하는 계약 검사다. layout에서 'fColumnHeight'의 존재를 확인한다.
    def test_next_card_survives_graph_flow_and_selected_slot_failures(self) -> None:
        layout = function_body(self.boss_cpp, "void Client::CValtanBossTool::Render_PatternFlowTab()")
        self.assertNotIn("return;", layout)
        self.assertIn("fColumnHeight", layout)
        self.assertLess(layout.index("##bossFlowSelectedPane"), layout.index("##bossNextPatternCard"))
        self.assertIn("ImGui::EndChild();", layout[layout.index("Render_FlowSelectedSlot();"):layout.index("##bossNextPatternCard")])
        card = function_body(self.boss_cpp, "void Client::CValtanBossTool::Render_NextPatternCard()")
        for marker in ("Get_Snapshot", "Get_NextSnapshot", "Get_NextCommand",
                       "Clear_NextPattern", "Retry_NextPatternCommand", "UNCONFIRMED"):
            self.assertIn(marker, card)
        self.assertIn("Service.Can_QueueNextPattern", card)
        self.assertIn("!Next.Is_Live() || Next.bReservationConsumed ||", card)
        picker = function_body(self.boss_cpp, "void Client::CValtanBossTool::Render_NextPatternPicker()")
        self.assertIn("Service.Can_QueueNextPattern", picker)
        for forbidden in ("m_FlowDocument", "Find_SelectedFlowSlot", "Is_Dirty", "Has_ExternalConflict"):
            self.assertNotIn(forbidden, card)
        reload_graph = function_body(self.boss_cpp, "bool_t Client::CValtanBossTool::Reload_Graph()")
        self.assertNotIn("m_bNextPatternInventoryReady = false", reload_graph)
        self.assertNotIn("m_NextPatternIds.clear()", reload_graph)
        staged = reload_graph.index(
            "std::vector<std::string> StagedNextPatternIds"
        )
        build = reload_graph.index("Build_NextPatternInventory(")
        graph_commit = reload_graph.index("m_Graph =")
        next_commit = reload_graph.index("m_NextPatternIds =")
        ready_commit = reload_graph.index("m_bNextPatternInventoryReady = true")
        self.assertLess(staged, build)
        self.assertLess(build, graph_commit)
        self.assertLess(graph_commit, next_commit)
        self.assertLess(next_commit, ready_commit)
        self.assertEqual(1, reload_graph.count("m_NextPatternIds ="))
        for function in ("Reload_FlowDocument", "Save_FlowDocument"):
            body = function_body(self.boss_cpp, "bool_t Client::CValtanBossTool::" + function + "()")
            for forbidden in ("Queue_NextPattern", "Clear_NextPattern", ".Submit(", "Send_"):
                self.assertNotIn(forbidden, body)

    # unittest가 발견해 실행하는 계약 검사다. start에서 'Has_PendingStart'의 존재를 확인한다.
    def test_next_ownership_guards_repeat_flow_and_other_tools(self) -> None:
        for signature in (
            "void Client::CValtanBossTool::Update_PlayRepeat(",
            "void Client::CValtanBossTool::Render_ActionBar()",
            "void Client::CValtanBossTool::Render_FlowSelectedSlot()",
        ):
            self.assertIn("Has_PlaybackOwnership", function_body(self.boss_cpp, signature))
        action_bar = function_body(self.boss_cpp, "void Client::CValtanBossTool::Render_ActionBar()")
        repeat_begin = action_bar.index('ImGui::Checkbox("Repeat"')
        self.assertIn("bNextOwnsPlayback", action_bar[:repeat_begin])
        service = (ROOT / "Client/Private/ValtanPatternTestService.cpp").read_text(encoding="utf-8")
        submit = function_body(service, "bool Client::CValtanPatternTestService::Submit(")
        self.assertIn("Has_PlaybackOwnership() || Is_FlowInFlight()", submit)
        flow = (ROOT / "Client/Private/ValtanPatternFlowService.cpp").read_text(encoding="utf-8")
        start = function_body(flow, "bool Client::CValtanPatternFlowService::Start(")
        self.assertIn("Has_PendingStart", start)
        self.assertIn("Has_PendingNextCommand", start)
        self.assertIn("VALTAN_PATTERN_FLOW_START_STATE::WAITING_VERDICT", start)
        self.assertIn("CValtanPatternTestService::Get().Update();", self.main_cpp)

    # unittest가 발견해 실행하는 계약 검사다. retry에서 'Advance_RequestSequence'의 부재를 확인한다.
    def test_next_wire_stays_behind_single_shared_service_queue(self) -> None:
        send = function_body(self.network_cpp, "bool CNetworkManager::Send_ValtanNextPatternCommand(")
        self.assertIn("Write_Message(payloadWriter, message)", send)
        for operation in ("PLAY_PATTERN_ID", "QUEUE_NEXT_PATTERN_ID", "QUEUE_NEXT_LIVE_PATTERN_ID", "CLEAR_NEXT_PATTERN_ID"):
            self.assertIn("VALTAN_TEST_OPERATION::" + operation + " == result.eOperation", self.network_cpp)
        service = (ROOT / "Client/Private/ValtanPatternTestService.cpp").read_text(encoding="utf-8")
        update = function_body(service, "void Client::CValtanPatternTestService::Update()")
        self.assertLess(update.index("const bool connected = Is_Connected()"), update.index("if (!connected || bWorldChanged)"))
        self.assertLess(update.index("if (!connected || bWorldChanged)"), update.index("while (Consume_Result(Result))"))
        retry = function_body(service, "bool Client::CValtanPatternTestService::Retry_NextPatternCommand(")
        self.assertIn("Send_Request(m_NextCommand.Request)", retry)
        self.assertNotIn("Advance_RequestSequence", retry)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_server_holds_completed_stable_id_pattern_until_next_request(self) -> None:
        completion = function_body(
            self.server_room,
            "bool LostArk::Server::CGameRoom::Refresh_ValtanPatternIdTestState(",
        )
        self.assertIn(
            "boss->bAutomaticPatternSequenceTestOverride = true",
            completion,
        )
        self.assertIn(
            "boss->bAutomaticPatternSequenceTestHold = true",
            completion,
        )
        self.assertIn(
            "Hold a completed stable-ID test idle without advancing the Product rotation",
            self.server_tests,
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 reload_graph.index 호출 경로를 검사한다.
    def test_product_fallback_is_generation_pinned_read_only_and_shared(self) -> None:
        reload_graph = function_body(
            self.boss_cpp, "bool_t Client::CValtanBossTool::Reload_Graph()"
        )
        self.assertLess(
            reload_graph.index("CanonicalAdmission.Acquire(Diagnostic)"),
            reload_graph.index("Load_WhileAdmitted("),
        )
        self.assertIn(
            "Fail_GraphReload(Diagnostic.strStatus, nullptr)", reload_graph
        )
        self.assertIn("Fail_GraphReload(Status, &CanonicalAdmission)", reload_graph)
        fallback = function_body(
            self.boss_cpp, "bool_t Client::CValtanBossTool::Fail_GraphReload("
        )
        self.assertLess(
            fallback.index("StagedProduct.Load("),
            fallback.index("Validate_StillCurrent(CurrentStatus)"),
        )
        self.assertLess(
            fallback.index("Validate_StillCurrent(CurrentStatus)"),
            fallback.index("m_ProductFallbackEncounterReference ="),
        )
        self.assertIn("nullptr == pCanonicalAdmission", fallback)
        self.assertIn("no files were reopened", fallback)
        self.assertIn("Save, Restart, Play", fallback)
        self.assertIn("READ-ONLY PRODUCT FALLBACK", self.boss_cpp)
        self.assertIn(
            "m_eGraphAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED",
            fallback,
        )
        self.assertIn("Can_MutateValtanView(m_eGraphAdmission)", self.boss_cpp)

        effect_refresh = function_body(
            self.effect_cpp,
            "bool_t Client::CEffect_Tool::Refresh_ValtanPatternTree()",
        )
        self.assertLess(
            effect_refresh.index("CanonicalAdmission.Acquire(Diagnostic)"),
            effect_refresh.index("Load_WhileAdmitted("),
        )
        effect_fallback = function_body(
            self.effect_cpp,
            "bool_t Client::CEffect_Tool::Stage_ValtanProductFallback(",
        )
        self.assertLess(
            effect_fallback.index("Validate_StillCurrent(CurrentStatus)"),
            effect_fallback.index("m_ValtanProductFallbackEncounter ="),
        )
        self.assertIn(
            "Render_ValtanProductFallbackSection(strSearch)", self.effect_cpp
        )

        workbench = (
            ROOT / "Client/Private/ValtanActionWorkbench.cpp"
        ).read_text(encoding="utf-8")
        composition_fallback = function_body(
            workbench,
            "bool_t Client::CValtanActionWorkbench::Stage_ProductFallback(",
        )
        self.assertLess(
            composition_fallback.index("Validate_StillCurrent(CurrentStatus)"),
            composition_fallback.index("m_ProductFallbackEncounter ="),
        )
        self.assertIn("Render_ProductFallbackBrowser()", workbench)
        self.assertIn("VALTAN_VIEW_ADMISSION::REJECTED", workbench)

    # unittest가 발견해 실행하는 계약 검사다. save에서 'm_iValtanWorldOwnerStageDurationMs'의 존재를 확인한다.
    def test_boss_and_effect_views_share_display_and_mutation_admission(self) -> None:
        admission = (
            ROOT / "Client/Public/Loading_BossValtanView.h"
        ).read_text(encoding="utf-8")
        for token in (
            "enum class VALTAN_VIEW_ADMISSION",
            "Can_DisplayValtanView(",
            "Can_MutateValtanView(",
        ):
            self.assertIn(token, admission)
        for header in (self.boss_h, self.effect_h):
            self.assertIn('#include "Loading_BossValtanView.h"', header)

        effect_reload = function_body(
            self.effect_cpp,
            "bool_t Client::CEffect_Tool::Refresh_ValtanPatternTree()",
        )
        for token in (
            "VALTAN_VIEW_ADMISSION::ADMITTED",
            "VALTAN_VIEW_ADMISSION::STALE_PRESERVED",
            "VALTAN_VIEW_ADMISSION::REJECTED",
        ):
            self.assertIn(token, effect_reload)
        effect_render = function_body(
            self.effect_cpp,
            "void Client::CEffect_Tool::Render_ValtanPatternTreeSection(",
        )
        self.assertIn(
            "Can_DisplayValtanView(m_eValtanPatternTreeAdmission)",
            effect_render,
        )
        for signature in (
            "bool_t Client::CEffect_Tool::Can_PlayValtanServerPattern(",
            "bool_t Client::CEffect_Tool::Try_CreateValtanPatternEffect(",
            "bool_t Client::CEffect_Tool::Can_DeleteSelectedValtanPatternEffect(",
            "bool_t Client::CEffect_Tool::Try_SaveDocument()",
        ):
            body = function_body(self.effect_cpp, signature)
            self.assertIn(
                "Can_MutateValtanView(m_eValtanPatternTreeAdmission)", body
            )
        save = function_body(
            self.effect_cpp, "bool_t Client::CEffect_Tool::Try_SaveDocument()"
        )
        self.assertIn("m_iValtanWorldOwnerStageDurationMs", save)

    # unittest가 발견해 실행하는 계약 검사다. self.boss_h에서 'm_bCanonicalReloadRetryPending'의 존재를 확인한다.
    def test_boss_graph_transient_reload_retries_without_dropping_last_good(self) -> None:
        update = function_body(
            self.boss_cpp, "void Client::CValtanBossTool::Update("
        )
        reload_graph = function_body(
            self.boss_cpp, "bool_t Client::CValtanBossTool::Reload_Graph()"
        )
        schedule = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Schedule_CanonicalReloadRetry()",
        )
        fallback = function_body(
            self.boss_cpp, "bool_t Client::CValtanBossTool::Fail_GraphReload("
        )

        self.assertIn("CANONICAL_RELOAD_RETRY_SECONDS = 0.25", self.boss_h)
        self.assertIn("m_bCanonicalReloadRetryPending", self.boss_h)
        self.assertIn("m_dNextCanonicalReloadRetrySeconds", self.boss_h)
        self.assertIn(
            "ImGui::GetTime() >= m_dNextCanonicalReloadRetrySeconds", update
        )
        self.assertIn("(void)Reload_Graph();", update)
        self.assertIn("m_bCanonicalReloadRetryPending = true", schedule)
        self.assertIn("m_bCanonicalReloadRetryPending = false", reload_graph)
        self.assertIn("VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic", reload_graph)
        self.assertGreaterEqual(
            reload_graph.count("Diagnostic.Is_AutomaticRetryable()"), 2
        )
        self.assertIn("Diagnostic.Requires_ProductProjection()", reload_graph)
        self.assertIn("REPROJECTION_REQUIRED", reload_graph)
        self.assertIn(
            "VALTAN_CANONICAL_READ_DIAGNOSTIC::PRODUCT_PROJECTION_COMMAND",
            reload_graph,
        )
        effect_reload = function_body(
            self.effect_cpp,
            "bool_t Client::CEffect_Tool::Refresh_ValtanPatternTree()",
        )
        self.assertIn(
            "VALTAN_CANONICAL_READ_DIAGNOSTIC::PRODUCT_PROJECTION_COMMAND",
            effect_reload,
        )
        self.assertIn(
            '"powershell -ExecutionPolicy Bypass -File "', self.tree_h
        )
        self.assertIn(
            '"Tools/ValtanPipeline/Project-ValtanPatternMaster.ps1 -Mode PublishV2"',
            self.tree_h,
        )
        self.assertGreaterEqual(
            reload_graph.count("Schedule_CanonicalReloadRetry();"), 2
        )
        self.assertIn("Schedule_CanonicalReloadRetry();", fallback)
        self.assertNotIn("m_bGraphReady = false", reload_graph + fallback)
        self.assertNotIn("m_bProductFallbackReady = false", fallback)


if __name__ == "__main__":
    unittest.main()
