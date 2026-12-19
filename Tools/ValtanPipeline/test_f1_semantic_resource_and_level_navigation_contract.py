"""Check the F1 tool registry, lazy file access and typed Level routes."""

from __future__ import annotations

import pathlib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]


# 대표 호출 위치 · F1SemanticResourceAndLevelNavigationContractTests.setUpClass
# (ROOT / relative)에서 텍스트를 읽는다.
def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8-sig")


# 중첩 블록을 포함한 함수 하나를 추출해 다른 함수의 같은 호출로 검사가 통과하지 않게 한다.
def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    brace = source.index("{", start)
    depth = 0
    for index in range(brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start : index + 1]
    raise AssertionError(f"unterminated function: {signature}")


class F1SemanticResourceAndLevelNavigationContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.hub = read("Client/Private/Tools/Developer/DeveloperHubPanel.cpp")
        cls.navigation = read("Client/Private/Tools/World/LevelNavigationPanel.cpp")
        cls.authoring_h = read("Client/Public/DevTool_Manager.h")
        cls.character_select_cpp = read(
            "Client/Private/Level_CharacterSelect.cpp"
        )
        cls.character_select_h = read(
            "Client/Public/Level_CharacterSelect.h"
        )

    def test_hub_buttons_open_the_registered_authoring_owners(self) -> None:
        registry = read("Client/Private/Tools/Developer/DeveloperToolRegistry.cpp")
        lifecycle = read("Client/Private/Tools/Developer/DeveloperToolLifecycle.cpp")
        render = function_body(self.hub, "void CDevTool_Manager::Render_DeveloperTools()")
        cell = function_body(self.hub, "void CDevTool_Manager::Render_ToolCell(")
        activate = function_body(lifecycle, "HRESULT CDevTool_Manager::Activate_DebugTool(")
        self.assertIn("Get_DeveloperTools()", render)
        self.assertRegex(render, r"if\s*\(entry\.inHub\)\s*Render_ToolCell\(entry\.label, entry\.tool\)")
        self.assertIn("Open_DebugTool(eTool)", cell)
        self.assertIn("return Activate_DebugTool(tool, true)", lifecycle)
        self.assertIn("entry->activate(*this, eTool, bShowWindow)", activate)
        for tool, action, owner in (
            ("VALTAN_BOSS", "ValtanBoss", "Ensure_ValtanBoss()"),
            ("ANIMATION", "Animation", "Ensure_AnimationPreview()"),
            ("EFFECT", "Effect", "Connect_EffectWorkspace()"),
            ("EFFECT_V2", "EffectV2", "Open_EffectV2("),
        ):
            with self.subTest(tool=tool):
                self.assertRegex(registry, rf"\.tool = Tool::{tool},[^}}]*\.activate = Action::{action}\b")
                self.assertIn(owner, function_body(registry, f"static HRESULT {action}("))

    # unittest가 이 테스트 메서드를 실행한다. render 안에 token가 있는지 확인한다.
    def test_f1_has_no_raw_resource_index(self) -> None:
        render = function_body(self.hub, "void CDevTool_Manager::Render_DeveloperTools()")
        for forbidden in (
            "Diagnostics / Raw File Index",
            "Build Raw Index",
            "Refresh_DebugResourceFiles()",
            "m_DebugResourceFiles",
            "m_ResourceFiles.Refresh(",
            "recursive_directory_iterator",
        ):
            self.assertNotIn(forbidden, render)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 render.count 호출 경로를 검사한다.
    def test_f1_complete_play_does_no_disk_admission_per_frame(self) -> None:
        render = function_body(
            read("Client/Private/Tools/Boss/ValtanCompletePlayPanel.cpp"),
            "void CValtanCompletePlayPanel::Render()"
        )
        self.assertIn("Load Complete Play Inventory", render)
        self.assertIn("Inventory is loaded only on request", render)
        self.assertEqual(1, render.count("Refresh_Options();"))
        self.assertRegex(render, r'"Load Complete Play Inventory"\)\)\s*\{\s*Refresh_Options\(\);')
        for forbidden in (
            "Can_Play_ServerPattern",
            "make_unique<CBalanceTool>",
            "ImGuiTreeNodeFlags_DefaultOpen",
        ):
            self.assertNotIn(forbidden, render)

    # unittest가 이 테스트 메서드를 실행한다. open_raw 안에 token가 있는지 확인한다.
    def test_raw_open_status_does_not_claim_arbitrary_asset_editing(self) -> None:
        open_raw = function_body(
            self.hub, "void CDevTool_Manager::Open_DebugResourceFile("
        )
        for token in (
            "Read-only raw path selected",
            "this arbitrary file was not loaded",
            "m_ActionWorkbenches.Valtan()->Open_Valtan()",
            "Open_KoukuSaydonProfile",
        ):
            self.assertIn(token, open_raw)

    # unittest가 이 테스트 메서드를 실행한다. request 안에 token가 있는지 확인한다.
    def test_level_navigation_uses_typed_existing_routes(self) -> None:
        request = function_body(
            self.navigation, "bool_t CDeveloperLevelNavigation::Request("
        )
        self.assertIn("Request_ThroughLobby(currentLevel", request)
        request += function_body(self.navigation, "bool CDeveloperLevelNavigation::Request_ThroughLobby(")
        render = function_body(
            self.navigation, "void CDeveloperLevelNavigation::Render()"
        )
        for token in (
            "CLevel_Lobby::Submit_ProductCommand(stage)",
            "Submit_StageEntry(stage)",
            "CLobbyCommandService::Request(stage, token)",
            "CLevelTransitionService::Request_Load(",
            "LOBBY_STAGE::CHARACTER_SELECT",
            "LOBBY_STAGE::BERN",
            "LOBBY_STAGE::VALTAN",
            "LOBBY_STAGE::KOUKU_SAYDON",
            "LOBBY_STAGE::COLOSSEUM",
            "LOBBY_STAGE::MAHARAKA",
        ):
            self.assertIn(token, request)
        for forbidden in (
            "Change_Level",
            "CNetworkManager",
            "Send_DebugEnterKoukuSaydonArena",
            "Debug_Request_KoukuSaydonArena()",
            "press KoukuSaydon again after admission",
        ):
            self.assertNotIn(forbidden, request)
        self.assertNotRegex(request, r"\bLOBBY_STAGE::KOUKU\b")
        for token in (
            'SeparatorText("Level Navigation")',
            '"Current: %s"',
            '"| Pending: %s"',
            'LEVEL::LOBBY, "Lobby"',
            'LEVEL::CHARACTER_SELECT, "Character Select"',
            'LEVEL::BERN, "Bern"',
            'LEVEL::VALTAN_ARENA, "Valtan"',
            'LEVEL::KOUKUSAYDON_ARENA, "KoukuSaydon"',
            'LEVEL::COLOSSEUM, "Entrance PvP Arena"',
            'LEVEL::MAHARAKA, "Maharaka"',
            "ImGui::BeginDisabled(disable)",
            "timed out after 15 seconds and was unlocked",
            "m_bDebugLevelNavigationDeadlineActive = false",
        ):
            self.assertIn(token, render)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 request.index 호출 경로를 검사한다.
    def test_level_navigation_preserves_pending_and_failed_request_owners(self) -> None:
        request = function_body(
            self.navigation, "bool_t CDeveloperLevelNavigation::Request("
        )
        self.assertIn("Request_ThroughLobby(currentLevel", request)
        request += function_body(self.navigation, "bool CDeveloperLevelNavigation::Request_ThroughLobby(")
        for token in (
            "LEVEL::LOADING == currentLevel",
            "eTargetLevel == currentLevel",
            "LEVEL::END != m_eDebugLevelNavigationTarget",
            "CLevelTransitionService::Is_Pending()",
            "CLobbyCommandService::Cancel(",
            'token, "F1 Level Navigation load was rejected"',
        ):
            self.assertIn(token, request)
        self.assertLess(
            request.index("CLevelTransitionService::Is_Pending()"),
            request.index("Request_ThroughLobby(currentLevel"),
        )
        self.assertLess(
            request.index("CLobbyCommandService::Cancel("),
            request.index("m_eDebugLevelNavigationTarget = finalTarget"),
        )

    def test_bern_load_requires_matching_server_approval(self) -> None:
        lobby = read("Client/Private/Level_Lobby.cpp")
        resolve = function_body(lobby, "bool_t CLevel_Lobby::Resolve_Stage(")
        self.assertRegex(
            resolve,
            r"case LOBBY_STAGE::BERN:\s*outWorldId = WORLD_ID::BERN;"
            r"\s*outTargetLevel = LEVEL::BERN;\s*return true;",
        )
        accept = function_body(lobby, "void CLevel_Lobby::Consume_EnterAccepted()")
        load = accept.index("CLevelTransitionService::Request_Load(")
        for check in (
            "Try_Consume_EnterAccepted(accepted)",
            "ENTRY_STATE::WAITING_FOR_APPROVAL != m_Entry.phase",
            "accepted.iProtocolVersion != LostArk::Shared::NETWORK_PROTOCOL_VERSION",
            "accepted.eWorldId != m_Entry.worldId",
            "accepted.iPlayerId == LostArk::Shared::INVALID_PLAYER_ID",
            "accepted.iNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID",
            '"lobby.entry-accepted-invalid"',
            "const LEVEL approvedLevel = m_Entry.targetLevel",
        ):
            self.assertLess(accept.index(check), load)
        self.assertRegex(accept[load:], r'Request_Load\(\s*approvedLevel,\s*"lobby.enter-accepted"')
        reject = function_body(lobby, "void CLevel_Lobby::Consume_EnterRejected()")
        self.assertIn("Cancel_PendingEntry(", reject)
        self.assertNotIn("Request_Load(", reject)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 enter.index 호출 경로를 검사한다.
    def test_character_select_stage_route_preserves_class_and_token(self) -> None:
        enter = function_body(
            self.character_select_cpp,
            "bool_t CLevel_CharacterSelect::Enter_Stage(",
        )
        sources = function_body(
            self.character_select_cpp, "const char_t* Get_StageTransitionSource("
        )
        for stage in (
            "CHARACTER_SELECT", "BERN", "VALTAN", "KOUKU_SAYDON", "COLOSSEUM", "MAHARAKA"
        ):
            self.assertIn(f"case LOBBY_STAGE::{stage}:", sources)
        for token in (
            "m_iPendingClassIndex.has_value()",
            "Is_ClassPresentationPreparationPending()",
            "CCharacterSelectionState::Select(",
            "SUPPORTED_CLASSES[m_iSelectedClassIndex]",
            "CLobbyCommandService::Request(stage, token)",
            "CLobbyCommandService::Cancel(",
            "m_eMode = MODE::RETURNING_TO_LOBBY",
        ):
            self.assertIn(token, enter)
        self.assertLess(
            enter.index("CCharacterSelectionState::Select("),
            enter.index("CLobbyCommandService::Request(stage, token)"),
        )
        for forbidden in ("CNetworkManager", "Change_Level"):
            self.assertNotIn(forbidden, enter)
        self.assertIn("bool_t Submit_StageEntry(LOBBY_STAGE", self.character_select_h)

    # unittest가 발견해 실행하는 계약 검사다. wrapper에서 'CNetworkManager'의 부재를 확인한다.
    def test_kouku_wrapper_is_the_character_select_sink_owner(self) -> None:
        wrapper = function_body(
            self.character_select_cpp,
            "bool_t CLevel_CharacterSelect::Debug_Request_KoukuSaydonArena()",
        )
        for token in (
            "MODE::SERVER_ARENA",
            "CLevelTransitionService::Is_Pending()",
            "m_pWorldEntityCommandSink->Request_EnterKoukuSaydonArena(",
            "m_iNextKoukuArenaRequestSequence",
        ):
            self.assertIn(token, wrapper)
        self.assertNotIn("CNetworkManager", wrapper)
        panel = function_body(
            self.character_select_cpp,
            "void CLevel_CharacterSelect::Update_SelectionPanel()",
        )
        self.assertIn("Debug_Request_KoukuSaydonArena()", panel)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 render.index 호출 경로를 검사한다.
    def test_level_panel_precedes_tool_launchers(self) -> None:
        render = function_body(
            self.hub, "void CDevTool_Manager::Render_DeveloperTools()"
        )
        self.assertLess(
            render.index("m_LevelNavigation.Render();"),
            render.index("Get_DeveloperTools()"),
        )
        for token in (
            "m_LevelNavigation",
            "Request_LevelNavigation",
            "m_eDebugLevelNavigationTarget",
        ):
            self.assertIn(token, self.authoring_h + read("Client/Public/DeveloperPanelState.h"))

    # unittest가 이 테스트 메서드를 실행한다.
    def test_declared_canonical_sources_exist(self) -> None:
        for relative in (
            "Data/Valtan/Valtan.gameplay.json",
            "Data/Valtan/Valtan.presentation.json",
            "Data/Effects/EffectCatalog.json",
            "Data/Effects/V2/Bindings/BOSS_VALTAN.effectv2bindings.json",
            "Data/Animation/Authored/Valtan/Valtan.patternsoundcues.json",
            "Data/Balance/BossProfiles.json",
            "Data/Encounters/Valtan/ValtanEncounter.json",
        ):
            self.assertTrue((ROOT / relative).is_file(), relative)


if __name__ == "__main__":
    unittest.main()
