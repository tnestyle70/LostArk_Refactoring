#pragma once

#include "Client_StdDefines.h"
#include "PlayerCommandSink.h"

NS_BEGIN(Client)

// 레벨이 보유하고 입력 처리기가 IPlayerCommandSink로 차용하는 네트워크 구현이다.
// 명령 전송·응답 큐의 수명은 CNetworkManager가 관리한다. 이 객체는 아래 typed 요청을 해당 네트워크 경로에 연결한다.
class CNetworkPlayerCommandSink final : public IPlayerCommandSink
{
public:
	CNetworkPlayerCommandSink& operator=(const CNetworkPlayerCommandSink&) = delete;

	// CPlayerUIInput::Request_Equipment(PlayerUIInput.cpp) → CNetworkManager::Send_SetEquipment(NetworkManager_Inventory.cpp)
	bool Request_SetEquipment(
		uint32_t sequence, LostArk::Shared::EQUIPMENT_SLOT slot, bool equip, const string& itemId) override;
	// CPlayerUIInput::Request_Repair(PlayerUIInput.cpp) → CNetworkManager::Send_RepairEquipment(NetworkManager_Inventory.cpp)
	bool Request_RepairEquipment(uint32_t sequence, bool allSlots) override;
	// CPlayerUIInput::Request_Purchase(PlayerUIInput.cpp) → CNetworkManager::Send_BuyItems(NetworkManager_Inventory.cpp)
	bool Request_BuyItems(
		uint32_t sequence, const string& npcId, const vector<LostArk::Shared::SHOP_BASKET_ENTRY>& basket) override;
	// CItemUpgradeWindow::Update_ItemUpgradeReforgeButton(ItemUpgradeWindow.cpp) → CNetworkManager::Send_UpgradeEquipment(NetworkManager_Inventory.cpp)
	bool Request_UpgradeEquipment(const LostArk::Shared::C2S_UPGRADE_EQUIPMENT&) override;
	// 호출 위치 · LevelTransitionService.cpp의 CLevelTransitionService::Return_ToCharacterSelect
	// CNetworkManager::Send_CaptureCharacter(NetworkManager_Inventory.cpp)
	bool Request_CaptureCharacter(uint32_t requestSequence) override;
	// CLevel_Bern::Try_Send_CharacterRestore(Level_Bern.cpp) → CNetworkManager::Send_RestoreCharacter(NetworkManager_Inventory.cpp)
	bool Request_RestoreCharacter(const LostArk::Shared::C2S_RESTORE_CHARACTER&) override;
	// CPlayerController::Request_UseItem(PlayerController.cpp) → CNetworkManager::Send_UseItem(NetworkManager_Inventory.cpp)
	bool Request_UseItem(const LostArk::Shared::C2S_USE_ITEM&) override;
	// CPlayerController::Request_DebugGiveItem(PlayerController.cpp) → CNetworkManager::Send_DebugGiveItem(NetworkManager_Inventory.cpp)
	bool Request_DebugGiveItem(const LostArk::Shared::C2S_DEBUG_GIVE_ITEM&) override;
	// CBalanceTestPanel::Reload(BalanceTestPanel.cpp) → CNetworkManager::Request_BalanceRefresh(NetworkManager_DevTool.cpp)
	bool Request_BalanceRefresh() override;
	// CBalanceTestPanel::Save_AndApply(BalanceTestPanel.cpp) → CNetworkManager::Send_BalancePatch(NetworkManager_DevTool.cpp)
	bool Request_BalancePatch(const LostArk::Shared::C2S_BALANCE_PATCH&) override;
	// CBalanceTestPanel::Update(BalanceTestPanel.cpp) → CNetworkManager::Try_Consume_BalanceResult(NetworkManager_DevTool.cpp)
	bool Consume_BalanceResult(LostArk::Shared::S2C_BALANCE_RESULT&) override;
	// CBalanceTestPanel::Update(BalanceTestPanel.cpp) → CNetworkManager::Copy_BalanceSnapshot(NetworkManager_DevTool.cpp)
	bool Copy_BalanceSnapshot(
		LostArk::Shared::GameplayDataRevision&, vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>&) const override;
	// 수명 진단에서 현재 살아 있는 네트워크 수신자 수를 읽는다.
	static uint32_t Get_LiveInstanceCount();
	// CBalanceTestPanel::Render_KillBossControl(BalanceTestPanel.cpp) → CNetworkManager::Send_DebugKillGateBosses(NetworkManager_Boss.cpp)
	bool Request_DebugKillGateBosses(const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES&) override;
	// CBalanceTestPanel::Render_CooldownControl(BalanceTestPanel.cpp) → CNetworkManager::Send_SetCooldownMode(NetworkManager_DevTool.cpp)
	bool Request_SetCooldownMode(const LostArk::Shared::C2S_SET_COOLDOWN_MODE&) override;
	// CBalanceTestPanel::Render_KillBossControl(BalanceTestPanel.cpp) → CNetworkManager::Try_Consume_DebugKillGateBossesResult(NetworkManager_Boss.cpp)
	bool Consume_DebugKillGateBossesResult(LostArk::Shared::S2C_DEBUG_KILL_GATE_BOSSES_RESULT&) override;
	// CBalanceTestPanel::Render_CooldownControl(BalanceTestPanel.cpp) → CNetworkManager::Try_Consume_SetCooldownModeResult(NetworkManager_DevTool.cpp)
	bool Consume_SetCooldownModeResult(LostArk::Shared::S2C_SET_COOLDOWN_MODE_RESULT&) override;
	// CKoukuRaidPlaybackSession::Cancel(KoukuRaidPlaybackSession.cpp) → CNetworkManager::Send_KoukuRaid(NetworkManager_Boss.cpp)
	bool Request_KoukuRaid(const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request) override;
	// CMaharakaAITool::Submit(MaharakaAITool.cpp) → CNetworkManager::Send_MaharakaAITuning(NetworkManager_DevTool.cpp)
	bool Request_MaharakaAITuning(const LostArk::Shared::C2S_MAHARAKA_AI_TUNING& request) override;
	// CMaharakaAITool::Update(MaharakaAITool.cpp) → CNetworkManager::Try_Consume_MaharakaAITuning(NetworkManager_DevTool.cpp)
	bool Consume_MaharakaAITuning(LostArk::Shared::S2C_MAHARAKA_AI_TUNING& result) override;
	// CDevTool_Manager::Render_ArenaCameraAndPlayerControls(LevelNavigationPanel.cpp) → CNetworkManager::Send_DebugWorldPlayback(NetworkManager_DevTool.cpp)
	bool Request_DebugWorldPlayback(const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request) override;
	// CDevTool_Manager::Render_ArenaCameraAndPlayerControls(LevelNavigationPanel.cpp) → CNetworkManager::Try_Consume_DebugWorldPlaybackResult(NetworkManager_DevTool.cpp)
	bool Consume_DebugWorldPlaybackResult(LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT& result) override;

