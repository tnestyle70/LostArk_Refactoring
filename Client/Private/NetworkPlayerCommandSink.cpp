#include "NetworkPlayerCommandSink.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "NetworkManager.h"

NS_BEGIN(Client)
// NetworkManager_Inventory.cpp에서 C2S_SET_EQUIPMENT 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_SetEquipment(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_SetEquipment(
	uint32_t sequence, LostArk::Shared::EQUIPMENT_SLOT slot, bool equip, const string& itemId)
{
	return CNetworkManager::Get().Send_SetEquipment(sequence, slot, equip, itemId);
}

// NetworkManager_Inventory.cpp에서 C2S_REPAIR_EQUIPMENT 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_RepairEquipment(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_RepairEquipment(uint32_t sequence, bool allSlots)
{
	return CNetworkManager::Get().Send_RepairEquipment(sequence, allSlots);
}

// NetworkManager_Inventory.cpp에서 C2S_BUY_ITEMS 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_BuyItems(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_BuyItems(
	uint32_t sequence, const string& npcId, const vector<LostArk::Shared::SHOP_BASKET_ENTRY>& basket)
{
	return CNetworkManager::Get().Send_BuyItems(sequence, npcId, basket);
}

// NetworkManager_Inventory.cpp에서 C2S_UPGRADE_EQUIPMENT 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_UpgradeEquipment(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_UpgradeEquipment(const LostArk::Shared::C2S_UPGRADE_EQUIPMENT& request)
{
	return CNetworkManager::Get().Send_UpgradeEquipment(request);
}

// NetworkManager_Inventory.cpp에서 C2S_CAPTURE_CHARACTER 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_CaptureCharacter(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_CaptureCharacter(const uint32_t requestSequence)
{
	return CNetworkManager::Get().Send_CaptureCharacter(requestSequence);
}

// NetworkManager_Inventory.cpp에서 C2S_RESTORE_CHARACTER 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_RestoreCharacter(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_RestoreCharacter(const LostArk::Shared::C2S_RESTORE_CHARACTER& request)
{
	return CNetworkManager::Get().Send_RestoreCharacter(
		request.iRequestSequence,
		request.Items,
		request.iSilver,
		request.iGold,
		request.iHonorTitleId);
}

// NetworkManager_Inventory.cpp에서 C2S_USE_ITEM 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_UseItem(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_UseItem(const LostArk::Shared::C2S_USE_ITEM& request)
{
	return CNetworkManager::Get().Send_UseItem(request);
}

// NetworkManager_Inventory.cpp에서 C2S_DEBUG_GIVE_ITEM 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugGiveItem(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_DebugGiveItem(const LostArk::Shared::C2S_DEBUG_GIVE_ITEM& request)
{
	return CNetworkManager::Get().Send_DebugGiveItem(request.iRequestSequence, request.strItemId, request.iQuantity);
}

// NetworkManager_Boss.cpp에서 C2S_DEBUG_KILL_GATE_BOSSES 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugKillGateBosses(GameRoom_GateProgress.cpp)
bool CNetworkPlayerCommandSink::Request_DebugKillGateBosses(const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES& request)
{
	return CNetworkManager::Get().Send_DebugKillGateBosses(request);
}

// NetworkManager_Boss.cpp의 m_DebugKillGateBossesResults에서 S2C_DEBUG_KILL_GATE_BOSSES_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_DebugKillGateBossesResult(
	LostArk::Shared::S2C_DEBUG_KILL_GATE_BOSSES_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_DebugKillGateBossesResult(result);
}

// NetworkManager_DevTool.cpp에서 C2S_MAHARAKA_AI_TUNING 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_MaharakaAITuning(GameRoom_MaharakaAI.cpp)
bool CNetworkPlayerCommandSink::Request_MaharakaAITuning(const LostArk::Shared::C2S_MAHARAKA_AI_TUNING& request)
{
	return CNetworkManager::Get().Send_MaharakaAITuning(request);
}

// NetworkManager_DevTool.cpp의 m_MaharakaAITuningResults에서 S2C_MAHARAKA_AI_TUNING 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_MaharakaAITuning(LostArk::Shared::S2C_MAHARAKA_AI_TUNING& result)
{
	return CNetworkManager::Get().Try_Consume_MaharakaAITuning(result);
}

