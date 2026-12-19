#pragma once

#include "Client_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

// 레벨이 연결한 입력 수신 경계다. 컨트롤러·제품 UI·도구가 입력을 보내고 서버에서 도착한 결과를 이 경계로 읽는다.
// 네트워크 구현의 Request 성공은 송신 또는 조회 예약 성공을 뜻한다. 서버의 승인과 상태 변경은 응답·스냅샷에서 확인한다.
// 기본 구현이 false인 명령·조회는 해당 수신자가 지원해야 사용할 수 있다. 순수 가상 함수는 각 구현이 제공한다.
class IPlayerCommandSink
{
public:
	// 레벨이나 컨트롤러가 인터페이스로 보유한 마지막 참조를 해제하면 구체 수신자의 자원이 먼저 정리된다.
	virtual ~IPlayerCommandSink() = default;
	// 아이템 UI가 배정한 요청 순번을 그대로 전달한다. 미지원 수신자는 서버 상태를 바꾸지 않고 실패를 돌려준다.
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Request_Equipment
	// equip이 장착·해제를 고르고 slot과 itemId가 대상을 정한다. 인벤토리 창은 서버의 소지품 스냅샷으로 장착 결과를 확인한다.
	virtual bool Request_SetEquipment(uint32_t, LostArk::Shared::EQUIPMENT_SLOT, bool, const string&)
	{
		return false;
	}
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Request_Repair
	// allSlots가 꺼지면 착용 중인 장비만, 켜지면 가방의 손상 장비까지 수리를 요청한다. 비용 차감과 내구도 회복은 방이 처리한다.
	virtual bool Request_RepairEquipment(uint32_t, bool)
	{
		return false;
	}
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Request_Purchase
	// npcId로 실제 상인 배치를 지정하고 basket에 품목과 수량을 담는다. 서버가 거래를 판정할 때까지 Client가 소지품을 미리 바꾸지 않는다.
	virtual bool Request_BuyItems(uint32_t, const string&, const vector<LostArk::Shared::SHOP_BASKET_ENTRY>&)
	{
		return false;
	}
	// 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update_ItemUpgradeReforgeButton
	// 아이템 ID·장착 슬롯·예상 강화 단계로 대상을 지정한다. 이전 단계와 일치하는지 서버가 확인한다.
	virtual bool Request_UpgradeEquipment(const LostArk::Shared::C2S_UPGRADE_EQUIPMENT&)
	{
		return false;
	}
	// 호출 위치 · CLevelTransitionService::Return_ToCharacterSelect(LevelTransitionService.cpp)
	// 캐릭터 선택으로 복귀하기 전, 현재 캐릭터의 서버 소지품·재화·칭호를 요청한다. 같은 순번의 캡처 응답을 받아야 로스터에 보관할 수 있다.
	virtual bool Request_CaptureCharacter(uint32_t)
	{
		return false;
	}
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Try_Send_CharacterRestore
	// 베른 입장 뒤 슬롯에 저장한 소지품·실링·골드·칭호를 서버에 제출한다. 해당 순번의 복원 응답이 돌아와야 전환이 끝난다.
	virtual bool Request_RestoreCharacter(const LostArk::Shared::C2S_RESTORE_CHARACTER&)
	{
		return false;
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Request_UseItem
	// 아이템 ID와 선택한 지면 좌표 또는 대상 엔티티를 넘긴다. 서버가 실제 소지 수량과 사용 조건을 판정한다.
	virtual bool Request_UseItem(const LostArk::Shared::C2S_USE_ITEM&)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugGiveItem
	// 도구에서 지정한 아이템 ID와 지급 수량을 방에 제출한다. 서버가 처리한 뒤 소지품 스냅샷에 결과가 반영된다.
	virtual bool Request_DebugGiveItem(const LostArk::Shared::C2S_DEBUG_GIVE_ITEM&)
	{
		return false;
	}
	// 호출 위치 · CBalanceTestPanel::Reload(BalanceTestPanel.cpp)
	// 연결되어 있으면 네트워크 관리자의 조회 예약을 세운다. 이후 페이지별로 읽은 서버 정본의 수치가 모두 준비되어야 조회 화면이 갱신된다.
	virtual bool Request_BalanceRefresh()
	{
		return false;
	}
	// 호출 위치 · CBalanceTestPanel::Save_AndApply(BalanceTestPanel.cpp)
	// 기준 revision과 수정할 수치 항목들을 서버에 제출한다. 저장·확정은 서버가 맡고 도구는 그 결과를 수신한다.
	virtual bool Request_BalancePatch(const LostArk::Shared::C2S_BALANCE_PATCH&)
	{
		return false;
	}
	// 호출 위치 · CBalanceTestPanel::Update(BalanceTestPanel.cpp)
	// 수치 변경 요청에 대한 서버 판정을 FIFO에서 한 건 꺼내 도구에 돌려준다.
	virtual bool Consume_BalanceResult(LostArk::Shared::S2C_BALANCE_RESULT&)
	{
		return false;
	}
	// 호출 위치 · CBalanceTestPanel::Update(BalanceTestPanel.cpp)
	// 호출자가 보관한 revision과 서버에서 완성한 최신값이 다를 때만 revision과 전체 entries를 함께 복사한다.
	virtual bool Copy_BalanceSnapshot(
		LostArk::Shared::GameplayDataRevision&, vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>&) const
	{
		return false;
	}

	// 호출 위치 · CBalanceTestPanel::Render_KillBossControl(BalanceTestPanel.cpp)
	// 현재 관문의 보스 처치 시험을 요청한다. 월드와 예상 보스 원형을 서버 쪽 보스와 대조한다.
	virtual bool Request_DebugKillGateBosses(const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES&)
	{
		return false;
	}
	// 호출 위치 · CBalanceTestPanel::Render_CooldownControl(BalanceTestPanel.cpp)
	// 디버그 재사용 시간 모드와 대상 월드를 지정한다. 방에서 적용을 판정한 뒤 같은 요청 순번으로 돌려준다.
	virtual bool Request_SetCooldownMode(const LostArk::Shared::C2S_SET_COOLDOWN_MODE&)
	{
		return false;
	}
	// 호출 위치 · CBalanceTestPanel::Render_KillBossControl(BalanceTestPanel.cpp)
	// 도구가 처리 결과와 실제 처치된 보스 수를 꺼내 요청한 관문의 조작과 대응시킨다.
	virtual bool Consume_DebugKillGateBossesResult(LostArk::Shared::S2C_DEBUG_KILL_GATE_BOSSES_RESULT&)
	{
		return false;
	}
	// 호출 위치 · CBalanceTestPanel::Render_CooldownControl(BalanceTestPanel.cpp)
	// 밸런스 도구가 재사용 시간 모드 변경의 서버 판정·월드·요청 순번을 받아 대기 중인 설정과 대조한다.
	virtual bool Consume_SetCooldownModeResult(LostArk::Shared::S2C_SET_COOLDOWN_MODE_RESULT&)
	{
		return false;
	}
	// 대표 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Cancel
	// 쿠크 레이드 제어 동작과 대상 관문·실행 세대를 보낸다. 준비 완료·실패 통지도 같은 요청 형식으로 해당 실행을 지목한다.
	virtual bool Request_KoukuRaid(const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST&)
	{
		return false;
	}
	// 호출 위치 · CMaharakaAITool::Submit(MaharakaAITool.cpp)
	// 워터팡 AI의 조회·적용·저장을 요청한다. 변경에는 예상 revision을 함께 보내고 설정 파일 저장은 서버가 맡는다.
	virtual bool Request_MaharakaAITuning(const LostArk::Shared::C2S_MAHARAKA_AI_TUNING&)
	{
		return false;
	}
	// 호출 위치 · CMaharakaAITool::Update(MaharakaAITool.cpp)
	// AI 도구가 다음 설정 응답의 판정·설정값·상태 문구를 꺼낸다. 요청 순번과 실제 revision으로 편집본을 대조한다.
	virtual bool Consume_MaharakaAITuning(LostArk::Shared::S2C_MAHARAKA_AI_TUNING&)
	{
		return false;
	}
	// 대표 호출 위치 · SequencePlaybackSession.cpp의 CSequencePlaybackSession::Submit_ViewerRequest (반환값을 sent에 저장)
	// 도구가 월드·재생 동작·대상 ID를 전달한다. 실행을 제어할 때는 세대와 발생 ID를, 위치 지정 동작에는 월드 좌표를 사용한다.
	virtual bool Request_DebugWorldPlayback(const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK&)
	{
		return false;
	}
	// 대표 호출 위치 · SequencePlaybackSession.cpp의 CSequencePlaybackSession::Poll_Results
	// 도구가 월드 재생 요청의 순번·대상·서버 판정을 받아 보류 중이던 조작의 결과를 표시한다.
	virtual bool Consume_DebugWorldPlaybackResult(LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT&)
	{
		return false;
	}

	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update_DebugPlayerPlacement (pickedX에 picked.x 전달)
	// 화면에서 고른 월드 좌표 pickedX·pickedY·pickedZ로 이동을 요청한다. 서버가 위치와 이동 가능 여부를 확인한다.
	virtual bool Request_DebugTeleportToPosition(
		uint32_t requestSequence, float pickedX, float pickedY, float pickedZ) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugReturnToKoukuStart
	// 쿠크 아레나에 저작된 시작 배치 player.spawn.kouku.party01로 되돌아가도록 요청한다. 실제 위치는 서버가 그 ID로 찾는다.
	virtual bool Request_DebugReturnToKoukuStart(uint32_t)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_DebugPlayerPlacement
	// 좌표 이동 시험의 순번·판정과 서버가 회신한 위치를 한 건 꺼낸다.
	virtual bool Consume_DebugTeleportResult(LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& result) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_DebugMarioJump
	// 마리오 점프 의도와 방향을 서버로 보낸다. Debug가 붙은 기존 wire 이름을 사용하며 점프의 실제 판정은 방이 맡는다.
	virtual bool Request_DebugMarioJump(uint32_t, LostArk::Shared::MARIO_DIRECTION)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_DebugMarioJump
	// 방에서 처리한 마리오 점프 시험 결과를 꺼낸다. 입력 순번으로 어느 점프에 대한 응답인지 구분한다.
	virtual bool Consume_DebugMarioJumpResult(LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT&)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_MarioReturn
	// 현재 플레이어가 마리오 구역에서 복귀하도록 요청한다. 서버가 참가 상태를 판정하고 같은 입력 순번으로 결과를 보낸다.
	virtual bool Request_MarioReturn(uint32_t)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_MarioReturn
	// 마리오 복귀 입력에 대한 성공 또는 거부 사유를 순번과 함께 입력 처리기에 돌려준다.
	virtual bool Consume_MarioReturnResult(LostArk::Shared::S2C_MARIO_RETURN_RESULT&)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_MarioControls
	// direction으로 마리오 레인의 좌·우·정지를 구분한다. STOP을 받으면 서버의 레인 이동을 멈춘다.
	virtual bool Request_MarioMove(uint32_t, LostArk::Shared::MARIO_DIRECTION)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugMadnessForm
	// F1에서 지정한 광대·플레이어 형태를 요청한다. 서버가 변신 상태를 소유하고 월드 스냅샷으로 보인다.
	virtual bool Request_DebugMadnessForm(uint32_t requestSequence, LostArk::Shared::PLAYER_MADNESS_FORM form) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_DebugPlayerPlacement
	// 도구가 광기 변신의 승인 여부와 서버에서 실제 적용 중인 형태를 함께 확인한다.
	virtual bool Consume_DebugMadnessFormResult(LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT& result) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Send_VehicleRidingRequest
	// H 입력이 선택한 탈것 ID로 탑승을 요청한다. INVALID_VEHICLE_ID는 현재 탈것에서 내리라는 입력이다.
	virtual bool Request_SetVehicleRiding(uint32_t, LostArk::Shared::VEHICLE_ID)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_VehicleRiding
	// 탑승·하차 요청의 순번과 실제 활성 탈것 ID를 돌려받아 대기 중인 조작을 끝낸다.
	virtual bool Consume_VehicleRidingResult(LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT&)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_HonorTitle
	// 칭호창이 선택한 ID를 장착하도록 요청한다. INVALID_HONOR_TITLE_ID는 표시 중인 칭호를 해제한다.
	virtual bool Request_SetHonorTitle(uint32_t, LostArk::Shared::HONOR_TITLE_ID)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_HonorTitle
	// 승인 여부와 적용된 칭호 ID를 받아 방금 보낸 칭호 변경과 대조한다.
	virtual bool Consume_HonorTitleResult(LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT&)
	{
		return false;
	}

	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update (slot에 LostArk::Shared::INTERACTION_SLOT::W 전달)
	// 특수 상호작용에 누른 슬롯을 보낸다. 방이 해당 월드에서 플레이어의 현재 상태에 맞는 동작을 정한다.
	virtual bool Request_InteractionSlot(uint32_t sequence, LostArk::Shared::INTERACTION_SLOT slot) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugKoukuHudMode
	// 도구에서 고른 HUD 표시 모드를 요청한다. 해당 월드에서 실제 허용한 모드는 서버 응답으로 확인한다.
	virtual bool Request_DebugKoukuHudMode(uint32_t sequence, LostArk::Shared::KOUKU_HUD_MODE mode) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugBingoFill
	// cellMask로 시험할 칸을 지정하고 reset으로 보드 초기화를 요청한다. 처리한 보드는 월드 스냅샷으로 돌아온다.
	virtual bool Request_DebugBingoFill(uint32_t sequence, uint32_t cellMask, bool reset) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugBingoBomb
	// 빙고 폭탄 시연을 요청한다. 운반자 선정과 폭탄 시계는 서버가 소유해 입력에서 운반자를 지정하지 않는다.
	virtual bool Request_DebugBingoBomb(uint32_t sequence) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugBingoHammer
	// 빙고 망치 시연을 요청한다. 타격 위치와 단계 시각은 서버가 정해 월드 스냅샷으로 배포한다.
	virtual bool Request_DebugBingoHammer(uint32_t sequence) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugResummonWaveMonsters
	// F1의 Normal Monster 1/2 버튼만 보낸다. 서버가 버튼을 고정 스폰 그룹에 연결하고 생성 결과를 월드 상태로 복제한다.
	virtual bool Request_DebugResummonWaveMonsters(uint32_t sequence, LostArk::Shared::WAVE_MONSTER_BUTTON button) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_DebugPlayerPlacement
	// 요청한 HUD 모드의 처리 결과와 현재 활성 override를 꺼내 디버그 화면에 반영한다.
	virtual bool Consume_DebugKoukuHudModeResult(LostArk::Shared::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT& result) = 0;

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_VehicleFlightInput
	// 비행 중 수평 입력 x·z와 상승·하강 입력 vertical을 함께 보낸다. 같은 이동 메시지에서 VEHICLE_FLIGHT 의도를 표시한다.
	virtual bool Request_VehicleFlightInput(uint32_t, float, float, float)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// 월드 좌표 x·y·z에 찍은 핑을 입력 순번과 함께 보낸다. 서버가 방과 송신자를 확인해 같은 방에 전달한다.
	virtual bool Request_RoomPing(uint32_t, float, float, float)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// 같은 방에서 수신한 핑 한 건의 송신자와 월드 위치를 꺼내 화면에 표시한다.
	virtual bool Consume_RoomPing(LostArk::Shared::S2C_ROOM_PING&)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_MoveToPointResolved (goalX에 goal.x 전달)
	// 우클릭 이동의 월드 목적지 goalX·goalZ와 입력 순번을 보낸다. 서버 이동 시뮬레이션이 도착 경로와 실제 위치를 결정한다.
	virtual bool Request_MoveGoal(uint32_t clientSequence, float goalX, float goalZ) = 0;

	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update (aimX에 aim.x 전달)
	// skillId와 조준점 aimX·aimZ를 방향 조준 의도로 보낸다. 직업·재사용 시간 등 실제 발동 조건은 방이 확인한다.
	virtual bool Request_UseSkill(
		uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float aimX, float aimZ) = 0;

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update 내부 람다 (targetX에 target.x 전달)
	// 지면 선택이 확정된 뒤에만 스킬과 targetX·targetZ를 제출한다. 같은 스킬 패킷에 GROUND_POINT를 기록해 방향 조준과 구분한다.
	virtual bool Request_UseGroundTargetSkill(
		uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float targetX, float targetZ) = 0;

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// 누른 스킬의 skillId와 입력 순번으로 키 해제를 알린다. 서버가 진행 중인 해당 행동의 종료 입력을 처리한다.
	virtual bool Request_ReleaseSkill(uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId) = 0;

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update (aimX에 aim.x 전달)
	// 진행 중인 스킬의 skillId와 갱신한 조준점 aimX·aimZ를 보낸다. 새 스킬 사용 요청과 별도 메시지다.
	virtual bool Request_SkillAim(
		uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float aimX, float aimZ) = 0;
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Request_RevivePlayer
	// 입력 순번과 연결된 세션으로 부활을 요청한다. 현재 사망 상태와 부활 위치는 방이 판정한다.
	virtual bool Request_RevivePlayer(uint32_t clientSequence) = 0;
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update_DebugMarioJump
	// 현재 표시된 상호작용 박스의 배치 ID만 보낸다. 서버가 플레이어가 아직 박스 안에 있는지 다시 확인한다.
	virtual bool Request_InteractTrigger(uint32_t clientSequence, const string& triggerPlacementId) = 0;
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update_ContextMenuInput
	// 안내 NPC의 네트워크 ID와 시작·종료 동작을 보낸다. 서버가 안내 owner 세션과 NPC 상태를 관리한다.
	virtual bool Request_GuideControl(const LostArk::Shared::C2S_GUIDE_CONTROL&)
	{
		return false;
	}
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update_ContextMenuInput
	// 화면에서 우클릭한 같은 방 플레이어의 네트워크 ID를 보낸다. 파티와 초대 대기 상태는 서버가 소유한다.
	virtual bool Request_PartyInvite(uint32_t clientSequence, LostArk::Shared::NET_ENTITY_ID targetNetEntityId) = 0;
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update_InviteInput (fromNetEntityId에 m_PendingInvite.iFromNetEntityId 전달)
	// 초대한 플레이어의 네트워크 ID와 수락 여부로 대기 중인 초대에 답한다.
	virtual bool Request_PartyInviteRespond(
		uint32_t clientSequence, LostArk::Shared::NET_ENTITY_ID fromNetEntityId, bool accepted) = 0;
	// 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update
	// 같은 방에 보낼 본문을 넘긴다. 별도 요청 순번이나 승인 응답 없이 서버가 발신자를 포함한 방 참가자에게 S2C_CHAT을 중계한다.
	virtual bool Request_SendChat(const string& text) = 0;
#ifdef _DEBUG
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugKillSelf 내부 람다
	// 개발용 사망 시험을 현재 세션에 요청한다. 다른 플레이어를 지정할 대상 ID가 없다.
	virtual bool Request_DebugKillSelf(uint32_t clientSequence) = 0;
#endif
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update (aimX에 aim.x 전달)
	// 레이드 명단의 슬롯 번호(1~3)와 월드 조준점을 보낸다. 해당 슬롯의 에스더와 게이지 사용 조건은 서버가 정한다.
	virtual bool Request_EstherSkill(uint32_t clientSequence, uint8_t slotIndex, float aimX, float aimZ) = 0;
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_DebugUseEsther
	// F1 시험에서 명단 슬롯 대신 에스더 종류와 조준점을 직접 지정한다. 일반 게이지 소모 경로와 별도로 판정한다.
	virtual bool Request_DebugUseEsther(uint32_t, LostArk::Shared::ESTHER_ID, float, float)
	{
		return false;
	}
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_UseSquareHole
	// 월드맵에서 고른 스퀘어홀의 1부터 시작하는 행 번호를 보낸다. 연주 중 입력 제약과 이후 이동은 서버가 처리한다.
	virtual bool Request_UseSquareHole(uint32_t clientSequence, uint16_t holeId) = 0;
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Advance_ClassAssetPreparation
	// 캐릭터 선택에서 고른 직업 ID를 보낸다. 방이 현재 플레이어 상태를 새 직업으로 바꾸고 복제한 결과로 화면을 교체한다.
	virtual bool Request_ChangeCharacterClass(uint32_t clientSequence, CHARACTER_CLASS_ID characterClass) = 0;
	// 베른 안내 NPC의 배치 ID(npc.bern.beda.guide 또는 npc.bern.aylara)로 발탄 입장을 요청한다. 현재 파티 입장 제안은 별도 Request_RaidEntryPropose를 사용한다.
	virtual bool Request_ConfirmNpcEntry(uint32_t clientSequence, const string& npcPlacementId) = 0;
	// 파티 레이드 입장 투표 발의(리더/솔로). eTarget으로 발탄/쿠크를 고른다 -- NPC가
	// 아니라 UI 탭이 소유하며 Server가 이 값으로 target world를 결정한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryModal (target에 intent.eTarget 전달)
	// 목표 레이드와 베른 안내 NPC 배치를 지정해 입장을 제안한다. 파티원은 서버가 보낸 제안 ID로 응답한다.
	virtual bool Request_RaidEntryPropose(
		uint32_t clientSequence, const string& npcPlacementId, LostArk::Shared::RAID_ENTRY_TARGET target) = 0;
	// 투표 프롬프트에 대한 개별 수락/거절 응답. proposalId는 프롬프트가 준 값 그대로.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryModal (proposalId에 intent.iProposalId 전달)
	// 서버가 보낸 proposalId에 동의 여부를 회신한다. 서버가 아직 열린 같은 제안인지 확인해 표를 집계한다.
	virtual bool Request_RaidEntryRespond(uint32_t clientSequence, uint32_t proposalId, bool accepted) = 0;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress
	// 관문 클리어 뒤 파티장 또는 솔로 플레이어가 진행 동작 kind를 제안한다. 관문·투표 상태는 서버가 배포한다.
	virtual bool Request_GateProgressPropose(uint32_t, LostArk::Shared::GATE_PROGRESS_KIND)
	{
		return false;
	}
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress
	// 제안 ID와 찬반을 전달한다. 서버가 참가자의 표를 집계한 뒤 바뀐 관문 진행 상태를 보낸다.
	virtual bool Request_GateProgressRespond(uint32_t, uint32_t, bool)
	{
		return false;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_EntryAssembly
	// 현재 관문·클리어 마스크와 열린 제안의 투표 상태를 꺼내 발탄·쿠크 진행 UI에 전달한다.
	virtual bool Consume_GateProgressState(LostArk::Shared::S2C_GATE_PROGRESS_STATE&)
	{
		return false;
	}
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_GateProgress
	// 이번 관문의 참가자별 기여도 결산을 꺼낸다. 레이드 결과창이 서버가 확정한 값으로 MVP 화면을 구성한다.
	virtual bool Consume_RaidMvpResult(LostArk::Shared::S2C_RAID_MVP_RESULT&)
	{
		return false;
	}
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryModal
	// 베른의 콜로세움 NPC 배치를 지정해 매칭 대기열 참가를 요청한다.
	virtual bool Request_ColosseumQueueJoin(uint32_t, const string&)
	{
		return false;
	}
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ValtanEntryModal
	// 대기창에서 취소한 세션을 콜로세움 대기열에서 빼도록 요청한다.
	virtual bool Request_ColosseumQueueLeave(uint32_t)
	{
		return false;
	}
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update_ContextMenuInput
	// 현재 경기 ID와 고른 용병의 네트워크 ID를 보낸다. 서버가 경기와 대상의 영입 가능 여부를 확인한다.
	virtual bool Request_ColosseumRecruit(uint32_t, uint64_t, LostArk::Shared::NET_ENTITY_ID)
	{
		return false;
	}
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Poll_ColosseumQueueState
	// 대기 인원·필요 인원·마감 tick을 받아 베른의 대기창에 반영한다.
	virtual bool Consume_ColosseumQueueState(LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE&)
	{
		return false;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_ColosseumMatch
	// 로딩을 마친 경기 ID를 회신한다. 서버가 같은 경기의 참가자 준비 완료로 처리한다.
	virtual bool Request_ColosseumLoadReady(uint64_t)
	{
		return false;
	}
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_ColosseumMatch
	// 복귀할 경기 ID를 보낸다. 종료된 경기와 현재 세션을 대조한 뒤 서버가 전환을 처리한다.
	virtual bool Request_ColosseumReturn(uint64_t)
	{
		return false;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_EntryAssembly
	// 발탄·쿠크 클리어 뒤 돌아가기 입력을 제출한다. 서버가 관문 클리어 조건을 확인해 베른으로의 전환을 처리한다.
	virtual bool Request_ReturnToBern(uint32_t clientSequence) = 0;
};

NS_END