	// CPlayerController::Request_DebugTeleportToPosition(PlayerController.cpp) → CNetworkManager::Send_DebugTeleportToPosition(NetworkManager_DevTool.cpp)
	bool Request_DebugTeleportToPosition(
		uint32_t requestSequence, float pickedX, float pickedY, float pickedZ) override;
	// CPlayerController::Request_DebugReturnToKoukuStart(PlayerController.cpp) → CNetworkManager::Send_DebugTeleportToPlacement(NetworkManager_DevTool.cpp)
	bool Request_DebugReturnToKoukuStart(uint32_t requestSequence) override;
	// CPlayerController::Update_DebugPlayerPlacement(PlayerController.cpp) → CNetworkManager::Try_Consume_DebugTeleportResult(NetworkManager_DevTool.cpp)
	bool Consume_DebugTeleportResult(LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& result) override;
	// CPlayerController::Update_DebugMarioJump(PlayerController.cpp) → CNetworkManager::Send_DebugMarioJump(NetworkManager_Boss.cpp)
	bool Request_DebugMarioJump(uint32_t clientSequence, LostArk::Shared::MARIO_DIRECTION direction) override;
	// CPlayerController::Update_MarioReturn(PlayerController.cpp) → CNetworkManager::Send_MarioReturn(NetworkManager_Boss.cpp)
	bool Request_MarioReturn(uint32_t clientSequence) override;
	// CPlayerController::Update_MarioReturn(PlayerController.cpp) → CNetworkManager::Try_Consume_MarioReturnResult(NetworkManager_Boss.cpp)
	bool Consume_MarioReturnResult(LostArk::Shared::S2C_MARIO_RETURN_RESULT& result) override;
	// CPlayerController::Update_MarioControls(PlayerController.cpp) → CNetworkManager::Send_MarioMove(NetworkManager_Boss.cpp)
	bool Request_MarioMove(uint32_t clientSequence, LostArk::Shared::MARIO_DIRECTION direction) override;
	// CPlayerController::Update_DebugMarioJump(PlayerController.cpp) → CNetworkManager::Try_Consume_DebugMarioJumpResult(NetworkManager_Boss.cpp)
	bool Consume_DebugMarioJumpResult(LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT& result) override;
	// CPlayerController::Request_DebugMadnessForm(PlayerController.cpp) → CNetworkManager::Send_DebugSetMadnessForm(NetworkManager_Boss.cpp)
	bool Request_DebugMadnessForm(uint32_t requestSequence, LostArk::Shared::PLAYER_MADNESS_FORM form) override;
	// CPlayerController::Update_DebugPlayerPlacement(PlayerController.cpp) → CNetworkManager::Try_Consume_DebugMadnessFormResult(NetworkManager_Boss.cpp)
	bool Consume_DebugMadnessFormResult(LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT& result) override;
	// CPlayerController::Send_VehicleRidingRequest(PlayerController.cpp) → CNetworkManager::Send_SetVehicleRiding(NetworkManager_Player.cpp)
	bool Request_SetVehicleRiding(uint32_t requestSequence, LostArk::Shared::VEHICLE_ID vehicleId) override;
	// CPlayerController::Update_VehicleRiding(PlayerController.cpp) → CNetworkManager::Try_Consume_VehicleRidingResult(NetworkManager_Player.cpp)
	bool Consume_VehicleRidingResult(LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT& result) override;
	// CPlayerController::Request_HonorTitle(PlayerController.cpp) → CNetworkManager::Send_SetHonorTitle(NetworkManager_Inventory.cpp)
	bool Request_SetHonorTitle(uint32_t requestSequence, LostArk::Shared::HONOR_TITLE_ID titleId) override;
	// CPlayerController::Update_HonorTitle(PlayerController.cpp) → CNetworkManager::Try_Consume_HonorTitleResult(NetworkManager_Inventory.cpp)
	bool Consume_HonorTitleResult(LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT& result) override;