// NetworkManager_DevTool.cpp에서 C2S_DEBUG_WORLD_PLAYBACK 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugWorldPlayback(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_DebugWorldPlayback(const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request)
{
	return CNetworkManager::Get().Send_DebugWorldPlayback(request);
}

// NetworkManager_DevTool.cpp의 m_DebugWorldPlaybackResults에서 S2C_DEBUG_WORLD_PLAYBACK_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_DebugWorldPlaybackResult(
	LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_DebugWorldPlaybackResult(result);
}
NS_END

std::atomic_uint32_t Client::CNetworkPlayerCommandSink::s_iLiveInstanceCount = 0u;

NS_BEGIN(Client)
// 수명 검사에서 현재 살아 있는 네트워크 명령 수신자의 수를 읽는다.
uint32_t CNetworkPlayerCommandSink::Get_LiveInstanceCount()
{
	return s_iLiveInstanceCount.load();
}

// NetworkManager_DevTool.cpp에서 C2S_DEBUG_TELEPORT_TO_POSITION 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugTeleportToPosition(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugTeleportToPosition(
	const uint32_t requestSequence, const float pickedX, const float pickedY, const float pickedZ)
{
	return CNetworkManager::Get().Send_DebugTeleportToPosition(requestSequence, pickedX, pickedY, pickedZ);
}

// NetworkManager_DevTool.cpp에서 C2S_DEBUG_TELEPORT_TO_PLACEMENT 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugTeleportToPlacement(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugReturnToKoukuStart(const uint32_t requestSequence)
{
	return CNetworkManager::Get().Send_DebugTeleportToPlacement(requestSequence, "player.spawn.kouku.party01");
}

// NetworkManager_DevTool.cpp의 m_DebugTeleportResults에서 S2C_DEBUG_TELEPORT_TO_POSITION_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_DebugTeleportResult(
	LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_DebugTeleportResult(result);
}

// NetworkManager_Boss.cpp에서 C2S_DEBUG_MARIO_JUMP 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugMarioJump(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugMarioJump(
	const uint32_t clientSequence, const LostArk::Shared::MARIO_DIRECTION direction)
{
	return CNetworkManager::Get().Send_DebugMarioJump(clientSequence, direction);
}

// NetworkManager_Boss.cpp에서 C2S_MARIO_RETURN 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_MarioReturn(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_MarioReturn(const uint32_t clientSequence)
{
	return CNetworkManager::Get().Send_MarioReturn(clientSequence);
}

// NetworkManager_Boss.cpp의 m_MarioReturnResults에서 S2C_MARIO_RETURN_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_MarioReturnResult(LostArk::Shared::S2C_MARIO_RETURN_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_MarioReturnResult(result);
}

// NetworkManager_Boss.cpp에서 C2S_MARIO_MOVE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_MarioMove(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_MarioMove(
	const uint32_t clientSequence, const LostArk::Shared::MARIO_DIRECTION direction)
{
	return CNetworkManager::Get().Send_MarioMove(clientSequence, direction);
}

// NetworkManager_Boss.cpp의 m_DebugMarioJumpResults에서 S2C_DEBUG_MARIO_JUMP_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_DebugMarioJumpResult(LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_DebugMarioJumpResult(result);
}

// NetworkManager_Boss.cpp에서 C2S_DEBUG_SET_MADNESS_FORM 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugSetMadnessForm(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugMadnessForm(
	const uint32_t requestSequence, const LostArk::Shared::PLAYER_MADNESS_FORM form)
{
	return CNetworkManager::Get().Send_DebugSetMadnessForm(requestSequence, form);
}

// NetworkManager_Boss.cpp의 m_DebugMadnessFormResults에서 S2C_DEBUG_SET_MADNESS_FORM_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_DebugMadnessFormResult(
	LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_DebugMadnessFormResult(result);
}

// NetworkManager_Player.cpp에서 C2S_SET_VEHICLE_RIDING 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_SetVehicleRiding(GameRoom_VehicleRiding.cpp)
bool CNetworkPlayerCommandSink::Request_SetVehicleRiding(
	const uint32_t requestSequence, const LostArk::Shared::VEHICLE_ID vehicleId)
{
	return CNetworkManager::Get().Send_SetVehicleRiding(requestSequence, vehicleId);
}

