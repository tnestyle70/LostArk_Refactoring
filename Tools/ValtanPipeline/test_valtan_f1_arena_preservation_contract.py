import re
import unittest
from pathlib import Path

import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import read_source_text


ROOT = Path(__file__).resolve().parents[2]


# 대표 호출 위치 · ValtanF1ArenaPreservationContractTests.test_f1_root_window_has_no_hard_minimum_or_maximum
# 이 단계에서 read_source_text에 전달하고 그 결과를 반환한다.
def read(relative_path: str) -> str:
    return read_source_text(ROOT / relative_path, encoding="utf-8-sig")


# 대표 호출 위치 · ValtanF1ArenaPreservationContractTests.test_f1_root_window_has_no_hard_minimum_or_maximum
# depth == 0 조건에 해당하면 source[start:index + 1]를 즉시 반환한다.
def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start : index + 1]
    raise AssertionError(f"unterminated function: {signature}")


def pattern_command_blocks(evaluate: str) -> str:
    """패턴 요청의 중복 확인과 실제 실행 블록을 모두 검사한다."""
    guard = "if (isPatternIdCommand)"
    return "\n".join(
        function_body(evaluate[match.start():], guard)
        for match in re.finditer(re.escape(guard), evaluate)
    )


class ValtanF1ArenaPreservationContractTests(unittest.TestCase):
    # unittest가 발견해 실행하는 계약 검사다. render에서 'Try_PlaySelected'의 존재를 확인한다.
    def test_complete_play_is_an_explicit_boss_only_server_action(self) -> None:
        main = read("Client/Private/MainApp.cpp")
        render = function_body(main, "void CValtanCompletePlayPanel::Render()")
        submit = function_body(main, "bool_t CValtanCompletePlayPanel::Try_PlaySelected(")

        self.assertIn("Valtan Complete Play (Server Boss Replay)", render)
        self.assertIn("ImGui::Button(\"Complete Play##GlobalServerPattern\")", render)
        self.assertIn("Try_PlaySelected", render)
        self.assertIn("arena walls, floors, debris, collision, and Nav state are preserved", render)
        self.assertIn("Play_ServerPattern", submit)
        for forbidden in (
            "Set_ServerArenaPreset",
            "Submit_Test",
            "Set_Visible",
            "Set_Position",
            "Set_WorldMatrix",
        ):
            self.assertNotIn(forbidden, render + submit)

    # unittest가 발견해 실행하는 계약 검사다. header에서 'Get_ServerPatternStatus'의 존재를 확인한다.
    def test_complete_play_status_tracks_the_matching_server_lifecycle(self) -> None:
        main = read("Client/Private/MainApp.cpp")
        boss = read("Client/Private/ValtanBossTool.cpp")
        header = read("Client/Public/ValtanBossTool.h")
        render = function_body(main, "void CValtanCompletePlayPanel::Render()")
        status = function_body(boss, "bool_t CValtanBossTool::Get_ServerPatternStatus(")

        self.assertIn("Get_ServerPatternStatus", header)
        self.assertIn("m_bCompletePlayStatusTracking", render)
        self.assertIn("Get_ServerPatternStatus", render)
        self.assertIn("Get_Snapshot", status)
        self.assertIn("CONSUMER_ID", status)
        self.assertIn("strPatternId", status)
        self.assertIn("Is_InFlight", status)

    # unittest가 발견해 실행하는 계약 검사다. render에서 'Can_Play_ServerPattern'의 부재를 확인한다.
    def test_complete_play_waits_for_the_saved_server_revision(self) -> None:
        main = read("Client/Private/MainApp.cpp")
        boss = read("Client/Private/ValtanBossTool.cpp")
        render = function_body(main, "void CValtanCompletePlayPanel::Render()")
        gate = function_body(
            boss, "bool_t CValtanBossTool::Get_ServerActivePatternRevision("
        )
        submit = function_body(
            boss, "bool_t CValtanBossTool::Submit_SelectedPattern()"
        )
        prepare = function_body(boss, "void CValtanBossTool::Update_PlayPreparation()")

        self.assertNotIn("Can_Play_ServerPattern", render)
        self.assertNotIn("make_unique<CBalanceTool>", render)
        self.assertIn("ImGui::BeginDisabled(!canCompletePlay || preparing)", render)
        self.assertIn("Acquire_ServerPlaybackAdmission", submit)
        self.assertIn("Has_PendingCommand", gate)
        self.assertIn("strCandidateRevision", gate)
        self.assertIn("bCandidateIsServerActive", gate)
        self.assertIn("Server-active revision", gate)
        self.assertIn("ServerActiveRevision", gate)
        self.assertIn("expectedActiveRevision", submit)
        self.assertNotIn("CValtanPatternTestService::Get().Submit", submit)
        self.assertIn("pending.revision = expectedActiveRevision", submit)
        self.assertIn("pending.sound = PinnedSoundReceipt", submit)
        final_check = prepare.index("revision != pending.revision || sound != pending.sound")
        self.assertLess(prepare.index("Acquire_ServerPlaybackAdmission("), final_check)
        self.assertLess(final_check, prepare.index("CValtanPatternTestService::Get().Submit"))
        self.assertIn("Cancel_PlayPreparation(", prepare[final_check:prepare.index("m_PlayPreparation.reset()", final_check)])

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 render.count 호출 경로를 검사한다.
    def test_arena_presets_are_five_explicit_buttons_with_clear_labels(self) -> None:
        main = read("Client/Private/MainApp.cpp")
        render = function_body(main, "void DEVELOPER_ARENA_CONTROLS::Render_ValtanState(")
        self.assertIn("Render_ValtanPreset(workbenches", render)
        render += function_body(main, "void DEVELOPER_ARENA_CONTROLS::Render_ValtanPreset(")

        self.assertIn("if (ImGui::SmallButton(label))", render)
        self.assertEqual(1, render.count("Set_ServerArenaPreset("))
        # CPP의 UTF-8 바이트 리터럴을 실제 표시 문자열로 읽어 레이블과 전송할 enum을 한 쌍으로 검사한다.
        render = re.sub(
            r"(?:\\x[0-9A-Fa-f]{2})+",
            lambda match: bytes.fromhex(match.group().replace("\\x", "")).decode("utf-8"),
            render,
        )
        buttons = re.findall(
            r'Render_ValtanPreset\(workbenches, ready, "([^"]+)##GlobalArenaPreset",\s*'
            r'LostArk::Shared::VALTAN_ARENA_PRESET::(\w+)\);',
            render,
        )
        self.assertCountEqual(buttons, (
            ("전체 벽 복원", "FRESH"),
            ("외곽 벽 제거", "CIRCLE_WALLS_GONE"),
            ("3시 지형 붕괴", "THREE_OCLOCK_BROKEN"),
            ("9시 지형 붕괴", "NINE_OCLOCK_BROKEN"),
            ("전체 붕괴 (3시 + 9시)", "BOTH_SIDES_BROKEN"),
        ))
        for forbidden in ("Set_Visible", "Set_Position", "Set_WorldMatrix"):
            self.assertNotIn(forbidden, render)

    # unittest가 발견해 실행하는 계약 검사다. render에서 'm_bServerArenaPresetStatusTracking'의 존재를 확인한다.
    def test_arena_status_polls_the_exact_server_transaction(self) -> None:
        main = read("Client/Private/MainApp.cpp")
        boss = read("Client/Private/ValtanBossTool.cpp")
        level = read("Client/Private/Level_ValtanArena.cpp")
        render = function_body(main, "void DEVELOPER_ARENA_CONTROLS::Render_ValtanState(")
        self.assertIn("Render_ValtanPreset(workbenches", render)
        render += function_body(main, "void DEVELOPER_ARENA_CONTROLS::Render_ValtanPreset(")
        pending = function_body(
            level, "bool_t CLevel_ValtanArena::Is_ArenaPresetRequestPending() const"
        )

        self.assertIn("m_bServerArenaPresetStatusTracking", render)
        self.assertIn("Get_ServerArenaPresetStatus", render)
        self.assertIn("Is_ServerArenaPresetPending", render)
        self.assertIn("Get_ArenaTestStatus", boss)
        self.assertIn("Is_ArenaPresetRequestPending", boss)
        self.assertIn("SET_ARENA_PRESET", pending)

    # unittest가 발견해 실행하는 계약 검사다. active에서 'Is_WorldDestructionSynchronized'의 존재를 확인한다.
    def test_active_state_is_read_only_replication_projection(self) -> None:
        level = read("Client/Private/Level_ValtanArena.cpp")
        active = function_body(
            level, "CLevel_ValtanArena::Get_ArenaActiveState() const"
        )

        self.assertIn("Is_WorldDestructionSynchronized", active)
        self.assertIn("Get_WorldDestructionGroupStates", active)
        self.assertIn("Get_WorldDestructionDiagnostics", active)
        for forbidden in ("Set_Visible", "Set_Position", "Set_WorldMatrix", "Send_"):
            self.assertNotIn(forbidden, active)

    # unittest가 발견해 실행하는 계약 검사다. level_submit에서 'Submit_Test'의 존재를 확인한다.
    def test_preset_route_delegates_to_the_level_transaction_owner_only(self) -> None:
        boss = read("Client/Private/ValtanBossTool.cpp")
        level = read("Client/Private/Level_ValtanArena.cpp")
        boss_submit = function_body(
            boss, "bool_t CValtanBossTool::Set_ServerArenaPreset("
        )
        level_submit = function_body(
            level, "bool_t CLevel_ValtanArena::Set_ArenaPreset("
        )

        self.assertIn("arena->Set_ArenaPreset", boss_submit)
        self.assertIn("Submit_Test", level_submit)
        self.assertIn("SET_ARENA_PRESET", level_submit)
        for forbidden in (
            "Set_Visible",
            "Set_Position",
            "Set_WorldMatrix",
            "Send_ValtanTest",
        ):
            self.assertNotIn(forbidden, boss_submit + level_submit)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 developer_tools.count 호출 경로를 검사한다.
    def test_hidden_legacy_panel_is_not_a_second_visible_command_path(self) -> None:
        level = read("Client/Private/Level_ValtanArena.cpp")
        header = read("Client/Public/Level_ValtanArena.h")
        update = function_body(level, "void CLevel_ValtanArena::Update(")
        main = read("Client/Private/MainApp.cpp")
        developer_tools = function_body(main, "void CDevTool_Manager::Render_DeveloperTools()")

        for retired in (
            "Render_AuditionPanel",
            "Load_AuditionTimeline",
            "Start_EnvironmentTimeline",
            "Start_AuthoredRotationPlayback",
            "Advance_EnvironmentTimeline",
            "AUDITION_TIMELINE_ROW",
            "ENVIRONMENT_TIMELINE_STEP",
        ):
            self.assertNotIn(retired, level + header)
        self.assertIn("Update_TestTransaction();", update)
        self.assertEqual(1, developer_tools.count("m_ValtanCompletePlay.Render();"))
        self.assertEqual(1, developer_tools.count("m_ArenaControls.Render_ServerState(m_ActionWorkbenches);"))

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 evaluate.index 호출 경로를 검사한다.
    def test_server_rejects_revision_unaware_tests_before_mutation(self) -> None:
        server = read("Server/Private/GameRoom_ValtanTest.cpp")
        evaluate = function_body(
            server, "CGameRoom::Evaluate_ValtanTest("
        )

        guard = evaluate.index("if (!isPatternIdCommand && !isArenaPreset)")
        receipt = evaluate.index("bool shouldStorePatternIdReceipt")
        mutation = evaluate.index("const auto evaluate = [&]()")
        self.assertLess(guard, receipt)
        self.assertLess(guard, mutation)
        self.assertIn("REJECTED_PATTERN_UNAVAILABLE", evaluate[guard:receipt])
        self.assertIn("SET_ARENA_PRESET", evaluate[:guard])

    # unittest가 발견해 실행하는 계약 검사다. developer_tools에서 'LostArkDeveloperToolsResizableV1'의 존재를 확인한다.
    def test_f1_root_window_has_no_hard_minimum_or_maximum(self) -> None:
        main = read("Client/Private/MainApp.cpp")
        developer_tools = function_body(main, "void CDevTool_Manager::Render_DeveloperTools()")

        self.assertIn("ImGui::SetNextWindowSize(vDefaultSize", developer_tools)
        window = function_body(read("Client/Private/Tools/Developer/DevToolWindows.cpp"),
                               "bool CDevTool_Manager::Begin_HubWindow()")
        self.assertIn("if (!Begin_HubWindow())", developer_tools)
        self.assertNotIn("ImGui::SetNextWindowSizeConstraints", developer_tools + window)
        self.assertIn("LostArkDeveloperToolsResizableV1", window)
        self.assertNotIn("ImGuiWindowFlags_AlwaysAutoResize", developer_tools + window)
        self.assertIn('"##DeveloperToolLaunchGrid"', developer_tools)
        self.assertIn("iToolButtonColumns", developer_tools)
        self.assertIn("Render_ToolCell(entry.label, entry.tool)", developer_tools)
        self.assertIn("ImGui::TableNextColumn()", function_body(main, "void CDevTool_Manager::Render_ToolCell("))
        self.assertNotIn(
            'toolButton("Valtan Boss Tool", DEBUG_TOOL::VALTAN_BOSS, true);\n\tImGui::SameLine()',
            developer_tools,
        )

    # unittest가 발견해 실행하는 계약 검사다. pattern_branch에서 'Build_ValtanBossOnlyTestReset'의 존재를 확인한다.
    def test_pattern_replay_never_resets_environment_owners(self) -> None:
        server = read("Server/Private/GameRoom_ValtanTest.cpp")
        boss_only = function_body(
            server,
            "bool CGameRoom::Reset_ValtanBossOnlyTestState(",
        )
        evaluate = function_body(
            server, "CGameRoom::Evaluate_ValtanTest("
        )
        pattern_branch = pattern_command_blocks(evaluate)

        self.assertIn("Build_ValtanBossOnlyTestReset", pattern_branch)
        self.assertIn("Reset_ValtanBossOnlyTestState", pattern_branch)
        self.assertNotIn("Reset_ValtanTestState(", pattern_branch)
        self.assertIn("Build_ValtanBossOnlyTestReset", boss_only)
        self.assertIn("boss = std::move(stagedBoss)", boss_only)
        for forbidden in (
            "m_WorldDestructionRuntime",
            "m_EncounterPropRuntime",
            "Reset_WorldCollision",
            "Reset_Navigation",
            "Commit_WorldDestruction",
        ):
            self.assertNotIn(forbidden, boss_only)

    # unittest가 발견해 실행하는 계약 검사다. header에서 'Restart_SelectedPattern'의 존재를 확인한다.
    def test_explicit_pattern_restart_is_exact_and_arena_preserving(self) -> None:
        boss = read("Client/Private/ValtanBossTool.cpp")
        header = read("Client/Public/ValtanBossTool.h")
        service = read("Client/Private/ValtanPatternTestService.cpp")
        server = read("Server/Private/GameRoom_ValtanTest.cpp")
        action_bar = function_body(boss, "void CValtanBossTool::Render_ActionBar()")
        restart = function_body(
            service,
            "bool CValtanPatternTestService::Restart_ActivePattern(",
        )
        evaluate = function_body(
            server, "CGameRoom::Evaluate_ValtanTest("
        )

        self.assertIn("Restart Active Pattern (Keep Arena)", action_bar)
        self.assertIn("Restart_SelectedPattern()", action_bar)
        self.assertIn("Restart_SelectedPattern", header)
        self.assertIn("Restart_ServerPattern", header)
        restart_submit = function_body(
            boss, "bool_t CValtanBossTool::Restart_SelectedPattern()"
        )
        self.assertIn("Restart_ActivePattern", restart_submit)
        for marker in (
            "VALTAN_PATTERN_TEST_STATE::ACTIVE",
            "VALTAN_PATTERN_TEST_STATE::COMPLETED",
            "m_hasAuthoritativeLifecycle",
            "m_NextSnapshot.Is_Live()",
            "Has_PendingNextCommand()",
            "Is_FlowInFlight()",
            "Is_FlowStartPending()",
            "m_RestartFallback = m_Snapshot",
        ):
            self.assertIn(marker, restart)
        for marker in (
            "VALTAN_TEST_OPERATION::RESTART_PATTERN_ID",
            "iPredecessorRoomTestEpoch",
            "iPredecessorPatternSequence",
            "ExpectedDefinitionRevision",
            "REJECTED_OCCURRENCE_PRESERVED",
        ):
            self.assertIn(marker, evaluate)
        self.assertIn("Reset_ValtanBossOnlyTestState", evaluate)
        pattern_branch = pattern_command_blocks(evaluate)
        self.assertIn("Reset_ValtanBossOnlyTestState(", pattern_branch)
        self.assertNotIn("Reset_ValtanTestState(", pattern_branch)

    # unittest가 발견해 실행하는 계약 검사다. action_bar에서 'PLAY_PATTERN_ID'의 존재를 확인한다.
    def test_pattern_restart_and_saved_flow_restart_are_distinct(self) -> None:
        boss = read("Client/Private/ValtanBossTool.cpp")
        action_bar = function_body(boss, "void CValtanBossTool::Render_ActionBar()")
        restart_flow = function_body(
            boss,
            "bool_t CValtanBossTool::Restart_SavedFlow()",
        )
        server = read("Server/Private/GameRoom_ValtanTest.cpp")
        pattern_start = function_body(
            server, "CGameRoom::Evaluate_ValtanTest("
        )
        flow_start = function_body(
            server, "CGameRoom::Evaluate_ValtanPatternFlowStart("
        )

        self.assertIn("Play Selected Pattern (Keep Arena)", action_bar)
        self.assertIn("Restart Active Pattern (Keep Arena)", action_bar)
        self.assertIn("Restart_SelectedPattern()", action_bar)
        self.assertIn("PLAY_PATTERN_ID", action_bar)
        self.assertIn("RESTART_PATTERN_ID", action_bar)
        self.assertIn("does not reload the saved Flow", action_bar)
        for marker in (
            "Reload_FlowDocument()",
            "Start_Flow(",
        ):
            self.assertIn(marker, restart_flow)
        self.assertNotIn("Restart_SavedSinglePatternFreshArena", boss)
        self.assertNotIn("bRequireSingleSavedPattern", boss)
        self.assertIn("Reset_ValtanBossOnlyTestState", pattern_start)
        pattern_command = pattern_command_blocks(pattern_start)
        self.assertIn("Reset_ValtanBossOnlyTestState(", pattern_command)
        self.assertNotIn("Reset_ValtanTestState(", pattern_command)
        self.assertIn("Reset_ValtanTestState(*boss", flow_start)
        self.assertIn("m_WorldDestructionRuntime", flow_start)
        self.assertIn("m_EncounterPropRuntime", flow_start)

    # unittest가 발견해 실행하는 계약 검사다. packet에서 'PLAY_PATTERN_ID'의 존재를 확인한다.
    def test_wire_has_stable_pattern_and_explicit_arena_operations(self) -> None:
        packet = read("Shared/Public/Network/PacketMessages.h")
        self.assertIn("PLAY_PATTERN_ID", packet)
        self.assertIn("SET_ARENA_PRESET", packet)
        for preset in (
            "FRESH",
            "CIRCLE_WALLS_GONE",
            "THREE_OCLOCK_BROKEN",
            "NINE_OCLOCK_BROKEN",
            "BOTH_SIDES_BROKEN",
        ):
            self.assertIn(preset, packet)


if __name__ == "__main__":
    unittest.main()