	// CPlayerController::Poll_SkillSlots(PlayerController.cpp) → CNetworkManager::Send_InteractionSlot(NetworkManager_Player.cpp)
	bool Request_InteractionSlot(uint32_t sequence, LostArk::Shared::INTERACTION_SLOT slot) override;
	// CPlayerController::Request_DebugBingoFill(PlayerController.cpp) → CNetworkManager::Send_DebugBingoFill(NetworkManager_Boss.cpp)
	bool Request_DebugBingoFill(uint32_t sequence, uint32_t cellMask, bool reset) override;
	// CPlayerController::Request_DebugBingoBomb(PlayerController.cpp) → CNetworkManager::Send_DebugBingoBomb(NetworkManager_Boss.cpp)
	bool Request_DebugBingoBomb(uint32_t sequence) override;
	// CPlayerController::Request_DebugBingoHammer(PlayerController.cpp) → CNetworkManager::Send_DebugBingoHammer(NetworkManager_Boss.cpp)
	bool Request_DebugBingoHammer(uint32_t sequence) override;
	// CPlayerController::Request_DebugResummonWaveMonsters(PlayerController.cpp) → CNetworkManager::Send_DebugResummonWaveMonsters(NetworkManager_DevTool.cpp)
	bool Request_DebugResummonWaveMonsters(uint32_t sequence, LostArk::Shared::WAVE_MONSTER_BUTTON button) override;
	// CPlayerController::Request_DebugKoukuHudMode(PlayerController.cpp) → CNetworkManager::Send_DebugKoukuHudMode(NetworkManager_Boss.cpp)
	bool Request_DebugKoukuHudMode(uint32_t sequence, LostArk::Shared::KOUKU_HUD_MODE mode) override;
	// CPlayerController::Update_DebugPlayerPlacement(PlayerController.cpp) → CNetworkManager::Try_Consume_DebugKoukuHudModeResult(NetworkManager_Boss.cpp)
	bool Consume_DebugKoukuHudModeResult(LostArk::Shared::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT& result) override;