// NetworkManager_Player.cpp의 m_VehicleRidingResults에서 S2C_SET_VEHICLE_RIDING_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_VehicleRidingResult(LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_VehicleRidingResult(result);
}

// NetworkManager_Inventory.cpp에서 C2S_SET_HONOR_TITLE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_SetHonorTitle(GameRoom_HonorTitle.cpp)
bool CNetworkPlayerCommandSink::Request_SetHonorTitle(
	const uint32_t requestSequence, const LostArk::Shared::HONOR_TITLE_ID titleId)
{
	return CNetworkManager::Get().Send_SetHonorTitle(requestSequence, titleId);
}

// NetworkManager_Inventory.cpp의 m_HonorTitleResults에서 S2C_SET_HONOR_TITLE_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_HonorTitleResult(LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_HonorTitleResult(result);
}

// NetworkManager_Player.cpp에서 C2S_INTERACTION_SLOT 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_InteractionSlot(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_InteractionSlot(uint32_t sequence, LostArk::Shared::INTERACTION_SLOT slot)
{
	return CNetworkManager::Get().Send_InteractionSlot(sequence, slot);
}

// NetworkManager_Boss.cpp에서 C2S_DEBUG_BINGO_FILL 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugBingoFill(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugBingoFill(uint32_t sequence, uint32_t cellMask, bool reset)
{
	return CNetworkManager::Get().Send_DebugBingoFill(sequence, cellMask, reset);
}

// NetworkManager_Boss.cpp에서 C2S_DEBUG_BINGO_BOMB 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugBingoBomb(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugBingoBomb(uint32_t sequence)
{
	return CNetworkManager::Get().Send_DebugBingoBomb(sequence);
}

// NetworkManager_Boss.cpp에서 C2S_DEBUG_BINGO_HAMMER 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugBingoHammer(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugBingoHammer(uint32_t sequence)
{
	return CNetworkManager::Get().Send_DebugBingoHammer(sequence);
}

// NetworkManager_DevTool.cpp에서 C2S_DEBUG_RESUMMON_WAVE_MONSTERS 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugResummonWaveMonsters(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_DebugResummonWaveMonsters(
	uint32_t sequence, LostArk::Shared::WAVE_MONSTER_BUTTON button)
{
	return CNetworkManager::Get().Send_DebugResummonWaveMonsters(sequence, button);
}

// NetworkManager_Boss.cpp에서 C2S_DEBUG_SET_KOUKU_HUD_MODE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugSetKoukuHudMode(GameRoom_KoukuPlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugKoukuHudMode(uint32_t sequence, LostArk::Shared::KOUKU_HUD_MODE mode)
{
	return CNetworkManager::Get().Send_DebugKoukuHudMode(sequence, mode);
}

// NetworkManager_Boss.cpp의 m_DebugKoukuHudModeResults에서 S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_DebugKoukuHudModeResult(
	LostArk::Shared::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_DebugKoukuHudModeResult(result);
}

// NetworkManager_Player.cpp에서 C2S_MOVE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_Move(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_VehicleFlightInput(uint32_t sequence, float x, float z, float vertical)
{
	return CNetworkManager::Get().Send_VehicleFlightInput(sequence, x, z, vertical);
}

// NetworkManager_Party.cpp에서 C2S_ROOM_PING 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_RoomPing(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_RoomPing(uint32_t sequence, float x, float y, float z)
{
	return CNetworkManager::Get().Send_RoomPing(sequence, x, y, z);
}

// NetworkManager_Party.cpp의 m_RoomPings에서 S2C_ROOM_PING 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_RoomPing(LostArk::Shared::S2C_ROOM_PING& ping)
{
	return CNetworkManager::Get().Try_Consume_RoomPing(ping);
}

// NetworkManager_Player.cpp에서 C2S_MOVE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_Move(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_MoveGoal(uint32_t clientSequence, float goalX, float goalZ)
{
	return CNetworkManager::Get().Send_MoveGoal(clientSequence, goalX, goalZ);
}

// NetworkManager_Player.cpp에서 C2S_USE_SKILL 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_UseSkill(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_UseSkill(
	uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float aimX, float aimZ)
{
	return CNetworkManager::Get().Send_UseSkill(clientSequence, skillId, aimX, aimZ);
}

