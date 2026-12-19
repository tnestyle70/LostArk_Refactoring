"""Source/data contract for Release level diagnostics and product input paths."""

from __future__ import annotations

import json
import pathlib
import re
import unittest

import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import read_source_text


ROOT = pathlib.Path(__file__).resolve().parents[2]


# 대표 호출 위치 · ReleaseClientSurfaceContractTests.test_raid_entry_modal_updates_in_owning_levels_before_world_input
# 이 단계에서 read_source_text에 전달하고 그 결과를 반환한다.
def read(relative: str) -> str:
    return read_source_text(ROOT / relative, encoding="utf-8-sig")


class ReleaseClientSurfaceContractTests(unittest.TestCase):
    # unittest가 발견해 실행하는 계약 검사다. body에서 'KoukuSaydon2'의 부재를 확인한다.
    def test_lobby_panel_is_debug_only_and_product_buttons_cover_four_commands(self) -> None:
        header = read("Client/Public/Level_Lobby.h")
        source = read("Client/Private/Level_Lobby.cpp")
        main = read("Client/Private/UI/LobbyScreens.cpp")
        layout = json.loads(read("Data/UI/Lobby/Lobby_Layout.json"))

        self.assertIn("void Update_LevelChangeRequest();", header)
        self.assertNotIn("CLevel_Lobby::Render()", source)
        update = re.search(r"void CLevel_Lobby::Update\([^)]*\)\s*\{(.*?)\n\}", source, re.S)
        self.assertIsNotNone(update)
        self.assertLess(update[1].index("Update_LevelChangeRequest();"), update[1].index("Update_EntryApproval();"))
        panel = re.search(r"void CLevel_Lobby::Update_LevelChangeRequest\(\)\s*\{(?P<body>.*?)\n\}", source, re.S)
        self.assertIsNotNone(panel)
        body = panel["body"]
        buttons = re.search(r"#ifdef _DEBUG(.*?)#endif", body, re.S)
        self.assertIsNotNone(buttons)
        self.assertEqual(buttons[1].count('ImGui::Button("KoukuSaydon")'), 1)
        self.assertNotIn("KoukuSaydon2", body)
        self.assertNotIn("CLobbyCommandService::Request", body)
        self.assertLess(body.index("Try_Consume(command)"), body.index("ImGui::Button("))
        self.assertLess(buttons.end(), body.index("Begin_StageRequest(command)"))

        slot_ids = [slot["id"] for slot in layout["slots"]]
        self.assertEqual(slot_ids.count("Lobby_JoinButton"), 1)
        self.assertEqual(slot_ids.count("Lobby_StatusText"), 1)
        self.assertIn("Lobby_JoinButton", main)
        self.assertIn("CLevel_Lobby::Can_SubmitProductCommand()", main)
        self.assertIn(
            "CLevel_Lobby::Submit_ProductCommand(LOBBY_STAGE::CHARACTER_SELECT)", main
        )
        self.assertIn("CLevel_Lobby::Get_ProductStatus()", read("Client/Private/Tools/World/LevelNavigationPanel.cpp"))
        self.assertIn("Get_LobbySlotRect", main)
        for stage in (
            "LOBBY_STAGE::TEST",
            "LOBBY_STAGE::CHARACTER_SELECT",
            "LOBBY_STAGE::VALTAN",
            "LOBBY_STAGE::BERN",
        ):
            self.assertIn(stage, source)
        self.assertIn("LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE", source)

        for raw_detail in (
            "Describe_ServerEndpoint",
            "Remote endpoint",
            "Local endpoint",
            "WSA",
            "C2S_",
            "S2C_",
            "Capture path",
            "Recovery detail",
            "Protocol:",
        ):
            self.assertNotIn(raw_detail, panel.group("body"))
        self.assertNotIn('m_strStatus = "Server connection failed for "', source)
        self.assertNotIn('m_strStatus = "C2S_ENTER_WORLD', source)
        self.assertIn(
            '"Could not connect to Server. Check that Server is running, then try again."',
            source,
        )
        self.assertIn(
            '"Could not send the entry request. Check the Server connection, then try again."',
            source,
        )
        self.assertIn(
            'm_strStatus = "Entry request sent. Waiting for Server approval."',
            source,
        )
        self.assertGreaterEqual(source.count("diagnosticDetail"), 4)

    # unittest가 발견해 실행하는 계약 검사다. source에서 'Render_CreateCharacterProductInputHost'의 부재를 확인한다.
    def test_character_select_modal_input_runs_in_update_and_panel_is_debug_only(self) -> None:
        source = read("Client/Private/Level_CharacterSelect.cpp")
        tools = read("Client/Private/Tools/Developer/AuthoringFrame.cpp")
        self.assertIn("Set_SelectionPanelVisible(m_pImGuiLayer && IsHubVisible())", tools)
        update = re.search(r"void CLevel_CharacterSelect::Update\([^)]*\)\s*\{(.*?)\n\}", source, re.S)
        self.assertIsNotNone(update)
        self.assertRegex(update[1], r"#ifdef _DEBUG\s+if \(m_bSelectionPanelVisible\)\s+Update_SelectionPanel\(\);\s+#endif")
        self.assertLess(update[1].index("nicknameWasOpen ="), update[1].index("Update_Customizing("))
        self.assertRegex(update[1], r"if \(nicknameWasOpen && m_isCreateCharacterModalOpen\)\s*Update_CreateCharacterModalInput\(\)")
        render = re.search(r"HRESULT CLevel_CharacterSelect::Render\(\)\s*\{(.*?)\n\}", source, re.S)
        self.assertIsNotNone(render)
        self.assertNotIn("Update_CreateCharacterModalInput", render[1])
        self.assertNotIn("Render_CreateCharacterProductInputHost", source)
        modal = re.search(r"void CLevel_CharacterSelect::Update_CreateCharacterModalInput\(\)\s*\{(.*?)\n\}", source, re.S)
        self.assertIsNotNone(modal)
        self.assertIn("Router.Take_TypedChars()", modal[1])
        self.assertIn("Confirm_CreateCharacter()", modal[1])
        self.assertIn("Cancel_CreateCharacter()", modal[1])
        self.assertIn("CUIInputRouter::Get().Start_TextInput();", source)
        self.assertNotIn("ImGui::BeginPopupModal(", source)
        self.assertNotIn("ImGui::OpenPopup(", source)
        self.assertNotIn("ImGui::InputText(", source)

        panel = re.search(
            r"void CLevel_CharacterSelect::Update_SelectionPanel\(\)"
            r"\s*\{(?P<body>.*?)\n\}\n#endif",
            source,
            re.S,
        )
        self.assertIsNotNone(panel)
        self.assertNotIn("m_hasCreateCharacterButtonClick = false", panel.group("body"))
        self.assertNotIn("Open_CreateCharacterModal();", panel.group("body"))

        layout = json.loads(read("Data/UI/ClassSelect/ClassSelect_Layout.json"))
        slot_ids = [slot["id"] for slot in layout["slots"]]
        self.assertEqual(slot_ids.count("CharacterSelect_StatusText"), 1)
        self.assertEqual(slot_ids.count("CreateCharacterModal_StatusText"), 1)
        self.assertIn("CLevel_CharacterSelect::Render_CreateCharacterModalText", source)
        self.assertIn("CreateCharacterModal_StatusText", source)
        self.assertIn("Has_CompleteProductButtonSlots", source)
        self.assertIn("Resolve_ProductButtonRect", source)
        self.assertIn("Is_ProductPointerHovered()", source)
        self.assertIn("SetMouseButtonBlocked(DIM::LB, true)", source)
        self.assertIn("SPAWN_HIT_ORDER", source)
        self.assertIn('m_strStatus = "Enter a 1-32 byte nickname, then confirm."', source)

    # unittest가 발견해 실행하는 계약 검사다. choose에서 'CRaidEntryPreviewView'의 부재를 확인한다.
    def test_raid_entry_modal_updates_in_owning_levels_before_world_input(self) -> None:
        bern = read("Client/Private/Level_Bern.cpp")
        island = read("Client/Private/Level_Development.cpp")
        view = read("Client/Private/RaidEntryPreviewView.cpp")
        draw = read("Client/Private/UI/ClientUIFrame.cpp")
        overlays = read("Client/Private/Tools/Developer/DeveloperToolFrame.cpp")
        choose = read("Client/Private/Level_CharacterSelect.cpp")

        self.assertNotIn("CRaidEntryPreviewView", choose)
        self.assertNotIn("Render_ValtanEntryModal()", overlays)
        self.assertNotIn("Render_TravelModal()", overlays)
        self.assertNotIn("Render_ValtanEntryModalText();", bern)
        self.assertEqual(draw.count("bern->Render_ValtanEntryModalText();"), 1)
        self.assertIn("social->Render_TravelModalText();", draw)
        self.assertIn("m_pValtanEntryView->Update(fTimeDelta)", bern)
        self.assertIn("m_TravelEntryView->Update(delta)", island)
        self.assertIn("!entryBlocksWorld &&", bern)
        self.assertIn("!travelOwnedInput && Can_ControlPlayer(camera)", island)
        for owner in (bern, island):
            self.assertIn("Close_VoteConfirm(vote.iProposalId)", owner)
            self.assertIn("Request_RaidEntryRespond(", owner)

        self.assertIn("Set_Screen(SCREEN::CLOSED);", view.split("::~CRaidEntryPreviewView()", 1)[0])
        self.assertIn("const bool_t acceptClick = !m_hasJustOpened;", view)
        self.assertIn("CUIPointerScope pointer(this);", view)
        self.assertIn("acceptClick && isHovered && Router.Is_Clicked", view)
        self.assertIn("m_iVoteProposalId == proposalId", view)
        for kind in ("PROPOSE", "RESPOND", "COLOSSEUM_JOIN", "COLOSSEUM_LEAVE"):
            self.assertIn("RAID_ENTRY_INTENT::" + kind, view)
        self.assertNotIn("CRaidEntryPreviewView::Render()", view)

    # unittest가 발견해 실행하는 계약 검사다. return_body에서 'm_bValtanRaidCleared'의 존재를 확인한다.
    def test_valtan_raid_clear_release_path_uses_reliable_death_and_consumes_input(self) -> None:
        header = read("Client/Public/Level_ValtanArena.h")
        source = read("Client/Private/Level_ValtanArena.cpp")
        replication = read("Client/Private/ClientReplication.cpp")
        view_model = read("Client/Private/CombatHUDViewModel.cpp")
        server = read("Server/Private/GameRoom_PartyWorld.cpp")
        layout = json.loads(read("Data/UI/RaidClear/RaidClear_Layout.json"))

        presentation = read("Client/Private/ValtanArenaPresentation.h")
        self.assertIn('#include "ValtanArenaPresentation.h"', source)
        self.assertRegex(presentation, r'RAID_CLEAR_TEST_MODE_ENV\s*=\s*"LOSTARK_RAID_CLEAR_TEST_MODE";')
        self.assertRegex(source, r'bool_t Is_RaidClearTestModeEnabled\(\)\s*\{[^}]*'
                                 r'_dupenv_s\(&value, &valueLength, RAID_CLEAR_TEST_MODE_ENV\)')
        raid_clear = source.split("void CLevel_ValtanArena::Update_RaidClear(", 1)[1].split("\n}", 1)[0]
        self.assertIn("Is_RaidClearTestModeEnabled()", raid_clear)
        # fTimeDelta joined the signature when the death screen moved to CUI_Sprite: its
        # flipbook slots need a clock of their own (CUILayoutRuntime::Update).
        self.assertIn(
            "Update_DeadScene(bool_t isBlockedByRaidClear, f32_t fTimeDelta);", header
        )

        update = source.split("void CLevel_ValtanArena::Update(f32_t fTimeDelta)", 1)[1].split("\n}", 1)[0]
        self.assertIn("Update_RaidHUDAndController(fTimeDelta);", update)
        hud = source.split("void CLevel_ValtanArena::Update_RaidHUDAndController(", 1)[1].split("\n}", 1)[0]
        raid_clear_update = hud.index("Update_RaidClear(fTimeDelta);")
        controller_update = hud.index("\n\tm_PlayerController.Update(")
        self.assertLess(raid_clear_update, controller_update)
        update_slice = hud[raid_clear_update:controller_update]
        modal = re.search(r"if \(isRaidClearActive\)\s*\{([^}]+)\}", update_slice)
        self.assertIsNotNone(modal)
        self.assertIn("SetMouseButtonBlocked(DIM::LB, true)", modal[1])
        self.assertIn("SetMouseButtonBlocked(DIM::RB, true)", modal[1])
        self.assertIn("cameraAcceptsGameplay && !isRaidClearActive", hud[controller_update:])

        despawn_start = replication.index(
            "bool Client::CClientReplication::Apply_WorldEntityDespawn("
        )
        despawn_end = replication.index("\n}", despawn_start)
        self.assertIn("Set_BossDeadRaw(true);", replication[despawn_start:despawn_end])

        reset_start = view_model.index(
            "void Client::CCombatHUDViewModel::Reset_RuntimeState()"
        )
        reset_end = view_model.index("\n}", reset_start)
        reset_body = view_model[reset_start:reset_end]
        self.assertIn("m_bBossDeadRaw = false;", reset_body)
        self.assertIn("m_RaidClearTextRects = {};", reset_body)

        return_start = server.index(
            "void LostArk::Server::CGameRoom::Handle_ReturnToBern("
        )
        return_end = server.index("\n}", return_start)
        return_body = server[return_start:return_end]
        self.assertIn("m_bValtanRaidCleared", return_body)
        self.assertIn("Is_RaidClearTestModeEnabled()", return_body)

        slot_ids = [slot["id"] for slot in layout["slots"]]
        self.assertEqual(slot_ids.count("RaidClear_ReturnButton"), 1)

    # unittest가 발견해 실행하는 계약 검사다. source에서 'DEFAULT_RETRY_RECT'의 존재를 확인한다.
    def test_loading_release_has_product_recovery_without_visible_imgui_windows(self) -> None:
        header = read("Client/Public/Level_Loading.h")
        source = read("Client/Private/Level_Loading.cpp")
        recovery = json.loads(read("Data/UI/Loading/LoadingRecovery.json"))

        self.assertRegex(
            header,
            r"#ifdef _DEBUG\s+void Render_LoadingProgressDiagnostics\(\);\s+#endif",
        )
        self.assertIn("void Render_LoadingRecoveryProduct();", header)
        self.assertNotIn('ImGui::Begin(\n\t\t\t"Loading recovery"', source)
        self.assertIn("Render_LoadingRecoveryProduct();", source)
        self.assertIn('"Loading progress"', source)
        self.assertIn("DEFAULT_RETRY_RECT", source)
        # The recovery panel is real CUI_Sprite art now, so the ImGui fallback rectangles
        # (AddRectFilled) it used to draw when a slot was missing are gone; the authored
        # rect still has to be validated before it replaces the default one.
        self.assertNotIn("AddRectFilled", source)
        self.assertIn("make_unique<CUILayoutRuntime>", source)
        self.assertIn('Set_SlotVisible("LoadingRecovery_Panel", true)', source)
        self.assertIn("Router.Is_Clicked(", source)
        self.assertIn("std::isfinite(AuthoredRect.fWidth)", source)

        slots = [slot["id"] for slot in recovery["slots"]]
        for slot_id in (
            "LoadingRecovery_Panel",
            "LoadingRecovery_Message",
            "LoadingRecovery_RetryButton",
        ):
            self.assertEqual(slots.count(slot_id), 1)


if __name__ == "__main__":
    unittest.main()