	// CPlayerController::Update_VehicleFlightInput(PlayerController.cpp) → CNetworkManager::Send_VehicleFlightInput(NetworkManager_Player.cpp)
	bool Request_VehicleFlightInput(uint32_t sequence, float x, float z, float vertical) override;
	// CPlayerController::Update(PlayerController.cpp) → CNetworkManager::Send_RoomPing(NetworkManager_Party.cpp)
	bool Request_RoomPing(uint32_t sequence, float x, float y, float z) override;
	// CPlayerController::Update(PlayerController.cpp) → CNetworkManager::Try_Consume_RoomPing(NetworkManager_Party.cpp)
	bool Consume_RoomPing(LostArk::Shared::S2C_ROOM_PING& ping) override;
	// CPlayerController::Request_MoveToPointResolved(PlayerController.cpp) → CNetworkManager::Send_MoveGoal(NetworkManager_Player.cpp)
	bool Request_MoveGoal(uint32_t clientSequence, float goalX, float goalZ) override;
	// CPlayerController::Poll_VehicleSkillSlots(PlayerController.cpp) → CNetworkManager::Send_UseSkill(NetworkManager_Player.cpp)
	bool Request_UseSkill(uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float aimX, float aimZ) override;
	// CPlayerController::Update(PlayerController.cpp) → CNetworkManager::Send_UseGroundTargetSkill(NetworkManager_Player.cpp)
	bool Request_UseGroundTargetSkill(
		uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float targetX, float targetZ) override;
	// CPlayerController::Update(PlayerController.cpp) → CNetworkManager::Send_ReleaseSkill(NetworkManager_Player.cpp)
	bool Request_ReleaseSkill(uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId) override;
	// CPlayerController::Update(PlayerController.cpp) → CNetworkManager::Send_SkillAim(NetworkManager_Player.cpp)
	bool Request_SkillAim(uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float aimX, float aimZ) override;
	// CPlayerController::Submit_InteractIfOffered(PlayerController.cpp) → CNetworkManager::Send_InteractTrigger(NetworkManager_Player.cpp)
	bool Request_InteractTrigger(uint32_t clientSequence, const string& triggerPlacementId) override;
	// CPlayerController::Request_Revive(PlayerController.cpp) → CNetworkManager::Send_RevivePlayer(NetworkManager_Player.cpp)
	bool Request_RevivePlayer(uint32_t clientSequence) override;
#ifdef _DEBUG
	// CPlayerController::Request_DebugKillSelf(PlayerController.cpp) → CNetworkManager::Send_DebugKillSelf(NetworkManager_DevTool.cpp)
	bool Request_DebugKillSelf(uint32_t clientSequence) override;
#endif
	// CPlayerController::Update(PlayerController.cpp) → CNetworkManager::Send_EstherSkill(NetworkManager_Player.cpp)
	bool Request_EstherSkill(uint32_t clientSequence, uint8_t slotIndex, float aimX, float aimZ) override;
	// CPlayerController::Request_DebugUseEsther(PlayerController.cpp) → CNetworkManager::Send_DebugUseEsther(NetworkManager_DevTool.cpp)
	bool Request_DebugUseEsther(
		uint32_t requestSequence, LostArk::Shared::ESTHER_ID esther, float aimX, float aimZ) override;
	// CPlayerController::Request_UseSquareHole(PlayerController.cpp) → CNetworkManager::Send_UseSquareHole(NetworkManager_Player.cpp)
	bool Request_UseSquareHole(uint32_t clientSequence, uint16_t holeId) override;
	// CLevel_CharacterSelect::Advance_ClassAssetPreparation(Level_CharacterSelect.cpp) → CNetworkManager::Send_ChangeCharacterClass(NetworkManager_Player.cpp)
	bool Request_ChangeCharacterClass(uint32_t clientSequence, CHARACTER_CLASS_ID characterClass) override;
	// CNetworkManager::Send_ConfirmNpcEntry(NetworkManager_Party.cpp)
	bool Request_ConfirmNpcEntry(uint32_t clientSequence, const string& npcPlacementId) override;
	// CLevel_Bern::Update_ValtanEntryModal(Level_Bern.cpp) → CNetworkManager::Send_RaidEntryPropose(NetworkManager_Party.cpp)
	bool Request_RaidEntryPropose(
		uint32_t clientSequence, const string& npcPlacementId, LostArk::Shared::RAID_ENTRY_TARGET target) override;
	// CLevel_Bern::Update_ValtanEntryModal(Level_Bern.cpp) → CNetworkManager::Send_RaidEntryRespond(NetworkManager_Party.cpp)
	bool Request_RaidEntryRespond(uint32_t clientSequence, uint32_t proposalId, bool accepted) override;
	// CLevel_KoukuSaydonArena::Update_GateProgress(Level_KoukuSaydonArena.cpp) → CNetworkManager::Send_GateProgressPropose(NetworkManager_Party.cpp)
	bool Request_GateProgressPropose(uint32_t clientSequence, LostArk::Shared::GATE_PROGRESS_KIND kind) override;
	// CLevel_KoukuSaydonArena::Update_GateProgress(Level_KoukuSaydonArena.cpp) → CNetworkManager::Send_GateProgressRespond(NetworkManager_Party.cpp)
	bool Request_GateProgressRespond(uint32_t clientSequence, uint32_t proposalId, bool accepted) override;
	// CLevel_KoukuSaydonArena::Update_GateProgress(Level_KoukuSaydonArena.cpp) → CNetworkManager::Try_Consume_GateProgressState(NetworkManager_Party.cpp)
	bool Consume_GateProgressState(LostArk::Shared::S2C_GATE_PROGRESS_STATE& outState) override;
	// CLevel_Bern::Update_ValtanEntryModal(Level_Bern.cpp) → CNetworkManager::Send_ColosseumQueueJoin(NetworkManager_Party.cpp)
	bool Request_ColosseumQueueJoin(uint32_t clientSequence, const string& npcPlacementId) override;
	// CLevel_Bern::Update_ValtanEntryModal(Level_Bern.cpp) → CNetworkManager::Send_ColosseumQueueLeave(NetworkManager_Party.cpp)
	bool Request_ColosseumQueueLeave(uint32_t clientSequence) override;
	// CPartyInteractionView::Update_ContextMenuInput(PartyInteractionView.cpp) → CNetworkManager::Send_ColosseumRecruit(NetworkManager_Party.cpp)
	bool Request_ColosseumRecruit(
		uint32_t clientSequence, uint64_t matchId, LostArk::Shared::NET_ENTITY_ID mercenaryNetEntityId) override;
	// CLevel_Bern::Poll_ColosseumQueueState(Level_Bern.cpp) → CNetworkManager::Try_Consume_ColosseumQueueState(NetworkManager_Party.cpp)
	bool Consume_ColosseumQueueState(LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE& outState) override;
	// CLevel_Development::Update_ColosseumMatch(Level_Development.cpp) → CNetworkManager::Send_ColosseumLoadReady(NetworkManager_Party.cpp)
	bool Request_ColosseumLoadReady(uint64_t matchId) override;
	// CLevel_Development::Update_ColosseumMatch(Level_Development.cpp) → CNetworkManager::Send_ColosseumReturn(NetworkManager_Party.cpp)
	bool Request_ColosseumReturn(uint64_t matchId) override;
	// CLevel_KoukuSaydonArena::Update_GateProgress(Level_KoukuSaydonArena.cpp) → CNetworkManager::Try_Consume_RaidMvpResult(NetworkManager_Party.cpp)
	bool Consume_RaidMvpResult(LostArk::Shared::S2C_RAID_MVP_RESULT& outResult) override;
	// CLevel_KoukuSaydonArena::Update_GateProgress(Level_KoukuSaydonArena.cpp) → CNetworkManager::Send_ReturnToBern(NetworkManager_Party.cpp)
	bool Request_ReturnToBern(uint32_t clientSequence) override;
	// CPartyInteractionView::Update_ContextMenuInput(PartyInteractionView.cpp) → CNetworkManager::Send_GuideControl(NetworkManager_Party.cpp)
	bool Request_GuideControl(const LostArk::Shared::C2S_GUIDE_CONTROL& request) override;
	// CPartyInteractionView::Update_ContextMenuInput(PartyInteractionView.cpp) → CNetworkManager::Send_PartyInvite(NetworkManager_Party.cpp)
	bool Request_PartyInvite(uint32_t clientSequence, LostArk::Shared::NET_ENTITY_ID targetNetEntityId) override;
	// CPartyInteractionView::Update_InviteInput(PartyInteractionView.cpp) → CNetworkManager::Send_PartyInviteRespond(NetworkManager_Party.cpp)
	bool Request_PartyInviteRespond(
		uint32_t clientSequence, LostArk::Shared::NET_ENTITY_ID fromNetEntityId, bool accepted) override;
	// CChatWindowView::Update(ChatWindowView.cpp) → CNetworkManager::Send_Chat(NetworkManager_Party.cpp)
	bool Request_SendChat(const string& text) override;

private:
	static std::atomic_uint32_t s_iLiveInstanceCount;

public:
	// 레벨 진입 때 생성되며 컨트롤러·UI가 같은 명령 경계를 공유한다.
	CNetworkPlayerCommandSink();
	// 레벨이 만든 인스턴스의 수명을 추적하므로 복사 생성·대입을 막고 원래 객체의 참조를 공유한다.
	CNetworkPlayerCommandSink(const CNetworkPlayerCommandSink&) = delete;
	// 마지막 소유 참조가 놓이면 이 구현의 생존 수를 감소시킨다.
	~CNetworkPlayerCommandSink() override;
};

NS_END