// NetworkManager_Player.cpp에서 C2S_USE_SKILL 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_UseSkill(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_UseGroundTargetSkill(
	uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float targetX, float targetZ)
{
	return CNetworkManager::Get().Send_UseGroundTargetSkill(clientSequence, skillId, targetX, targetZ);
}

// NetworkManager_Player.cpp에서 C2S_RELEASE_SKILL 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ReleaseSkill(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_ReleaseSkill(uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId)
{
	return CNetworkManager::Get().Send_ReleaseSkill(clientSequence, skillId);
}

// NetworkManager_Player.cpp에서 C2S_UPDATE_SKILL_AIM 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_UpdateSkillAim(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_SkillAim(
	uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float aimX, float aimZ)
{
	return CNetworkManager::Get().Send_SkillAim(clientSequence, skillId, aimX, aimZ);
}

// NetworkManager_Player.cpp에서 C2S_INTERACT_TRIGGER 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_InteractTrigger(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_InteractTrigger(const uint32_t clientSequence, const string& triggerPlacementId)
{
	return CNetworkManager::Get().Send_InteractTrigger(clientSequence, triggerPlacementId);
}

// NetworkManager_Player.cpp에서 C2S_REVIVE_PLAYER 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_RevivePlayer(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_RevivePlayer(const uint32_t clientSequence)
{
	return CNetworkManager::Get().Send_RevivePlayer(clientSequence);
}

NS_END

#ifdef _DEBUG
NS_BEGIN(Client)

// NetworkManager_DevTool.cpp에서 C2S_DEBUG_KILL_SELF 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugKillSelf(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugKillSelf(const uint32_t clientSequence)
{
	return CNetworkManager::Get().Send_DebugKillSelf(clientSequence);
}

NS_END
#endif

NS_BEGIN(Client)
// NetworkManager_DevTool.cpp에서 연결을 확인한 뒤 페이지 조회를 예약한다. 반환값은 예약 성공 여부이며 첫 페이지 전송은 후속 갱신에서 진행한다.
bool CNetworkPlayerCommandSink::Request_BalanceRefresh()
{
	return CNetworkManager::Get().Request_BalanceRefresh();
}

// NetworkManager_DevTool.cpp에서 C2S_BALANCE_PATCH로 직렬화해 보낸다. 서버의 수치 변경 완료 여부는 수신 결과로 확인한다.
bool CNetworkPlayerCommandSink::Request_BalancePatch(const LostArk::Shared::C2S_BALANCE_PATCH& request)
{
	return CNetworkManager::Get().Send_BalancePatch(request);
}

// NetworkManager_DevTool.cpp의 m_BalanceResults에서 S2C_BALANCE_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_BalanceResult(LostArk::Shared::S2C_BALANCE_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_BalanceResult(result);
}

// NetworkManager_DevTool.cpp에서 새 revision이 있는 경우에만 두 출력 인자를 바꾼다. 조회한 수치 표는 네트워크 관리자에도 유지된다.
bool CNetworkPlayerCommandSink::Copy_BalanceSnapshot(
	LostArk::Shared::GameplayDataRevision& revision, vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>& entries) const
{
	return CNetworkManager::Get().Copy_BalanceSnapshot(revision, entries);
}

// NetworkManager_DevTool.cpp에서 C2S_SET_COOLDOWN_MODE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_SetCooldownMode(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_SetCooldownMode(const LostArk::Shared::C2S_SET_COOLDOWN_MODE& request)
{
	return CNetworkManager::Get().Send_SetCooldownMode(request);
}

// NetworkManager_DevTool.cpp의 m_SetCooldownModeResults에서 S2C_SET_COOLDOWN_MODE_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_SetCooldownModeResult(LostArk::Shared::S2C_SET_COOLDOWN_MODE_RESULT& result)
{
	return CNetworkManager::Get().Try_Consume_SetCooldownModeResult(result);
}

// NetworkManager_Boss.cpp에서 C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_KoukuRaidRequest(GameRoom_KoukuRaidFlow.cpp)
bool CNetworkPlayerCommandSink::Request_KoukuRaid(const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request)
{
	return CNetworkManager::Get().Send_KoukuRaid(request);
}

