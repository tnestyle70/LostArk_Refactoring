#!/usr/bin/env python3
"""Static orchestration contract for Action Presentation Workbench.

The Workbench may compose domain owners, but it must not create a second
network, boss, effect, sound, or arena runtime.  These checks keep the first
integrated slice on stable Product identities and typed Server commands.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import re
import unittest

import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import cpp_function_body, read_source_text


ROOT = Path(__file__).resolve().parents[2]


# 대표 호출 위치 · ActionPresentationWorkbenchContractTests.setUpClass
# 이 단계에서 read_source_text에 전달하고 그 결과를 반환한다.
def read(relative: str) -> str:
    return read_source_text(ROOT / relative, encoding="utf-8")


# 대표 호출 위치 · ActionPresentationWorkbenchContractTests.test_debug_workspace_is_non_exclusive (source에 self.main_cpp 전달)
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


class ActionPresentationWorkbenchContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.animation_h = read("Client/Public/Animation_Tool.h")
        cls.valtan_view_admission_h = read(
            "Client/Public/Loading_BossValtanView.h"
        )
        cls.animation_cpp = read("Client/Private/Animation_Tool.cpp")
        cls.composition_h = read(
            "Client/Public/ValtanActionWorkbench.h"
        )
        cls.composition_cpp = read(
            "Client/Private/ValtanActionWorkbench.cpp"
        )
        cls.composition_blueprint_cpp = read(
            "Client/Private/ValtanActionWorkbench_Blueprint.cpp"
        )
        cls.animation_binding_h = read(
            "Client/Public/Loading_BossValtanAnimationBinding.h"
        )
        cls.animation_binding_cpp = read(
            "Client/Private/Loading_BossValtanAnimationBinding.cpp"
        )
        cls.animation_binding_harness = read(
            "Tools/BossToolTests/Private/"
            "ValtanPatternAnimationBindingDocumentContractTests.cpp"
        )
        cls.balance_h = read("Client/Public/BalanceTool.h")
        cls.balance_cpp = read("Client/Private/BalanceTool.cpp")
        cls.valtan_tree_h = read("Client/Public/ValtanPatternTree.h")
        cls.valtan_tree_cpp = read("Client/Private/ValtanPatternTree.cpp")
        cls.boss_h = read("Client/Public/ValtanBossTool.h")
        cls.boss_cpp = read("Client/Private/ValtanBossTool.cpp")
        cls.level_h = read("Client/Public/Level_ValtanArena.h")
        cls.level_cpp = read("Client/Private/Level_ValtanArena.cpp")
        cls.client_replication_h = read("Client/Public/ClientReplication.h")
        cls.client_replication_cpp = read("Client/Private/ClientReplication.cpp")
        cls.effect_v2_cpp = read("Client/Private/Effect_Tool_V2.cpp")
        cls.effect_v1_cpp = read("Client/Private/Effect_Tool.cpp")
        cls.character_preview_cpp = read(
            "Client/Private/CharacterPreviewPanel.cpp"
        )
        cls.main_cpp = read("Client/Private/MainApp.cpp")
        cls.authoring_h = read("Client/Public/DevTool_Manager.h")
        cls.sequencer_cpp = read("Client/Private/SequencerTool.cpp")
        cls.packet_h = read("Shared/Public/Network/PacketMessages.h")
        cls.packet_cpp = read("Shared/Private/Network/PacketMessages.cpp")
        cls.packet_type_h = read("Shared/Public/Network/PacketType.h")
        cls.room_cpp = read("Server/Private/GameRoom.cpp")
        cls.combat_runtime_cpp = read("Server/Private/CombatObjectRuntime.cpp")
        cls.valtan_cpp = read("Client/Private/Valtan.cpp")
        cls.valtan_h = read("Client/Public/Valtan.h")
        cls.combat_sound_document_h = read(
            "Client/Public/ValtanCombatObjectSoundCueDocument.h"
        )
        cls.combat_sound_document_cpp = read(
            "Client/Private/ValtanCombatObjectSoundCueDocument.cpp"
        )
        cls.pattern_sound_document_cpp = read(
            "Client/Private/ValtanPatternSoundCueDocument.cpp"
        )
        cls.pattern_sound_harness = read(
            "Tools/BossToolTests/Private/"
            "ValtanPatternSoundCueDocumentContractTests.cpp"
        )

    # unittest가 발견해 실행하는 계약 검사다. developer_tools에서 'iToolButtonColumns'의 존재를 확인한다.
    def test_primary_window_has_one_workbench_identity(self) -> None:
        developer_tools = function_body(
            read("Client/Private/Tools/Developer/DeveloperHubPanel.cpp"), "void CDevTool_Manager::Render_DeveloperTools()",
        )
        animation = function_body(
            self.animation_cpp, "void Client::CAnimation_Tool::Render()",
        )
        registry = read("Client/Private/Tools/Developer/DeveloperToolRegistry.cpp")
        self.assertIn("Render_ToolCell(entry.label, entry.tool)", developer_tools)
        self.assertIn("Get_DeveloperFocusOptions()", developer_tools)
        for tool, label, rank in (("SEQUENCER", "Sequencer", 8), ("WORLD_OBJECT", "Sequencer / World Object", 2),
                                  ("SEQUENCER_BENCHMARK", "Sequencer / Sequence", 9), ("ANIMATION", "Animation Clip Tool", 10)):
            rows = [line for line in registry.splitlines() if f".tool = Tool::{tool}," in line]
            self.assertEqual(1, len(rows))
            self.assertIn(f'.label = "{label}"', rows[0])
            self.assertIn(f".focusOrder = {rank}", rows[0])
        self.assertNotIn('"Composition Sequencer"', registry)
        self.assertIn('"##DeveloperToolLaunchGrid"', developer_tools)
        self.assertIn("iToolButtonColumns", developer_tools)
        for window in (
            '"Composition Actions###CompositionPatternsWindow"',
            '"Composition Preview###CompositionPreviewWindow"',
            '"Sequencer###CompositionSequencerWindowResizableV3"',
            '"Box Detail###CompositionDetailsWindow"',
            '"Composition Resources###CompositionResourcesWindowResizableV2"',
            '"Composition Toolbar###CompositionSessionWindow"',
        ):
            self.assertIn(window, self.sequencer_cpp)
        for token in ("Selected_Session()", "Begin_WorkbenchFrame()",
                      "Render_WorkbenchPane(", "End_WorkbenchFrame()"):
            self.assertIn(token, self.sequencer_cpp)
        self.assertIn(
            '"Animation Clip Tool###AnimationClipToolResizableV1"', animation,
        )
        self.assertNotRegex(
            developer_tools,
            r'Render_ToolCell\(\s*"(?:Valtan|KoukuSaydon) Action Workbench"',
        )
        self.assertNotRegex(
            developer_tools,
            r'"Action Workbench"\s*,\s*DEBUG_TOOL::ANIMATION',
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_workbench_reopen_preserves_draft_and_explicit_boss_selects_owner_gate(self) -> None:
        reopen = function_body(self.sequencer_cpp, "void CSequencerTool::Open()")
        explicit_open = function_body(
            self.sequencer_cpp,
            "void CSequencerTool::Open(const COMPOSITION_WORKBENCH_BOSS boss)",
        )
        select = function_body(self.sequencer_cpp, "void CSequencerTool::Select_Boss(")
        selector = function_body(self.sequencer_cpp, "void CSequencerTool::Render_BossSelector()")
        self.assertNotIn("m_eSelectedBoss =", reopen)
        self.assertNotIn("Select_Boss(", reopen)
        for body in (reopen, explicit_open, select):
            self.assertNotIn("Reload(", body)
            self.assertNotIn("Save(", body)
        self.assertIn("Open(TARGET::BOSS, boss);", explicit_open)
        self.assertIn("m_NextSelection.boss = boss;", selector)
        apply = function_body(self.sequencer_cpp, "void CSequencerTool::Update_TargetSelection()")
        self.assertIn("Select_Boss(boss);", apply)
        self.assertIn("session->Select_WorkbenchBoss(boss);", select)
        self.assertIn("m_bSequencerMaximized = false;", reopen)
        for pane in ("ACTIONS", "RESOURCES", "DETAILS"):
            self.assertIn(f"m_PaneVisible[static_cast<size_t>(PANE::{pane})] = true;", reopen)
        self.assertIn("m_bRestoreAuthoringPanesRequested = true;", reopen)
        resources = function_body(self.sequencer_cpp, "void CSequencerTool::Render_Pane(")
        self.assertIn("pane == PANE::RESOURCES && m_bPhysicalAnimationBrowserVisible", resources)

    def test_one_shell_routes_document_categories_and_reuses_window_ids(self) -> None:
        pane_ids = function_body(self.sequencer_cpp, "const char* CSequencerTool::PaneWindowId(")
        ids = re.findall(r'return "[^"\n]*###([^"\n]+)";', pane_ids)
        self.assertEqual(len(ids), len(set(ids)))
        for pane in ("SEQUENCER", "ACTIONS", "RESOURCES", "DETAILS", "PREVIEW", "BOSS_PATTERN", "TOOLBAR"):
            self.assertEqual(1, pane_ids.count(f"case PANE::{pane}:"))
        self.assertNotIn("SequenceBenchmark", pane_ids)
        routing = function_body(self.sequencer_cpp, "Client::COMPOSITION_CATEGORY CSequencerTool::Selected_Category()")
        selector = function_body(self.sequencer_cpp, "void CSequencerTool::Render_ActionSelector()")
        for target, category in (("EFFECT", "EFFECT"), ("WORLD_OBJECT", "WORLD_OBJECT"), ("MOVIE", "MOVIE"),
                                 ("CHARACTER", "CHARACTER"), ("SEQUENCE", "SEQUENCE")):
            self.assertIn(f"TARGET::{target}", selector)
            self.assertIn(f"case TARGET::{target}: return COMPOSITION_CATEGORY::{category};", " ".join(routing.split()))
        for boss_category in ("BOSS_VALTAN", "BOSS_KOUKU"):
            self.assertIn(f"return COMPOSITION_CATEGORY::{boss_category};", routing)
        owner = read("Client/Private/ActionWorkbenchSessions.cpp")
        self.assertEqual(1, owner.count("std::make_unique<CSequencerTool>"))
        for signature in ("void CSequencerTool::Select_Boss(", "void CSequencerTool::Render_BossSelector()"):
            self.assertIn("m_eSelectedTarget == TARGET::SEQUENCE && boss == BOSS::VALTAN",
                          function_body(self.sequencer_cpp, signature))

    def test_installed_clip_preview_requires_a_consumer_and_cancels_pending_input(self) -> None:
        browser = read("Client/Private/Tools/Sequencer/SequencerAnimationBrowser.cpp")
        owner = read("Client/Private/ActionWorkbenchSessions.cpp")
        draw = function_body(browser, "bool CSequencerAnimationBrowser::Render(")
        setup = function_body(owner, "void CActionWorkbenchSessions::Ensure_Sequencer(")
        self.assertIn("Get_SequencerPreviewRoutes()", setup)
        self.assertIn("route.animationBrowser && route.workbench", setup)
        self.assertIn("m_HasPreviewRoute && m_HasPreviewRoute()", draw)
        self.assertIn("&CSequencerAnimationBrowser::Render_AnimationRow", draw)
        row = function_body(browser, "void CSequencerAnimationBrowser::Render_AnimationRow(")
        self.assertIn("hasPreviewRoute && ImGui::IsMouseDoubleClicked", row)
        self.assertIn("Queue_AnimationPreview(resource)", row)
        play_button = draw.index("Play Preview##")
        self.assertLess(draw.index("ImGui::BeginDisabled(!hasPreviewRoute)"), play_button)
        self.assertLess(play_button, draw.index("ImGui::EndDisabled()", play_button))
        self.assertIn("hasPreviewRoute && (m_SelectedAnimationResource", draw)
        for function in ("Select_Target", "Select_Boss", "Deactivate"):
            body = function_body(self.sequencer_cpp, f"void CSequencerTool::{function}(")
            self.assertIn("m_AnimationBrowser.Cancel_PreviewRequests();", body)
        cancel = function_body(browser, "void CSequencerAnimationBrowser::Cancel_PreviewRequests()")
        self.assertIn("m_PendingAnimationPreview.reset();", cancel)
        self.assertIn("m_eAnimationPreviewTransport = ANIMATION_PREVIEW_TRANSPORT::NONE;", cancel)

    def test_shared_boss_toolbar_respects_playback_owner_and_selected_document(self) -> None:
        valtan = function_body(read("Client/Private/ValtanActionWorkbench_TimelinePanel.cpp"),
                               "bool Client::CValtanActionWorkbench::Execute_WorkbenchAction(")
        kouku = function_body(read("Client/Private/KoukuSaydonActionWorkbench_Preview.cpp"),
                              "bool Client::CKoukuCompositionEditor::Execute_WorkbenchAction(")
        for body in (valtan, kouku):
            self.assertIn("Delete_SelectedBoxes(m_strSelectedPatternId, status)", body)
            self.assertNotIn("Play_ServerVerification", body)
            self.assertNotIn("Request_SelectedServerPlay", body)
            self.assertNotIn("Request_CompleteSequencePlay", body)
        self.assertLess(valtan.index("IsValtanServerPlaybackBusy"), valtan.index("Seek_EffectivePreview"))
        self.assertIn("m_iWorkbenchFrameDraftGeneration != m_pBalanceTool->Get_ValtanDraftGeneration()", valtan)
        self.assertLess(kouku.index("m_Workbench.m_ServerPlaybackActive()"), kouku.index("Request_PatternPreview("))
        self.assertIn("m_TimelinePanel.selectionPatternId != m_strSelectedPatternId", kouku)
        self.assertIn("Request_BundlePreview(m_TimelinePanel.cursorMs)", kouku)
        self.assertIn("m_PreviewPanel.localPreviewSnapshotId != id || !Request_PreviewPause()", kouku)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 publish.index 호출 경로를 검사한다.
    def test_sequence_workspace_cannot_publish_or_request_server_play(self) -> None:
        workbench = read("Client/Private/KoukuSaydonActionWorkbench.cpp")
        publish = function_body(workbench, "bool_t Client::CKoukuSaydonActionWorkbench::Publish_AllPatterns(")
        rejected = function_body(publish, "if (m_bSequenceWorkspace)")
        self.assertIn("return false;", rejected)
        self.assertLess(publish.index("if (m_bSequenceWorkspace)"), publish.index("CProjectDataRoot::Get()"))
        for signature in ("bool_t Client::CKoukuSaydonActionWorkbench::Consume_ServerPlayRequest(",
                          "bool_t Client::CKoukuSaydonActionWorkbench::Consume_BundleServerPlayRequest("):
            body = function_body(workbench, signature)
            self.assertRegex(body, r"if \(m_bSequenceWorkspace \|\|[^\n]+\)\s*return false;")
        toolbar = function_body(workbench, "void Client::CKoukuSaydonActionWorkbench::Render_Toolbar()")
        patterns = function_body(workbench, "void Client::CKoukuSaydonActionWorkbench::Render_PatternsAndResources()")
        self.assertIn('ImGui::Button("Complete Play (Server)")',
                      function_body(toolbar, "if (!m_bSequenceWorkspace)"))
        self.assertIn('ImGui::Button("Publish All Patterns##PatternList")',
                      function_body(patterns, "if (!m_bSequenceWorkspace)"))
        save = function_body(workbench, "bool_t Client::CKoukuSaydonActionWorkbench::Save(")
        self.assertIn("m_DraftEditor.Save(candidate, merged, outStatus)", save)
        persistence = function_body(workbench, "bool Client::CKoukuDraftEditor::Save(")
        self.assertIn("m_Document.Save_Atomic(candidate, status)", persistence)
        self.assertIn("Saved all Sequence changes to the independent Sequencer workspace.", save)
        self.assertNotIn("Publish_AllPatterns(", save)

    # unittest가 발견해 실행하는 계약 검사다. developer_tools에서 'ImGuiWindowFlags_AlwaysAutoResize'의 부재를 확인한다.
    def test_f1_has_no_hard_bounds_and_owner_windows_keep_layout_contracts(
        self,
    ) -> None:
        developer_tools = function_body(
            self.main_cpp,
            "void CDevTool_Manager::Render_DeveloperTools()",
        )
        animation = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render()",
        )
        composition = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render()",
        )
        for token in (
            "ImGui::GetMainViewport()",
            "ImGui::SetNextWindowSize(vDefaultSize, ImGuiCond_FirstUseEver)",
            '"LostArk Developer Tools###LostArkDeveloperToolsResizableV1"',
        ):
            self.assertIn(token, developer_tools)
        self.assertNotIn("ImGuiWindowFlags_AlwaysAutoResize", developer_tools)
        self.assertNotIn("ImGui::SetNextWindowSizeConstraints", developer_tools)

        for token in (
            "WORKBENCH_DEFAULT_WIDTH",
            "WORKBENCH_DEFAULT_HEIGHT",
            "ImGui::GetMainViewport()",
            "m_bResetWorkbenchLayoutRequested",
            "ImGuiCond_Always",
            'ImGui::SmallButton("Reset Animation Tool Layout")',
            '"Animation Clip Tool###AnimationClipToolResizableV1"',
            "ImGui::SetNextWindowSizeConstraints",
        ):
            self.assertIn(token, animation)
        self.assertRegex(
            self.animation_cpp,
            r"WORKBENCH_DEFAULT_WIDTH\s*=\s*900\.f",
        )
        self.assertRegex(
            self.animation_cpp,
            r"WORKBENCH_DEFAULT_HEIGHT\s*=\s*700\.f",
        )
        self.assertIn(
            "bool_t m_bResetWorkbenchLayoutRequested = false;",
            self.animation_h,
        )
        self.assertNotIn("ImGuiWindowFlags_AlwaysAutoResize", animation)

        for token in (
            "BuildCompositionDefaultLayout",
            "ImGui::GetMainViewport()",
            "m_bResetLayoutRequested",
            "ImGuiCond_FirstUseEver",
        ):
            self.assertIn(token, self.composition_cpp)
        for window_signature in (
            "void Client::CValtanActionWorkbench::Render_PatternsWindow(",
            "void Client::CValtanActionWorkbench::Render_PreviewWindow(",
            "void Client::CValtanActionWorkbench::Render_SequencerWindow(",
            "void Client::CValtanActionWorkbench::Render_DetailsWindow(",
            "void Client::CValtanActionWorkbench::Render_ResourcesWindow(",
        ):
            self.assertNotIn(
                "ImGuiWindowFlags_AlwaysAutoResize",
                function_body(self.composition_cpp, window_signature),
            )
        self.assertNotIn(
            "ImGui::SetNextWindowSizeConstraints",
            self.composition_cpp,
            "Composition must not turn its default size into a hard bound",
        )
        for token in (
            "COMPOSITION_LEFT_COLUMN_WIDTH_RATIO = 0.18f",
            "COMPOSITION_RIGHT_COLUMN_WIDTH_RATIO = 0.20f",
            "TIMELINE_ROW_HEIGHT = 24.f",
            "TIMELINE_BLOCK_VERTICAL_PADDING = 2.f",
            '"Composition Resources###CompositionResourcesWindowResizableV2"',
            '"Sequencer###CompositionSequencerWindowResizableV3"',
        ):
            self.assertIn(token, self.composition_cpp)
        for removed_fixed_height in (
            "COMPOSITION_RESOURCES_DEFAULT_HEIGHT_SCALE",
            "COMPOSITION_SEQUENCER_DEFAULT_HEIGHT_SCALE",
            "TIMELINE_CANVAS_MINIMUM_HEIGHT",
            "TIMELINE_ROW_HEIGHT = 48.f",
            "TIMELINE_BLOCK_VERTICAL_PADDING = 6.f",
        ):
            self.assertNotIn(removed_fixed_height, self.composition_cpp)
        default_layout = function_body(
            self.composition_cpp,
            "COMPOSITION_DEFAULT_LAYOUT BuildCompositionDefaultLayout(",
        )
        for unscaled_owner_size in (
            "layout.ResourcesSize = ImVec2(leftWidth, leftBottomHeight)",
            "layout.SequencerSize = ImVec2(centerWidth, sequencerHeight)",
        ):
            self.assertIn(unscaled_owner_size, default_layout)
        column_ratios = re.search(
            r"COMPOSITION_LEFT_COLUMN_WIDTH_RATIO\s*=\s*([0-9.]+)f;"
            r"[\s\S]*?COMPOSITION_RIGHT_COLUMN_WIDTH_RATIO\s*=\s*([0-9.]+)f;",
            self.composition_cpp,
        )
        self.assertIsNotNone(column_ratios)
        left_ratio, right_ratio = map(float, column_ratios.groups())
        self.assertAlmostEqual(0.18, left_ratio)
        self.assertAlmostEqual(0.20, right_ratio)
        self.assertAlmostEqual(0.62, 1.0 - left_ratio - right_ratio)
        self.assertNotIn(
            '"Composition Resources###CompositionResourcesWindow"',
            self.composition_cpp,
        )
        self.assertNotIn(
            '"Composition Sequencer###CompositionSequencerWindow"',
            self.composition_cpp,
        )
        self.assertIn("bool_t m_bResetLayoutRequested = false;", self.composition_h)

        kouku_saydon = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_KoukuSaydonActionBindings(",
        )
        for token in (
            "KOUKU_SAYDON_ACTION_LIST_MIN_WIDTH",
            "KOUKU_SAYDON_ACTION_DETAIL_MIN_WIDTH",
            'ImGui::InvisibleButton("##KoukuSaydonActionSplitter"',
            "ImGui::GetIO().MouseDelta.x",
            "m_fKoukuSaydonActionListWidth",
            '"##KoukuSaydonActionDetail"',
        ):
            self.assertIn(token, kouku_saydon)

    # unittest가 발견해 실행하는 계약 검사다. fit_duration에서 'm_iTimelineDurationMs'의 존재를 확인한다.
    def test_sequencer_uses_compact_dynamic_rows_and_explicit_fit_maximize(
        self,
    ) -> None:
        timeline = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_Timeline(",
        )
        self.assertRegex(
            timeline,
            r'ImGui::SliderFloat\(\s*"Zoom \(px/sec\)",\s*'
            r"&m_TimelinePanel.pixelsPerSecond,\s*40\.f,\s*1200\.f,",
        )
        self.assertIn(
            "m_TimelinePanel.pixelsPerSecond, 40.f, 1200.f", timeline
        )
        fit_duration = timeline[
            timeline.index("const uint32_t iFitDurationMs") :
            timeline.index("const float fFitClockWidth")
        ]
        self.assertIn("m_iTimelineDurationMs", fit_duration)
        self.assertIn("MAX_TIMELINE_RENDER_DURATION_MS", fit_duration)
        fit_width = timeline[
            timeline.index("const float fFitClockWidth") :
            timeline.index("ImGui::SetNextItemWidth(220.f)")
        ]
        for fit_inset in (
            "TIMELINE_LANE_LABEL_WIDTH",
            "TIMELINE_LABEL_MAXIMUM_WIDTH_PX",
            "ImGui::GetStyle().ScrollbarSize",
            "ImGui::GetStyle().ChildBorderSize * 2.f",
        ):
            self.assertIn(fit_inset, fit_width)

        fit_at = timeline.index('ImGui::Button("Fit Timeline")')
        maximize_at = timeline.index(
            'm_TimelinePanel.maximized ? "Restore Timeline" : "Maximize Timeline"'
        )
        self.assertLess(fit_at, maximize_at)
        fit_gate = timeline[timeline.rfind("ImGui::BeginDisabled", 0, fit_at) : fit_at]
        self.assertIn("0u == m_iTimelineDurationMs", fit_gate)
        fit_action = timeline[fit_at:maximize_at]
        self.assertIn("fFitClockWidth * 1000.f", fit_action)
        self.assertIn("static_cast<float>(iFitDurationMs)", fit_action)
        self.assertIn("40.f, 1200.f", fit_action)
        self.assertIn("Pack_TimelineSubrows()", fit_action)

        desired_at = timeline.index("const float fDesiredCanvasHeight")
        child_at = timeline.index("ImGui::BeginChild", desired_at)
        dynamic_height = timeline[desired_at:child_at]
        for token in (
            "TIMELINE_ROW_HEIGHT",
            "1.f + static_cast<float>(std::accumulate(",
            "m_TimelineLaneSubrowCounts.begin()",
            "m_TimelineLaneSubrowCounts.end()",
            "ImGui::GetStyle().ItemSpacing.y",
            "static_cast<float>(m_TimelineLaneSubrowCounts.size())",
            "ImGui::GetStyle().ScrollbarSize",
            "(std::min)(fDesiredCanvasHeight, ImGui::GetContentRegionAvail().y)",
        ):
            self.assertIn(token, dynamic_height)
        self.assertNotIn("420", dynamic_height)
        clock_width = timeline[
            timeline.index("const float fClockCanvasWidth") : desired_at
        ]
        self.assertIn("const float fClockCanvasWidth = (std::max)(\n\t\t1.f,", clock_width)
        self.assertNotIn("520.f", clock_width)
        self.assertIn(
            '"##ActionCompositionTimelineCanvas", ImVec2(0.f, fAvailableHeight)',
            timeline[child_at : timeline.index("ImGui::EndChild()", child_at)],
        )

        box_at = timeline.index("const ImVec2 BlockMin(")
        hover_at = timeline.index("const bool_t bBlockHovered", box_at)
        self.assertIn(
            "const bool_t bLaneRowHovered = ImGui::IsItemHovered();",
            timeline[:box_at],
        )
        hit_geometry = timeline[box_at:hover_at]
        for visual_box in (
            "fSubrowY + TIMELINE_BLOCK_VERTICAL_PADDING",
            "fSubrowY + TIMELINE_ROW_HEIGHT -",
            "TIMELINE_BLOCK_VERTICAL_PADDING",
        ):
            self.assertIn(visual_box, hit_geometry)
        for full_row_hit in (
            "const ImVec2 HitMin(fStartX, fSubrowY)",
            "const ImVec2 HitMax(",
            "fSubrowY + TIMELINE_ROW_HEIGHT",
        ):
            self.assertIn(full_row_hit, hit_geometry)
        hover = timeline[hover_at : timeline.index("const auto ItemStage", hover_at)]
        self.assertIn("bLaneRowHovered", hover)
        self.assertIn(
            "ImGui::IsMouseHoveringRect(HitMin, HitMax, true)", hover
        )
        self.assertNotIn("BlockMin, BlockMax, true", hover)
        self.assertLess(
            hover_at,
            timeline.index(
                "if (bBlockHovered && ImGui::IsMouseClicked", hover_at
            ),
        )

        for removed_explanation in (
            "One Server Pattern clock.",
            "LIVE: Animation + V1/V2 Effect",
            "Effect timing and Sound timing remain unsaved",
        ):
            self.assertNotIn(removed_explanation, timeline)

        self.assertIn(
            "bool maximized = false;", read("Client/Public/ValtanActionWorkbench_TimelineState.h")
        )
        for removed_rect_state in (
            "m_bTimelineRestoreWindowRectRequested",
            "m_bTimelineWindowRectCaptured",
            "m_vTimelineWindowPosition",
            "m_vTimelineWindowSize",
        ):
            self.assertNotIn(removed_rect_state, self.composition_h)
        sequencer_window = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_SequencerWindow(",
        )
        for maximize_contract in (
            '"Composition Timeline###CompositionTimelineMaximizedOverlay"',
            "ImGuiWindowFlags_NoDocking",
            "ImGuiWindowFlags_NoSavedSettings",
            "pViewport->WorkPos.x + pViewport->WorkSize.x * 0.02f",
            "pViewport->WorkPos.y + pViewport->WorkSize.y * 0.02f",
            "pViewport->WorkSize.x * 0.96f",
            "pViewport->WorkSize.y * 0.96f",
            "ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always)",
            "ImGui::SetNextWindowPos(Layout.SequencerPos, Condition)",
            "ImGui::SetNextWindowSize(Layout.SequencerSize, Condition)",
            "bool_t bMaximizedOverlayOpen = true",
            "m_TimelinePanel.maximized ?",
            "&bMaximizedOverlayOpen : &m_bSequencerWindowVisible",
            "ImGui::Begin(\n\t\tpWindowTitle, pWindowOpen, WindowFlags)",
            "if (m_TimelinePanel.maximized && !bMaximizedOverlayOpen)",
            "m_TimelinePanel.maximized = false",
        ):
            self.assertIn(maximize_contract, sequencer_window)
        for forbidden_normal_rect_mutation in (
            "ImGui::GetWindowPos()",
            "ImGui::GetWindowSize()",
            "m_bTimelineRestoreWindowRectRequested",
        ):
            self.assertNotIn(
                forbidden_normal_rect_mutation, sequencer_window
            )
        render = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render()",
        )
        self.assertLess(
            render.index("Render_SequencerWindow("),
            render.index("if (!m_TimelinePanel.maximized)"),
        )
        sibling_gate = function_body(render, "if (!m_TimelinePanel.maximized)")
        for sibling in (
            "Render_BossPatternWindow(",
            "Render_PatternsWindow(",
            "Render_PreviewWindow(",
            "Render_DetailsWindow(",
            "Render_ResourcesWindow(",
        ):
            self.assertIn(sibling, sibling_gate)

    # unittest가 발견해 실행하는 계약 검사다. lanes에서 'strStageFilter'의 존재를 확인한다.
    def test_valtan_workbench_has_stable_three_plus_one_pane_shell(self) -> None:
        for token in (
            "enum class VALTAN_WORKBENCH_SELECTION_KIND",
            "m_eValtanWorkbenchSelection",
            "m_strValtanWorkbenchPatternId",
            "m_strValtanWorkbenchStageId",
        ):
            self.assertIn(token, self.animation_h)

        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        for token in (
            '"##ValtanWorkbenchMain"',
            "ImGuiTableFlags_Resizable",
            '"Master / Outliner"',
            '"Preview / Transport"',
            '"Persistent Detail"',
            '"##ValtanWorkbenchOutliner"',
            '"##ValtanWorkbenchPreview"',
            '"##ValtanWorkbenchDetail"',
            '"##ValtanWorkbenchDataFiles"',
            "Pattern.strPatternId",
            "Stage.strStageId",
            "m_strValtanWorkbenchPatternId",
            "m_strValtanWorkbenchStageId",
            "Render_ValtanStageDraftInspector(",
            "Render_ValtanSelectedResourceUsage(*pSelected, pSelectedStage);",
            "m_hasEffectToolOpenRequest",
            "m_hasCameraToolOpenRequest",
        ):
            self.assertIn(token, workbench)
        self.assertRegex(
            workbench,
            r'ImGui::BeginTable\(\s*"##ValtanWorkbenchMain"\s*,\s*3\s*,',
        )
        self.assertNotRegex(
            workbench,
            r'InputTextMultiline\([^\n]*(?:JSON|Json|json)',
        )

        lanes = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPresentationLanes(",
        )
        self.assertIn("strStageFilter", lanes)
        self.assertIn("Stage.strStageId != strStageFilter", lanes)
        self.assertRegex(
            workbench,
            r"Render_ValtanPresentationLanes\(\s*\*pSelected,\s*"
            r"pSelectedStage->strStageId\s*\)",
        )

    # unittest가 발견해 실행하는 계약 검사다. render에서 'Resolve_Model'의 부재를 확인한다.
    def test_valtan_arena_without_model_still_enters_data_only_master(self) -> None:
        render = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render()",
        )
        preview = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_Preview(",
        )
        for token in (
            "Reload_Canonical()",
            "Normalize_Selection()",
            "Find_SelectedPattern()",
            "Ensure_TimelineCache(pPattern)",
            "Render_SequencerWindow(",
            "Render_PatternsWindow(",
            "Render_PreviewWindow(",
            "Render_DetailsWindow(",
            "Render_ResourcesWindow(",
        ):
            self.assertIn(token, render)
        self.assertNotIn("Render_SessionWindow(", render)
        self.assertLess(
            render.index("Reload_Canonical()"),
            render.index("Render_SequencerWindow("),
            "canonical data admission must not wait for a preview model",
        )
        self.assertNotIn("Resolve_Model", render)
        self.assertNotIn("CAnimationTargetService", render)
        self.assertIn('Preview.bModelReady ? "READY" : "DATA-ONLY"', preview)
        self.assertIn(
            "ImGui::BeginDisabled(nullptr == m_pAnimationTool", preview
        )
        self.assertNotIn(
            "if (nullptr == m_pAnimationTool)\n\t\treturn",
            render,
            "a missing preview owner may disable transport, not erase data panels",
        )

    # unittest가 발견해 실행하는 계약 검사다. first_open_fallback에서 'Reload_ValtanSource'의 부재를 확인한다.
    def test_first_dirty_balance_open_preserves_draft_and_stages_product_browser(
        self,
    ) -> None:
        reload_canonical = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::Reload_Canonical(",
        )
        for token in (
            "const bool_t bBalanceDraftDirty",
            "const bool_t bHasDisplaySnapshot",
            "if (bBalanceDraftDirty && bHasDisplaySnapshot)",
            "if (bBalanceDraftDirty)",
            "The draft was left untouched",
            "only the last saved canonical Product was staged for read-only browsing",
        ):
            self.assertIn(token, reload_canonical)
        first_open_fallback = reload_canonical[
            reload_canonical.rindex("if (bBalanceDraftDirty)") :
            reload_canonical.index("std::string AuthoringStatus;")
        ]
        self.assertIn("Preserve_OrCommitReadOnlyProduct(", first_open_fallback)
        self.assertNotIn("Reload_ValtanSource", first_open_fallback)
        self.assertNotIn("Discard", first_open_fallback)
        self.assertLess(
            reload_canonical.index("Build_PlayablePatternInventory("),
            reload_canonical.rindex("if (bBalanceDraftDirty)"),
            "the saved Product and playable inventory must stage before the dirty-draft read-only commit",
        )
        self.assertLess(
            reload_canonical.rindex("if (bBalanceDraftDirty)"),
            reload_canonical.index("Reload_ValtanSource("),
            "a dirty Balance draft must return through Product-only admission before source reload can replace it",
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 patterns_window.index 호출 경로를 검사한다.
    def test_patterns_window_exposes_canonical_admission_status_and_reload(self) -> None:
        patterns_window = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_PatternsWindow(",
        )
        for token in (
            'ImGui::TextDisabled("Canonical admission: %s", Admission_Label())',
            'ImGui::SmallButton("Reload Canonical")',
            "(void)Reload_Canonical();",
            'ImGui::TextWrapped("Canonical status: %s", m_strStatus.c_str())',
        ):
            self.assertIn(token, patterns_window)
        self.assertLess(
            patterns_window.index("Admission_Label()"),
            patterns_window.index('ImGui::BeginTabBar("##CompositionPatternDomainTabs")'),
        )

    # unittest가 발견해 실행하는 계약 검사다. self.composition_cpp에서 'm_eDebugInputOwner'의 부재를 확인한다.
    def test_workbench_can_reclaim_preview_owner_after_domain_deep_link(
        self,
    ) -> None:
        preview = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_Preview(",
        )
        consume = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::"
            "Consume_PreviewOwnerClaimRequest()",
        )
        frame = function_body(self.main_cpp, "void CMainApp::Update(")
        self.assertIn("m_FrameHost->Update_AuthoringPreviews(fTimeDelta)", frame)
        authoring = function_body(self.main_cpp, "void CDevTool_Manager::Update_AuthoringPreviews(")

        for token in (
            "Consume_PreviewOwnerClaimRequest",
            "Set_PreviewOwnerActive",
            "m_bPreviewOwnerClaimRequested",
            "m_bPreviewOwnerActive",
        ):
            self.assertIn(token, self.composition_h)
        for token in (
            '"Viewport preview owner: %s"',
            '"Claim Preview Owner"',
            "m_bPreviewOwnerClaimRequested = true",
            "m_bPreviewOwnerActive",
        ):
            self.assertIn(token, preview)
        self.assertIn("m_bPreviewOwnerClaimRequested = false", consume)

        self.assertIn("Update_Animation(dt)", authoring)
        self.assertIn("Update_ValtanWorkbenchRequests()", authoring)
        animation = function_body(self.main_cpp, "void CDevTool_Manager::Update_Animation(")
        claim = function_body(self.main_cpp, "void CDevTool_Manager::Update_ValtanPreviewClaim(")
        requests = function_body(self.main_cpp, "void CDevTool_Manager::Update_ValtanWorkbenchRequests(")
        self.assertIn("Set_PreviewOwnerActive(", requests)
        for token in (
            "Consume_PreviewOwnerClaimRequest()",
            "IsWindowVisible(DEBUG_TOOL::SEQUENCER)",
            "Uses_ValtanSession()",
            "Stop_CompositionPreview(m_AuthoringPreview.Get_Owner())",
            "SetInputOwner(",
            "COMPOSITION_WORKBENCH_TARGET::SEQUENCE",
        ):
            self.assertIn(token, claim)
        self.assertLess(
            authoring.index("Update_ValtanPreviewClaim()"),
            authoring.index("Update_Animation(fTimeDelta)"),
            "MainApp must restore Composition ownership before Animation Tool update",
        )
        self.assertIn("m_ToolWorkspace.Find_Animation()->Update(", animation)
        self.assertLess(authoring.index("Update_Animation(fTimeDelta)"), authoring.index("Update_ValtanEffectGraphRefresh()"))
        self.assertNotIn("m_eDebugInputOwner", self.composition_cpp)

    # unittest가 이 테스트 메서드를 실행한다. linked 안에 category가 있는지 확인한다.
    def test_resources_omits_redundant_selected_semantic_links_without_raw_scan(
        self,
    ) -> None:
        linked = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_SemanticLinkedRows(",
        )
        resources = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_ResourcesWindow(",
        )

        for category in (
            '"Animation Sequence Slots"',
            '"Exact Effect Invocations"',
            '"Pattern Sound Events"',
            '"Camera / Light References"',
            '"World / Light Event References"',
            '"Server Collider Owner"',
        ):
            self.assertIn(category, linked)
        for identity in (
            "Clip.strClipOccurrenceId",
            "Clip.strClipName",
            "Cue.strOccurrenceId",
            "Cue.strEffectAssetId",
            "Cue.strSoundEvent",
            "Cue.ResolvedAssetIds.size()",
            '"UNRESOLVED"',
            "Camera.strCameraInvocationId",
            "Camera.strCameraCueId",
            "Event.strTriggerKind",
            "pStage->strHitShape",
            "pStage->strServerDamageProfileId",
        ):
            self.assertIn(identity, linked)
        for routing in (
            "DETAIL_OWNER::ANIMATION",
            "DETAIL_OWNER::EFFECT",
            "DETAIL_OWNER::SOUND",
            "DETAIL_OWNER::CAMERA",
            "DETAIL_OWNER::WORLD",
            "DETAIL_OWNER::GAMEPLAY_STAGE",
            "m_eDetailOwner = eOwner",
            "m_strSelectedStableId = strStableId",
        ):
            self.assertIn(routing, linked)
        for forbidden in (
            "filesystem",
            "recursive_directory_iterator",
            "directory_iterator",
            "Refresh_DebugResourceFiles",
        ):
            self.assertNotIn(forbidden, linked)

        self.assertNotIn("Render_SemanticLinkedRows(", resources)
        self.assertIn('"##CompositionResourceDomainTabs"', resources)

    # unittest가 발견해 실행하는 계약 검사다. gameplay에서 'Draft.actions.push_back'의 부재를 확인한다.
    def test_pattern_details_exposes_core_tuning_and_truthful_create_boundary(
        self,
    ) -> None:
        details = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_Details(",
        )
        gameplay = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::"
            "Render_GameplayStageDetails(",
        )

        # Pattern Root shows the whole-pattern clock as an editable table and
        # keeps only the one authoring limit the lanes cannot show.
        for overview in (
            '"Pattern Timeline"',
            '"##PatternTimeline"',
            '"##PatternTimelineDuration"',
            "ApplyStageClockPolicy(",
            '"Grab release action creation is unavailable in this revision;',
        ):
            self.assertIn(overview, details)
        for existing_vertical_slice in (
            '"Replace Stage Slots"',
            '"Append to Stage Slots"',
            '"WAIT / GAP##BossPatternAdd"',
            '"Add Server Collider (BOX)"',
            '"Counter Enabled"',
            '"Counter Hit -> Groggy"',
        ):
            self.assertIn(
                existing_vertical_slice,
                self.composition_cpp + self.composition_blueprint_cpp,
            )

        for release_mode in (
            '"Release Mode"',
            '"HOLD"',
            '"OPPOSITE_KNOCKBACK"',
            '"ARENA_EJECTION"',
            '"Release Velocity (m/s)"',
            '"Release Duration (ms)"',
            '"Release Rotation / Yaw Offset (deg)"',
        ):
            self.assertIn(release_mode, gameplay)
        self.assertIn("Action.strReleaseMode = ReleaseModes", gameplay)
        self.assertIn("Action.fSpeedMps = 10.f", gameplay)
        self.assertIn("Action.iDurationMs = 500u", gameplay)
        self.assertIn("Action.fYawOffsetDegrees = 0.f", gameplay)
        self.assertIn("SetValtanStageDraftWithSoundDependencyAdmission(", gameplay)
        self.assertNotIn(
            "Draft.actions.push_back",
            gameplay,
            "Workbench must not fake release-action creation through the read-only inventory",
        )

    # unittest가 이 테스트 메서드를 실행한다. effect_owner 안에 token가 있는지 확인한다.
    def test_effect_selected_collider_routes_to_server_gameplay_owner(self) -> None:
        details = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_Details(",
        )
        effect_owner = function_body(
            details,
            "if (DETAIL_OWNER::EFFECT == Read_SelectedBox().track)",
        )
        for token in (
            "bHasServerCollider",
            "bColliderAddAdmitted",
            "bColliderTuneAdmitted",
            "bColliderRemoveAdmitted",
            '"Add Manual Test Server Collider / Hit Schedule"',
            "m_eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE",
            'm_strSelectedStableId = pStage->strStageId + "/collider"',
            "no geometry is inferred from the Effect",
        ):
            self.assertIn(token, effect_owner)

    # unittest가 발견해 실행하는 계약 검사다. not_ready에서 'm_strValtanPatternMasterStatus'의 존재를 확인한다.
    def test_canonical_failure_keeps_shell_data_files_and_diagnostic(self) -> None:
        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        not_ready = function_body(workbench, "if (!bReady)")
        self.assertIn("m_strValtanPatternMasterStatus", not_ready)
        self.assertNotIn(
            "return;",
            not_ready,
            "canonical admission failure must flow into the persistent shell",
        )
        for token in (
            '"##ValtanWorkbenchMain"',
            '"##ValtanWorkbenchOutliner"',
            '"##ValtanWorkbenchDetail"',
            '"##ValtanWorkbenchSequencer"',
            '"##ValtanWorkbenchDataFiles"',
        ):
            self.assertIn(token, workbench)

        data_files = workbench[workbench.index('"##ValtanWorkbenchDataFiles"') :]
        self.assertIn(
            "m_strValtanPatternMasterStatus",
            data_files,
            "Data Files must retain the exact canonical join diagnostic",
        )

    # unittest가 발견해 실행하는 계약 검사다. animation_owner에서 'bHasPreviewModel'의 존재를 확인한다.
    def test_model_capability_guards_local_preview_and_typed_clip_owners(self) -> None:
        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        self.assertIn(
            "const bool_t bHasPreviewModel = nullptr != pModel;",
            workbench,
        )

        offline_guard = re.search(
            r"ImGui::BeginDisabled\(\s*!bHasPreviewModel\s*\|\|\s*!bMutationAdmitted\s*\);"
            r"(?P<body>[\s\S]*?)ImGui::EndDisabled\(\);",
            workbench,
        )
        self.assertIsNotNone(offline_guard)
        assert offline_guard is not None
        self.assertIn('ImGui::Button("Pattern Offline")', offline_guard.group("body"))
        self.assertNotIn(
            'ImGui::Button("Complete Play (Server/Arena)")',
            offline_guard.group("body"),
            "Server Complete Play must not depend on a local preview model",
        )
        self.assertIn(
            "Can_MutateValtanView(m_eValtanPatternMasterAdmission)",
            function_body(
                self.animation_cpp,
                "bool_t Client::CAnimation_Tool::Start_ValtanPatternMasterPreview(",
            ),
            "the backend preview adapter must also reject stale-preserved data",
        )

        animation_owner_start = workbench.index(
            "VALTAN_WORKBENCH_DETAIL_OWNER::ANIMATION =="
        )
        animation_owner_end = workbench.index(
            "VALTAN_WORKBENCH_DETAIL_OWNER::EFFECT ==",
            animation_owner_start,
        )
        animation_owner = workbench[animation_owner_start:animation_owner_end]
        self.assertIn("bHasPreviewModel", animation_owner)
        self.assertIn("Render_ValtanAnimationBindingInspector(", animation_owner)

        sound_owner_start = workbench.index(
            "VALTAN_WORKBENCH_DETAIL_OWNER::SOUND =="
        )
        sound_owner_end = workbench.index(
            "VALTAN_WORKBENCH_DETAIL_OWNER::CAMERA ==",
            sound_owner_start,
        )
        sound_owner = workbench[sound_owner_start:sound_owner_end]
        self.assertIn("bHasPreviewModel", sound_owner)
        self.assertIn("Render_ValtanPatternSoundInspector(", sound_owner)

        self.assertIn('ImGui::Button("Complete Play (Server/Arena)")', workbench)
        self.assertIn("Debug_CompletePlaySelected", workbench)
        self.assertIn("Set_ServerArenaPreset", workbench)

    # unittest가 발견해 실행하는 계약 검사다. placement에서 'CNetworkManager'의 부재를 확인한다.
    def test_valtan_arena_requests_only_the_exact_admitted_preview(self) -> None:
        render = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render()",
        )
        exact_request = re.search(
            r"ETOUI\(LEVEL::VALTAN_ARENA\)[\s\S]*?"
            r'Select_TargetAsset\(\s*"Valtan"\s*\)',
            render,
        )
        self.assertIsNotNone(
            exact_request,
            "Valtan Arena Workbench must request the admitted Valtan preview by asset ID",
        )
        self.assertNotIn("CAnimationTargetService::Bind_Preview", render)

        select_asset = function_body(
            self.character_preview_cpp,
            "bool_t Client::CCharacterPreviewPanel::Select_Asset(",
        )
        for token in (
            "bRaidCompositionPreview",
            "Is_CompositionAnimationTargetAsset(asset.pAssetName)",
            "Try_ResolveRaidPreviewPlacement(",
            "CLoading_BossValtan::Ensure_Prototypes(",
            "CAnimationTargetService::Bind_Preview(",
            'TEXT("Layer_AnimationPreview")',
            "desc.fCollisionRadius = 0.f",
            "desc.isServerAuthoritative = false",
        ):
            self.assertIn(token, select_asset)

        placement = function_body(
            self.level_cpp,
            "bool_t CLevel_ValtanArena::Try_Get_AuthoringPreviewPlacement(",
        )
        for token in (
            "m_Replication.Get_LocalCharacter()",
            "Try_SampleTargetGround(",
            "STATE::RIGHT",
            "Get_ValtanPresentationState()",
        ):
            self.assertIn(token, placement)
        self.assertNotIn("Set_State(", placement)
        self.assertNotIn("CNetworkManager", placement)

        select_target = function_body(
            self.character_preview_cpp,
            "bool_t Client::CCharacterPreviewPanel::Select_TargetAsset(",
        )
        self.assertIn("Try_ResolveRaidPreviewPlacement(", select_target)
        self.assertIn("Target=LOCAL ARENA PREVIEW", select_target)
        self.assertIn("Server boss=UNCHANGED", select_target)

        sequence_preview = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Preview_ValtanCompositionSequence(",
        )
        for token in (
            "Target=ARENA CLONE",
            "Get_CurrentAnimIndex()",
            "Server Valtan=UNCHANGED",
        ):
            self.assertIn(token, sequence_preview)

        preview_state = function_body(
            self.animation_cpp,
            "Client::CAnimation_Tool::Get_ValtanCompositionPreviewState() const",
        )
        for token in (
            "bSourceSequencePlaying",
            "m_iValtanPatternPreviewItem",
            "Get_CurrentAnimIndex()",
            "strSourceSequenceStatus",
        ):
            self.assertIn(token, preview_state)

        model_stage = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Stage_ValtanCompositionPreview(",
        )
        self.assertNotIn("Reload_ValtanPatternMaster", model_stage)
        self.assertNotIn("m_eValtanPatternMasterAdmission", model_stage)
        self.assertIn('Select_TargetAsset("Valtan")', model_stage)

        draft_pattern = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Play_ValtanCompositionDraftPattern(",
        )
        self.assertIn("Reload_ValtanPatternMaster()", draft_pattern)

        sequence_browser = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_SequenceBrowser(",
        )
        preview_button = sequence_browser.index(
            'ImGui::Button("Preview Sequence on Arena Clone")'
        )
        preview_gate = sequence_browser.rfind(
            "ImGui::BeginDisabled(", 0, preview_button
        )
        self.assertNotIn(
            "m_eAdmission",
            sequence_browser[preview_gate:preview_button],
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 stage_preview.index 호출 경로를 검사한다.
    def test_valtan_arena_auto_preview_is_identity_and_generation_driven(self) -> None:
        render = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render()",
        )
        for token in (
            "CAnimationTargetService::Resolve_AssetName()",
            "CAnimationTargetService::Resolve_Boss()",
            "CAnimationTargetService::Resolve_TargetGeneration()",
            "m_iValtanAutoPreviewAttemptGeneration",
            "m_iValtanAutoPreviewSuccessGeneration",
        ):
            self.assertIn(token, render)
        self.assertRegex(
            render,
            r'"Valtan"\s*==\s*strResolvedAssetName[\s\S]*?'
            r'nullptr\s*!=\s*pResolvedValtanBoss',
        )
        stage_preview = function_body(
            render, "const auto TryStageValtanPreview = [&]()"
        )
        self.assertIn('Select_TargetAsset("Valtan")', stage_preview)
        self.assertLess(
            stage_preview.index('Select_TargetAsset("Valtan")'),
            stage_preview.index("m_iValtanAutoPreviewSuccessGeneration"),
        )
        self.assertNotIn(
            "nullptr == Resolve_Model()",
            render,
            "a scene player model must not suppress the exact Valtan preview request",
        )
        self.assertRegex(
            render,
            r"m_iValtanAutoPreviewAttemptGeneration\s*=\s*"
            r"iResolvedTargetGeneration;[\s\S]*?TryStageValtanPreview\(\);",
        )

    # unittest가 발견해 실행하는 계약 검사다. local_stage에서 'm_LocalPreviewClipByActionId'의 존재를 확인한다.
    def test_valtan_dirty_workspace_uses_only_exact_preview_model(self) -> None:
        composition_play = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::Play_EffectivePreview(",
        )
        draft_play = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Play_ValtanCompositionDraftPattern(",
        )
        start_preview = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Start_ValtanPatternMasterPreview(",
        )
        local_stage = function_body(
            self.valtan_cpp,
            "bool_t CValtan::Stage_LocalPatternAuthoringPreview(",
        )
        self.assertIn(
            "Play_ValtanCompositionDraftPattern(\n\t\t\tPattern, m_ePreviewPath, status)",
            composition_play,
        )
        self.assertNotIn(
            "Play_ValtanCompositionPattern(",
            composition_play,
            "the effective dirty draft must not fall back to the saved Product view",
        )
        for token in (
            "m_ValtanCompositionDraftPreview = Pattern",
            "m_bValtanCompositionDraftPreviewReady = true",
            "Start_ValtanPatternMasterPreview(\n\t\tpModel, m_ValtanCompositionDraftPreview, ePath)",
        ):
            self.assertIn(token, draft_play)
        for token in (
            "CAnimationTargetService::Resolve_Boss()",
            "PreviewBoss->Get_BodyModel() != pModel",
            "PreviewBoss->Stage_LocalPatternAuthoringPreview(Pattern, Status)",
        ):
            self.assertIn(token, start_preview)
        self.assertIn("m_LocalPreviewClipByActionId", local_stage)
        self.assertIn("m_LocalPreviewHitAreaByActionId", local_stage)
        self.assertIn("m_bLocalPatternAuthoringPreview = true", local_stage)
        self.assertNotIn(
            "m_PatternClipByActionId =",
            local_stage,
            "local authoring preview must not overwrite the admitted Product bindings",
        )

    # unittest가 이 테스트 메서드를 실행한다. changed 안에 token가 있는지 확인한다.
    def test_valtan_auto_preview_latch_resets_on_every_level_instance(self) -> None:
        self.assertIn("void On_LevelChanged();", self.animation_h)
        changed = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::On_LevelChanged()",
        )
        for token in (
            "m_iValtanAutoPreviewAttemptGeneration = 0u;",
            "m_iValtanAutoPreviewSuccessGeneration = 0u;",
            "m_bValtanWorkspaceTabInitialized = false;",
        ):
            self.assertIn(token, changed)
        self.assertIn("m_pAnimationTool->On_LevelChanged();", self.main_cpp)

    # unittest가 발견해 실행하는 계약 검사다. reload_master에서 'STALE_PRESERVED'의 존재를 확인한다.
    def test_valtan_canonical_admission_distinguishes_stale_preserved(self) -> None:
        for token in (
            '#include "Loading_BossValtanView.h"',
            "VALTAN_VIEW_ADMISSION",
            "m_eValtanPatternMasterAdmission",
        ):
            self.assertIn(token, self.animation_h)
        for token in (
            "enum class VALTAN_VIEW_ADMISSION",
            "UNLOADED",
            "ADMITTED",
            "STALE_PRESERVED",
            "REJECTED",
            "Can_DisplayValtanView(",
            "Can_MutateValtanView(",
            "VALTAN_VIEW_ADMISSION::STALE_PRESERVED == eAdmission",
            "VALTAN_VIEW_ADMISSION::ADMITTED == eAdmission",
        ):
            self.assertIn(token, self.valtan_view_admission_h)
        reload_master = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Reload_ValtanPatternMaster()",
        )
        self.assertIn("STALE_PRESERVED", reload_master)
        self.assertIn("REJECTED", reload_master)
        self.assertIn("ADMITTED", reload_master)
        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        self.assertIn("ValtanPatternMasterAdmissionLabel(", workbench)

    # unittest가 발견해 실행하는 계약 검사다. self.animation_cpp에서 'WORKBENCH_THREE_PANE_INNER_WIDTH'의 존재를 확인한다.
    def test_valtan_three_pane_tables_scroll_in_narrow_layouts(self) -> None:
        self.assertIn("WORKBENCH_THREE_PANE_INNER_WIDTH", self.animation_cpp)
        unavailable = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMasterUnavailableShell(",
        )
        ready = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        for body in (unavailable, ready):
            self.assertIn("ImGuiTableFlags_ScrollX", body)
            self.assertIn("WORKBENCH_THREE_PANE_INNER_WIDTH", body)

    # unittest가 발견해 실행하는 계약 검사다. tabs에서 'ImGuiTabItemFlags_SetSelected'의 존재를 확인한다.
    def test_valtan_workspace_defaults_to_pattern_then_gates_source_tools(self) -> None:
        tabs = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanWorkspaceTabs(",
        )
        pattern = 'ImGui::BeginTabItem("Pattern Workbench"'
        source = 'ImGui::BeginTabItem("Animation Clips / Sequence Intake"'
        self.assertIn(pattern, tabs)
        self.assertIn(source, tabs)
        self.assertLess(tabs.index(pattern), tabs.index(source))
        self.assertIn("ImGuiTabItemFlags_SetSelected", tabs)
        self.assertIn("Render_ValtanPatternMaster(pModel);", tabs)
        self.assertIn("Render_ValtanAnimationSourceWorkspace(pModel);", tabs)

        preview = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternPreview(",
        )
        self.assertNotIn("Render_ValtanPatternMaster(", preview)
        source_body = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanAnimationSourceWorkspace(",
        )
        for token in (
            "Render_Playback(pModel);",
            "Render_ValtanPatternPreview(pModel);",
            "Render_NotifyReference(pModel);",
            "Render_HitAreaWires(pModel);",
            "Render_SkillReference(pModel, true);",
            "Render_AnimationList(pModel);",
            "Render_ValtanCustomChainWindow(pModel);",
        ):
            self.assertIn(token, source_body)
        master = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        self.assertNotIn("Render_SkillReference(", master)

        render = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render()",
        )
        collapsed = function_body(render, "if (bValtanWorkspaceMode)")
        self.assertIn('ImGui::CollapsingHeader("Target / Model View")', collapsed)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 positions.append 호출 경로를 검사한다.
    def test_selected_pattern_resources_are_semantic_and_focus_typed_detail(self) -> None:
        resources = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanSelectedResourceUsage(",
        )
        ordered_slots = (
            "Gameplay Source / Product",
            "Collider / Hit",
            "Motion / Flow",
            "Animation Chain",
            "Animation Clips",
            "Effect Cues / Assets",
            "Sound Cues / Assets",
            "Camera / World",
        )
        positions = []
        for slot in ordered_slots:
            self.assertIn(slot, resources)
            positions.append(resources.index(slot))
        self.assertEqual(positions, sorted(positions))
        for token in (
            "Pattern.strPatternId",
            "pStage->strStageId",
            "pStage->ClipOccurrences",
            "pStage->ProductCues",
            "m_ValtanPatternSoundCues.Cues",
            "m_eValtanWorkbenchDetailOwner = eOwner;",
            "m_bValtanWorkbenchFocusDetailRequested = true;",
            'ImGui::CollapsingHeader("Raw owner index / diagnostics")',
        ):
            self.assertIn(token, resources)

    # unittest가 발견해 실행하는 계약 검사다. workbench에서 'm_bValtanPatternAnimationBindingDirty'의 존재를 확인한다.
    def test_persistent_detail_reads_projected_animation_product_without_saving_it(
        self,
    ) -> None:
        for token in (
            "enum class VALTAN_WORKBENCH_DETAIL_OWNER",
            "m_eValtanWorkbenchDetailOwner",
            "m_ValtanPatternAnimationBindingDraft",
            "m_bValtanPatternAnimationBindingDirty",
            "Render_ValtanAnimationBindingInspector",
        ):
            self.assertIn(token, self.animation_h)

        inspector = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Render_ValtanAnimationBindingInspector(",
        )
        loader = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Load_ValtanAnimationBindingDraft(",
        )
        self.assertIn(
            "CValtanPatternAnimationBindingDocument::Load(", loader
        )
        self.assertIn(
            "m_strValtanPatternAnimationBindingBaselineSourceBytes.clear()", loader
        )
        active_inspector = inspector.split("#if 0", 1)[0]
        for token in (
            "AUTHORING OWNER: Data/Valtan/Valtan.presentation.json",
            "READ-ONLY GENERATED PRODUCT:",
            "Sequence rows are read-only until a typed presentation-source adapter stages them",
            "Stage.ClipOccurrences",
            "strClipOccurrenceId",
            "ProductBinding->Clips.size()",
        ):
            self.assertIn(token, active_inspector)
        for forbidden in (
            "CValtanPatternAnimationBindingDocument::Save_Atomic(",
            '"Save Animation Bindings"',
            '"Add Sequence Slot"',
            '"Set Blank / NONE Draft"',
        ):
            self.assertNotIn(forbidden, active_inspector)

        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        self.assertIn(
            "Render_ValtanAnimationBindingInspector(", workbench
        )
        self.assertIn("VALTAN_WORKBENCH_DETAIL_OWNER::ANIMATION", workbench)
        self.assertIn("m_bValtanPatternAnimationBindingDirty", workbench)
        resources = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanSelectedResourceUsage(",
        )
        self.assertIn(
            "Data/Animation/Authored/Valtan/Valtan.patternbindings.json",
            resources,
        )

    # unittest가 이 테스트 메서드를 실행한다. inspector 안에 token가 있는지 확인한다.
    def test_persistent_detail_exposes_first_ui_admission_rows(self) -> None:
        inspector = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanStageDraftInspector(",
        )
        for token in (
            '"Server wall / blank timeline ms"',
            '"VALTAN_HIGH_JUMP"',
            '"AIRBORNE"',
            '"RELEASE_GRABBED_PLAYERS"',
            '"Typed row %zu',
            '"Release yaw offset deg"',
            "yawOffsetDegrees=%.3f",
            '"Set 180 deg Draft"',
            '"Saved yawOffsetDegrees',
        ):
            self.assertIn(token, inspector)

        counter = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanCounterWindowInspector(",
        )
        for token in ('"Counterable true', '"Counterable false'):
            self.assertIn(token, counter)

        sound = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Render_ValtanPatternSoundInspector(",
        )
        for token in (
            "Cue.strBindingId",
            "Cue.strOccurrenceId",
            "Cue.strSoundBank",
            "Cue.strSoundEvent",
        ):
            self.assertIn(token, sound)

        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        self.assertIn("Render_ValtanPatternSoundInspector(", workbench)
        self.assertRegex(
            workbench,
            r"if \(Render_ValtanPatternSoundInspector\([\s\S]*?"
            r"bReloadPatternMasterAfterSave = true;",
        )
        self.assertRegex(
            workbench,
            r'Pattern\.strDisplayName\s*\+\s*" \| "\s*\+\s*'
            r'Pattern\.strPatternId',
        )

    # unittest가 발견해 실행하는 계약 검사다. reload_sound에서 'm_strValtanPatternSoundCueBaselineSourceBytes'의 존재를 확인한다.
    def test_counter_and_pattern_sound_use_landed_typed_owner_apis(self) -> None:
        for token in (
            "Render_ValtanCounterWindowInspector",
            "Render_ValtanPatternSoundInspector",
            "m_bValtanPatternSoundCuesDirty",
        ):
            self.assertIn(token, self.animation_h)

        counter = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanCounterWindowInspector(",
        )
        for token in (
            "Get_ValtanCounterWindowDraft(",
            "Set_ValtanCounterWindowDraft(",
            '"Counter Enabled"',
            '"GROGGY"',
            "successStageId",
            "successActionId",
            '"Counterable ENTER=true / EXIT=false"',
            '"Groggy ENTER=true / EXIT=false"',
            '"TIMEOUT/default branch',
        ):
            self.assertIn(token, counter)

        sound = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Render_ValtanPatternSoundInspector(",
        )
        for token in (
            '"Save Pattern Sound"',
            "Save_ValtanCompositionPatternSounds(SaveStatus)",
            '"Sound Event"',
            "CSoundCueCatalog::Collect_EventNames(\"Valtan\")",
            "Cue.strSoundBank",
            "Cue.strSoundEvent",
            '"startMs"',
            '"once"',
            '"each_loop"',
            "m_bValtanPatternSoundCuesDirty = true",
            "CValtanPatternSoundCueDocument::Add_AuthoringRow(",
            "CValtanPatternSoundCueDocument::Remove_AuthoringRow(",
            '"Add Exact Pattern Sound Row"',
            '"Remove Exact Pattern Sound Row"',
            "CreatedRowId.strBindingId",
            "PendingRemoveRowId.strOccurrenceId",
            "ClipSourceDurationSecondsByName",
            "CActionPresentationTimeline::Resolve_ClipDuration(",
            "CActionPresentationTimeline::Resolve_CueWallOffset(",
            "fEffectiveSourceEndMilliseconds",
            "fRemainingStageWallSeconds",
            '"Runtime-equivalent source window:',
        ):
            self.assertIn(token, sound)
        self.assertNotIn(
            "CValtanPatternSoundCueDocument::Save_Atomic(",
            sound,
            "the inspector must delegate commit to the typed Sound owner API",
        )
        duration_lookup = cpp_function_body(
            self.animation_cpp,
            "std::unordered_map<std::string, f32_t>\n\tCollectModelClipSourceDurationSeconds(",
        )
        for token in (
            "pModel->Get_NumAnimations()",
            "pModel->Get_AnimationName(",
            "pModel->Get_AnimationTickPerSecond(",
            "pModel->Get_AnimationProgress(",
        ):
            self.assertIn(token, duration_lookup)

        save_sound = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Save_ValtanCompositionPatternSounds(",
        )
        for token in (
            "m_bValtanPatternSoundCuesReady",
            "m_bValtanPatternSoundCuesDirty",
            "CollectModelClipSourceDurationSeconds(Resolve_Model())",
            "CValtanPatternSoundCueDocument::Save_Atomic(",
            "m_strValtanPatternSoundCueBaselineSourceBytes",
            "Reload_ValtanPatternSoundCues()",
            "Pattern Sound saved and loaded.",
        ):
            self.assertIn(token, save_sound)
        self.assertNotIn(
            "Apply_ValtanCompositionPatternSoundsToActiveConsumers(",
            save_sound,
            "source Save must not race the exact-revision runtime admission gate",
        )
        self.assertRegex(
            save_sound,
            r"CValtanPatternSoundCueDocument::Save_Atomic\(\s*"
            r"m_ValtanPatternSoundCues\s*,\s*Durations\s*,\s*"
            r"m_strValtanPatternSoundCueBaselineSourceBytes",
        )
        apply_sound = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Apply_ValtanCompositionPatternSoundsToActiveConsumers(",
        )
        self.assertIn(
            "Reload_PrimaryValtanPresentationAuthoring(",
            apply_sound,
        )
        self.assertIn("ExpectedRevision, ArenaStatus", apply_sound)
        self.assertIn(
            "Boss->Reload_PatternPresentationAuthoring(PreviewStatus)",
            apply_sound,
        )

        composition_gameplay = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Render_GameplayStageDetails(",
        )
        for token in (
            "Get_ValtanCounterWindowDraft(",
            "Set_ValtanCounterWindowDraft(",
            "Counter.successStageId",
            "Counter.successActionId",
        ):
            self.assertIn(token, composition_gameplay)
        for token in (
            "Patch_ValtanCompositionPatternSound(",
            "Prepare_ValtanCompositionPatternSoundSave(",
            "Begin_ValtanCompositionSave(",
            "Accept_ValtanCompositionPatternSoundSave(",
            "Resolve_ValtanCompositionPatternSoundWindow(",
        ):
            self.assertIn(token, self.composition_cpp)
        composition_save = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::Save_Reload()",
        )
        self.assertNotIn(
            "Save_ValtanCompositionPatternSounds(", composition_save
        )

        reload_sound = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Reload_ValtanPatternSoundCues(",
        )
        self.assertIn(
            "CValtanPatternSoundCueDocument::Load_ForAuthoring(", reload_sound
        )
        self.assertIn(
            "m_strValtanPatternSoundCueBaselineSourceBytes", reload_sound
        )
        self.assertIn("m_bValtanPatternSoundCuesDirty = false", reload_sound)
        self.assertIn("m_bValtanPatternSoundCuesDirty", function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Is_AnyDocumentDirty() const",
        ))

        self.assertIn("Reload_PatternSoundCues", self.valtan_h)
        runtime_reload = function_body(
            self.valtan_cpp,
            "bool_t CValtan::Reload_PatternSoundCues_WhileAdmitted(",
        )
        self.assertIn("m_PatternSoundCuesByActionId = std::move(Staged)", runtime_reload)
        public_reload = function_body(
            self.valtan_cpp,
            "bool_t CValtan::Reload_PatternSoundCues(",
        )
        self.assertIn(
            "Reload_PatternPresentationAuthoring(strOutStatus)", public_reload
        )

    # unittest가 이 테스트 메서드를 실행한다. save 안에 token가 있는지 확인한다.
    def test_pattern_sound_save_locks_exact_join_dependencies_through_commit(
        self,
    ) -> None:
        save = function_body(
            self.pattern_sound_document_cpp,
            "bool_t Client::CValtanPatternSoundCueDocument::Save_Atomic(",
        )
        for token in (
            "SOUND_JOINED_OWNER_SOURCE_SNAPSHOT",
            "Resolve_EncounterPath()",
            'CValtanPatternAnimationBindingDocument::Resolve_Path("Valtan")',
            "DependencySnapshots[0u].SourceBytes",
            "DependencySnapshots[1u].SourceBytes",
            "SOUND_JOINED_OWNER_COMMIT_GUARD CommitGuard",
            "CommitGuard.Lock_AndVerify(",
        ):
            self.assertIn(token, save)
        for token in (
            "FILE_SHARE_READ",
            "Encounter/Animation bytes changed while staging",
            "SOUND_AUTHORING_SAVE_MUTEX",
        ):
            self.assertIn(token, self.pattern_sound_document_cpp)
        hook = "LOSTARK_TEST_VALTAN_SOUND_MUTATE_DEPENDENCY_BEFORE_COMMIT"
        self.assertIn(hook, self.pattern_sound_document_cpp)
        self.assertIn(hook, self.pattern_sound_harness)
        self.assertIn("mid-save Animation dependency mutation", self.pattern_sound_harness)
        self.assertIn("mid-save Encounter dependency mutation", self.pattern_sound_harness)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 save.split 호출 경로를 검사한다.
    def test_valtan_animation_binding_product_save_is_fail_closed(self) -> None:
        self.assertIn("static bool_t Save_Atomic(", self.animation_binding_h)
        save = function_body(
            self.animation_binding_cpp,
            "bool_t CValtanPatternAnimationBindingDocument::Save_Atomic(",
        )
        active_save = save.split("#if 0", 1)[0]
        for token in (
            "outCommittedSourceBytes.clear()",
            "read-only generated Product",
            "Data/Valtan/Valtan.presentation.json",
            "return false;",
        ):
            self.assertIn(token, active_save)
        for forbidden in (
            "Read_BinaryText(",
            "Make_BossPatternTemporaryPath(",
            "Commit_BossPatternTemporary(",
            "outCommittedSourceBytes = serialized",
        ):
            self.assertNotIn(forbidden, active_save)
        for token in (
            "!CValtanPatternAnimationBindingDocument::Save_Atomic(",
            "ReadText(source) == sourceText",
            "rejectedCommittedBytes.empty()",
            'status.find("read-only generated Product")',
        ):
            self.assertIn(token, self.animation_binding_harness)

    # unittest가 발견해 실행하는 계약 검사다. self.valtan_h에서 'Reload_PatternBindings'의 존재를 확인한다.
    def test_generated_animation_product_reload_is_transactional_and_inspector_is_read_only(
        self,
    ) -> None:
        self.assertIn("Reload_PatternBindings", self.valtan_h)
        runtime_reload = function_body(
            self.valtan_cpp,
            "bool_t CValtan::Reload_PatternBindings_WhileAdmitted(",
        )
        for token in (
            "CValtanPatternAnimationBindingDocument::Load(",
            "Build_PatternTimeline(",
            "staged.emplace(",
            "m_PatternClipByActionId = std::move(staged)",
            "m_iPatternPresentationClipOccurrenceIndex",
        ):
            self.assertIn(token, runtime_reload)
        self.assertLess(
            runtime_reload.index("Build_PatternTimeline("),
            runtime_reload.index("m_PatternClipByActionId = std::move(staged)"),
        )
        self.assertNotIn("m_PatternClipByActionId.clear", runtime_reload)

        inspector = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Render_ValtanAnimationBindingInspector(",
        )
        for token in (
            "AUTHORING OWNER: Data/Valtan/Valtan.presentation.json",
            "READ-ONLY GENERATED PRODUCT: Data/Animation/Authored/Valtan/Valtan.patternbindings.json",
            "Reload Read-only Animation Product",
            "Sequence rows are read-only until a typed presentation-source adapter stages them",
        ):
            self.assertIn(token, inspector)
        for forbidden in (
            "CValtanPatternAnimationBindingDocument::Save_Atomic(",
            "Reload_PrimaryValtanPresentationAuthoring(",
            "Reload_PatternPresentationAuthoring(",
            "bReloadJoinedWorkbenchAfterSave = true",
        ):
            self.assertNotIn(forbidden, inspector)

        joined_reload = function_body(
            self.valtan_cpp,
            "bool_t CValtan::Reload_PatternPresentationAuthoring_Impl(",
        )
        for token in (
            "PreviousBindings",
            "PreviousEffectCues",
            "PreviousSoundCues",
            "PreviousCombatObjectSoundCues",
            "PreviousShakeCues",
            "CValtanCanonicalProductReadAdmission CanonicalAdmission",
            "CValtanPresentationGenerationReadAdmission GenerationAdmission",
            "GenerationAdmission.Acquire_Receipt(",
            "VALTAN_CANONICAL_READ_DIAGNOSTIC CanonicalDiagnostic",
            "CanonicalAdmission.Acquire(CanonicalDiagnostic)",
            "Reload_PatternBindings_WhileAdmitted(StepStatus)",
            "Reload_PatternEffectCues_WhileAdmitted(StepStatus)",
            "Reload_PatternSoundCues_WhileAdmitted(StepStatus)",
            "Reload_CombatObjectSoundCues_WhileAdmitted(StepStatus)",
            "Reload_PatternShakeCues_WhileAdmitted(StepStatus)",
            "GenerationAdmission.Validate_StillCurrent(StepStatus)",
            "CanonicalAdmission.Validate_StillCurrent(StepStatus)",
            "StagedBindings",
            "StagedCombatObjectSoundCues",
            "RestorePrevious()",
            "m_PatternClipByActionId = PreviousBindings",
            "m_PatternEffectCuesByActionId = PreviousEffectCues",
            "m_PatternSoundCuesByActionId = PreviousSoundCues",
            "m_CombatObjectSoundCuesBySource = PreviousCombatObjectSoundCues",
            "m_PatternShakeCuesByActionId = PreviousShakeCues",
            "CurrentPresentationReceipt",
            "std::move(CurrentPresentationReceipt)",
        ):
            self.assertIn(token, joined_reload)
        self.assertNotIn(
            "GenerationAdmission.Acquire_ExactReceipt(", joined_reload
        )

        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        save_call = workbench.index("Render_ValtanAnimationBindingInspector(")
        deferred_reload = workbench.rindex("if (bReloadPatternMasterAfterSave)")
        self.assertLess(save_call, deferred_reload)
        deferred = workbench[deferred_reload:]
        self.assertIn("if (Reload_ValtanPatternMaster())", deferred)
        self.assertIn("Joined Workbench reload rejected", deferred)
        self.assertIn("previous admitted view preserved", deferred)
        self.assertIn("ReloadDiagnostic", deferred)

    # unittest가 발견해 실행하는 계약 검사다. self.client_replication_h에서 'CPrimaryValtanPresentationFreshnessGate'의 존재를 확인한다.
    def test_saved_presentation_reloads_authoritative_primary_valtan_and_gates_play(
        self,
    ) -> None:
        for token in (
            "Reload_PrimaryValtanPresentationAuthoring",
            "Reload_PrimaryValtanCombatObjectSoundCues",
            "Can_Play_PrimaryValtanPresentation",
        ):
            self.assertIn(token, self.client_replication_h)
            self.assertIn(token, self.level_h)
        self.assertIn(
            "CPrimaryValtanPresentationFreshnessGate", self.client_replication_h
        )

        joined_reload = function_body(
            self.client_replication_cpp,
            "bool_t Client::CClientReplication::Reload_PrimaryValtanPresentationAuthoring(",
        )
        for token in (
            '"BOSS_VALTAN"',
            "INVALID_NET_ENTITY_ID",
            "Reload_PatternPresentationAuthoring(",
            "m_PrimaryValtanJoinedPresentationFreshness.Reject(",
        ):
            self.assertIn(token, joined_reload)

        combat_reload = function_body(
            self.client_replication_cpp,
            "bool_t Client::CClientReplication::Reload_PrimaryValtanCombatObjectSoundCues(",
        )
        self.assertIn(
            "Try_Get_ValtanPresentationGenerationReceipt(", combat_reload
        )
        self.assertIn("ExpectedRevision, PresentationReceipt", combat_reload)
        self.assertIn("Reload_PatternPresentationAuthoring(", combat_reload)
        self.assertNotIn("Reload_CombatObjectSoundCues(", combat_reload)
        self.assertIn(
            "m_PrimaryValtanCombatObjectSoundFreshness.Reject(", combat_reload
        )
        self.assertIn(
            "m_PrimaryValtanJoinedPresentationFreshness.Admit(", combat_reload
        )
        self.assertIn(
            "m_PrimaryValtanCombatObjectSoundFreshness.Admit(", combat_reload
        )

        playback_admission = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Acquire_ServerPlaybackAdmission(",
        )
        self.assertIn(
            "Can_Play_PrimaryValtanPresentation(", playback_admission
        )
        self.assertIn(
            "Get_PrimaryValtanPatternSoundSourceReceipt(", playback_admission
        )
        self.assertIn("SoundAdmission.Acquire(", playback_admission)

        animation_inspector = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Render_ValtanAnimationBindingInspector(",
        )
        sound_inspector = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Render_ValtanPatternSoundInspector(",
        )
        sound_save = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Save_ValtanCompositionPatternSounds(",
        )
        canonical_save = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::Save_Reload()",
        )
        save_completion = function_body(
            self.composition_cpp,
            "void Client::CValtanActionWorkbench::Update_SaveState()",
        )
        owner_accept = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::Accept_PendingSaveOwners(",
        )
        graph_reopen = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::Reload_AfterPendingSave(",
        )
        toolbar = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::Render_Toolbar(",
        )
        self.assertIn(
            "READ-ONLY GENERATED PRODUCT: Data/Animation/Authored/Valtan/Valtan.patternbindings.json",
            animation_inspector,
        )
        self.assertNotIn(
            "Reload_PrimaryValtanPresentationAuthoring(", animation_inspector
        )
        self.assertIn("Save_ValtanCompositionPatternSounds(SaveStatus)", sound_inspector)
        self.assertNotIn(
            "Reload_PrimaryValtanPresentationAuthoring(",
            sound_inspector,
            "the inspector delegates runtime freshness to the typed Save owner",
        )
        self.assertNotIn(
            "Apply_ValtanCompositionPatternSoundsToActiveConsumers(",
            sound_save,
        )
        sound_apply = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Apply_ValtanCompositionPatternSoundsToActiveConsumers(",
        )
        self.assertIn("Reload_PrimaryValtanPresentationAuthoring(", sound_apply)
        sound_retry = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Retry_ValtanCompositionPatternSoundRuntimeApply(",
        )
        self.assertIn(
            "Apply_ValtanCompositionPatternSoundsToActiveConsumers(",
            sound_retry,
        )
        save_launch_edges = (
            "Prepare_ValtanCompositionPatternSoundSave(",
            "Prepare_BossValtanBindingDraftSave(",
            "Begin_ValtanCompositionSave(",
        )
        for token in save_launch_edges:
            self.assertIn(token, canonical_save)
        save_launch_positions = [
            canonical_save.index(token) for token in save_launch_edges
        ]
        self.assertEqual(save_launch_positions, sorted(save_launch_positions))
        self.assertEqual(
            1, canonical_save.count("Begin_ValtanCompositionSave(")
        )
        for token in (
            "Accept_ValtanCompositionPatternSoundSave(",
            "Accept_BossValtanBindingDraftSave(",
        ):
            self.assertIn(token, owner_accept)
        completion_edges = (
            "Accept_PendingSaveOwners(",
            "Consume_ValtanSaveJobReceipt(",
            "Reload_AfterPendingSave(",
        )
        completion_positions = [
            save_completion.index(token) for token in completion_edges
        ]
        self.assertEqual(completion_positions, sorted(completion_positions))
        self.assertIn("Reload_CanonicalGraph(BossStatus)", graph_reopen)
        self.assertIn("Reload_Canonical()", graph_reopen)
        self.assertNotIn("Accept_PendingSaveOwners(", canonical_save)
        self.assertNotIn("Reload_AfterPendingSave(", canonical_save)
        self.assertNotIn("Save_ValtanProduct(", canonical_save)
        self.assertNotIn(
            "Save_ValtanCompositionPatternSounds(", canonical_save
        )
        for token in (
            "patternSoundBaselineBytes",
            "patternSoundCandidateBytes",
            "effectV2BaselineBytes",
            "effectV2CandidateBytes",
            'm_strStatus = "[Pipeline] Nothing was saved. "',
        ):
            self.assertIn(token, canonical_save)
        self.assertIn("Observe_ServerActivePatternRevision(", toolbar)
        self.assertNotIn("Get_ServerActivePatternRevision(", toolbar)
        self.assertIn("ExpectedServerRevision", toolbar)
        self.assertIn("VerifyAuthoritativeFreshnessGate", self.animation_binding_harness)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 flow_start.index 호출 경로를 검사한다.
    def test_boss_pattern_start_entries_use_typed_services_and_saved_flow_reset(
        self,
    ) -> None:
        # 호출 위치 · ActionPresentationWorkbenchContractTests.test_boss_pattern_start_entries_use_typed_services_and_saved_flow_reset
        # 전달받은 submission 값을 body.index 호출에 넘겨 하위 처리를 수행한다.
        def require_gate_before(body: str, submission: str) -> None:
            gate = body.index("Acquire_ServerPlaybackAdmission(")
            submit = body.index(submission)
            self.assertLess(gate, submit)

        direct = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Submit_SelectedPattern()",
        )
        require_gate_before(direct, "m_PlayPreparation = std::move(pending)")
        submit_pending = function_body(self.boss_cpp, "void Client::CValtanBossTool::Update_PlayPreparation(")
        self.assertIn("CValtanPatternTestService::Get().Submit(", submit_pending)
        self.assertIn("pending.patternId", submit_pending)

        isolated = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Preview_SelectedFlowSlotIsolated()",
        )
        require_gate_before(isolated, "CValtanPatternTestService::Get().Submit(")

        flow_start = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Start_Flow(",
        )
        first_slot = flow_start.index("pFlow->Slots.front().strSlotId")
        delegate = flow_start.index(
            "Start_FlowAtSlot(StartSlotId, pRequiredDefinitionRevision)"
        )
        self.assertLess(first_slot, delegate)
        flow_submit = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Start_FlowAtSlot(",
        )
        self.assertIn("CValtanPatternFlowService::Get().Start(", flow_submit)
        restart_saved = self.boss_cpp[
            self.boss_cpp.index(
                "bool_t Client::CValtanBossTool::Restart_SavedFlow()"
            ) :
            self.boss_cpp.index(
                "bool_t Client::CValtanBossTool::Request_RevivePlayer("
            )
        ]
        self.assertLess(
            restart_saved.index("Reload_FlowDocument()"),
            restart_saved.index("return Start_Flow("),
        )
        self.assertIn(
            "bHasSavedGameplayExpectation ? &SavedCandidateRevision : nullptr",
            restart_saved,
        )

        server_start = function_body(
            self.room_cpp,
            "LostArk::Server::CGameRoom::Evaluate_ValtanPatternFlowStart(",
        )
        reset = server_start.index(
            "Reset_ValtanTestState(*boss, resetTick, resetStatus)"
        )
        commit = server_start.index(
            "m_ValtanPatternFlowTest = std::move(stagedFlow)"
        )
        lifecycle = server_start.index("Queue_ValtanPatternFlowLifecycle(")
        self.assertLess(reset, commit)
        self.assertLess(commit, lifecycle)

        next_picker = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_NextPatternPicker()",
        )
        self.assertIn("Queue_NextServerPattern(", next_picker)
        self.assertNotIn("Service.Queue_NextPattern(", next_picker)

        next_card = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_NextPatternCard()",
        )
        next_gate = next_card.index("Acquire_ServerPlaybackAdmission(")
        self.assertLess(next_card.index("Service.Clear_NextPattern("), next_gate)
        self.assertLess(next_gate, next_card.index("Service.Retry_NextPatternCommand("))

        flow_detail = function_body(
            self.boss_cpp,
            "void Client::CValtanBossTool::Render_FlowSelectedSlot()",
        )
        self.assertIn("Stop_AfterCurrent(", flow_detail)
        self.assertNotIn("Acquire_ServerPlaybackAdmission(", flow_detail)
        self.assertNotIn("FlowService.Retry_Start(", flow_detail)
        self.assertIn("FlowService.Retry_Start(", restart_saved)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_primary_valtan_freshness_latches_across_despawn_until_reset_or_reload(
        self,
    ) -> None:
        despawn = function_body(
            self.client_replication_cpp,
            "bool Client::CClientReplication::Apply_WorldEntityDespawn(",
        )
        self.assertNotIn(
            "m_PrimaryValtanJoinedPresentationFreshness.Admit(", despawn
        )
        self.assertNotIn(
            "m_PrimaryValtanCombatObjectSoundFreshness.Admit(", despawn
        )
        self.assertIn("A despawn must not erase a reload rejection", despawn)

        reset = function_body(
            self.client_replication_cpp,
            "void Client::CClientReplication::Reset_World(",
        )
        self.assertIn(
            "m_PrimaryValtanJoinedPresentationFreshness.Reject(", reset
        )
        self.assertIn(
            "m_PrimaryValtanCombatObjectSoundFreshness.Reject(", reset
        )
        self.assertIn(
            "despawn/no-consumer lifecycle cleared a rejected freshness gate",
            self.animation_binding_harness,
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 workbench.index 호출 경로를 검사한다.
    def test_joined_tracks_are_one_full_width_sequencer_between_main_and_files(
        self,
    ) -> None:
        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        main = workbench.index('"##ValtanWorkbenchMain"')
        sequencer = workbench.index('"##ValtanWorkbenchSequencer"')
        data_files = workbench.index('"##ValtanWorkbenchDataFiles"')
        self.assertLess(main, sequencer)
        self.assertLess(sequencer, data_files)
        self.assertEqual(1, workbench.count("Render_ValtanPresentationLanes("))
        self.assertIn('"Sequencer / Joined Tracks"', workbench)
        self.assertIn(
            "Render_ValtanSelectedResourceUsage(*pSelected, pSelectedStage);",
            workbench,
        )
        self.assertNotIn('"Joined Tracks", "READ-ONLY COMPOSITE', workbench)
        self.assertNotIn("Codec READY / no Product owner path bound", workbench)
        self.assertNotIn("No selected .sequence.json owner", workbench)

        lanes = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPresentationLanes(",
        )
        for token in (
            '"##JoinedTrackSegments"',
            '"Animation"',
            '"Effect"',
            '"Sound"',
            '"Camera"',
            '"World"',
        ):
            self.assertIn(token, lanes)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 preview.index 호출 경로를 검사한다.
    def test_joined_lanes_expose_sound_assets_and_combat_hit_gap(self) -> None:
        lane = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPresentationLanes(",
        )
        for token in (
            "Stage.ClipOccurrences",
            "Stage.ProductCues",
            "Stage.CombatObjectEffects",
            "Stage.CameraInvocations",
            "m_ValtanPatternShakeCues",
            "Pattern.WorldEventTriggerRefs",
            "CombatObject.HitIds",
            "CombatObject.HitOffsetsMs",
            "m_ValtanCombatObjectSoundCues",
            'CSoundCueCatalog::Find_Variants("Valtan"',
            "Preview_ValtanSoundAsset",
            "COVERAGE GAP: %zu Server combat-object semantic event(s)",
            'ImGui::SeparatorText("Camera / Shake")',
            'ImGui::SeparatorText("World Event / Runtime UI")',
        ):
            self.assertIn(token, lane)

        preview = function_body(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Preview_ValtanSoundAsset(",
        )
        self.assertRegex(
            preview,
            r"CRuntimeAssetRoot::Resolve\(\s*strResourceAssetId\s*\)",
        )
        self.assertLess(
            preview.index("CRuntimeAssetRoot::Resolve"),
            preview.index("CGameInstance::Get().Play_Sound"),
        )
        for forbidden in ("C:\\Users\\", "Client/Bin/Resources", "..\\"):
            self.assertNotIn(forbidden, preview)

    # unittest가 발견해 실행하는 계약 검사다. Path(asset_id).parts에서 '..'의 부재를 확인한다.
    def test_combat_object_sound_joins_exactly_one_server_event_identity(self) -> None:
        product = json.loads(
            read("Data/Encounters/Valtan/ValtanCombatObjects.json")
        )
        bindings = json.loads(
            read(
                "Data/Animation/Authored/Valtan/"
                "Valtan.combatobjectsoundcues.json"
            )
        )
        sound_catalog = json.loads(
            read("Data/Sound/CharacterSoundCatalog.json")
        )
        resource_root = Path(
            os.environ.get(
                "LOSTARK_RESOURCE_ROOT",
                ROOT / "Client" / "Bin" / "Resources",
            )
        )
        product_sources = {
            (entry["combatObjectArchetypeId"], "hitId", hit["hitId"])
            for entry in product["objects"]
            for hit in entry["hits"]
        } | {
            (
                entry["combatObjectArchetypeId"],
                "presentationEventId",
                event["presentationEventId"],
            )
            for entry in product["objects"]
            for event in entry.get("presentationEvents", [])
        }
        self.assertEqual("lostark.valtan-combat-object-sound-cues", bindings["schema"])
        self.assertGreater(len(bindings["cues"]), 0)
        bound_sources: set[tuple[str, str, str]] = set()
        for cue in bindings["cues"]:
            source_keys = {"hitId", "presentationEventId"} & cue.keys()
            self.assertEqual(1, len(source_keys))
            source_key = next(iter(source_keys))
            source = (
                cue["combatObjectArchetypeId"],
                source_key,
                cue[source_key],
            )
            self.assertIn(source, product_sources)
            self.assertNotIn(source, bound_sources)
            bound_sources.add(source)
            variants = sound_catalog["classes"]["Valtan"][cue["soundEvent"]]
            self.assertGreater(len(variants), 0)
            for asset_id in variants:
                self.assertTrue(asset_id.startswith("Sound/Valtan/"))
                self.assertTrue(asset_id.endswith(".wav"))
                self.assertNotIn("..", Path(asset_id).parts)
                self.assertTrue(
                    (resource_root / Path(asset_id)).is_file(),
                    f"missing physical sound dependency: {asset_id}",
                )

        self.assertIn(
            (
                "combatobject.valtan.ground-roar.rock",
                "hitId",
                "hit.valtan.ground-roar.rock.explode",
            ),
            bound_sources,
        )
        self.assertIn(
            (
                "combatobject.valtan.red-blade-wave.projectile",
                "hitId",
                "hit.valtan.red-blade-wave.projectile.01",
            ),
            bound_sources,
        )
        red_blade_cue = next(
            cue
            for cue in bindings["cues"]
            if cue["combatObjectArchetypeId"]
            == "combatobject.valtan.red-blade-wave.projectile"
        )
        self.assertEqual("G_Voltan2_Attack29_Shot1", red_blade_cue["soundEvent"])
        valtan_events = sound_catalog["classes"]["Valtan"]
        self.assertEqual(
            4, len(valtan_events["G_Voltan2_Attack09_ProjCreat1"])
        )
        self.assertEqual(
            1, len(valtan_events["G_Voltan2_Attack09_ProjExp2"])
        )

        for token in (
            "S2C_COMBAT_OBJECT_PRESENTATION_EVENT",
            "NETWORK_PROTOCOL_VERSION = 58;",
        ):
            self.assertIn(token, self.packet_type_h)
        for token in (
            "strHitId",
            "PendingPresentationEvents",
        ):
            self.assertIn(token, self.combat_runtime_cpp)
        for token in (
            "Apply_CombatObjectPresentationEvent",
            "m_CombatObjectSoundCuesBySource",
            "Play_Sound",
        ):
            self.assertIn(token, self.valtan_cpp)
        for token in (
            "strPresentationEventId",
            "bHasHitId == bHasPresentationEventId",
            "presentationEventId",
        ):
            self.assertIn(token, self.combat_sound_document_cpp)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_ground_roar_has_spawn_stomps_and_impact_sound(self) -> None:
        sounds = json.loads(read(
            "Data/Animation/Authored/Valtan/Valtan.patternsoundcues.json"
        ))["cues"]
        ground_roar = [
            cue for cue in sounds
            if cue["patternId"] == "VALTAN_GROUND_ROAR"
            and cue["stageId"] == "STEP_01"
        ]
        self.assertEqual(
            [
                (
                    "G_Voltan2_Attack09_ProjCreat1", 1,
                    "valtan.sequence.sequence.400440.0.step-01.clip-01",
                ),
                (
                    "G_Voltan2_Attack10_CastVox1", 1,
                    "valtan.sequence.sequence.400440.0.step-01.clip-01",
                ),
                (
                    "G_Voltan2_Attack02_Shot1", 600,
                    "valtan.sequence.sequence.400440.0.step-01.clip-01",
                ),
                (
                    "G_Voltan2_FootStep1", 600,
                    "valtan.sequence.sequence.400440.0.step-01.clip-01",
                ),
                (
                    "G_Voltan2_Attack10_Cast1", 600,
                    "valtan.sequence.sequence.400440.0.step-01.clip-01",
                ),
                (
                    "G_Voltan2_FootStep1", 1300,
                    "valtan.sequence.sequence.400440.0.step-01.clip-01",
                ),
                (
                    "G_Voltan2_Attack02_Shot1", 1300,
                    "valtan.sequence.sequence.400440.0.step-01.clip-01",
                ),
                (
                    "G_Voltan2_Attack10_Cast1", 1300,
                    "valtan.sequence.sequence.400440.0.step-01.clip-01",
                ),
                (
                    "G_Voltan2_Attack18_Cast1", 1,
                    "valtan.sequence.sequence.400440.0.step-01.roar.clip-05",
                ),
                (
                    "G_Voltan2_Attack18_Shot7", 100,
                    "valtan.sequence.sequence.400440.0.step-01.roar.clip-05",
                ),
                (
                    "G_Voltan2_Attack18_ShotVox4", 100,
                    "valtan.sequence.sequence.400440.0.step-01.roar.clip-05",
                ),
                (
                    "G_Voltan2_Attack18_Shot7", 900,
                    "valtan.sequence.sequence.400440.0.step-01.roar.clip-05",
                ),
            ],
            [
                (cue["soundEvent"], cue["startMs"], cue["clipOccurrenceId"])
                for cue in ground_roar
            ],
        )
        self.assertTrue(all(
            cue["actionId"] == "valtan.sequence.sequence.400440.0.step-01"
            for cue in ground_roar
        ))

    # unittest가 이 테스트 메서드를 실행한다. 'STEP_05'와 burst['scope']['stageId']의 일치를 확인한다.
    def test_six_pizza_keeps_only_the_once_shout_burst(self) -> None:
        bindings = json.loads(read(
            "Data/Effects/V2/Bindings/BOSS_VALTAN.effectv2bindings.json"
        ))["bindings"]
        pizza = [
            row
            for row in bindings
            if row["scope"]["patternId"] == "VALTAN_SIX_PIZZA_106"
            and row["resource"]["id"]
            in {"boss.valtan.shout", "boss.valtan.shout.burst"}
        ]
        self.assertEqual(1, len(pizza))
        burst = pizza[0]
        self.assertEqual("STEP_05", burst["scope"]["stageId"])
        self.assertEqual("GROUP", burst["resource"]["kind"])
        self.assertEqual("boss.valtan.shout.burst", burst["resource"]["id"])
        self.assertEqual("CLIP_OCCURRENCE", burst["clock"]["basis"])
        self.assertEqual(
            "valtan.sequence.center-six-pizza-charge.step-05.clip-01",
            burst["clock"]["clipOccurrenceId"],
        )
        self.assertEqual("ONCE", burst["clock"]["repeatPolicy"])
        self.assertEqual(1300, burst["clock"]["startMs"])
        self.assertEqual("b_effectroot", burst["anchor"]["slotId"])
        self.assertEqual(
            "SNAPSHOT_AT_START", burst["anchor"]["followPolicy"]
        )
        self.assertEqual("TARGET_YAW", burst["anchor"]["rotationBasis"])
        self.assertEqual("NATURAL", burst["stopPolicy"])

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 binding.get 호출 경로를 검사한다.
    def test_trash_capture_preimpact_has_the_authored_slam_sound(self) -> None:
        sounds = json.loads(read(
            "Data/Animation/Authored/Valtan/Valtan.patternsoundcues.json"
        ))["cues"]
        bindings = json.loads(read(
            "Data/Animation/Authored/Valtan/Valtan.patternbindings.json"
        ))["bindings"]
        catalog = json.loads(read("Data/Sound/CharacterSoundCatalog.json"))
        expected_patterns = {
            "VALTAN_TRASH", "VALTAN_TRASH_CATCH_IF",
            "VALTAN_TRASH_CATCH_SUCCESS",
        }
        slam = [
            row for row in sounds
            if row["stageId"] == "CATCH_PRE_IMPACT"
            and row["soundEvent"] == "G_Voltan2_Attack12_Shot3"
        ]
        self.assertEqual(expected_patterns, {row["patternId"] for row in slam})
        self.assertEqual(3, len(slam))
        clips = {
            clip["clipOccurrenceId"]: clip
            for binding in bindings
            for clip in binding.get("clips", [])
            if isinstance(clip, dict)
        }
        for cue in slam:
            clip = clips[cue["clipOccurrenceId"]]
            self.assertEqual(1200, cue["startMs"] - clip["sourceStartMs"])
            self.assertLess(cue["startMs"],
                            clip["sourceStartMs"] + clip["playMs"])
        variants = catalog["classes"]["Valtan"]["G_Voltan2_Attack12_Shot3"]
        self.assertEqual([
            "Sound/Valtan/g_voltan2_attack12_shot3__382941727.wav"
        ], variants)
        self.assertTrue((ROOT / "Client/Bin/Resources" / variants[0]).is_file())

    # unittest가 발견해 실행하는 계약 검사다. workbench에서 'm_bValtanCombatObjectSoundCuesDirty'의 존재를 확인한다.
    def test_only_one_user_facing_save_drives_explicit_internal_stages(self) -> None:
        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        self.assertEqual(
            1,
            len(re.findall(
                r'ImGui::Button\(\s*"Save & Apply##ValtanPatternMaster"',
                workbench,
            )),
        )
        for forbidden_label in (
            '"Validate Joined"',
            '"Save Domain"',
            '"Publish Candidate"',
            '"Apply Revision"',
            '"Apply Hot Reload"',
            '"Save Everything"',
        ):
            self.assertNotIn(forbidden_label, workbench)
        self.assertIn("m_pBalanceTool->Save_ValtanProduct", workbench)
        self.assertIn("m_bValtanCombatObjectSoundCuesDirty", workbench)
        self.assertIn("legacy direct source replacement was retired", workbench)
        for unsafe_route in (
            "Begin_SourceReplacement",
            "Commit_SourceReplacement",
            "Rollback_SourceReplacement",
        ):
            self.assertNotIn(unsafe_route, workbench)
        sound_block = workbench.index(
            "if (m_bValtanCombatObjectSoundCuesDirty)"
        )
        product_save = workbench.index("m_pBalanceTool->Save_ValtanProduct")
        self.assertLess(sound_block, product_save)

        reload_guard = re.search(
            r"ImGui::BeginDisabled\((?P<guard>.*?)\);\s*"
            r'if \(ImGui::SmallButton\("Reload Valtan Pattern Master"\)\)',
            workbench,
            re.S,
        )
        self.assertIsNotNone(reload_guard)
        self.assertIn(
            "m_bValtanCombatObjectSoundCuesDirty",
            reload_guard.group("guard"),
        )

        save = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Save_ValtanProduct(",
        )
        validation = save.index("Validate_ValtanDraft")
        canonical = save.index("Save_ValtanCanonicalProduct")
        product = save.index("Publish_ValtanCandidate")
        self.assertLess(validation, product)
        self.assertLess(canonical, product)
        self.assertNotIn("Save_ValtanAuthoring", save)
        self.assertIn("Apply_ValtanRevision", save)
        apply_revision = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Apply_ValtanRevision(",
        )
        self.assertIn("RequestValtanHotReload", apply_revision)

        sound_reload = function_body(
            self.valtan_cpp,
            "bool_t CValtan::Reload_CombatObjectSoundCues(",
        )
        self.assertNotIn(
            "m_iLastCombatObjectPresentationEventSequence = 0u", sound_reload
        )
        for token in ("MoveFileExW", "MOVEFILE_REPLACE_EXISTING"):
            self.assertIn(token, self.combat_sound_document_cpp)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 begin.index 호출 경로를 검사한다.
    def test_legacy_combat_sound_direct_save_is_hard_rejected(self) -> None:
        for declaration in (
            "Begin_SourceReplacement",
            "Commit_SourceReplacement",
            "Rollback_SourceReplacement",
        ):
            self.assertIn(declaration, self.combat_sound_document_h)

        begin = function_body(
            self.combat_sound_document_cpp,
            "bool_t Client::CValtanCombatObjectSoundCueDocument::Begin_SourceReplacement(",
        )
        self.assertIn("Direct combat-object Sound source replacement is retired", begin)
        self.assertLess(begin.index("return false;"), begin.index("#if 0"))

        standalone_save = function_body(
            self.combat_sound_document_cpp,
            "bool_t Client::CValtanCombatObjectSoundCueDocument::Save_Source(",
        )
        self.assertLess(
            standalone_save.index("Begin_SourceReplacement"),
            standalone_save.index("Commit_SourceReplacement"),
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 animation_panel.index 호출 경로를 검사한다.
    def test_workbench_uses_stable_domain_boundaries_not_network(self) -> None:
        combined = self.animation_h + "\n" + self.animation_cpp
        for forbidden in (
            "CMainApp::Get_Active",
            '#include "NetworkManager.h"',
            '#include "ValtanPatternTestService.h"',
            "CNetworkManager::",
            "CValtanPatternTestService::",
            "Send_ValtanTest",
        ):
            self.assertNotIn(forbidden, combined)
        for route in (
            "Debug_SelectCompletePlayPattern",
            "Debug_CompletePlaySelected",
            "m_pValtanBossTool->Set_ServerArenaPreset",
            "m_pBalanceTool->Set_ValtanStageDraft",
            "Consume_EffectToolOpenRequest",
            "Consume_CameraToolOpenRequest",
        ):
            self.assertIn(route, combined)
        animation_panel = function_body(
            self.animation_cpp, "void Client::CAnimation_Tool::Render_ValtanPatternMaster("
        )
        complete_play = animation_panel[animation_panel.index('ImGui::Button("Complete Play (Server/Arena)")'):]
        self.assertRegex(
            complete_play,
            r"(?s)if\s*\(auto\* const pApp = CClientDeveloperTools::Get\(\)\.Find_PlaybackCommands\(\)\)"
            r"\s*\{\s*if\s*\(pApp->Debug_SelectCompletePlayPattern\(\s*pSelected->strPatternId\)\)"
            r"\s*\{\s*\(void\)pApp->Debug_CompletePlaySelected\(Status\);",
        )
        developer_tools = read("Client/Public/ClientDeveloperTools.h")
        self.assertIn("IWorkbenchPlaybackCommands* Find_PlaybackCommands() const", developer_tools)
        self.assertIn("public IWorkbenchPlaybackCommands", self.authoring_h)
        self.assertIn("Bind_Authoring(*host, host.get())", read("Client/Private/Tools/Developer/DevTool_Manager.cpp"))
        self.assertIn(
            "m_ToolWorkspace.Find_Animation()->Consume_CameraToolOpenRequest",
            self.main_cpp,
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 re.sub의 동작을 시험한다.
    def test_world_authoring_commands_follow_editor_configuration(self) -> None:
        # 월드 편집기 구현과 같은 구성에서만 명령을 노출한다. Release에서도 일반 재생은 유지한다.
        authoring = read("Client/Public/DevTool_Manager.h")
        self.assertRegex(authoring, r"#ifdef _DEBUG\s+public IWorldAuthoringCommands,\s*#endif")
        initialize = function_body(
            read("Client/Private/Tools/Developer/DevTool_Manager.cpp"),
            "Client::Create_EditorFrameHost(",
        )
        initialize = re.sub(r"//[^\n]*", "", initialize)
        branches = re.search(r"#ifdef _DEBUG(.*?)#else(.*?)#endif", initialize, re.DOTALL)
        self.assertIsNotNone(branches)
        self.assertIn("Bind_Authoring(*host, host.get())", branches.group(1))
        self.assertIn("Bind_Authoring(*host, nullptr)", branches.group(2))

    # unittest가 이 테스트 메서드를 실행한다. self.balance_h 안에 token가 있는지 확인한다.
    def test_typed_stage_inspector_reuses_balance_draft_and_keeps_clocks_separate(
        self,
    ) -> None:
        for token in (
            "struct PATTERN_STAGE_EDIT final",
            "hitOuterRadius",
            "hitInnerRadius",
            "hitAngleDegrees",
            "hitLength",
            "hitHalfWidth",
            "hitCount",
            "hitIntervalMs",
            "hitDelayMs",
            "damageProfileId",
            "pushRangeM",
            "pushMs",
            "knockdown",
            "downMs",
            "Get_ValtanStageDraft",
            "Set_ValtanStageDraft",
        ):
            self.assertIn(token, self.balance_h)

        setter = function_body(
            self.balance_cpp,
            "bool Client::CBalanceTool::Set_ValtanStageDraft(",
        )
        for token in (
            "FindValtanPattern",
            "FindValtanStage",
            "stable identity, derived admission, and motion kind are read-only",
            "MANUAL_SERVER_AUDITION Stage admits ACTIVE, WINDUP, or GROGGY",
            "stageKindChanged",
            "IsValtanStageGeometryValid",
            "finalIntervalHit",
            "captureReactionValid",
            "MarkDirty(true)",
        ):
            self.assertIn(token, setter)
        for forbidden in ("ofstream", "CNetworkManager", "Send_"):
            self.assertNotIn(forbidden, setter)
        self.assertIn(
            'readBoundedDouble(*hit, "pushRangeM", -20.0, 20.0',
            self.balance_cpp,
        )

        inspector = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanStageDraftInspector(",
        )
        for token in (
            "Get_ValtanStageDraft",
            "Set_ValtanStageDraft",
            'ImGui::SeparatorText("Server Stage Clock")',
            'ImGui::SeparatorText("Stage Identity / Motion")',
            'ImGui::SeparatorText("Server Stage Actions")',
            'ImGui::SeparatorText("Branches / Counter Proxy")',
            'ImGui::SeparatorText("Effect Cue Details")',
            'ImGui::SeparatorText("Server Hit / Collider")',
            'ImGui::SeparatorText("Server Hit Schedule")',
            'ImGui::SeparatorText("Server Player Reaction")',
            "DamageProfile (read-only)",
            "AWAY_FROM_HIT_SOURCE",
            "TOWARD_HIT_SOURCE",
            "derived speed %.3f m/s",
            "AIRBORNE duration is the boss stage/blank wall-clock",
            '"Release yaw offset deg"',
            '"Local Y rotation deg"',
            '"arena.center.facing"',
            '"arena.center.target-follow"',
        ):
            self.assertIn(token, inspector)
        for forbidden in ("CDataJson", "CNetworkManager", "ofstream"):
            self.assertNotIn(forbidden, inspector)

        for token in (
            "SET_STAGE_GRABBED_RELEASE",
            "SET_EFFECT_CUE_LOCAL_YAW",
            "fYawOffsetDegrees",
            "strOccurrenceId",
        ):
            self.assertIn(token, self.balance_cpp + self.valtan_tree_h)
        self.assertNotRegex(
            inspector,
            r"Collider NONE[\s\S]{0,180}return;",
            "event-only stages must continue to render Action/Effect families",
        )

        for token in (
            "strDirectionPolicy",
            "fSpeedMps",
            "fMaximumDistanceM",
            "iLifetimeMs",
        ):
            self.assertIn(token, self.valtan_tree_h)
            self.assertIn(token, self.valtan_tree_cpp)
        lane = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPresentationLanes(",
        )
        for token in (
            "Product clock (read-only): life %u ms",
            "combat-object +%u ms (local clock; stage duration %u ms)",
            "Separate clocks: AIRBORNE stage %u ms | axe lifetime %u ms | first axe-local hit atMs %u",
        ):
            self.assertIn(token, lane)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 play.index 호출 경로를 검사한다.
    def test_effect_v2_server_play_reuses_shared_complete_play_owner(self) -> None:
        play = function_body(
            self.effect_v2_cpp,
            "bool_t Client::CEffect_Tool_V2::Try_PlayValtanServerPattern(",
        )
        acquire = play.index("CClientDeveloperTools::Get().Find_PlaybackCommands()")
        unavailable = play.index("if (nullptr == pApp)", acquire)
        select = play.index("if (!pApp->Debug_SelectCompletePlayPattern(Pattern.strPatternId))", unavailable)
        submit = play.index("return pApp->Debug_CompletePlaySelected(", select)
        self.assertIn("return false;", play[unavailable:select])
        self.assertIn("return false;", play[select:submit])
        owner = function_body(self.main_cpp, "bool_t CDevTool_Manager::Debug_CompletePlaySelected(")
        self.assertRegex(
            owner, r"m_ActionWorkbenches\.ValtanBoss\(\)->Play_ServerPattern\(\s*m_strCompletePlayPatternId,"
        )
        for forbidden in (
            "CMainApp::Get_Active",
            "CNetworkManager::",
            "CValtanPatternTestService::Get().Submit",
            "Send_ValtanTest",
            "Set_Visible",
        ):
            self.assertNotIn(forbidden, play)
        self.assertIn(
            'ImGui::Button("Complete Play (Server/Arena)")',
            self.effect_v2_cpp,
        )

    # unittest가 발견해 실행하는 계약 검사다. boss_route에서 'CNetworkManager'의 부재를 확인한다.
    def test_arena_presets_cross_the_single_level_request_owner(self) -> None:
        for token in (
            "VALTAN_ARENA_PRESET",
            "SET_ARENA_PRESET",
        ):
            self.assertIn(token, self.packet_h)
            self.assertIn(token, self.packet_cpp)

        boss_route = function_body(
            self.boss_cpp,
            "bool_t Client::CValtanBossTool::Set_ServerArenaPreset(",
        )
        self.assertIn("CLevel_ValtanArena::Get_Active", boss_route)
        self.assertIn("arena->Set_ArenaPreset", boss_route)
        self.assertNotIn("CNetworkManager", boss_route)

        level_route = function_body(
            self.level_cpp,
            "bool_t CLevel_ValtanArena::Set_ArenaPreset(",
        )
        self.assertIn("Submit_Test", level_route)
        self.assertIn("SET_ARENA_PRESET", level_route)

        server_route = function_body(
            self.room_cpp,
            "LostArk::Server::CGameRoom::Evaluate_ValtanTest(",
        )
        for token in (
            "Resolve_ValtanArenaPreset",
            "Reset_ValtanTestState",
            "Prepare_ValtanTimelineArenaState",
            "Commit_WorldDestructionTransaction",
            "bAutomaticPatternSequenceTestHold",
        ):
            self.assertIn(token, server_route)

        for label in (
            '"Fresh / All Walls"',
            '"Circle / Walls Gone"',
            '"Break 3 O\'Clock"',
            '"Break 9 O\'Clock"',
            '"Break 3 + 9 O\'Clock"',
        ):
            self.assertIn(label, self.animation_cpp)

        active_state = function_body(
            self.level_cpp,
            "CLevel_ValtanArena::Get_ArenaActiveState() const",
        )
        for token in (
            "Get_WorldDestructionGroupStates",
            "OUTER_RING_GROUP_PREFIX",
            "THREE_OCLOCK_GROUP_PREFIX",
            "NINE_OCLOCK_GROUP_PREFIX",
            "Get_WorldDestructionDiagnostics",
            "iActiveWallCollisionCount",
            "iActiveNavBlockerRegionCount",
            "iNavigationRevision",
            "Get_ActiveActorCount",
        ):
            self.assertIn(token, active_state)

        global_controls = function_body(
            self.main_cpp,
            "void DEVELOPER_ARENA_CONTROLS::Render_ServerState(",
        )
        self.assertIn("Render_ValtanState(workbenches)", global_controls)
        global_controls += function_body(self.main_cpp, "void DEVELOPER_ARENA_CONTROLS::Render_ValtanState(")
        self.assertIn("Render_ValtanPreset(workbenches", global_controls)
        global_controls += function_body(self.main_cpp, "void DEVELOPER_ARENA_CONTROLS::Render_ValtanPreset(")
        for token in (
            "Get_ServerArenaActiveState",
            "Set_ServerArenaPreset",
            "Active boxes are replicated facts",
            "VALTAN_ARENA_PRESET::FRESH",
            "VALTAN_ARENA_PRESET::CIRCLE_WALLS_GONE",
            "VALTAN_ARENA_PRESET::THREE_OCLOCK_BROKEN",
            "VALTAN_ARENA_PRESET::NINE_OCLOCK_BROKEN",
            "VALTAN_ARENA_PRESET::BOTH_SIDES_BROKEN",
            "active collision",
            "active nav regions",
        ):
            self.assertIn(token, global_controls)
        self.assertNotIn("Set_ServerArenaChannelActive", global_controls)
        self.assertNotIn("Set_Visible", global_controls)

    # unittest가 발견해 실행하는 계약 검사다. panel에서 'CNetworkManager'의 부재를 확인한다.
    def test_debug_workspace_is_non_exclusive(self) -> None:
        ensure = function_body(
            self.main_cpp,
            "HRESULT CDevTool_Manager::Activate_DebugTool(",
        )
        for forbidden in (
            "DEBUG_TOOL::MAP != eTool",
            "DEBUG_TOOL::CAMERA != eTool",
            "m_eActiveDebugTool",
        ):
            self.assertNotIn(forbidden, ensure)
        self.assertIn("Set_DebugToolVisible(eTool, true)", ensure)

        frame = function_body(self.main_cpp, "HRESULT CMainApp::Render()")
        self.assertIn("m_FrameHost->Render()", frame)
        render = function_body(self.main_cpp, "void CDevTool_Manager::Render()")
        windows = function_body(self.main_cpp, "void CDevTool_Manager::Render_ToolWindows()")
        self.assertIn("Render_ToolWindows()", render)
        for tool, method in (("MAP", "MapWorkspace"), ("ANIMATION", "Animation"), ("EFFECT", "EffectV1"),
                             ("RENDERING", "RenderingAndLayout"), ("UI", "RenderingAndLayout"),
                             ("BALANCE", "Balance"), ("VALTAN_BOSS", "ValtanBoss"), ("CAMERA", "DebugInspectors"),
                             ("EFFECT_V2", "EffectV2")):
            self.assertIn(f"Render_{method}();", windows)
            pane = function_body(self.main_cpp, f"void CDevTool_Manager::Render_{method}()")
            self.assertIn(f"IsWindowVisible(DEBUG_TOOL::{tool})", pane)
            if tool == "EFFECT_V2":
                self.assertIn("m_ToolWorkspace.Find_EffectV2()->Render()", pane)
            if tool == "VALTAN_BOSS":
                self.assertIn("m_ActionWorkbenches.ValtanBoss()->Render()", pane)
        self.assertNotIn("switch (m_eActiveDebugTool)", windows)

        for relative, token in (
            ("Client/Private/MapTool.cpp", "Debug_CompletePlaySelected"),
            ("Client/Private/HUDLayoutTool.cpp", "Debug_CompletePlaySelected"),
            ("Client/Private/CameraTool.cpp", "Debug_CompletePlaySelected"),
        ):
            self.assertIn(token, read(relative), relative)

        complete_play = function_body(
            self.main_cpp,
            "bool_t CDevTool_Manager::Debug_CompletePlaySelected(",
        )
        self.assertIn("m_ValtanCompletePlay.Try_PlaySelected(strOutStatus)", complete_play)
        panel = function_body(self.main_cpp, "bool_t CValtanCompletePlayPanel::Try_PlaySelected(")
        self.assertIn("m_ActionWorkbenches.ValtanBoss()->Play_ServerPattern", panel)
        self.assertNotIn("CNetworkManager", panel)
        self.assertNotIn("CNetworkManager", complete_play)

        for token in (
            "Debug_SelectCompletePlayPattern",
            "Debug_GetSelectedCompletePlayPatternId",
            "m_strCompletePlayPatternId",
        ):
            self.assertIn(token, self.authoring_h + self.main_cpp)
        self.assertNotIn("m_iCompletePlayPattern", self.authoring_h + self.main_cpp)

        for source in (
            self.animation_cpp,
            self.effect_v1_cpp,
            self.effect_v2_cpp,
            self.boss_cpp,
            read("Client/Private/MapTool.cpp"),
            read("Client/Private/HUDLayoutTool.cpp"),
            read("Client/Private/CameraTool.cpp"),
        ):
            if "Complete Play" in source:
                self.assertIn("Debug_CompletePlaySelected", source)

        for source in (
            self.animation_cpp,
            self.effect_v1_cpp,
            self.effect_v2_cpp,
        ):
            self.assertIn("Debug_SelectCompletePlayPattern", source)

    # unittest가 이 테스트 메서드를 실행한다. deactivate 안에 token가 있는지 확인한다.
    def test_effect_v2_hide_and_level_change_release_preview_not_draft(self) -> None:
        deactivate = function_body(
            self.effect_v2_cpp,
            "void Client::CEffect_Tool_V2::Deactivate()",
        )
        for token in (
            "Stop_ValtanTimeline()",
            "Clear_FollowTarget()",
            "Remove_GameObject_from_Layer",
            "Despawn_Target()",
        ):
            self.assertIn(token, deactivate)
        for forbidden in (
            "m_SlotBindings.clear",
            "m_Documents.clear",
            "m_szEffectId[0]",
        ):
            self.assertNotIn(forbidden, deactivate)
        self.assertIn("m_ToolWorkspace.Find_EffectV2()->Deactivate()", self.main_cpp)
        self.assertIn("m_pEffectToolV2->On_LevelChanged()", self.main_cpp)

        frame = function_body(self.main_cpp, "void CMainApp::Update(")
        self.assertIn("m_FrameHost->Update_AuthoringPreviews(fTimeDelta)", frame)
        authoring = function_body(self.main_cpp, "void CDevTool_Manager::Update_AuthoringPreviews(")
        for method, tool in (("Map", "MAP"), ("Animation", "ANIMATION"), ("Camera", "CAMERA")):
            self.assertIn(f"Update_{method}(dt)", authoring)
            update = function_body(self.main_cpp, f"void CDevTool_Manager::Update_{method}(")
            self.assertIn(f"DEBUG_TOOL::{tool} == InputOwner()", update)
        self.assertIn("Explicit viewport/preview owner", self.main_cpp)
        map_update = function_body(
            read("Client/Private/MapTool.cpp"),
            "void Client::CMapTool::Update(",
        )
        self.assertIn("bAllowWorldInput && isMapAuthoringLevel", map_update)

    # unittest가 발견해 실행하는 계약 검사다. restart에서 'Restart_ServerPattern'의 존재를 확인한다.
    def test_complete_play_preserves_server_arena_and_uses_scroll_selection(
        self,
    ) -> None:
        controls = function_body(
            self.main_cpp,
            "void CValtanCompletePlayPanel::Render()",
        )
        self.assertRegex(
            controls,
            r'ImGui::BeginChild\(\s*"CompletePlayPatternInventory"',
        )
        for token in (
            "ImGuiListClipper",
            "ImGui::Selectable",
            "Debug_CompletePlaySelected",
        ):
            self.assertIn(token, controls)
        for forbidden in (
            "BeginCombo",
            "Set_ServerArenaPreset",
            "VALTAN_ARENA_PRESET::FRESH",
        ):
            self.assertNotIn(forbidden, controls)

        toolbar = function_body(
            self.composition_cpp,
            "bool_t Client::CValtanActionWorkbench::Render_Toolbar(",
        )
        complete_play = function_body(
            toolbar, 'if (ImGui::Button("Play on Server"'
        )
        restart = function_body(
            toolbar, 'if (ImGui::Button("Restart"'
        )
        fresh_arena = function_body(
            toolbar, 'if (ImGui::Button("Restore Arena"'
        )
        self.assertIn("Debug_CompletePlaySelected(Status)", complete_play)
        self.assertIn("Restart_ServerPattern", restart)
        for preserved_command in (complete_play, restart):
            self.assertNotIn("Set_ServerArenaPreset", preserved_command)
            self.assertNotIn("VALTAN_ARENA_PRESET::FRESH", preserved_command)
        self.assertIn("Set_ServerArenaPreset", fresh_arena)
        self.assertIn("VALTAN_ARENA_PRESET::FRESH", fresh_arena)

        reset_contract = self.room_cpp.index(
            "Both supported worlds use this boss-only reset"
        )
        pattern_start = self.room_cpp.rfind(
            "if (isPatternIdCommand)", 0, reset_contract
        )
        pattern_end = self.room_cpp.index(
            "SET_ARENA_PRESET is the only consumer", reset_contract
        )
        self.assertGreaterEqual(pattern_start, 0)
        pattern_play = self.room_cpp[pattern_start:pattern_end]
        self.assertIn("Build_ValtanBossOnlyTestReset", pattern_play)
        self.assertIn("Reset_ValtanBossOnlyTestState", pattern_play)
        self.assertNotIn("Reset_ValtanTestState", pattern_play)
        for preserved_owner in (
            "m_WorldDestructionRuntime",
            "m_EncounterPropRuntime",
            "m_ServerCollisionSystem.Reset_RuntimeStates",
            "m_ServerNavigation.Reset_RuntimeBlockers",
        ):
            self.assertNotIn(preserved_owner, pattern_play)

    # unittest가 이 테스트 메서드를 실행한다. workbench 안에 token가 있는지 확인한다.
    def test_workbench_exposes_applied_sources_and_valtan_balance_owner(
        self,
    ) -> None:
        workbench = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanPatternMaster(",
        )
        for token in (
            '"Applied Product Sources / Editability"',
            "Data/Valtan/Valtan.gameplay.json",
            "Data/Balance/BossProfiles.json and DamageProfiles.json",
            "Data/Valtan/Valtan.presentation.json",
            '"Open Valtan Balance / Gameplay"',
            "m_pBalanceTool->Open_Valtan()",
            "Animation Sequence Intake is an offline reviewed source",
        ):
            self.assertIn(token, workbench)

        self.assertIn("void Open_Valtan();", self.balance_h)
        open_valtan = function_body(
            self.balance_cpp,
            "void Client::CBalanceTool::Open_Valtan()",
        )
        for token in ("Open();", "m_showPlayers = false", '"BOSS_VALTAN"'):
            self.assertIn(token, open_valtan)

    # unittest가 이 테스트 메서드를 실행한다. inspector 안에 token가 있는지 확인한다.
    def test_high_jump_axe_count_uses_the_typed_product_draft(self) -> None:
        inspector = function_body(
            self.animation_cpp,
            "void Client::CAnimation_Tool::Render_ValtanStageDraftInspector(",
        )
        for token in (
            '"VALTAN_HIGH_JUMP"',
            '"AIRBORNE"',
            '"Axes per alive player"',
            "Get_ValtanHighJumpAxeCountDraft",
            "Set_ValtanHighJumpAxeCountDraft",
            '"PER_ALIVE_PLAYER draft %u | saved %u',
        ):
            self.assertIn(token, inspector)
        for forbidden in (
            "m_valtanAxeVolley",
            "SET_AXE_VOLLEY",
            "Data/Valtan/Valtan.gameplay.json",
        ):
            self.assertNotIn(forbidden, inspector)

    # unittest가 발견해 실행하는 계약 검사다. semantic_refresh에서 'recursive_directory_iterator'의 부재를 확인한다.
    def test_f1_resources_are_semantic_owner_entry_points_only(self) -> None:
        hub = read("Client/Private/Tools/Developer/DeveloperHubPanel.cpp")
        inventory = function_body(hub, "void DEVELOPER_RESOURCE_FILES::Refresh()")
        render = function_body(hub, "void CDevTool_Manager::Render_DeveloperTools()")
        open_file = function_body(hub, "void CDevTool_Manager::Open_DebugResourceFile(")
        for token in (
            '"Valtan Action Composition"',
            '"Data/Valtan/Valtan.gameplay.json"',
            '"Data/Valtan/Valtan.presentation.json"',
            '"Valtan Effect Resources"',
            '"Data/Effects"',
            '"Valtan Pattern Sound Cues"',
            '"Data/Animation/Authored/Valtan/Valtan.patternsoundcues.json"',
            '"Valtan Encounter Runtime"',
            "DEBUG_TOOL::VALTAN_ACTION_WORKBENCH",
        ):
            self.assertIn(token, inventory)
        self.assertIn("Open_DebugTool(file.eTool)", open_file)
        self.assertIn("Open_DebugTool(DEBUG_TOOL::VALTAN_ACTION_WORKBENCH)", open_file)
        self.assertIn("m_ActionWorkbenches.Valtan()->Open_Valtan()", open_file)

        for token in (
            "CRuntimeAssetRoot::Get_ResourceRoot",
            "CProjectDataRoot::Get",
            '"DataFiles/Map"',
            '"Data/Effects/V2"',
            '"Resources/Sound"',
            '"KoukuSaydon"',
            '"Resources/Map/LV_LUT_MIDNIGHTC_ED/"',
            '"Resources/Character/MN_RPCT_05/"',
        ):
            self.assertIn(token, inventory)
        for forbidden in (
            "copy_file",
            "copy(",
            "rename(",
            "remove(",
            "ofstream",
        ):
            self.assertNotIn(
                forbidden,
                inventory + open_file,
            )
        self.assertIn('ImGui::SeparatorText("Authoring Sources")', render)
        self.assertIn("F1 does not build a raw physical-file index", render)
        self.assertIn("load inside the selected Tool, never in F1", render)
        self.assertNotIn("recursive_directory_iterator", inventory)
        for forbidden in (
            "Diagnostics / Raw File Index",
            "Build Raw Index",
            "Refresh_DebugResourceFiles()",
            "Open_DebugResourceFile(iFile)",
            "m_DebugResourceFiles",
        ):
            self.assertNotIn(forbidden, render)


    # unittest가 발견해 실행하는 계약 검사다. 본문에서 ensure.index 호출 경로를 검사한다.
    def test_composition_first_open_admits_boss_server_inventory(self) -> None:
        ensure = function_body(
            self.main_cpp,
            "HRESULT CDevTool_Manager::Activate_DebugTool(",
        )
        self.assertIn("Activate_DebugTool(entry->activationParent, bShowWindow)", ensure)
        registry = read("Client/Private/Tools/Developer/DeveloperToolRegistry.cpp")
        row = next(line for line in registry.splitlines() if ".tool = Tool::VALTAN_ACTION_WORKBENCH," in line)
        self.assertIn(".activationParent = Tool::SEQUENCER", row)
        self.assertIn("Configure_SequencerWorkspace(show)", function_body(registry, "static HRESULT Sequencer("))
        configure = function_body(self.main_cpp, "HRESULT CDevTool_Manager::Configure_SequencerWorkspace(")
        self.assertIn("m_ActionWorkbenches.Ensure_Valtan(", configure)
        frame = function_body(self.composition_cpp, "void Client::CValtanActionWorkbench::Begin_WorkbenchFrame()")
        gate = function_body(frame, "if (!m_bWorkbenchBossLoadAttempted && nullptr != m_pValtanBossTool)")
        self.assertIn("m_bWorkbenchBossLoadAttempted = true", gate)
        self.assertIn("m_pValtanBossTool->Reload_CanonicalGraph(status)", gate)
        self.assertLess(frame.index("Reload_CanonicalGraph(status)"), frame.index("Reload_Canonical()"))

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 parser.count 호출 경로를 검사한다.
    def test_native_master_parser_accepts_canonical_sequence_zero(self) -> None:
        parser = function_body(
            self.valtan_tree_cpp,
            "bool_t Parse_MasterPattern(",
        )
        self.assertNotIn("0.0 == pSourceSequence->Get_Number()", parser)
        self.assertNotIn(
            '0.0 == Source.Find("sequenceIndex")->Get_Number()', parser
        )
        self.assertGreaterEqual(parser.count("4096.0 <"), 2)


if __name__ == "__main__":
    unittest.main()