// NetworkManager_Player.cpp에서 C2S_USE_ESTHER_SKILL 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_UseEstherSkill(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_EstherSkill(
	const uint32_t clientSequence, const uint8_t slotIndex, const float aimX, const float aimZ)
{
	return CNetworkManager::Get().Send_EstherSkill(clientSequence, slotIndex, aimX, aimZ);
}

// NetworkManager_DevTool.cpp에서 C2S_DEBUG_USE_ESTHER 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_DebugUseEsther(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_DebugUseEsther(
	const uint32_t requestSequence, const LostArk::Shared::ESTHER_ID esther, const float aimX, const float aimZ)
{
	return CNetworkManager::Get().Send_DebugUseEsther(requestSequence, esther, aimX, aimZ);
}

// NetworkManager_Player.cpp에서 C2S_USE_SQUAREHOLE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_UseSquareHole(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_UseSquareHole(const uint32_t clientSequence, const uint16_t holeId)
{
	return CNetworkManager::Get().Send_UseSquareHole(clientSequence, holeId);
}

// NetworkManager_Player.cpp에서 C2S_CHANGE_CHARACTER_CLASS 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ChangeCharacterClass(GameRoom_PlayerCommands.cpp)
bool CNetworkPlayerCommandSink::Request_ChangeCharacterClass(
	const uint32_t clientSequence, const CHARACTER_CLASS_ID characterClass)
{
	return CNetworkManager::Get().Send_ChangeCharacterClass(clientSequence, characterClass);
}

// NetworkManager_Party.cpp에서 C2S_CONFIRM_NPC_ENTRY 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ConfirmNpcEntry(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_ConfirmNpcEntry(const uint32_t clientSequence, const string& npcPlacementId)
{
	return CNetworkManager::Get().Send_ConfirmNpcEntry(clientSequence, npcPlacementId);
}

// NetworkManager_Party.cpp에서 C2S_RAID_ENTRY_PROPOSE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_RaidEntryPropose(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_RaidEntryPropose(
	const uint32_t clientSequence, const string& npcPlacementId, const LostArk::Shared::RAID_ENTRY_TARGET target)
{
	return CNetworkManager::Get().Send_RaidEntryPropose(clientSequence, npcPlacementId, target);
}

// NetworkManager_Party.cpp에서 C2S_RAID_ENTRY_RESPOND 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_RaidEntryRespond(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_RaidEntryRespond(
	const uint32_t clientSequence, const uint32_t proposalId, const bool accepted)
{
	return CNetworkManager::Get().Send_RaidEntryRespond(clientSequence, proposalId, accepted);
}

// NetworkManager_Party.cpp에서 C2S_GATE_PROGRESS_PROPOSE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_GateProgressPropose(GameRoom_GateProgress.cpp)
bool CNetworkPlayerCommandSink::Request_GateProgressPropose(
	const uint32_t clientSequence, const LostArk::Shared::GATE_PROGRESS_KIND kind)
{
	return CNetworkManager::Get().Send_GateProgressPropose(clientSequence, kind);
}

// NetworkManager_Party.cpp에서 C2S_GATE_PROGRESS_RESPOND 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_GateProgressRespond(GameRoom_GateProgress.cpp)
bool CNetworkPlayerCommandSink::Request_GateProgressRespond(
	const uint32_t clientSequence, const uint32_t proposalId, const bool accepted)
{
	return CNetworkManager::Get().Send_GateProgressRespond(clientSequence, proposalId, accepted);
}

// NetworkManager_Party.cpp의 m_GateProgressStates에서 S2C_GATE_PROGRESS_STATE 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_GateProgressState(LostArk::Shared::S2C_GATE_PROGRESS_STATE& outState)
{
	return CNetworkManager::Get().Try_Consume_GateProgressState(outState);
}

// NetworkManager_Party.cpp에서 C2S_COLOSSEUM_QUEUE_JOIN 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ColosseumQueueJoin(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_ColosseumQueueJoin(const uint32_t clientSequence, const string& npcPlacementId)
{
	return CNetworkManager::Get().Send_ColosseumQueueJoin(clientSequence, npcPlacementId);
}

// NetworkManager_Party.cpp에서 C2S_COLOSSEUM_QUEUE_LEAVE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ColosseumQueueLeave(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_ColosseumQueueLeave(const uint32_t clientSequence)
{
	return CNetworkManager::Get().Send_ColosseumQueueLeave(clientSequence);
}

// NetworkManager_Party.cpp에서 C2S_COLOSSEUM_RECRUIT 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ColosseumRecruit(GameRoom_Colosseum.cpp)
bool CNetworkPlayerCommandSink::Request_ColosseumRecruit(
	const uint32_t clientSequence, const uint64_t matchId, const LostArk::Shared::NET_ENTITY_ID mercenaryNetEntityId)
{
	return CNetworkManager::Get().Send_ColosseumRecruit(clientSequence, matchId, mercenaryNetEntityId);
}

// NetworkManager_Party.cpp의 m_ColosseumQueueStates에서 S2C_COLOSSEUM_QUEUE_STATE 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_ColosseumQueueState(LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE& outState)
{
	return CNetworkManager::Get().Try_Consume_ColosseumQueueState(outState);
}

// NetworkManager_Party.cpp에서 C2S_COLOSSEUM_LOAD_READY 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ColosseumLoadReady(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_ColosseumLoadReady(const uint64_t matchId)
{
	return CNetworkManager::Get().Send_ColosseumLoadReady(matchId);
}

// NetworkManager_Party.cpp에서 C2S_COLOSSEUM_RETURN 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ColosseumReturn(GameRoom_Inventory.cpp)
bool CNetworkPlayerCommandSink::Request_ColosseumReturn(const uint64_t matchId)
{
	return CNetworkManager::Get().Send_ColosseumReturn(matchId);
}

// NetworkManager_Party.cpp의 m_RaidMvpResults에서 S2C_RAID_MVP_RESULT 한 건을 꺼낸다. 비어 있으면 출력 인자를 유지하고 false를 반환한다.
bool CNetworkPlayerCommandSink::Consume_RaidMvpResult(LostArk::Shared::S2C_RAID_MVP_RESULT& outResult)
{
	return CNetworkManager::Get().Try_Consume_RaidMvpResult(outResult);
}

// NetworkManager_Party.cpp에서 C2S_RETURN_TO_BERN 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_ReturnToBern(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_ReturnToBern(const uint32_t clientSequence)
{
	return CNetworkManager::Get().Send_ReturnToBern(clientSequence);
}

// NetworkManager_Party.cpp에서 C2S_GUIDE_CONTROL 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_GuideControl(GameRoom_Guide.cpp)
bool CNetworkPlayerCommandSink::Request_GuideControl(const LostArk::Shared::C2S_GUIDE_CONTROL& request)
{
	return CNetworkManager::Get().Send_GuideControl(request);
}

// NetworkManager_Party.cpp에서 C2S_PARTY_INVITE 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_PartyInvite(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_PartyInvite(
	const uint32_t clientSequence, const LostArk::Shared::NET_ENTITY_ID targetNetEntityId)
{
	return CNetworkManager::Get().Send_PartyInvite(clientSequence, targetNetEntityId);
}

// NetworkManager_Party.cpp에서 C2S_PARTY_INVITE_RESPOND 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_PartyInviteRespond(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_PartyInviteRespond(
	const uint32_t clientSequence, const LostArk::Shared::NET_ENTITY_ID fromNetEntityId, const bool accepted)
{
	return CNetworkManager::Get().Send_PartyInviteRespond(clientSequence, fromNetEntityId, accepted);
}

// NetworkManager_Party.cpp에서 C2S_CHAT 메시지를 보낸다. 처리 위치 · CGameRoom::Handle_Chat(GameRoom_PartyWorld.cpp)
bool CNetworkPlayerCommandSink::Request_SendChat(const string& text)
{
	return CNetworkManager::Get().Send_Chat(text);
}
// Level_CharacterSelect.cpp 등에서 레벨 명령 수신자를 만들 때 생존 수를 기록한다.
CNetworkPlayerCommandSink::CNetworkPlayerCommandSink()
{
	++s_iLiveInstanceCount;
}
// 마지막 소유 참조가 해제되어 수신자가 사라질 때 생성 시 증가한 수를 되돌린다.
CNetworkPlayerCommandSink::~CNetworkPlayerCommandSink()
{
	--s_iLiveInstanceCount;
}
NS_END
