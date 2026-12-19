#include <WinSock2.h>
#include "Network/PacketType.h"

#include "Client_StdDefines.h"
#include <dinput.h>
#include "imgui.h"
#include "PlayerController.h"
#include "CharacterSelectionState.h"
#include "ItemCatalog.h"
#include "ActorCatalog.h"
#include "Character.h"
#include "EffectFailureDiagnostic.h"
#include "CombatHUDViewModel.h"
#include "GameInstance.h"
#include "PlayerCommandSink.h"
#include "PlayerSkillCatalog.h"
#include "SkillGroundTargetPreview.h"
#include "ClickMoveEffect.h"
#include "Transform.h"
#include "UIInputRouter.h"
#include "UserSettingsDocument.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include <cstdio>

using namespace LostArk::Shared;

/* 시스템의 마우스 버튼 교환은 모든 게임플레이 이동·공격 입력이
	읽는 두 함수에서 적용한다. UI는 라우터가 실제 왼쪽 클릭을
	읽으므로 교환 설정과 독립적이다. */
// 대표 호출 위치 · CPlayerController::Update
static Engine::DIM Move_MouseButton()
{
	return Client::CUserSettings::Get().Is_MouseButtonSwapped() ? Engine::DIM::LB : Engine::DIM::RB;
}
// 대표 호출 위치 · CPlayerController::Update
// Client::CUserSettings::Get().Is_MouseButtonSwapped() 조건을 만족하는 경우 Engine::DIM::RB : Engine::DIM:를 반환한다. 그 밖에는 LB를 반환한다.
static Engine::DIM Attack_MouseButton()
{
	return Client::CUserSettings::Get().Is_MouseButtonSwapped() ? Engine::DIM::RB : Engine::DIM::LB;
}

/* 이 표는 직업과 무관하게 퀵슬롯의 물리 키만
	정한다. 슬롯 이름은 Data/Balance/PlayerSkills.json의
	직업별 inputSlot과
	일치해 데이터에 추가한 스킬을 바로

	연결한다. V와 ALT_V는 DIK_V를
	공유하므로 보조키에 따라 하나만 허용한다. */
// PlayerController.cpp의 CPlayerController::Poll_SkillSlots에서 byKeyCode 값을 읽는다.
struct SLOT_KEY
{
	const char* pInputSlot;
	uint8_t byKeyCode;
	bool_t requiresAlt;
};

static constexpr SLOT_KEY SlotKeys[] = {
	{"Q", DIK_Q, false},
	{"W", DIK_W, false},
	{"E", DIK_E, false},
	{"R", DIK_R, false},
	{"A", DIK_A, false},
	{"S", DIK_S, false},
	{"D", DIK_D, false},
	{"F", DIK_F, false},
	{"T", DIK_T, false},
	{"X", DIK_X, false},
	{"Z", DIK_Z, false},
	{"V", DIK_V, false},
	{"ALT_V", DIK_V, true},
	{"SPACE", DIK_SPACE, false},
};

static constexpr size_t SlotKeyCount = sizeof(SlotKeys) / sizeof(SlotKeys[0]);

/* 물총을 든 워터팡 플레이어는 Q/W/E/R 네 슬롯을 물총 공격에 사용한다. */
// 호출 위치 · CPlayerController::Poll_SkillSlots
static bool_t Is_WaterGunQuickSlot(const char* pInputSlot)
{
	return nullptr != pInputSlot && '\0' != pInputSlot[0] && '\0' == pInputSlot[1] &&
		   nullptr != LostArk::Shared::Find_MaharakaWaterGunSkillBySlot(pInputSlot[0]);
}

static constexpr std::chrono::milliseconds MOVE_GOAL_RESEND_INTERVAL{50};
static constexpr f32_t MOVE_GOAL_DEADZONE_RADIUS = 0.5f;
static constexpr f32_t MOVE_GOAL_RESEND_EPSILON = 0.25f;

/* 바다는 반투명해 커서 광선이 해저를 가리키면 보이는 수면과 다른 XZ가
	   나온다. 선체 용골이 수면 위에 떠 있는
	   높이(Tools/ShipPipeline/build_sea_nav.py의
	   -SHIP_DRAFT_M)를 기준으로 광선과 선박 평면의 교점을 이동 목표로 쓴다. */
static constexpr f32_t SHIP_WATER_BELOW_ROOT_M = 0.15f;

static constexpr std::chrono::milliseconds SKILL_AIM_RESEND_INTERVAL{50};
static constexpr f32_t SKILL_AIM_RESEND_EPSILON = 0.1f;

// 호출 위치 · CPlayerController::Update
static bool_t Is_GroundTargetSkillAvailable(
	const Client::PLAYER_SKILL_DEFINITION& skill, const Client::HUD_PLAYER_STATE& player)
{
	if (!player.isValid || player.isPreview || 0u == player.iCurrentHp ||
		player.eCharacterClass != skill.eCharacterClass ||
		LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE != skill.eSkillKind ||
		LostArk::Shared::SKILL_TARGET_INTENT_KIND::GROUND_POINT != skill.eTargetIntent)
	{
		return false;
	}

	const bool canStartImmediately = LostArk::Shared::PLAYER_ACTION_STATE::NONE == player.eAction;
	bool canStageAfterCombo = false;

	if (LostArk::Shared::PLAYER_ACTION_STATE::SKILL == player.eAction &&
		LostArk::Shared::INVALID_SKILL_ID != player.iCurrentSkillId && player.iCurrentSkillId != skill.iSkillId)
	{
		const Client::PLAYER_SKILL_DEFINITION* running = Client::CPlayerSkillCatalog::Find_ById(player.iCurrentSkillId);
		canStageAfterCombo = nullptr != running && LostArk::Shared::PLAYER_SKILL_KIND::COMBO == running->eSkillKind;
	}

	if (!canStartImmediately && !canStageAfterCombo)
	{
		return false;
	}

	/* 서버는 COMBO 중 명시적 스킬을 대기 명령으로
		받고 동작 끝에 재검증한다. 다만 최신 스냅샷에서
		이미 비용 부족이나 사용 불가임이 분명하면 미리보기를
		거절해 확정 화면만 닫힌 뒤 실패하는 일을 피한다. */
	if (player.iCurrentResource < skill.iResourceCost || player.iCurrentIdentity < skill.iIdentityCost ||
		(LostArk::Shared::PLAYER_STANCE_ID::NONE != skill.eRequiredStance && player.eStance != skill.eRequiredStance))
	{
		return false;
	}

	// 판단 1. player.Skills의 항목이 조건을 만족하면 hudSkill.Is_Ready(player.iServerTick)을 돌려준다. 끝까지 일치하지 않을 때의 결과는
	// false이다.
	for (const Client::HUD_SKILL_STATE& hudSkill : player.Skills)
	{
		if (hudSkill.iSkillId == skill.iSkillId)
		{
			return hudSkill.Is_Ready(player.iServerTick);
		}
	}

	return false;
}

/* 로컬에서 요청 가능 여부만 확인한다. 인벤토리·재사용 대기시간·대상의 최종 결정은 서버가 한다. */
// 대표 호출 위치 · CPlayerController::Update
static bool_t Is_GroundTargetItemAvailable(
	const Client::ITEM_DEFINITION& item,
	const Client::HUD_PLAYER_STATE& player,
	const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& inventory)
{
	// 판단 1. item.fTargetRangeM가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!item.isGroundTargeted || !std::isfinite(item.fTargetRangeM) || item.fTargetRangeM <= 0.f || !player.isValid ||
		player.isPreview || !player.iCurrentHp || !player.isCombatReady || player.isPatternBound ||
		player.eAction != PLAYER_ACTION_STATE::NONE || player.iVehicleId != 0u ||
		player.eMadnessForm != PLAYER_MADNESS_FORM::NORMAL || player.eKoukuHudMode != KOUKU_HUD_MODE::NONE)
	{
		return false;
	}

	for (const auto& cooldown : player.Cooldowns)
	{
		if (cooldown.iSkillId == item.iBattleSkillId &&
			static_cast<int32_t>(player.iServerTick - cooldown.iCooldownEndTick) < 0)
		{
			return false;
		}
	}

	for (size_t index = 0u; index < player.iActiveBuffCount && index < MAX_ACTIVE_BUFFS; ++index)
	{
		if (player.ActiveBuffs[index].iBuffId == 33500u &&
			static_cast<int32_t>(player.iServerTick - player.ActiveBuffs[index].iEndTick) < 0)
		{
			return false;
		}
	}

	return std::any_of(
		inventory.Items.begin(),
		inventory.Items.end(),
		[&](const auto& owned)
		{
			return owned.strItemId == item.strItemId && owned.iQuantity > 0u &&
				   owned.eEquippedSlot == EQUIPMENT_SLOT::NONE;
		});
}

// 대표 호출 위치 · CPlayerController::Update
// 서버의 패턴 구속이나 잡힘 등 플레이어 조작을 대신하는 상태인지 확인한다.
static bool_t Is_PlayerControlCaptured(const Client::HUD_PLAYER_STATE& player)
{
	return player.isPatternBound || LostArk::Shared::PLAYER_ACTION_STATE::GRABBED == player.eAction;
}

NS_BEGIN(Client)
// m_pLocalCharacter.lock() 값이 character와 같은 경우 이 단계에서 반환한다. character 값을 m_pLocalCharacter에 기록한다.
void CPlayerController::Set_LocalCharacter(const shared_ptr<CCharacter>& character)
{
	if (m_pLocalCharacter.lock() == character)
	{
		return;
	}

	m_eInputAuthority = INPUT_AUTHORITY::OBSERVE_ONLY;
	m_pLocalCharacter = character;

	if (m_pClickMoveEffect)
	{
		m_pClickMoveEffect->Clear();
	}

	Cancel_GroundTargeting();
	m_iNextMoveSequence = 1;
	m_iNextActionSequence = 1;
	m_wasRightMouseDown = false;
	m_wasRightMousePhysicallyDown = false;
	m_wasVehicleKeyDown = false;
	m_wasVehicleDismountKeyDown = false;
	m_wasVehicleSkillKeyDown.fill(false);
	m_wasWaterGunKeyDown.fill(false);
	m_bWaterGunOwnsQuickSlots = false;
	m_wasKeyDown.fill(false);
	m_iHeldSkillId = LostArk::Shared::INVALID_SKILL_ID;
	m_byHeldKeyCode = 0;
	m_iHeldBasicAttackSkillId = LostArk::Shared::INVALID_SKILL_ID;
	m_BasicAttackPressEdgeGate.Reset();
	m_BasicAttackResendGate.Reset();
	m_CaptureInputGate.Reset();
	m_VehicleFlightInputGate.Reset();
	m_VehicleFlightDirection = {};
	m_iVehicleFlightAxes = 0;
	m_VehicleFlightInputSentAt = {};
	m_LastVehicleFlightInput = {};
	m_PingInputGate.Reset();
	m_wasPingKeyDown.fill(false);
	m_LastMoveGoalSentAt = {};
	m_LastSentMoveGoal = {};
	m_LastSkillAimSentAt = {};
	m_LastSentSkillAim = {};
}

void CPlayerController::Rebind_LocalCharacter(const shared_ptr<CCharacter>& character)
{
	if (m_pLocalCharacter.lock() == character)
	{
		return;
	}

	m_pLocalCharacter = character;

	if (m_pClickMoveEffect)
	{
		m_pClickMoveEffect->Clear_Move();
	}

	Cancel_GroundTargeting();
	// 마리오 스테이지 스냅샷 뒤에 복원된 몸체도 같은 서버
	// 플레이어다. 기존 물리 키·마우스의 눌림·해제 상태를
	// 유지해 계속 누른 버튼이 새 입력으로 보이지 않게 한다.
	m_iHeldSkillId = LostArk::Shared::INVALID_SKILL_ID;
	m_byHeldKeyCode = 0;
	m_iHeldBasicAttackSkillId = LostArk::Shared::INVALID_SKILL_ID;
	m_LastMoveGoalSentAt = {};
	m_LastSentMoveGoal = {};
	m_LastSkillAimSentAt = {};
	m_LastSentSkillAim = {};
}

// 직접 호출 · CLevel_Bern::Bind_CameraAndAwaitTransitionOrRestore(Level_Bern.cpp)
void CPlayerController::Update(const FRAME_PERMISSIONS permissions)
{
	// 복원 중에는 두 권한을 모두 닫는다. 분리된 F1 창은 배치를 준비할 수 있고 월드 클릭은 주 창에서만 받는다.
	m_eInputAuthority = INPUT_AUTHORITY::OBSERVE_ONLY;

	if (!CCharacterSelectionState::Is_WorldStateSyncPending())
	{
		if (permissions.gameplayCommands && GetForegroundWindow() == g_hWnd)
		{
			m_eInputAuthority = INPUT_AUTHORITY::GAMEPLAY;
		}
		else if (permissions.debugPlacement)
		{
			m_eInputAuthority = INPUT_AUTHORITY::DEBUG_PLACEMENT;
		}
	}

	const bool_t gameplayCommandsEnabled = m_eInputAuthority == INPUT_AUTHORITY::GAMEPLAY;

	// OBSERVE_ONLY도 진행 중 홀드 해제, 마우스 edge, 배치·칭호 등 서버 응답을 소비한다.
	Update_DebugPlayerPlacement();

	const bool_t marioControlsActive = Update_MarioControls(gameplayCommandsEnabled);
	{
		const bool_t useRawVehicleKeyboard = m_allowCapturedKeyboardInput && GetForegroundWindow() == g_hWnd;
		const bool_t vehicleInputAllowed =
			gameplayCommandsEnabled && !marioControlsActive && !m_GroundTargeting.Is_Active() &&
			!Is_PlayerControlCaptured(CCombatHUDViewModel::Get().Get_Player()) && GetForegroundWindow() == g_hWnd &&
			!ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive() &&
			(useRawVehicleKeyboard || !CGameInstance::Get().IsKeyboardInputBlocked());

		Update_VehicleRiding(vehicleInputAllowed, useRawVehicleKeyboard);
		Update_VehicleFlightInput(vehicleInputAllowed, useRawVehicleKeyboard);
	}
	Update_HonorTitle();

	/* Suppress_MoveClickThisFrame의 일회성 억제
	상태는 이 프레임에 아래의 어느 분기를 실행하든 여기서 소비한다. */
	const bool_t isMoveClickSuppressed = m_isMoveClickSuppressed;

	m_isMoveClickSuppressed = false;

	const bool_t isControlCaptured = Is_PlayerControlCaptured(CCombatHUDViewModel::Get().Get_Player());

	const bool_t isLeftMousePhysicallyDown =
		0 != (CGameInstance::Get().Get_DIMouseStateRaw(Attack_MouseButton()) & 0x80);

	const bool_t isMazeLeftPressed = isLeftMousePhysicallyDown && !m_wasMazeLeftMouseDown;

	m_wasMazeLeftMouseDown = isLeftMousePhysicallyDown;

	const bool_t isRightMousePhysicallyDown =
		0 != (CGameInstance::Get().Get_DIMouseStateRaw(Move_MouseButton()) & 0x80);

	// 조기 반환 전에 실제 버튼 눌림을 기록한다. UI나 점유가 해제돼도 새로운 클릭으로 보지 않는다.
	const bool_t isRightMousePressed = isRightMousePhysicallyDown && !m_wasRightMousePhysicallyDown;

	m_wasRightMousePhysicallyDown = isRightMousePhysicallyDown;

	const bool_t pingLeftDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(Engine::DIM::LB) & 0x80);

	const bool_t pingCtrlDown = 0 != (CGameInstance::Get().Get_DIKeyStateRaw(DIK_LCONTROL) & 0x80) ||
								0 != (CGameInstance::Get().Get_DIKeyStateRaw(DIK_RCONTROL) & 0x80);

	bool_t otherPingCommand = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(Engine::DIM::RB) & 0x80);

	for (size_t key = 0u; key < m_wasPingKeyDown.size(); ++key)
	{
		const bool_t down = 0 != (CGameInstance::Get().Get_DIKeyStateRaw(static_cast<uint8_t>(key)) & 0x80);

		if (key != DIK_LCONTROL && key != DIK_RCONTROL && down && !m_wasPingKeyDown[key])
		{
			otherPingCommand = true;
		}

		m_wasPingKeyDown[key] = down;
	}

	const auto& pingPlayer = CCombatHUDViewModel::Get().Get_Player();

	const bool_t pingEnabled =
		gameplayCommandsEnabled && !isControlCaptured && !marioControlsActive && !m_GroundTargeting.Is_Item() &&
		pingPlayer.iVehicleId != LostArk::Shared::ANCIENT_SEA_VEHICLE_ID && !isMoveClickSuppressed &&
		!m_pLocalCharacter.expired() && pingPlayer.isValid && 0u != pingPlayer.iCurrentHp &&
		!CGameInstance::Get().IsMouseInputBlocked() && !CUIInputRouter::Get().Is_MouseClaimedThisFrame() &&
		(!pingLeftDown || 0 != (CGameInstance::Get().Get_DIMouseState(Engine::DIM::LB) & 0x80)) &&
		(m_allowCapturedKeyboardInput || !CGameInstance::Get().IsKeyboardInputBlocked()) &&
		!ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive();

	const bool_t pingRequested = m_PingInputGate.Observe(pingCtrlDown, pingLeftDown, otherPingCommand, pingEnabled);

	// 판단 1. 수신한 핑은 이 클라이언트의 플레이어가 잡혔거나 사망했거나 창 포커스를 잃어도 계속 표시한다.
	if (m_pCommandSink)
	{
		LostArk::Shared::S2C_ROOM_PING ping;

		while (m_pCommandSink->Consume_RoomPing(ping))
		{
			if (m_pClickMoveEffect)
			{
				m_pClickMoveEffect->Play_Ping(
					{ping.fPositionX, ping.fPositionY, ping.fPositionZ},
					ping.iFromNetEntityId,
					ping.iClientSequence);
			}
		}
	}

	if (pingRequested)
	{
		Cancel_GroundTargeting();
		m_BasicAttackResendGate.Suppress_UntilRelease();

		const auto owner = m_pLocalCharacter.lock();
		const auto transform = owner ? owner->Get_Transform() : nullptr;
		float3_t picked{}, grounded{};

		if (transform && m_pCommandSink &&
			Try_PickGroundPlane(XMVectorGetY(transform->Get_State(STATE::POSITION)), picked) &&
			owner->Try_SampleTargetGround(picked.x, picked.z, grounded) &&
			m_pCommandSink->Request_RoomPing(m_iNextActionSequence, grounded.x, grounded.y, grounded.z))
		{
			if (++m_iNextActionSequence == 0u)
			{
				m_iNextActionSequence = 1u;
			}
		}
	}

	for (size_t key = 0u; key < m_wasKeyDown.size(); ++key)
	{
		const bool_t down = 0 != (CGameInstance::Get().Get_DIKeyStateRaw(static_cast<uint8_t>(key)) & 0x80);

		m_CaptureInputGate.Observe(key, down, isControlCaptured);

		if (isControlCaptured || (marioControlsActive && key != DIK_Q && key != DIK_W))
		{
			m_wasKeyDown[key] = down;
		}
	}

	/* 지점 지정은 두 물리 버튼을 뗄 때까지 점유한다. UI·포커스 때문에
	   취소한 프레임이나 버튼 교환 상태에서 확정한 프레임도 포함한다. */
	const bool_t itemOwnsMouse = m_GroundTargeting.Is_Item();

	m_CaptureInputGate.Observe(
		CPLAYER_CAPTURE_INPUT_GATE::LEFT_MOUSE,
		isLeftMousePhysicallyDown,
		isControlCaptured || marioControlsActive || itemOwnsMouse);
	m_CaptureInputGate.Observe(
		CPLAYER_CAPTURE_INPUT_GATE::RIGHT_MOUSE,
		isRightMousePhysicallyDown,
		isControlCaptured || marioControlsActive || itemOwnsMouse);

	if (m_pClickMoveEffect && (!gameplayCommandsEnabled || isControlCaptured || marioControlsActive))
	{
		m_pClickMoveEffect->Clear_Move();
	}

	if (isControlCaptured || marioControlsActive)
	{
		Cancel_GroundTargeting();
		m_iHeldSkillId = LostArk::Shared::INVALID_SKILL_ID;
		m_byHeldKeyCode = 0u;
		m_iHeldBasicAttackSkillId = LostArk::Shared::INVALID_SKILL_ID;
		(void)m_BasicAttackPressEdgeGate.Should_Submit(
			isLeftMousePhysicallyDown,
			false,
			std::chrono::steady_clock::now());
		m_wasRightMouseDown = isRightMousePhysicallyDown;
		(void)Poll_EstherSlot(true, true);

		/* 마리오는 방향키와 기믹 상호작용 Q/W를 소유하고
		직업·마우스 명령을 막는다. 구속 상태에서 끊긴 누름도
		명령으로 재전송하지 않는다. 구속 중에는 G 제안에
		응답할 수 없지만 마리오는 방향키 사용이 허용되는
		상태이면 상호작용 박스에 응답할 수 있다. */
		const bool_t suppressMarioInput = isControlCaptured || !gameplayCommandsEnabled ||
										  GetForegroundWindow() != g_hWnd ||
										  CGameInstance::Get().IsKeyboardInputBlocked() ||
										  ImGui::GetIO().WantTextInput || CUIInputRouter::Get().Is_TextInputActive();

		if (marioControlsActive &&
			LostArk::Shared::KOUKU_HUD_MODE::MARIO == CCombatHUDViewModel::Get().Get_Player().eKoukuHudMode)
		{
			LostArk::Shared::SKILL_ID unusedSkill = LostArk::Shared::INVALID_SKILL_ID;
			LostArk::Shared::SKILL_ID unusedRelease = LostArk::Shared::INVALID_SKILL_ID;

			Poll_SkillSlots(suppressMarioInput, true, m_pLocalCharacter.lock(), unusedSkill, unusedRelease);
		}

		Submit_InteractIfOffered(suppressMarioInput, true);
		return;
	}

	//imgui로 mouse block된 상태가 아니고, Right Button
	const bool_t isRightMouseDown = !m_CaptureInputGate.Is_Blocked(CPLAYER_CAPTURE_INPUT_GATE::RIGHT_MOUSE) &&
									!CGameInstance::Get().IsMouseInputBlocked() &&
									!(Engine::DIM::LB == Move_MouseButton() && m_PingInputGate.Owns_LeftPress()) &&
									0 != (CGameInstance::Get().Get_DIMouseState(Move_MouseButton()) & 0x80);

	const bool_t isKeyboardBlocked = CGameInstance::Get().IsKeyboardInputBlocked();

	const bool_t useRawKeyboard = m_allowCapturedKeyboardInput && GetForegroundWindow() == g_hWnd;

	/* 원시 키보드 통과 경로는 SetInputBlocked를 거치지 않는다. ImGui의 텍스트
	입력뿐 아니라 CUIInputRouter가 관리하는 제품 닉네임 필드의 점유도 직접 확인한다. */
	const bool_t suppressKeyboard = useRawKeyboard
										? (ImGui::GetIO().WantTextInput || CUIInputRouter::Get().Is_TextInputActive())
										: isKeyboardBlocked;

	//weak_ptr로 가지고 있는 character lock
	const shared_ptr<CCharacter> character = m_pLocalCharacter.lock();
	const shared_ptr<IPlayerCommandSink> commandSink = m_pCommandSink;

	if (LostArk::Shared::KOUKU_HUD_MODE::MAZE == CCombatHUDViewModel::Get().Get_Player().eKoukuHudMode &&
		gameplayCommandsEnabled && character && commandSink && isMazeLeftPressed && !m_PingInputGate.Owns_LeftPress() &&
		!isControlCaptured && GetForegroundWindow() == g_hWnd && !CGameInstance::Get().IsMouseInputBlocked() &&
		!m_CaptureInputGate.Is_Blocked(CPLAYER_CAPTURE_INPUT_GATE::LEFT_MOUSE))
	{
		if (commandSink->Request_InteractionSlot(m_iNextActionSequence, LostArk::Shared::INTERACTION_SLOT::W) &&
			0u == ++m_iNextActionSequence)
		{
			m_iNextActionSequence = 1u;
		}
	}

	if (LostArk::Shared::KOUKU_HUD_MODE::NONE != CCombatHUDViewModel::Get().Get_Player().eKoukuHudMode)
	{
		Cancel_GroundTargeting();
	}

	if (m_GroundTargeting.Is_Active())
	{
		const auto& playerState = CCombatHUDViewModel::Get().Get_Player();

		const bool_t isItem = m_GroundTargeting.Is_Item();
		const PLAYER_SKILL_DEFINITION* targetingDefinition =
			isItem ? nullptr : CPlayerSkillCatalog::Find_ById(m_GroundTargeting.Get_SkillId());
		const ITEM_DEFINITION* targetingItem =
			isItem ? CItemCatalog::Find_ById(m_GroundTargeting.Get_ItemId()) : nullptr;
		const bool_t itemInputBlocked =
			isItem && (CGameInstance::Get().IsMouseInputBlocked() || CGameInstance::Get().IsKeyboardInputBlocked() ||
					   CUIInputRouter::Get().Is_MouseClaimedThisFrame() || CUIInputRouter::Get().Is_TextInputActive() ||
					   ImGui::GetIO().WantTextInput);

		const bool_t targetAvailable =
			isItem ? (targetingItem && !itemInputBlocked && playerState.eCharacterClass == m_eItemTargetingClass &&
					  CGameInstance::Get().Get_CurrentLevelID() == m_iItemTargetingLevel &&
					  CCombatHUDViewModel::Get().Has_Inventory() &&
					  Is_GroundTargetItemAvailable(
						  *targetingItem,
						  playerState,
						  CCombatHUDViewModel::Get().Get_Inventory()))
				   : (targetingDefinition && Is_GroundTargetSkillAvailable(*targetingDefinition, playerState));

		if (!gameplayCommandsEnabled || nullptr == character || nullptr == commandSink ||
			nullptr == m_pGroundTargetPreview || !targetAvailable)
		{
			Cancel_GroundTargeting();
		}
		else
		{
			const shared_ptr<CTransform> transform = character->Get_Transform();

			if (nullptr == transform)
			{
				Cancel_GroundTargeting();
			}
			else
			{
				const vector_t position = transform->Get_State(STATE::POSITION);
				float3_t caster{};

				XMStoreFloat3(&caster, position);
				float3_t rawCursor{};

				if (Try_PickGroundPlane(caster.y, rawCursor) && m_GroundTargeting.Update_Cursor(caster, rawCursor))
				{
					float3_t sampled{};
					const float3_t& clamped = m_GroundTargeting.Get_TargetPosition();
					const bool_t hasWalkableSample = character->Try_SampleTargetGround(clamped.x, clamped.z, sampled);

					if (isItem)
					{
						// 클라이언트 내비게이션에는 서버의 표면·낭떠러지 판정 전체가
						// 없다. 기존처럼 범위 제한한 아이템 요청을 유지하고 보행
						// 가능 샘플은 표식 높이만 보정한다. 실제 투척은 서버가 승인한다.
						float3_t previewTarget = clamped;

						if (hasWalkableSample && std::isfinite(sampled.y) && std::abs(sampled.y - caster.y) <= 3.f)
						{
							previewTarget.y = sampled.y;
						}

						(void)m_GroundTargeting.Apply_TargetSample(previewTarget);
					}
					else if (hasWalkableSample)
					{
						(void)m_GroundTargeting.Apply_WalkableSample(sampled);
					}
				}
				else
				{
					m_GroundTargeting.Invalidate_Cursor(caster);
				}

				m_pGroundTargetPreview->Set_State(
					caster,
					m_GroundTargeting.Get_TargetPosition(),
					m_GroundTargeting.Can_Confirm());

				const Engine::DIM confirmButton = isItem ? Engine::DIM::LB : Attack_MouseButton();
				const Engine::DIM cancelButton = isItem ? Engine::DIM::RB : Move_MouseButton();
				const bool_t confirmDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(confirmButton) & 0x80);

				const bool_t cancelDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(cancelButton) & 0x80);

				const auto click = Poll_GroundTargetingClick(
					confirmDown,
					cancelDown,
					!CGameInstance::Get().IsMouseInputBlocked() && !m_PingInputGate.Owns_LeftPress() &&
						0 != (CGameInstance::Get().Get_DIMouseState(confirmButton) & 0x80),
					isItem || isRightMouseDown,
					m_wasTargetingLeftMouseDown,
					m_wasTargetingRightMouseDown);

				// 판단 2. GROUND_TARGETING_CLICK::CANCEL 상태에 들어온 경우의 동작은 Cancel_GroundTargeting 호출로 처리한다.
				if (GROUND_TARGETING_CLICK::CANCEL == click)
				{
					Cancel_GroundTargeting();
				}
				else if (GROUND_TARGETING_CLICK::CONFIRM == click && m_GroundTargeting.Can_Confirm())
				{
					const float3_t target = m_GroundTargeting.Get_TargetPosition();
					const auto requestGroundTarget = [&]()
					{
						if (isItem)
						{
							LostArk::Shared::C2S_USE_ITEM request;
							request.iRequestSequence = m_GroundTargeting.Get_ItemRequestSequence();
							request.strItemId = m_GroundTargeting.Get_ItemId();
							request.hasGroundTarget = true;
							request.fTargetX = target.x;
							request.fTargetZ = target.z;
							return commandSink->Request_UseItem(request);
						}

						return commandSink->Request_UseGroundTargetSkill(
							m_iNextActionSequence,
							m_GroundTargeting.Get_SkillId(),
							target.x,
							target.z);
					};

					if (Try_Commit_GroundTargetConfirmation(m_BasicAttackResendGate, requestGroundTarget))
					{
						if (!isItem && 0u == ++m_iNextActionSequence)
						{
							m_iNextActionSequence = 1u;
						}

						Cancel_GroundTargeting();
					}
				}
			}
		}

		LostArk::Shared::SKILL_ID ignoredSkill = LostArk::Shared::INVALID_SKILL_ID;
		LostArk::Shared::SKILL_ID ignoredRelease = LostArk::Shared::INVALID_SKILL_ID;

		Poll_SkillSlots(true, useRawKeyboard, character, ignoredSkill, ignoredRelease);
		(void)Poll_EstherSlot(true, useRawKeyboard);
		(void)Poll_InteractKey(true, useRawKeyboard);
		m_wasRightMouseDown = isRightMouseDown;
		return;
	}

	const auto& movePlayer = CCombatHUDViewModel::Get().Get_Player();

	Update_MovePicking(
		gameplayCommandsEnabled && !isMoveClickSuppressed && GetForegroundWindow() == g_hWnd &&
			!ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive() &&
			!CGameInstance::Get().IsMouseInputBlocked() && !CUIInputRouter::Get().Is_MouseClaimedThisFrame() &&
			!m_CaptureInputGate.Is_Blocked(CPLAYER_CAPTURE_INPUT_GATE::RIGHT_MOUSE) &&
			!(Engine::DIM::LB == Move_MouseButton() && m_PingInputGate.Owns_LeftPress()) && movePlayer.isValid &&
			movePlayer.iCurrentHp != 0u &&
			movePlayer.eVehicleFlightPhase == LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED &&
			!(movePlayer.iVehicleId == LostArk::Shared::ANCIENT_SEA_VEHICLE_ID &&
			  Move_MouseButton() == Engine::DIM::LB) &&
			character && commandSink,
		isRightMouseDown,
		isRightMousePressed,
		character);

	LostArk::Shared::SKILL_ID requestedSkillId = LostArk::Shared::INVALID_SKILL_ID;
	LostArk::Shared::SKILL_ID releasedSkillId = LostArk::Shared::INVALID_SKILL_ID;
	const bool_t isMounted = 0u != CCombatHUDViewModel::Get().Get_Player().iVehicleId;

	/* 서버가 물총 장착을 복제한 워터팡 캐릭터는 Q/W/E/R로 물총을 쏘며 다른 슬롯은 직업이 계속 사용한다. */
	const bool_t isWaterGunArmed = !isMounted && CCombatHUDViewModel::Get().Get_Player().isWaterpangArmed;

	m_bWaterGunOwnsQuickSlots = isWaterGunArmed;
	Poll_SkillSlots(
		suppressKeyboard || !gameplayCommandsEnabled || isMounted,
		useRawKeyboard,
		character,
		requestedSkillId,
		releasedSkillId);
	Poll_VehicleSkillSlots(suppressKeyboard || !gameplayCommandsEnabled || !isMounted, useRawKeyboard, character);
	Poll_WaterGunSlots(suppressKeyboard || !gameplayCommandsEnabled || !isWaterGunArmed, useRawKeyboard, character);

	if (LostArk::Shared::KOUKU_HUD_MODE::NONE != CCombatHUDViewModel::Get().Get_Player().eKoukuHudMode)
	{
		(void)Poll_EstherSlot(true, useRawKeyboard);
		m_BasicAttackResendGate.Suppress_UntilRelease();
		m_wasRightMouseDown = isRightMouseDown;
		return;
	}

	if (LostArk::Shared::INVALID_SKILL_ID != releasedSkillId && nullptr != commandSink &&
		commandSink->Request_ReleaseSkill(m_iNextActionSequence, releasedSkillId))
	{
		++m_iNextActionSequence;

		if (0 == m_iNextActionSequence)
		{
			m_iNextActionSequence = 1;
		}
	}

	if (LostArk::Shared::INVALID_SKILL_ID != requestedSkillId && nullptr != character && nullptr != commandSink)
	{
		const shared_ptr<CTransform> transform = character->Get_Transform();

		// 판단 3. transform의 참조를 얻은 경우에만 멤버 Get_State에 접근한다.
		if (nullptr != transform)
		{
			const PLAYER_SKILL_DEFINITION* requestedDefinition = CPlayerSkillCatalog::Find_ById(requestedSkillId);

			if (nullptr != requestedDefinition &&
				LostArk::Shared::SKILL_TARGET_INTENT_KIND::GROUND_POINT == requestedDefinition->eTargetIntent)
			{
				const auto& playerState = CCombatHUDViewModel::Get().Get_Player();

				if (Is_GroundTargetSkillAvailable(*requestedDefinition, playerState) &&
					nullptr != m_pGroundTargetPreview &&
					m_GroundTargeting.Begin(requestedSkillId, requestedDefinition->fTargetMaximumRange) &&
					m_pGroundTargetPreview->Begin(*requestedDefinition))
				{
					m_wasTargetingLeftMouseDown = isLeftMousePhysicallyDown;
					m_wasTargetingRightMouseDown = isRightMousePhysicallyDown;
				}
				else
				{
					Cancel_GroundTargeting();
				}

				m_wasRightMouseDown = isRightMouseDown;
				return;
			}

			const vector_t position = transform->Get_State(STATE::POSITION);
			float3_t aim{};
			const f32_t groundY = XMVectorGetY(position);

			if (!Try_PickGroundPlane(groundY, aim))
			{
				const vector_t look = XMVector3Normalize(transform->Get_State(STATE::LOOK));
				aim.x = XMVectorGetX(position) + XMVectorGetX(look) * 5.f;
				aim.y = groundY;
				aim.z = XMVectorGetZ(position) + XMVectorGetZ(look) * 5.f;
			}

			if (commandSink->Request_UseSkill(m_iNextActionSequence, requestedSkillId, aim.x, aim.z))
			{
				const bool_t requestedBasicAttack = requestedSkillId == m_iHeldBasicAttackSkillId;

				if (requestedBasicAttack)
				{
					m_BasicAttackPressEdgeGate.Commit_Submission(std::chrono::steady_clock::now());
				}

				/* Poll_BasicAttack이 이미 이번 프레임 입력을 기록했다. 명시적 스킬이
				선택됐고 왼쪽 버튼이 실제로 계속 눌려 있을 때만 기본 공격 재전송을 억제한다. */
				const bool_t isBasicAttackPhysicallyHeld =
					0 != (CGameInstance::Get().Get_DIMouseStateRaw(Attack_MouseButton()) & 0x80);

				if (!requestedBasicAttack && isBasicAttackPhysicallyHeld)
				{
					m_BasicAttackResendGate.Suppress_UntilRelease();
				}

				++m_iNextActionSequence;

				if (0 == m_iNextActionSequence)
				{
					m_iNextActionSequence = 1;
				}

				if (requestedSkillId == m_iHeldSkillId)
				{
					m_LastSkillAimSentAt = std::chrono::steady_clock::now();
					m_LastSentSkillAim = aim;
				}
			}
		}
	}

	if (LostArk::Shared::INVALID_SKILL_ID != m_iHeldSkillId && gameplayCommandsEnabled && nullptr != character &&
		nullptr != commandSink)
	{
		const auto now = std::chrono::steady_clock::now();
		const shared_ptr<CTransform> transform = character->Get_Transform();
		float3_t aim{};

		if (now - m_LastSkillAimSentAt >= SKILL_AIM_RESEND_INTERVAL && nullptr != transform &&
			Try_PickGroundPlane(XMVectorGetY(transform->Get_State(STATE::POSITION)), aim))
		{
			const f32_t driftX = aim.x - m_LastSentSkillAim.x;
			const f32_t driftZ = aim.z - m_LastSentSkillAim.z;

			if (driftX * driftX + driftZ * driftZ >= SKILL_AIM_RESEND_EPSILON * SKILL_AIM_RESEND_EPSILON &&
				commandSink->Request_SkillAim(m_iNextActionSequence, m_iHeldSkillId, aim.x, aim.z))
			{
				m_LastSkillAimSentAt = now;
				m_LastSentSkillAim = aim;
				++m_iNextActionSequence;

				if (0 == m_iNextActionSequence)
				{
					m_iNextActionSequence = 1;
				}
			}
		}
	}

	Submit_InteractIfOffered(suppressKeyboard || !gameplayCommandsEnabled, useRawKeyboard);

	const uint8_t estherSlot =
		Poll_EstherSlot(suppressKeyboard || !gameplayCommandsEnabled || isMounted, useRawKeyboard);

	if (0 != estherSlot && nullptr != character && nullptr != commandSink)
	{
		const shared_ptr<CTransform> transform = character->Get_Transform();

		if (nullptr != transform)
		{
			const vector_t position = transform->Get_State(STATE::POSITION);
			float3_t aim{};
			const f32_t groundY = XMVectorGetY(position);

			if (!Try_PickGroundPlane(groundY, aim))
			{
				const vector_t look = XMVector3Normalize(transform->Get_State(STATE::LOOK));
				aim.x = XMVectorGetX(position) + XMVectorGetX(look) * 5.f;
				aim.y = groundY;
				aim.z = XMVectorGetZ(position) + XMVectorGetZ(look) * 5.f;
			}

			if (commandSink->Request_EstherSkill(m_iNextActionSequence, estherSlot, aim.x, aim.z))
			{
				++m_iNextActionSequence;

				if (0 == m_iNextActionSequence)
				{
					m_iNextActionSequence = 1;
				}
			}
		}
	}

	m_wasRightMouseDown = isRightMouseDown;
}

// 호출 위치 · CPlayerController::Update
void CPlayerController::Poll_SkillSlots(
	const bool_t isKeyboardBlocked,
	const bool_t useRawKeyboard,
	const shared_ptr<CCharacter>& character,
	LostArk::Shared::SKILL_ID& outSkillId,
	LostArk::Shared::SKILL_ID& outReleaseSkillId)
{
	const auto readKeyState = [this, useRawKeyboard](const uint8_t keyCode)
	{
		if (m_CaptureInputGate.Is_Blocked(keyCode) && keyCode != DIK_LMENU && keyCode != DIK_RMENU &&
			keyCode != DIK_LCONTROL && keyCode != DIK_RCONTROL)
		{
			return static_cast<int8_t>(0);
		}

		return useRawKeyboard ? CGameInstance::Get().Get_DIKeyStateRaw(keyCode)
							  : CGameInstance::Get().Get_DIKeyState(keyCode);
	};

	const auto mode = CCombatHUDViewModel::Get().Get_Player().eKoukuHudMode;

	if (LostArk::Shared::KOUKU_HUD_MODE::NONE != mode)
	{
		constexpr array<uint8_t, 8> keys = {DIK_Q, DIK_W, DIK_E, DIK_R, DIK_A, DIK_S, DIK_D, DIK_F};
		bool_t submitted = false;

		for (size_t i = 0; i < keys.size(); ++i)
		{
			const bool_t down = 0 != (readKeyState(keys[i]) & 0x80);

			if (mode == LostArk::Shared::KOUKU_HUD_MODE::MAZE && i != 0u)
			{
				m_wasKeyDown[keys[i]] = down;
				continue;
			}

			if (!isKeyboardBlocked && down && !m_wasKeyDown[keys[i]] && !submitted && m_pCommandSink)
			{
				submitted = m_pCommandSink->Request_InteractionSlot(
					m_iNextActionSequence,
					static_cast<LostArk::Shared::INTERACTION_SLOT>(i));

				if (submitted && 0u == ++m_iNextActionSequence)
				{
					m_iNextActionSequence = 1u;
				}
			}

			m_wasKeyDown[keys[i]] = down;
		}

		return;
	}

	const bool_t isAltDown = (0 != (readKeyState(DIK_LMENU) & 0x80) || 0 != (readKeyState(DIK_RMENU) & 0x80));

	/* Ctrl을 누른 프레임은 에스더 슬롯이 소유한다. 일반 슬롯 표를 건너뛰어
	Ctrl+Z/X가 워로드의 일반 Z/X 스탠스 전환을 함께 발생시키지 않게 한다. */
	const bool_t isCtrlDown = (0 != (readKeyState(DIK_LCONTROL) & 0x80) || 0 != (readKeyState(DIK_RCONTROL) & 0x80));

	const CHARACTER_SPEC* pSpec = nullptr != character ? character->Get_Spec() : nullptr;
	const LostArk::Shared::PLAYER_STANCE_ID stance = CCombatHUDViewModel::Get().Get_Player().eStance;

	/* 서버가 KNOCKDOWN을 유지하는 동안 슬롯 입력은 서버 승인
	규칙에 맞춰 해당 직업의 STANDUP 스킬로 해석한다. */
	const bool_t isKnockedDown =
		LostArk::Shared::PLAYER_ACTION_STATE::KNOCKDOWN == CCombatHUDViewModel::Get().Get_Player().eAction;

	/* V와 ALT_V가 같은 키를 쓰므로 모든 슬롯이
	프레임 시작 시점의 키 상태와 비교한 뒤 한 번에
	새 상태를 기록한다. 순회 중 기록하면 일반 V가
	입력을 먼저 소비해 Alt+V가 동작하지 않는다. */
	bool_t isDown[SlotKeyCount]{};

	for (size_t index = 0; index < SlotKeyCount; ++index)
	{
		isDown[index] = 0 != (readKeyState(SlotKeys[index].byKeyCode) & 0x80);
	}

	for (size_t index = 0; index < SlotKeyCount; ++index)
	{
		const SLOT_KEY& slot = SlotKeys[index];

		// 판단 1. 이번 순회가 찾는 슬롯은 isAltDown다. slot.requiresAlt가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (isKeyboardBlocked || isCtrlDown || slot.requiresAlt != isAltDown || !isDown[index] ||
			m_wasKeyDown[slot.byKeyCode] || nullptr == pSpec || LostArk::Shared::INVALID_SKILL_ID != outSkillId ||
			(m_bWaterGunOwnsQuickSlots && Is_WaterGunQuickSlot(slot.pInputSlot)))
		{
			continue;
		}

		/* 슬롯에 스킬이 없는 것은 정상이다. 해당 직업은 그 슬롯에 스킬을 배정하지 않았다. */
		/* 직업 없는 광대 명세를 입어도 착용자의 스킬을 찾도록
		외형 명세 대신 서버가 복제한 직업을 사용한다. */
		const PLAYER_SKILL_DEFINITION* pSkill =
			CPlayerSkillCatalog::Find_BySlot(character->Get_CharacterClass(), slot.pInputSlot, stance, isKnockedDown);

		// 판단 2. pSkill의 참조를 얻은 경우에만 멤버 iSkillId에 접근한다.
		if (nullptr != pSkill)
		{
			outSkillId = pSkill->iSkillId;

			if (LostArk::Shared::PLAYER_SKILL_KIND::HOLD == pSkill->eSkillKind)
			{
				m_iHeldSkillId = pSkill->iSkillId;
				m_byHeldKeyCode = slot.byKeyCode;
			}
		}
	}

	if (LostArk::Shared::INVALID_SKILL_ID != m_iHeldSkillId)
	{
		bool_t stillDown = false;

		for (size_t index = 0; index < SlotKeyCount; ++index)
		{
			if (SlotKeys[index].byKeyCode == m_byHeldKeyCode && isDown[index])
			{
				stillDown = true;
			}
		}

		if (isKeyboardBlocked || !stillDown)
		{
			outReleaseSkillId = m_iHeldSkillId;
			m_iHeldSkillId = LostArk::Shared::INVALID_SKILL_ID;
			m_byHeldKeyCode = 0;
		}
	}

	/* 보조키 때문에 제외한 슬롯도 물리 키 상태를 기록한다. V를
	누른 상태에서 Alt만 뗀 경우 새 누름이 되지 않게 한다. */
	for (size_t index = 0; index < SlotKeyCount; ++index)
	{
		m_wasKeyDown[SlotKeys[index].byKeyCode] = isDown[index];
	}

	Poll_BasicAttack(
		nullptr != character ? character->Get_CharacterClass() : LostArk::Shared::CHARACTER_CLASS_ID::END,
		stance,
		outSkillId,
		isKeyboardBlocked);
}

// 호출 위치 · CPlayerController::Poll_SkillSlots
// 입력 characterClass와 "LMB", stance를 CPlayerSkillCatalog::Find_BySlot에 전달한다.
void CPlayerController::Poll_BasicAttack(
	const CHARACTER_CLASS_ID characterClass,
	const LostArk::Shared::PLAYER_STANCE_ID stance,
	LostArk::Shared::SKILL_ID& outSkillId,
	const bool_t commandSuppressed)
{
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	const bool_t isPhysicallyDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(Attack_MouseButton()) & 0x80);

	const bool_t isGameplayDown = 0 != (CGameInstance::Get().Get_DIMouseState(Attack_MouseButton()) & 0x80);

	const bool_t resendSuppressed = m_BasicAttackResendGate.Observe_Button(isPhysicallyDown);

	if (!isPhysicallyDown)
	{
		(void)m_BasicAttackPressEdgeGate.Should_Submit(false, false, now);
		m_iHeldBasicAttackSkillId = LostArk::Shared::INVALID_SKILL_ID;
		return;
	}

	const PLAYER_SKILL_DEFINITION* pSkill = nullptr;

	if (LostArk::Shared::CHARACTER_CLASS_ID::END != characterClass)
	{
		pSkill = CPlayerSkillCatalog::Find_BySlot(characterClass, "LMB", stance);
	}

	const bool_t commandEligible = !m_CaptureInputGate.Is_Blocked(CPLAYER_CAPTURE_INPUT_GATE::LEFT_MOUSE) &&
								   isGameplayDown && !commandSuppressed && !resendSuppressed &&
								   !m_PingInputGate.Owns_LeftPress() && nullptr != pSkill &&
								   LostArk::Shared::INVALID_SKILL_ID == outSkillId;

	// 판단 1. 버튼이 눌려 있는 상태와 서버에 보낼 새 공격 요청을 구별한다. 허용된 입력 경계에서만 요청을 제출한다.
	if (!m_BasicAttackPressEdgeGate.Should_Submit(isPhysicallyDown, commandEligible, now))
	{
		return;
	}

	m_iHeldBasicAttackSkillId = pSkill->iSkillId;
	outSkillId = pSkill->iSkillId;
}

// 호출 위치 · CPlayerController::Update
uint8_t CPlayerController::Poll_EstherSlot(const bool_t isKeyboardBlocked, const bool_t useRawKeyboard)
{
	const auto readKeyState = [this, useRawKeyboard](const uint8_t keyCode)
	{
		if (m_CaptureInputGate.Is_Blocked(keyCode) && keyCode != DIK_LMENU && keyCode != DIK_RMENU &&
			keyCode != DIK_LCONTROL && keyCode != DIK_RCONTROL)
		{
			return static_cast<int8_t>(0);
		}

		return useRawKeyboard ? CGameInstance::Get().Get_DIKeyStateRaw(keyCode)
							  : CGameInstance::Get().Get_DIKeyState(keyCode);
	};

	const bool_t isCtrlDown = (0 != (readKeyState(DIK_LCONTROL) & 0x80) || 0 != (readKeyState(DIK_RCONTROL) & 0x80));
	constexpr uint8_t EstherKeys[3] = {DIK_Z, DIK_X, DIK_C};

	uint8_t pressedSlot = 0;

	for (size_t index = 0; index < 3; ++index)
	{
		const bool_t isDown = 0 != (readKeyState(EstherKeys[index]) & 0x80);

		// 판단 1. 에스더 슬롯은 Ctrl 조합과 슬롯 키의 입력을 함께 해석한다. UI가 키보드를 점유한 프레임에는 같은 입력으로 스킬을 요청하지 않는다.
		if (!isKeyboardBlocked && isCtrlDown && isDown && !m_wasEstherKeyDown[index] && 0 == pressedSlot)
		{
			pressedSlot = static_cast<uint8_t>(index + 1);
		}

		/* Ctrl 여부와 무관하게 Z의 물리 상태를 기록한다. Z를 이미 누른
		채 Ctrl을 추가해도 새 에스더 입력이 되지 않는다. */
		m_wasEstherKeyDown[index] = isDown;
	}

	return pressedSlot;
}
NS_END

// 대표 호출 위치 · CPlayerController::Update_VehicleRiding
// 입력 status와 "vehicle.riding"를 Write_EffectFailureDiagnostic에 전달한다.
static void Log_VehicleRiding(const char* status)
{
	Write_EffectFailureDiagnostic("vehicle.riding", status);
	OutputDebugStringA((string("[Client][VehicleRiding] ") + status + "\n").c_str());
}

NS_BEGIN(Client)
// 직접 호출 · CPlayerWindowSet::Update_LocalPlayerWindows(PlayerHUDWindows.cpp)
// vehicleId를 Send_VehicleRidingRequest에 넘긴다.
bool_t CPlayerController::Request_VehicleRiding(const uint32_t vehicleId)
{
	if (nullptr == m_pCommandSink || 0u != m_pendingVehicleRidingSequence)
	{
		Write_EffectFailureDiagnostic(
			"vehicle.riding",
			nullptr == m_pCommandSink ? "request refused: no command sink"
									  : "request refused: the previous riding request is still pending");
		return false;
	}

	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	if (!player.isValid || player.isPreview || vehicleId == player.iVehicleId || nullptr == m_pLocalCharacter.lock())
	{
		Write_EffectFailureDiagnostic(
			"vehicle.riding",
			"request refused: vehicleId=" + std::to_string(vehicleId) + " valid=" + std::to_string(player.isValid) +
				" preview=" + std::to_string(player.isPreview) +
				" alreadyOnIt=" + std::to_string(vehicleId == player.iVehicleId) +
				" localCharacter=" + std::to_string(nullptr != m_pLocalCharacter.lock()));
		return false;
	}

	return Send_VehicleRidingRequest(vehicleId);
}

// 직접 호출 · CPlayerUIInput::Request_UseItem(PlayerUIInput.cpp)
// player.eCharacterClass 값을 m_eItemTargetingClass에 대응시켜 기록한다.
bool_t CPlayerController::Request_UseItem(const uint32_t requestSequence, const string& itemId)
{
	const auto character = m_pLocalCharacter.lock();
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	const auto* item = CItemCatalog::Find_ById(itemId);

	// 판단 1. m_pCommandSink의 멤버 Request_UseItem에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (m_eInputAuthority != INPUT_AUTHORITY::GAMEPLAY || !m_pCommandSink || !character || !item || !player.isValid ||
		player.isPreview || !player.iCurrentHp || Is_PlayerControlCaptured(player))
	{
		return false;
	}

	if (item->isGroundTargeted)
	{
		if (!m_pGroundTargetPreview || !CCombatHUDViewModel::Get().Has_Inventory() || GetForegroundWindow() != g_hWnd ||
			CGameInstance::Get().IsKeyboardInputBlocked() || CGameInstance::Get().IsMouseInputBlocked() ||
			CUIInputRouter::Get().Is_MouseClaimedThisFrame() || CUIInputRouter::Get().Is_TextInputActive() ||
			ImGui::GetIO().WantTextInput ||
			!Is_GroundTargetItemAvailable(*item, player, CCombatHUDViewModel::Get().Get_Inventory()))
		{
			return false;
		}

		Cancel_GroundTargeting();

		if (!m_pGroundTargetPreview->Begin(item->RangePreview, item->TargetPreview) ||
			!m_GroundTargeting.Begin_Item(itemId, requestSequence, item->fTargetRangeM))
		{
			Cancel_GroundTargeting();
			return false;
		}

		m_eItemTargetingClass = player.eCharacterClass;
		m_iItemTargetingLevel = CGameInstance::Get().Get_CurrentLevelID();
		m_wasTargetingLeftMouseDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(Engine::DIM::LB) & 0x80);
		m_wasTargetingRightMouseDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(Engine::DIM::RB) & 0x80);
		return true;
	}

	if (m_GroundTargeting.Is_Active())
	{
		return false;
	}

	LostArk::Shared::C2S_USE_ITEM request;
	request.iRequestSequence = requestSequence;
	request.strItemId = itemId;

	if (itemId == "BATTLE_HOLY_CHARM")
	{
		vector_t rayOrigin, rayDirection;

		// 판단 2. XMStoreFloat3도 rayDirection를 사용하므로 먼저 Try_PickWorldRay의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!m_ItemTargetResolver || !Try_PickWorldRay(rayOrigin, rayDirection))
		{
			return false;
		}

		float3_t origin, direction;

		XMStoreFloat3(&origin, rayOrigin);
		XMStoreFloat3(&direction, rayDirection);
		request.iTargetPlayerNetEntityId = m_ItemTargetResolver(origin, direction);

		if (request.iTargetPlayerNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID)
		{
			return false;
		}
	}

	return m_pCommandSink->Request_UseItem(request);
}

// 직접 호출 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp)
// request를 m_pCommandSink->Request_DebugGiveItem에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CPlayerController::Request_DebugGiveItem(
	const uint32_t requestSequence, const string& itemId, const uint32_t quantity)
{
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	// 판단 1. m_pCommandSink의 멤버 Request_DebugGiveItem에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pCommandSink || !player.isValid || player.isPreview || !CItemCatalog::Find_ById(itemId))
	{
		return false;
	}

	LostArk::Shared::C2S_DEBUG_GIVE_ITEM request;
	request.iRequestSequence = requestSequence;
	request.strItemId = itemId;
	request.iQuantity = quantity;

	return m_pCommandSink->Request_DebugGiveItem(request);
}

// 호출 위치 · CPlayerController::Update
// m_pCommandSink->Consume_VehicleRidingResult에 result를 인자로 전달한다.
void CPlayerController::Update_VehicleRiding(const bool_t inputAllowed, const bool_t useRawKeyboard)
{
	S2C_SET_VEHICLE_RIDING_RESULT result{};

	while (nullptr != m_pCommandSink && m_pCommandSink->Consume_VehicleRidingResult(result))
	{
		if (0u == m_pendingVehicleRidingSequence || result.iRequestSequence != m_pendingVehicleRidingSequence)
		{
			continue;
		}

		m_pendingVehicleRidingSequence = 0u;

		switch (result.eResult)
		{
		case VEHICLE_RIDING_RESULT::ACCEPTED:
			Log_VehicleRiding(0u == result.iActiveVehicleId ? "Dismounted." : "Mounted.");
			break;
		case VEHICLE_RIDING_RESULT::REJECTED_WORLD_NOT_ALLOWED:
			Log_VehicleRiding("Vehicles cannot be ridden in this area.");
			break;
		case VEHICLE_RIDING_RESULT::REJECTED_PLAYER_STATE:
			Log_VehicleRiding("Cannot mount right now.");
			break;
		case VEHICLE_RIDING_RESULT::REJECTED_UNKNOWN_VEHICLE:
			Log_VehicleRiding("The Server does not know this vehicle.");
			break;
		case VEHICLE_RIDING_RESULT::REJECTED_SAME_STATE:
			break;
		default:
			Log_VehicleRiding("The Server rejected the riding request.");
			break;
		}
	}

	const auto now = std::chrono::steady_clock::now();

	if (0u != m_pendingVehicleRidingSequence && now - m_vehicleRidingSentAt > std::chrono::seconds(5))
	{
		m_pendingVehicleRidingSequence = 0u;
	}

	const auto readKey = [this, useRawKeyboard](const uint8_t keyCode)
	{
		const int8_t state = m_CaptureInputGate.Is_Blocked(keyCode)
								 ? static_cast<int8_t>(0)
								 : (useRawKeyboard ? CGameInstance::Get().Get_DIKeyStateRaw(keyCode)
												   : CGameInstance::Get().Get_DIKeyState(keyCode));

		return 0 != (state & 0x80);
	};

	const bool_t isDown = readKey(DIK_H);
	const bool_t isDismountDown = readKey(DIK_R);
	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	const bool_t dismountPressed =
		inputAllowed && isDismountDown && !m_wasVehicleDismountKeyDown && INVALID_VEHICLE_ID != player.iVehicleId;
	const bool_t pressed = (inputAllowed && isDown && !m_wasVehicleKeyDown) || dismountPressed;

	m_wasVehicleKeyDown = isDown;
	m_wasVehicleDismountKeyDown = isDismountDown;

	if (!pressed || 0u != m_pendingVehicleRidingSequence || nullptr == m_pCommandSink)
	{
		return;
	}

	const shared_ptr<CCharacter> character = m_pLocalCharacter.lock();

	// 판단 1. Send_VehicleRidingRequest 호출에 필요한 player의 조건을 먼저 확인한다. !player.isValid || player.isPreview
	// || nullptr == character인 경우에는 이 호출을 끝낸다.
	if (!player.isValid || player.isPreview || nullptr == character)
	{
		return;
	}

	VEHICLE_ID requested = INVALID_VEHICLE_ID;

	if (INVALID_VEHICLE_ID == player.iVehicleId)
	{
		const VEHICLE_ACTOR_ENTRY* preferred = CActorCatalog::Find_Vehicle(s_iPreferredVehicleId);

		if (nullptr != preferred && nullptr != preferred->Find_Rider(character->Get_CharacterClass()))
		{
			requested = preferred->vehicleId;
		}

		for (const VEHICLE_ACTOR_ENTRY& vehicle : CActorCatalog::Get_Vehicles())
		{
			if (INVALID_VEHICLE_ID != requested)
			{
				break;
			}

			if (nullptr != vehicle.Find_Rider(character->Get_CharacterClass()))
			{
				requested = vehicle.vehicleId;
			}
		}

		if (INVALID_VEHICLE_ID == requested)
		{
			Log_VehicleRiding("No vehicle has a riding pose for this class yet.");
			return;
		}
	}

	(void)Send_VehicleRidingRequest(requested);
}

void CPlayerController::Update_VehicleFlightInput(bool_t inputAllowed, bool_t useRawKeyboard)
{
	constexpr uint8_t flightKeys[] = {DIK_W, DIK_A, DIK_S, DIK_D, DIK_SPACE, DIK_LCONTROL, DIK_RCONTROL};

	for (const uint8_t key : flightKeys)
	{
		m_VehicleFlightInputGate.Observe(key, 0 != (CGameInstance::Get().Get_DIKeyStateRaw(key) & 0x80), !inputAllowed);
	}

	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	if (!m_pCommandSink || player.iVehicleId != ANCIENT_SEA_VEHICLE_ID ||
		player.eVehicleFlightPhase != VEHICLE_FLIGHT_PHASE::FLYING)
	{
		m_VehicleFlightInputSentAt = {};
		m_LastVehicleFlightInput = {};
		m_VehicleFlightDirection = {};
		m_iVehicleFlightAxes = 0;
		return;
	}

	const auto down = [&](uint8_t key)
	{
		if (!inputAllowed || m_VehicleFlightInputGate.Is_Blocked(key) || m_CaptureInputGate.Is_Blocked(key))
		{
			return false;
		}

		return 0 != ((useRawKeyboard ? CGameInstance::Get().Get_DIKeyStateRaw(key)
									 : CGameInstance::Get().Get_DIKeyState(key)) &
					 0x80);
	};

	const float right = static_cast<float>(down(DIK_D)) - static_cast<float>(down(DIK_A));
	const float forward = static_cast<float>(down(DIK_W)) - static_cast<float>(down(DIK_S));
	const float vertical =
		static_cast<float>(down(DIK_SPACE)) - static_cast<float>(down(DIK_LCONTROL) || down(DIK_RCONTROL));

	// WASD 조합이 바뀌는 순간에 카메라 기준 이동 방향을 잡는다. 버튼을 계속
	// 누른 동안 추적 카메라 회전이나 수동 궤도 회전이 이동 방향에 되먹임되지 않게 한다.
	const int axes = static_cast<int>(right) + 3 * static_cast<int>(forward);

	// 판단 1. 비행 축이 직전 전송 상태와 달라졌는지 확인해 같은 방향을 누르고 있는 동안의 처리와 새 조향 입력을 구별한다.
	if (axes != m_iVehicleFlightAxes)
	{
		m_iVehicleFlightAxes = axes;
		m_VehicleFlightDirection = {};

		const matrix_t cameraWorld =
			XMMatrixInverse(nullptr, XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW)));

		vector_t cameraForward = XMVectorSetY(cameraWorld.r[2], 0.f);
		vector_t cameraRight = XMVectorSetY(cameraWorld.r[0], 0.f);

		if (XMVectorGetX(XMVector3LengthSq(cameraForward)) > .0001f &&
			XMVectorGetX(XMVector3LengthSq(cameraRight)) > .0001f)
		{
			vector_t direction = XMVector3Normalize(cameraRight) * right + XMVector3Normalize(cameraForward) * forward;
			const float length = XMVectorGetX(XMVector3Length(direction));

			if (std::isfinite(length) && length > .0001f)
			{
				XMStoreFloat3(&m_VehicleFlightDirection, direction / (std::max)(1.f, length));
			}
		}
	}

	float3_t input = m_VehicleFlightDirection;
	input.y = vertical;

	const auto now = std::chrono::steady_clock::now();
	const bool changed = std::abs(input.x - m_LastVehicleFlightInput.x) > .001f ||
						 std::abs(input.y - m_LastVehicleFlightInput.y) > .001f ||
						 std::abs(input.z - m_LastVehicleFlightInput.z) > .001f;

	if (!changed && now - m_VehicleFlightInputSentAt < std::chrono::milliseconds(100))
	{
		return;
	}

	if (changed && now - m_VehicleFlightInputSentAt < std::chrono::milliseconds(33) &&
		(input.x != 0.f || input.y != 0.f || input.z != 0.f))
	{
		return;
	}

	if (m_pCommandSink->Request_VehicleFlightInput(m_iNextMoveSequence, input.x, input.z, input.y))
	{
		if (!++m_iNextMoveSequence)
		{
			m_iNextMoveSequence = 1u;
		}

		m_VehicleFlightInputSentAt = now;
		m_LastVehicleFlightInput = input;
	}
}

// 호출 위치 · CPlayerController::Update
// 방향 벡터를 단위 길이로 정규화한다. 계산 입력은 transform->Get_State(STATE::LOOK)이다.
void CPlayerController::Poll_VehicleSkillSlots(
	const bool_t isKeyboardBlocked, const bool_t useRawKeyboard, const shared_ptr<CCharacter>& character)
{
	// CPlayerController::Poll_VehicleSkillSlots의 VehicleSlotKeys 표에서 한 행을 구성한다. pInputSlot, byKeyCode를 같은 행에서 읽는다.
	struct VEHICLE_SLOT_KEY
	{
		const char* pInputSlot;
		uint8_t byKeyCode;
	};
	static constexpr VEHICLE_SLOT_KEY VehicleSlotKeys[] = {
		{"SPACE", DIK_SPACE},
		{"Q", DIK_Q},
		{"W", DIK_W},
		{"E", DIK_E},
	};
	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	const VEHICLE_ACTOR_ENTRY* vehicle = CActorCatalog::Find_Vehicle(player.iVehicleId);
	bool_t submitted = false;

	for (size_t index = 0u; index < std::size(VehicleSlotKeys); ++index)
	{
		const VEHICLE_SLOT_KEY& slot = VehicleSlotKeys[index];
		const int8_t state = m_CaptureInputGate.Is_Blocked(slot.byKeyCode)
								 ? static_cast<int8_t>(0)
								 : (useRawKeyboard ? CGameInstance::Get().Get_DIKeyStateRaw(slot.byKeyCode)
												   : CGameInstance::Get().Get_DIKeyState(slot.byKeyCode));

		const bool_t isDown = 0 != (state & 0x80);
		const bool_t pressed = isDown && !m_wasVehicleSkillKeyDown[index];

		m_wasVehicleSkillKeyDown[index] = isDown;

		// 판단 1. vehicle의 멤버 Find_SkillBySlot에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (isKeyboardBlocked || !pressed || submitted || nullptr == vehicle || nullptr == character ||
			nullptr == m_pCommandSink)
		{
			continue;
		}

		if (player.eVehicleFlightPhase != LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED && slot.byKeyCode != DIK_E)
		{
			continue;
		}

		const VEHICLE_SKILL_ENTRY* skill = vehicle->Find_SkillBySlot(slot.pInputSlot);
		const shared_ptr<CTransform> transform = character->Get_Transform();

		if (nullptr == skill || nullptr == transform)
		{
			continue;
		}

		const vector_t position = transform->Get_State(STATE::POSITION);
		const vector_t look = XMVector3Normalize(transform->Get_State(STATE::LOOK));
		submitted = m_pCommandSink->Request_UseSkill(
			m_iNextActionSequence,
			skill->skillId,
			XMVectorGetX(position) + XMVectorGetX(look) * 5.f,
			XMVectorGetZ(position) + XMVectorGetZ(look) * 5.f);

		if (submitted && 0u == ++m_iNextActionSequence)
		{
			m_iNextActionSequence = 1u;
		}
	}
}

// 호출 위치 · CPlayerController::Update
// 방향 벡터를 단위 길이로 정규화한다. 계산 입력은 transform->Get_State(STATE::LOOK)이다.
void CPlayerController::Poll_WaterGunSlots(
	const bool_t isKeyboardBlocked, const bool_t useRawKeyboard, const shared_ptr<CCharacter>& character)
{
	// CPlayerController::Poll_WaterGunSlots의 WaterGunSlotKeys 표에서 한 행을 구성한다. cInputSlot, byKeyCode를 같은 행에서 읽는다.
	struct WATER_GUN_SLOT_KEY
	{
		char cInputSlot;
		uint8_t byKeyCode;
	};
	static constexpr WATER_GUN_SLOT_KEY WaterGunSlotKeys[] = {
		{'Q', DIK_Q},
		{'W', DIK_W},
		{'E', DIK_E},
		{'R', DIK_R},
	};
	bool_t submitted = false;

	for (size_t index = 0u; index < std::size(WaterGunSlotKeys); ++index)
	{
		const WATER_GUN_SLOT_KEY& slot = WaterGunSlotKeys[index];
		const int8_t state = m_CaptureInputGate.Is_Blocked(slot.byKeyCode)
								 ? static_cast<int8_t>(0)
								 : (useRawKeyboard ? CGameInstance::Get().Get_DIKeyStateRaw(slot.byKeyCode)
												   : CGameInstance::Get().Get_DIKeyState(slot.byKeyCode));

		const bool_t isDown = 0 != (state & 0x80);
		const bool_t pressed = isDown && !m_wasWaterGunKeyDown[index];

		m_wasWaterGunKeyDown[index] = isDown;

		// 판단 1. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (isKeyboardBlocked || !pressed || submitted || nullptr == character || nullptr == m_pCommandSink)
		{
			continue;
		}

		const LostArk::Shared::MAHARAKA_WATERGUN_SKILL* skill =
			LostArk::Shared::Find_MaharakaWaterGunSkillBySlot(slot.cInputSlot);
		const shared_ptr<CTransform> transform = character->Get_Transform();

		if (nullptr == skill || nullptr == transform)
		{
			continue;
		}

		const vector_t position = transform->Get_State(STATE::POSITION);
		float3_t aim{};

		if (!Try_PickGroundPlane(XMVectorGetY(position), aim))
		{
			const vector_t look = XMVector3Normalize(transform->Get_State(STATE::LOOK));
			aim.x = XMVectorGetX(position) + XMVectorGetX(look) * 5.f;
			aim.y = XMVectorGetY(position);
			aim.z = XMVectorGetZ(position) + XMVectorGetZ(look) * 5.f;
		}

		submitted = m_pCommandSink->Request_UseSkill(m_iNextActionSequence, skill->iSkillId, aim.x, aim.z);

		if (submitted && 0u == ++m_iNextActionSequence)
		{
			m_iNextActionSequence = 1u;
		}
	}
}

// 호출 위치 · CPlayerController::Update_VehicleRiding
// Write_EffectFailureDiagnostic에 "vehicle.riding"를 인자로 전달한다.
bool_t CPlayerController::Send_VehicleRidingRequest(const uint32_t vehicleId)
{
	// 판단 1. m_pendingVehicleRidingSequence 갱신에 필요한 m_nextVehicleRidingSequence의 조건을 먼저 확인한다.
	// !m_pCommandSink->Request_SetVehicleRiding(m_nextVehicleRidingSequence, vehicleId)인 경우에는 false를
	// 반환한다.
	if (!m_pCommandSink->Request_SetVehicleRiding(m_nextVehicleRidingSequence, vehicleId))
	{
		Log_VehicleRiding("Could not send the riding request.");
		return false;
	}

	m_pendingVehicleRidingSequence = m_nextVehicleRidingSequence;
	Write_EffectFailureDiagnostic(
		"vehicle.riding",
		"request sent vehicleId=" + std::to_string(vehicleId) +
			" sequence=" + std::to_string(m_nextVehicleRidingSequence));
	m_vehicleRidingSentAt = std::chrono::steady_clock::now();

	if (0u == ++m_nextVehicleRidingSequence)
	{
		m_nextVehicleRidingSequence = 1u;
	}

	return true;
}
NS_END

// 대표 호출 위치 · CPlayerController::Update_HonorTitle
// 명예 칭호 처리 결과에 Client 식별 접두사를 붙여 디버그 출력에 남긴다.
static void Log_HonorTitle(const char* status)
{
	OutputDebugStringA((string("[Client][HonorTitle] ") + status + "\n").c_str());
}

NS_BEGIN(Client)
// commandSink 값을 m_pCommandSink에 기록한다.
void CPlayerController::Set_CommandSink(const shared_ptr<IPlayerCommandSink>& commandSink)
{
	if (m_pCommandSink != commandSink)
	{
		m_eInputAuthority = INPUT_AUTHORITY::OBSERVE_ONLY;
		Cancel_GroundTargeting();
		m_iLastMarioMoveDirection = 0;
		m_pendingVehicleRidingSequence = 0u;
		m_pendingHonorTitleSequence = 0u;
		m_pendingMarioReturnSequence = 0u;
		m_MarioReturnStatus.clear();
		m_pendingDebugMarioJumpSequence = 0u;
		m_debugMarioJumpStatus.clear();
	}

	if (m_pCommandSink != commandSink)
	{
		Cancel_DebugPlayerPlacement();
		m_pendingDebugPlacementSequence = 0u;
		m_debugPlacementSucceeded = false;
		m_debugPlacementStatus.clear();
#ifdef _DEBUG
		m_pendingDebugMadnessFormSequence = 0u;
#endif
		m_debugMadnessFormStatus.clear();
	}

	m_pCommandSink = commandSink;
}

void CPlayerController::Set_AllowCapturedKeyboardInput(bool_t allow)
{
	m_allowCapturedKeyboardInput = allow;
}

bool_t CPlayerController::Request_Revive()
{
	// 판단 1. m_pCommandSink의 멤버 Request_RevivePlayer에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCommandSink)
	{
		return false;
	}

	const bool_t captured = Is_PlayerControlCaptured(CCombatHUDViewModel::Get().Get_Player());

	if (!Try_SubmitUncapturedPlayerCommand(
			captured,
			[this]()
			{
				return m_pCommandSink->Request_RevivePlayer(m_iNextActionSequence);
			}))
	{
		return false;
	}

	++m_iNextActionSequence;

	if (0u == m_iNextActionSequence)
	{
		m_iNextActionSequence = 1u;
	}

	return true;
}

void CPlayerController::Set_MovementSurfaceResolver(MOVEMENT_SURFACE_RESOLVER resolver)
{
	m_MovementSurfaceResolver = std::move(resolver);
}

void CPlayerController::Set_ItemTargetResolver(ITEM_TARGET_RESOLVER resolver)
{
	m_ItemTargetResolver = std::move(resolver);
}

// 직접 호출 · CPlayerWindowSet::Update_LocalPlayerWindows(PlayerHUDWindows.cpp)
// m_pCommandSink가 null인 경우 또는 0u 값이 m_pendingHonorTitleSequence와 다른 경우 false를 반환한다. 입력 titleId와 m_nextHonorTitleSequence를 m_pCommandSink->Request_SetHonorTitle에 전달한다.
bool_t CPlayerController::Request_HonorTitle(const uint32_t titleId)
{
	// 판단 1. m_pCommandSink의 멤버 Request_SetHonorTitle에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pCommandSink || 0u != m_pendingHonorTitleSequence)
	{
		return false;
	}

	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	if (!player.isValid || player.isPreview || titleId == player.iHonorTitleId || nullptr == m_pLocalCharacter.lock())
	{
		return false;
	}

	if (!m_pCommandSink->Request_SetHonorTitle(m_nextHonorTitleSequence, titleId))
	{
		Log_HonorTitle("Could not send the title request.");
		return false;
	}

	m_pendingHonorTitleSequence = m_nextHonorTitleSequence;
	m_honorTitleSentAt = std::chrono::steady_clock::now();

	if (0u == ++m_nextHonorTitleSequence)
	{
		m_nextHonorTitleSequence = 1u;
	}

	return true;
}

// 직접 호출 · CPlayerWindowSet::Update_Minimap(PlayerHUDWindows.cpp)
// m_pCommandSink가 null인 경우 또는 0u 값이 holeId와 같은 경우 false를 반환한다. 입력 holeId와 m_nextSquareHoleSequence를 m_pCommandSink->Request_UseSquareHole에 전달한다.
bool_t CPlayerController::Request_UseSquareHole(const uint16_t holeId, const bool_t finishedColosseumReturn)
{
	// 판단 1. m_pCommandSink의 멤버 Request_UseSquareHole에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pCommandSink || 0u == holeId)
	{
		return false;
	}

	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	if (!player.isValid || player.isPreview ||
		(!finishedColosseumReturn && LostArk::Shared::PLAYER_ACTION_STATE::NONE != player.eAction) ||
		nullptr == m_pLocalCharacter.lock())
	{
		return false;
	}

	if (!m_pCommandSink->Request_UseSquareHole(m_nextSquareHoleSequence, holeId))
	{
		return false;
	}

	if (0u == ++m_nextSquareHoleSequence)
	{
		m_nextSquareHoleSequence = 1u;
	}

	return true;
}

// 호출 위치 · CPlayerController::Update
bool_t CPlayerController::Update_MarioControls(const bool_t gameplayCommandsEnabled)
{
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	const bool_t active = player.isValid && !player.isPreview && 0u != player.iMarioStage;
	const bool_t inputAllowed = active && gameplayCommandsEnabled && GetForegroundWindow() == g_hWnd &&
								!CGameInstance::Get().IsKeyboardInputBlocked() && !ImGui::GetIO().WantTextInput &&
								!CUIInputRouter::Get().Is_TextInputActive() && !Is_PlayerControlCaptured(player);

	const bool_t leftDown = 0 != (CGameInstance::Get().Get_DIKeyStateRaw(DIK_LEFT) & 0x80);

	const bool_t rightDown = 0 != (CGameInstance::Get().Get_DIKeyStateRaw(DIK_RIGHT) & 0x80);

	m_CaptureInputGate.Observe(DIK_LEFT, leftDown, !inputAllowed);
	m_CaptureInputGate.Observe(DIK_RIGHT, rightDown, !inputAllowed);

	const bool_t left = inputAllowed && leftDown && !m_CaptureInputGate.Is_Blocked(DIK_LEFT);
	const bool_t right = inputAllowed && rightDown && !m_CaptureInputGate.Is_Blocked(DIK_RIGHT);
	int8_t direction = left == right ? 0 : (left ? -1 : 1);

	if (0 != direction)
	{
		m_iMarioFacing = direction;
	}

	// 포커스된 저작 창은 텍스트 편집 중이 아니어도 키보드를 점유할 수
	// 있다. 명시적 복귀 단축키만 그 포커스를 통과하고 텍스트 필드·활성
	// 위젯·자유 카메라·백그라운드 창·구속 상태는 통과하지 않는다.
	const bool_t returnInputAllowed = active && gameplayCommandsEnabled && GetForegroundWindow() == g_hWnd &&
									  !ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive() &&
									  !ImGui::IsAnyItemActive() && !Is_PlayerControlCaptured(player);

	const bool_t returnSubmitted = Update_MarioReturn(returnInputAllowed);
	const bool_t jumpSubmitted =
		Update_DebugMarioJump(inputAllowed && !returnSubmitted && !m_pendingMarioReturnSequence);

	// 판단 1. 복귀 명령의 응답을 기다리는 동안에는 같은 캐릭터의 마리오 이동 요청을 추가하지 않는다.
	if (returnSubmitted || m_pendingMarioReturnSequence || jumpSubmitted || 0u == player.iCurrentHp ||
		PLAYER_ACTION_STATE::NONE != player.eAction)
	{
		direction = 0;
	}

	const auto now = std::chrono::steady_clock::now();
	const bool_t shouldSend = direction != m_iLastMarioMoveDirection ||
							  (0 != direction && now - m_MarioMoveSentAt >= std::chrono::milliseconds(100));

	if (nullptr != m_pCommandSink && shouldSend)
	{
		const MARIO_DIRECTION intent =
			direction < 0 ? MARIO_DIRECTION::LEFT : (direction > 0 ? MARIO_DIRECTION::RIGHT : MARIO_DIRECTION::STOP);

		if (m_pCommandSink->Request_MarioMove(m_iNextMarioMoveSequence, intent))
		{
			m_iLastMarioMoveDirection = direction;
			m_MarioMoveSentAt = now;

			if (0u == ++m_iNextMarioMoveSequence)
			{
				m_iNextMarioMoveSequence = 1u;
			}
		}
	}

	return active;
}

void CPlayerController::Update_HonorTitle()
{
	S2C_SET_HONOR_TITLE_RESULT result{};

	while (nullptr != m_pCommandSink && m_pCommandSink->Consume_HonorTitleResult(result))
	{
		// 판단 1. 칭호 응답은 보류 중인 요청의 일련번호와 맞아야 한다. 늦게 온 이전 응답으로 현재 요청의 결과를 바꾸지 않는다.
		if (0u == m_pendingHonorTitleSequence || result.iRequestSequence != m_pendingHonorTitleSequence)
		{
			continue;
		}

		m_pendingHonorTitleSequence = 0u;

		switch (result.eResult)
		{
		case HONOR_TITLE_RESULT::ACCEPTED:
			Log_HonorTitle(0u == result.iActiveHonorTitleId ? "Title removed." : "Title changed.");
			break;
		case HONOR_TITLE_RESULT::REJECTED_UNKNOWN_TITLE:
			Log_HonorTitle("The Server does not know this title.");
			break;
		case HONOR_TITLE_RESULT::REJECTED_SAME_STATE:
			break;
		default:
			Log_HonorTitle("The Server rejected the title request.");
			break;
		}
	}

	if (0u != m_pendingHonorTitleSequence &&
		std::chrono::steady_clock::now() - m_honorTitleSentAt > std::chrono::seconds(5))
	{
		m_pendingHonorTitleSequence = 0u;
	}
}

// 호출 위치 · CPlayerController::Update
bool_t CPlayerController::Poll_InteractKey(const bool_t isKeyboardBlocked, const bool_t useRawKeyboard)
{
	const int8_t state = m_CaptureInputGate.Is_Blocked(DIK_G)
							 ? static_cast<int8_t>(0)
							 : (useRawKeyboard ? CGameInstance::Get().Get_DIKeyStateRaw(DIK_G)
											   : CGameInstance::Get().Get_DIKeyState(DIK_G));

	const bool_t isDown = 0 != (state & 0x80);
	const bool_t pressed = !isKeyboardBlocked && isDown && !m_wasInteractKeyDown;

	/* 차단 중에도 해제를 기록해 차단 해제 직후 과거
	   입력이 새 동작으로 실행되지 않게 한다. */
	m_wasInteractKeyDown = isDown;

	return pressed;
}

// 호출 위치 · CPlayerController::Update
void CPlayerController::Submit_InteractIfOffered(const bool_t isKeyboardBlocked, const bool_t useRawKeyboard)
{
	const shared_ptr<IPlayerCommandSink> commandSink = m_pCommandSink;

	if (!Poll_InteractKey(isKeyboardBlocked, useRawKeyboard) || nullptr == commandSink)
	{
		return;
	}

	/* 서버가 지금 제시한 박스에 응답한다. 제안이 없으면
	   INTERACT_TRIGGER_HERE_ID로 보내 서버가
	   플레이어 위치의 G 전용 박스를 검사한다. 해당 박스 밖이면
	   아무 동작도 하지 않는다. */
	const string& offered = CCombatHUDViewModel::Get().Get_InteractPromptTriggerId();

	const string requested = offered.empty() ? string(LostArk::Shared::INTERACT_TRIGGER_HERE_ID) : offered;

	if (commandSink->Request_InteractTrigger(m_iNextActionSequence, requested))
	{
		++m_iNextActionSequence;

		// 판단 1. 상호작용 요청 번호에서 0은 미지정 값으로 남긴다. 마지막 번호 다음에 정수가 순환하더라도 유효한 새 번호를 준비한다.
		if (0 == m_iNextActionSequence)
		{
			m_iNextActionSequence = 1;
		}
	}
}

// 호출 위치 · CPlayerController::Update_MarioControls
// m_pCommandSink->Request_MarioReturn에 m_nextMarioReturnSequence를 넘겨 요청을 제출한다.
bool_t CPlayerController::Update_MarioReturn(const bool_t gameplayCommandsEnabled)
{
	const bool_t down = 0 != (CGameInstance::Get().Get_DIKeyStateRaw(DIK_0) & 0x80);

	const bool_t pressed = down && !m_wasMarioReturnDown;

	m_wasMarioReturnDown = down;

	if (m_pCommandSink)
	{
		S2C_MARIO_RETURN_RESULT result{};

		while (m_pCommandSink->Consume_MarioReturnResult(result))
		{
			// 판단 1. result.iClientSequence와 m_pendingMarioReturnSequence가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서
			// 건너뛴다.
			if (!m_pendingMarioReturnSequence || result.iClientSequence != m_pendingMarioReturnSequence ||
				result.eWorldId != WORLD_ID::KOUKUSAYDON_ARENA)
			{
				continue;
			}

			m_pendingMarioReturnSequence = 0u;

			switch (result.eResult)
			{
			case MARIO_RETURN_RESULT::ACCEPTED:
				m_MarioReturnStatus = "Returning to Gate 3. Phase 2 waits for landing and all three patterns.";
				break;
			case MARIO_RETURN_RESULT::REJECTED_WRONG_WORLD:
				m_MarioReturnStatus = "Return requires the KoukuSaydon arena.";
				break;
			case MARIO_RETURN_RESULT::REJECTED_PLAYER_STATE:
				m_MarioReturnStatus = "Finish the current move or action before pressing 0 to return.";
				break;
			case MARIO_RETURN_RESULT::REJECTED_STALE_SEQUENCE:
				m_MarioReturnStatus = "Server rejected an old return request.";
				break;
			case MARIO_RETURN_RESULT::REJECTED_OUTSIDE_MARIO:
				m_MarioReturnStatus = "Return requires an active Mario entry.";
				break;
			case MARIO_RETURN_RESULT::REJECTED_DESTINATION:
				m_MarioReturnStatus = "Gate 3 return is unavailable or blocked; the player remains in Mario.";
				break;
			default:
				m_MarioReturnStatus = "Unsupported Mario return result.";
				break;
			}
		}
	}

	if (m_pendingMarioReturnSequence &&
		std::chrono::steady_clock::now() - m_MarioReturnSentAt > std::chrono::seconds(5))
	{
		m_pendingMarioReturnSequence = 0u;
		m_MarioReturnStatus = "No Server return reply. Press 0 again to retry.";
	}

	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	if (!pressed || !player.isValid || player.isPreview)
	{
		return false;
	}

	if (!player.iMarioStage)
	{
		m_MarioReturnStatus = "0 return requires an active Server Mario entry.";
		return false;
	}

	if (!gameplayCommandsEnabled || m_GroundTargeting.Is_Active())
	{
		m_MarioReturnStatus =
			"0 return is blocked while editing, using free/cinematic camera, or player control is captured. Release 0 and retry in gameplay.";
		return false;
	}

	if (m_pendingMarioReturnSequence)
	{
		return false;
	}

	if (!player.iCurrentHp || player.eAction != PLAYER_ACTION_STATE::NONE)
	{
		m_MarioReturnStatus = "Finish the current move or action before pressing 0 to return.";
		return false;
	}

	// 판단 2. m_pCommandSink의 멤버 Request_MarioReturn에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pCommandSink)
	{
		m_MarioReturnStatus = "Mario return has no active Server command connection.";
		return false;
	}

	if (!m_pCommandSink->Request_MarioReturn(m_nextMarioReturnSequence))
	{
		m_MarioReturnStatus = "Could not send the Mario return request.";
		return false;
	}

	m_pendingMarioReturnSequence = m_nextMarioReturnSequence;

	if (!++m_nextMarioReturnSequence)
	{
		m_nextMarioReturnSequence = 1u;
	}

	m_MarioReturnSentAt = std::chrono::steady_clock::now();
	m_MarioReturnStatus = "Waiting for Server approval to return to Gate 3...";

	return true;
}
NS_END

#ifdef _DEBUG
NS_BEGIN(Client)

bool_t CPlayerController::Request_DebugKillSelf()
{
	// 판단 1. m_pCommandSink의 멤버 Request_DebugKillSelf에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCommandSink)
	{
		return false;
	}

	const bool_t captured = Is_PlayerControlCaptured(CCombatHUDViewModel::Get().Get_Player());

	if (!Try_SubmitUncapturedPlayerCommand(
			captured,
			[this]()
			{
				return m_pCommandSink->Request_DebugKillSelf(m_iNextActionSequence);
			}))
	{
		return false;
	}

	++m_iNextActionSequence;

	if (0u == m_iNextActionSequence)
	{
		m_iNextActionSequence = 1u;
	}

	return true;
}

NS_END
#endif

// 직접 호출 · CDevTool_Manager::Render_ArenaCameraAndPlayerControls(LevelNavigationPanel.cpp)
#ifdef _DEBUG
NS_BEGIN(Client)

bool_t CPlayerController::Begin_DebugPlayerPlacement(const LostArk::Shared::WORLD_ID worldId)
{
	if (m_eInputAuthority != INPUT_AUTHORITY::DEBUG_PLACEMENT || Is_DebugPlayerPlacementPending() ||
		m_pLocalCharacter.expired() || nullptr == m_pCommandSink ||
		(WORLD_ID::VALTAN_ARENA != worldId && WORLD_ID::KOUKUSAYDON_ARENA != worldId && WORLD_ID::BERN != worldId))
	{
		if (!Is_DebugPlayerPlacementPending())
		{
			m_debugPlacementStatus = "Move Player requires a live player and F6 free camera.";
		}

		return false;
	}

	Cancel_GroundTargeting();
	m_debugPlacementWorld = worldId;
	m_debugPlacementArmed = true;
	// 버튼을 누른 손을 한 번 뗀 뒤에야 뷰포트가 다음 클릭을 소비할 수 있다.
	m_wasDebugPlacementLeftDown = true;
	m_debugPlacementStatus = "Click visible ground once. Esc or right-click cancels.";

	return true;
}

NS_END

#endif

NS_BEGIN(Client)
// m_debugPlacementArmed를 false로 되돌린다.
void CPlayerController::Cancel_DebugPlayerPlacement()
{
	if (m_debugPlacementArmed)
	{
		m_debugPlacementStatus = "Player placement cancelled.";
	}

	m_debugPlacementArmed = false;
}

// false 값을 m_debugPlacementArmed에 기록한다.
void CPlayerController::Retire_DebugPlayerPlacementRequest(const string& reason)
{
	m_pendingDebugPlacementSequence = 0u;
	m_debugPlacementArmed = false;
	m_debugPlacementSucceeded = false;
	m_debugPlacementReplyDelayed = false;
	m_debugPlacementStatus = reason;
}

// 직접 호출 · CLevel_KoukuSaydonArena::Debug_ActivateGate(Level_KoukuSaydonArena.cpp)
bool_t CPlayerController::Request_DebugTeleportToPosition(
	const LostArk::Shared::WORLD_ID worldId, const f32_t x, const f32_t y, const f32_t z)
{
#ifndef _DEBUG
	if (WORLD_ID::VALTAN_ARENA != worldId && WORLD_ID::KOUKUSAYDON_ARENA != worldId)
	{
		return false;
	}
#endif
	// 판단 1. x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (Is_DebugPlayerPlacementPending() || m_pLocalCharacter.expired() || nullptr == m_pCommandSink ||
		(WORLD_ID::VALTAN_ARENA != worldId && WORLD_ID::KOUKUSAYDON_ARENA != worldId && WORLD_ID::BERN != worldId) ||
		!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
	{
		if (!Is_DebugPlayerPlacementPending())
		{
			m_debugPlacementStatus = "Gate placement requires a live player connection.";
		}

		return false;
	}

	Cancel_DebugPlayerPlacement();
	m_debugPlacementWorld = worldId;
	m_debugPlacementSucceeded = false;

	// 판단 2. 의도만 제출한다. 바닥 투영과 위치 초기화, 그 결과 스냅샷은 서버가 소유한다.
	if (!m_pCommandSink->Request_DebugTeleportToPosition(m_nextDebugPlacementSequence, x, y, z))
	{
		m_debugPlacementStatus = "Could not send gate placement request.";
		return false;
	}

	m_pendingDebugPlacementSequence = m_nextDebugPlacementSequence;

	if (0u == ++m_nextDebugPlacementSequence)
	{
		m_nextDebugPlacementSequence = 1u;
	}

	m_debugPlacementSentAt = std::chrono::steady_clock::now();
	m_debugPlacementReplyDelayed = false;
	m_debugPlacementStatus = "Waiting for Server gate placement approval...";

	return true;
}

// LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA 값을 m_debugPlacementWorld에 기록한다. m_pCommandSink->Request_DebugReturnToKoukuStart에 m_nextDebugPlacementSequence를 넘겨 요청을 제출한다.
bool_t CPlayerController::Request_DebugReturnToKoukuStart()
{
	// 판단 1. m_pCommandSink의 멤버 Request_DebugReturnToKoukuStart에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (Is_DebugPlayerPlacementPending() || m_pLocalCharacter.expired() || nullptr == m_pCommandSink)
	{
		if (!Is_DebugPlayerPlacementPending())
		{
			m_debugPlacementStatus = "Arena start requires a live player connection.";
		}

		return false;
	}

	Cancel_DebugPlayerPlacement();
	m_debugPlacementWorld = LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA;
	m_debugPlacementSucceeded = false;

	if (!m_pCommandSink->Request_DebugReturnToKoukuStart(m_nextDebugPlacementSequence))
	{
		m_debugPlacementStatus = "Could not send the authored arena start request.";
		return false;
	}

	m_pendingDebugPlacementSequence = m_nextDebugPlacementSequence;

	if (0u == ++m_nextDebugPlacementSequence)
	{
		m_nextDebugPlacementSequence = 1u;
	}

	m_debugPlacementSentAt = std::chrono::steady_clock::now();
	m_debugPlacementReplyDelayed = false;
	m_debugPlacementStatus = "Waiting for Server arena start reset approval...";

	return true;
}

// Workbench는 위치와 재생 식별자만 보내고, 실제 이동·중복 방지·roster 선택은 Server가 맡는다.
// 직접 호출 · CSequencePlaybackSession::Sample_Arrivals(SequencePlaybackSession.cpp)
bool_t CPlayerController::Request_KoukuRoomPlayerArrival(
	const uint32_t requestSequence,
	const uint32_t runEpoch,
	const string& rootPatternId,
	const string& occurrenceId,
	const uint32_t playerSlot,
	const f32_t x,
	const f32_t y,
	const f32_t z,
	string& outStatus)
{
	// 판단 1. x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pCommandSink || m_pLocalCharacter.expired() || !requestSequence || !runEpoch || playerSlot > 3u ||
		rootPatternId.empty() || occurrenceId.empty() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
	{
		outStatus = "Room player arrival requires a connected player and valid Sequence occurrence.";
		return false;
	}

	C2S_DEBUG_WORLD_PLAYBACK request{};
	request.iRequestSequence = requestSequence;
	request.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
	request.eOperation = DEBUG_WORLD_PLAYBACK_OPERATION::PLACE_ROOM_PLAYER;
	request.strTargetId = rootPatternId;
	request.iRunEpoch = runEpoch;
	request.strOccurrenceId = occurrenceId;
	request.iRoomPlayerSlot = static_cast<uint8_t>(playerSlot);
	request.fPositionX = x;
	request.fPositionY = y;
	request.fPositionZ = z;

	if (!m_pCommandSink->Request_DebugWorldPlayback(request))
	{
		outStatus = "Could not send Server room player arrival request.";
		return false;
	}

	outStatus = "Waiting for Server room player arrival approval.";

	return true;
}
NS_END

// 직접 호출 · CDevTool_Manager::Render_KoukuSaydonArenaControls(RaidArenaControls.cpp)
// 입력 cellMask와 m_iNextActionSequence, reset를 m_pCommandSink->Request_DebugBingoFill에 전달한다.
#ifdef _DEBUG
NS_BEGIN(Client)

bool_t CPlayerController::Request_DebugBingoFill(const uint32_t cellMask, const bool_t reset)
{
	if (m_pLocalCharacter.expired() || nullptr == m_pCommandSink ||
		!m_pCommandSink->Request_DebugBingoFill(m_iNextActionSequence, cellMask, reset))
	{
		return false;
	}

	if (0u == ++m_iNextActionSequence)
	{
		m_iNextActionSequence = 1u;
	}

	return true;
}

bool_t CPlayerController::Request_DebugBingoBomb()
{
	if (m_pLocalCharacter.expired() || nullptr == m_pCommandSink ||
		!m_pCommandSink->Request_DebugBingoBomb(m_iNextActionSequence))
	{
		return false;
	}

	if (0u == ++m_iNextActionSequence)
	{
		m_iNextActionSequence = 1u;
	}

	return true;
}

bool_t CPlayerController::Request_DebugBingoHammer()
{
	if (m_pLocalCharacter.expired() || nullptr == m_pCommandSink ||
		!m_pCommandSink->Request_DebugBingoHammer(m_iNextActionSequence))
	{
		return false;
	}

	if (0u == ++m_iNextActionSequence)
	{
		m_iNextActionSequence = 1u;
	}

	return true;
}

// 직접 호출 · CDevTool_Manager::Render_WaveMonsterButtons(RaidArenaControls.cpp)
// 입력 button와 m_iNextActionSequence를 m_pCommandSink->Request_DebugResummonWaveMonsters에 전달한다.
bool_t CPlayerController::Request_DebugResummonWaveMonsters(const LostArk::Shared::WAVE_MONSTER_BUTTON button)
{
	if (m_pLocalCharacter.expired() || nullptr == m_pCommandSink ||
		!m_pCommandSink->Request_DebugResummonWaveMonsters(m_iNextActionSequence, button))
	{
		return false;
	}

	if (0u == ++m_iNextActionSequence)
	{
		m_iNextActionSequence = 1u;
	}

	return true;
}

NS_END

#endif

NS_BEGIN(Client)
// 직접 호출 · CLevel_KoukuSaydonArena::Update_GateCommandResults(Level_KoukuSaydonArena.cpp)
// 입력 mode와 m_iNextActionSequence를 m_pCommandSink->Request_DebugKoukuHudMode에 전달한다.
bool_t CPlayerController::Request_DebugKoukuHudMode(const LostArk::Shared::KOUKU_HUD_MODE mode)
{
	if (m_pLocalCharacter.expired() || nullptr == m_pCommandSink ||
		!m_pCommandSink->Request_DebugKoukuHudMode(m_iNextActionSequence, mode))
	{
		m_debugMadnessFormStatus = "Could not send Clown HUD mode request.";
		return false;
	}

	if (0u == ++m_iNextActionSequence)
	{
		m_iNextActionSequence = 1u;
	}

	m_debugMadnessFormStatus = "Waiting for Server HUD and avatar state...";

	return true;
}
NS_END

// 직접 호출 · CDevTool_Manager::Render_KoukuSaydonArenaControls(RaidArenaControls.cpp)
#ifdef _DEBUG
NS_BEGIN(Client)

bool_t CPlayerController::Request_DebugMadnessForm(const LostArk::Shared::PLAYER_MADNESS_FORM form)
{
	// 판단 1. m_pCommandSink의 멤버 Request_DebugMadnessForm에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (Is_DebugMadnessFormPending() || m_pLocalCharacter.expired() || nullptr == m_pCommandSink ||
		!LostArk::Shared::Is_Valid_PlayerMadnessForm(form))
	{
		if (!Is_DebugMadnessFormPending())
		{
			m_debugMadnessFormStatus = "Avatar change requires a live player connection.";
		}

		return false;
	}

	// 판단 2. 변신 요청만 제출한다. 형태는 서버가 정하고 몸체 교체는 복제 스냅샷에서 이루어진다.
	if (!m_pCommandSink->Request_DebugMadnessForm(m_nextDebugMadnessFormSequence, form))
	{
		m_debugMadnessFormStatus = "Could not send the avatar change request.";
		return false;
	}

	m_pendingDebugMadnessFormSequence = m_nextDebugMadnessFormSequence;

	if (0u == ++m_nextDebugMadnessFormSequence)
	{
		m_nextDebugMadnessFormSequence = 1u;
	}

	m_debugMadnessFormStatus = "Waiting for the Server avatar verdict...";

	return true;
}

// 로컬 캐릭터와 명령 제출 경로를 확인해 디버그 에스더 요청을 보낸다. 제출에 쓰는 행동 순번은 0을 피한다.
// 직접 호출 위치 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp).
bool_t CPlayerController::Request_DebugUseEsther(const LostArk::Shared::ESTHER_ID esther)
{
	const shared_ptr<CCharacter> character = m_pLocalCharacter.lock();

	// 판단 1. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == character || nullptr == m_pCommandSink || !LostArk::Shared::Is_Valid_EstherId(esther))
	{
		return false;
	}

	const shared_ptr<CTransform> transform = character->Get_Transform();

	// 판단 2. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == transform)
	{
		return false;
	}

	const vector_t position = transform->Get_State(STATE::POSITION);
	const vector_t look = XMVector3Normalize(transform->Get_State(STATE::LOOK));

	if (!m_pCommandSink->Request_DebugUseEsther(
			m_iNextActionSequence,
			esther,
			XMVectorGetX(position) + XMVectorGetX(look) * 5.f,
			XMVectorGetZ(position) + XMVectorGetZ(look) * 5.f))
	{
		return false;
	}

	if (0u == ++m_iNextActionSequence)
	{
		m_iNextActionSequence = 1u;
	}

	return true;
}

NS_END

#endif

NS_BEGIN(Client)
// 직접 호출 · CLevel_Bern::Initialize(Level_Bern.cpp)
// m_pGroundTargetPreview가 유효한 경우 true를 반환한다.
bool_t CPlayerController::Initialize_TargetingPreview(const uint32_t levelIndex)
{
	if (nullptr != m_pGroundTargetPreview)
	{
		return true;
	}

	// 판단 1. m_pGroundTargetPreview 갱신에 필요한 levelIndex의 조건을 먼저 확인한다. levelIndex >= ETOUI(LEVEL::END)인
	// 경우에는 false를 반환한다.
	if (levelIndex >= ETOUI(LEVEL::END))
	{
		return false;
	}

	CGameObject::GAMEOBJECT_DESC desc{};
	shared_ptr<CGameObject> object;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::STATIC),
				CSkillGroundTargetPreview::PROTOTYPE_TAG,
				levelIndex,
				TEXT("Layer_SkillGroundTargetPreview"),
				&desc,
				&object)))
	{
		return false;
	}

	m_pGroundTargetPreview = dynamic_pointer_cast<CSkillGroundTargetPreview>(object);

	if (nullptr == m_pGroundTargetPreview)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, TEXT("Layer_SkillGroundTargetPreview"), object);
		return false;
	}

	return true;
}

// 직접 호출 · CLevel_Bern::Initialize(Level_Bern.cpp)
// m_pClickMoveEffect가 유효한 경우 true를 반환한다. clickMoveEffect의 내용을 m_pClickMoveEffect로 이동해 보관한다. 입력 levelIndex를 clickMoveEffect->Initialize_Effects에 전달한다.
bool_t CPlayerController::Initialize_ClickMoveEffect(const uint32_t levelIndex)
{
	if (nullptr != m_pClickMoveEffect)
	{
		return true;
	}

	// 판단 1. m_pClickMoveEffect 갱신에 필요한 levelIndex의 조건을 먼저 확인한다. levelIndex >= ETOUI(LEVEL::END)인 경우에는
	// false를 반환한다.
	if (levelIndex >= ETOUI(LEVEL::END))
	{
		return false;
	}

	CGameObject::GAMEOBJECT_DESC desc{};
	shared_ptr<CGameObject> object;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::STATIC),
				CClickMoveEffect::PROTOTYPE_TAG,
				levelIndex,
				TEXT("Layer_ClickMoveEffect"),
				&desc,
				&object)))
	{
		return false;
	}

	shared_ptr<CClickMoveEffect> clickMoveEffect = dynamic_pointer_cast<CClickMoveEffect>(object);

	// 판단 2. m_pClickMoveEffect 갱신은 Initialize_Effects 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할
	// 수 없다.
	if (nullptr == clickMoveEffect || !clickMoveEffect->Initialize_Effects(levelIndex))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, TEXT("Layer_ClickMoveEffect"), object);
		return false;
	}

	m_pClickMoveEffect = std::move(clickMoveEffect);

	return true;
}

void CPlayerController::Suppress_MoveClickThisFrame()
{
	m_isMoveClickSuppressed = true;
}

bool_t CPlayerController::Try_PickGroundPlane(f32_t groundY, float3_t& outPosition)
{
	//추후 navigation 사용해서 피킹과 스킬 사용에 따른 collider와도 연동을 시킨다.
	vector_t nearPoint{}, direction{};

	// 판단 1. XMVectorGetY도 direction를 사용하므로 먼저 Try_PickWorldRay의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Try_PickWorldRay(nearPoint, direction))
	{
		return false;
	}

	const f32_t directionY = XMVectorGetY(direction);

	// 판단 2. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
	if (std::abs(directionY) < 0.00001f)
	{
		return false;
	}

	const f32_t distance = (groundY - XMVectorGetY(nearPoint)) / directionY;

	if (distance < 0.f)
	{
		return false;
	}

	XMStoreFloat3(&outPosition, nearPoint + direction * distance);

	outPosition.y = groundY;

	return std::isfinite(outPosition.x) && std::isfinite(outPosition.y) && std::isfinite(outPosition.z);
}

bool_t CPlayerController::Try_PickWorldRay(vector_t& outOrigin, vector_t& outDirection)
{
	//현재 마우스 위치에서 world ray를 만든다 (near/far 언프로젝트).
	::POINT cursor{};

	// 판단 1. Client::CMapTool::Try_PickExistingModel에서 이 반환값을 받으면 m_Status 값을 갱신한다.
	if (!GetCursorPos(&cursor) || !ScreenToClient(g_hWnd, &cursor))
	{
		return false;
	}

	const float2_t viewport = CGameInstance::Get().Get_ViewportSize();

	if (viewport.x <= 0.f || viewport.y <= 0.f || cursor.x < 0 || cursor.y < 0 ||
		cursor.x >= static_cast<LONG>(viewport.x) || cursor.y >= static_cast<LONG>(viewport.y))
	{
		return false;
	}

	const matrix_t view = XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW));

	const matrix_t projection = XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::PROJ));

	const vector_t nearPoint = XMVector3Unproject(
		XMVectorSet(static_cast<f32_t>(cursor.x), static_cast<f32_t>(cursor.y), 0.f, 1.f),
		0.f,
		0.f,
		viewport.x,
		viewport.y,
		0.f,
		1.f,
		projection,
		view,
		XMMatrixIdentity());

	const vector_t farPoint = XMVector3Unproject(
		XMVectorSet(static_cast<f32_t>(cursor.x), static_cast<f32_t>(cursor.y), 1.f, 1.f),
		0.f,
		0.f,
		viewport.x,
		viewport.y,
		0.f,
		1.f,
		projection,
		view,
		XMMatrixIdentity());

	outOrigin = nearPoint;
	outDirection = farPoint - nearPoint;

	return true;
}

// 직접 호출 · CLevel_Bern::Update_ItemUpgradeNpcInteraction(Level_Bern.cpp)
// goal, playClickEffect, nullptr를 Request_MoveToPointResolved에 넘겨 그 결과를 반환한다.
bool_t CPlayerController::Request_MoveToPoint(const float3_t& goal, const bool_t playClickEffect)
{
	return Request_MoveToPointResolved(goal, playClickEffect, nullptr);
}

// 호출 위치 · CPlayerController::Request_MoveToPoint
bool_t CPlayerController::Request_MoveToPointResolved(
	const float3_t& goal, const bool_t playClickEffect, const float3_t* const pExactClickSurface)
{
	if (m_GroundTargeting.Is_Item() || Is_PlayerControlCaptured(CCombatHUDViewModel::Get().Get_Player()))
	{
		return false;
	}

	const shared_ptr<IPlayerCommandSink> commandSink = m_pCommandSink;

	// 판단 1. commandSink의 멤버 Request_MoveGoal에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == commandSink)
	{
		return false;
	}

	if (!commandSink->Request_MoveGoal(m_iNextMoveSequence, goal.x, goal.z))
	{
		return false;
	}

	// 타입이 지정된 이동 명령 전송이 성공한 뒤의 로컬 표현 예측이다.
	// 서버가 목표를 검증하며 실제 처리한 순번이 오면 예측을 종료한다.
	const shared_ptr<CCharacter> character = m_pLocalCharacter.lock();

	// 판단 2. character의 참조를 얻은 경우에만 멤버 Predict_NetworkMoveGoal에 접근한다.
	if (nullptr != character)
	{
		(void)character->Predict_NetworkMoveGoal(m_iNextMoveSequence, goal);
	}

	m_LastMoveGoalSentAt = std::chrono::steady_clock::now();
	m_LastSentMoveGoal = goal;

	if (playClickEffect && nullptr != m_pClickMoveEffect && nullptr != character)
	{
		if (nullptr != pExactClickSurface)
		{
			/* CPU 맵 표면의 실제 위치를 유지한다. 내비게이션
			   셀로 양자화한 높이로 바꾸면 깊이 검사하는 이펙트가
			   계단에 묻히거나 경사에서 위치가 어긋날 수 있다. */
			m_pClickMoveEffect->Play(*pExactClickSurface, character);
		}
		else
		{
			/* NPC 상호작용처럼 커서 피킹을 쓰지 않는 기존 호출부는
			   내비게이션 목적지만 제공하므로 기존 이동 표식 경로를 유지한다. */
			float3_t effectPosition{};

			if (character->Try_SampleTargetGround(goal.x, goal.z, effectPosition))
			{
				m_pClickMoveEffect->Play(effectPosition, character);
			}
		}
	}

	m_BasicAttackResendGate.Suppress_UntilRelease();
	++m_iNextMoveSequence;

	if (0 == m_iNextMoveSequence)
	{
		m_iNextMoveSequence = 1;
	}

	return true;
}

// 호출 위치 · CPlayerController::Update
void CPlayerController::Update_MovePicking(
	const bool_t enabled, const bool_t mouseDown, const bool_t freshPress, const shared_ptr<CCharacter>& character)
{
	const auto transform = character ? character->Get_Transform() : nullptr;

	if (!enabled || !mouseDown || !transform)
	{
		return;
	}

	const auto now = std::chrono::steady_clock::now();

	// 판단 1. 송신과 조회 모두 간격을 제한한다. 같은 목표·피킹 실패·전송 실패
	// 때문에 계속 누른 버튼이 매 렌더 프레임 전체 맵을 검색하지 않게 한다.
	if (!freshPress && (now - m_LastMoveGoalSentAt < MOVE_GOAL_RESEND_INTERVAL ||
						now - m_LastMoveSurfaceQueryAt < MOVE_GOAL_RESEND_INTERVAL))
	{
		return;
	}

	m_LastMoveSurfaceQueryAt = now;

	const auto position = transform->Get_State(STATE::POSITION);
	const auto vehicleId = CCombatHUDViewModel::Get().Get_Player().iVehicleId;

	const auto* vehicle = vehicleId ? CActorCatalog::Find_Vehicle(vehicleId) : nullptr;
	float3_t goal{};

	if (vehicle && vehicle->isShip)
	{
		if (!Try_PickGroundPlane(XMVectorGetY(position) - SHIP_WATER_BELOW_ROOT_M, goal))
		{
			return;
		}
	}
	else
	{
		vector_t rayOrigin{}, rayDirection{};

		if (!m_MovementSurfaceResolver || !Try_PickWorldRay(rayOrigin, rayDirection))
		{
			return;
		}

		float3_t origin{}, direction{};

		XMStoreFloat3(&origin, rayOrigin);
		XMStoreFloat3(&direction, rayDirection);

		// 판단 2. 이 입력 프레임에 피킹을 해결한다. 맞는 표면이 없으면 현재
		// 이동을 보존하며 GPU 리드백이나 지연 명령을 시작하지 않는다.
		if (!m_MovementSurfaceResolver(origin, direction, goal))
		{
			return;
		}
	}

	if (!std::isfinite(goal.x) || !std::isfinite(goal.y) || !std::isfinite(goal.z))
	{
		return;
	}

	if (Should_SendMoveGoal(!freshPress, XMVectorGetX(position), XMVectorGetZ(position), goal))
	{
		(void)Request_MoveToPointResolved(goal, freshPress, &goal);
	}
}

// 호출 위치 · CPlayerController::Update_MovePicking
bool_t CPlayerController::Should_SendMoveGoal(
	const bool_t wasRightMouseDown, const f32_t characterX, const f32_t characterZ, const float3_t& goal) const
{
	// 판단 1. 우클릭을 처음 누르면 새 이동을 보내고, 유지 중에는 시간 간격과 XZ 목적지 이동량으로 재전송 여부를 판정한다.
	if (!wasRightMouseDown)
	{
		return true;
	}

	if (std::chrono::steady_clock::now() - m_LastMoveGoalSentAt < MOVE_GOAL_RESEND_INTERVAL)
	{
		return false;
	}

	const f32_t reachX = goal.x - characterX;
	const f32_t reachZ = goal.z - characterZ;

	if (reachX * reachX + reachZ * reachZ < MOVE_GOAL_DEADZONE_RADIUS * MOVE_GOAL_DEADZONE_RADIUS)
	{
		return false;
	}

	const f32_t driftX = goal.x - m_LastSentMoveGoal.x;
	const f32_t driftZ = goal.z - m_LastSentMoveGoal.z;

	return driftX * driftX + driftZ * driftZ >= MOVE_GOAL_RESEND_EPSILON * MOVE_GOAL_RESEND_EPSILON;
}

// m_wasTargetingRightMouseDown를 false로 되돌린다.
void CPlayerController::Cancel_GroundTargeting()
{
	m_GroundTargeting.Cancel();
	m_eItemTargetingClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	m_iItemTargetingLevel = 0xffffffffu;

	// 판단 1. m_pGroundTargetPreview의 참조를 얻은 경우에만 멤버 Clear에 접근한다.
	if (nullptr != m_pGroundTargetPreview)
	{
		m_pGroundTargetPreview->Clear();
	}

	m_wasTargetingLeftMouseDown = false;
	m_wasTargetingRightMouseDown = false;
}

void CPlayerController::Update_DebugPlayerPlacement()
{
	const bool_t leftDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(Attack_MouseButton()) & 0x80);

	const bool_t leftPressed = leftDown && !m_wasDebugPlacementLeftDown;

	m_wasDebugPlacementLeftDown = leftDown;

	// 판단 1. m_pCommandSink의 참조를 얻은 경우에만 멤버 Consume_DebugTeleportResult에 접근한다.
	if (nullptr != m_pCommandSink)
	{
		S2C_DEBUG_TELEPORT_TO_POSITION_RESULT result{};

		while (m_pCommandSink->Consume_DebugTeleportResult(result))
		{
			if (0u == m_pendingDebugPlacementSequence || result.iRequestSequence != m_pendingDebugPlacementSequence ||
				result.eWorldId != m_debugPlacementWorld)
			{
				continue;
			}

			m_pendingDebugPlacementSequence = 0u;
			m_debugPlacementReplyDelayed = false;
			m_debugPlacementSucceeded = DEBUG_TELEPORT_RESULT::ACCEPTED == result.eResult;

			switch (result.eResult)
			{
			case DEBUG_TELEPORT_RESULT::ACCEPTED:
			{
				// 판단 1-1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
				if (const auto character = m_pLocalCharacter.lock())
				{
					character->Cancel_NetworkMovePrediction();
				}

				char status[160]{};

				sprintf_s(
					status,
					"Server moved player to (%.2f, %.2f, %.2f).",
					result.fPositionX,
					result.fPositionY,
					result.fPositionZ);
				m_debugPlacementStatus = status;
				break;
			}
			case DEBUG_TELEPORT_RESULT::REJECTED_DISABLED:
				m_debugPlacementStatus = "Move Player requires a Debug Server.";
				break;
			case DEBUG_TELEPORT_RESULT::REJECTED_SESSION:
				m_debugPlacementStatus = "Server rejected placement: player session is unavailable.";
				break;
			case DEBUG_TELEPORT_RESULT::REJECTED_WRONG_WORLD:
				m_debugPlacementStatus = "Server rejected placement: the current world changed.";
				break;
			case DEBUG_TELEPORT_RESULT::REJECTED_STALE_SEQUENCE:
				m_debugPlacementStatus = "Server rejected an old or duplicate placement request.";
				break;
			case DEBUG_TELEPORT_RESULT::REJECTED_PLAYER_STATE:
				m_debugPlacementStatus = "Server rejected placement: player is dead, falling or captured.";
				break;
			case DEBUG_TELEPORT_RESULT::REJECTED_INVALID_POSITION:
				m_debugPlacementStatus = "Server rejected placement: invalid picked position.";
				break;
			case DEBUG_TELEPORT_RESULT::REJECTED_NAVIGATION:
				m_debugPlacementStatus = "Server rejected placement: choose walkable ground.";
				break;
			case DEBUG_TELEPORT_RESULT::REJECTED_HEIGHT:
				m_debugPlacementStatus = "Server rejected placement: picked surface is not the navigation floor.";
				break;
			case DEBUG_TELEPORT_RESULT::REJECTED_COLLISION:
				m_debugPlacementStatus = "Server rejected placement: player would overlap a blocker.";
				break;
			default:
				m_debugPlacementStatus = "Server returned an unsupported placement result.";
				break;
			}
		}
	}

	{
		S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT modeResult{};

		while (nullptr != m_pCommandSink && m_pCommandSink->Consume_DebugKoukuHudModeResult(modeResult))
		{
			m_debugMadnessFormStatus = modeResult.eResult == DEBUG_KOUKU_HUD_MODE_RESULT::ACCEPTED
										   ? "Server accepted HUD mode; avatar and skills follow the snapshot."
										   : "Server rejected HUD mode (code " +
												 std::to_string(static_cast<unsigned>(modeResult.eResult)) + ").";
		}
#ifdef _DEBUG
		S2C_DEBUG_SET_MADNESS_FORM_RESULT formResult{};
		while (nullptr != m_pCommandSink && m_pCommandSink->Consume_DebugMadnessFormResult(formResult))
		{
			if (0u == m_pendingDebugMadnessFormSequence ||
				formResult.iRequestSequence != m_pendingDebugMadnessFormSequence)
			{
				continue;
			}

			m_pendingDebugMadnessFormSequence = 0u;

			const char* pForm = PLAYER_MADNESS_FORM::CLOWN == formResult.eActiveForm ? "clown" : "player";

			switch (formResult.eResult)
			{
			case DEBUG_MADNESS_FORM_RESULT::ACCEPTED:
				m_debugMadnessFormStatus =
					string("Server switched the avatar to ") + pForm + "; the next snapshot swaps the body.";
				break;
			case DEBUG_MADNESS_FORM_RESULT::REJECTED_DISABLED:
				m_debugMadnessFormStatus = "Avatar change requires a Debug Server.";
				break;
			case DEBUG_MADNESS_FORM_RESULT::REJECTED_SESSION:
				m_debugMadnessFormStatus = "Server rejected the avatar change: player session is unavailable.";
				break;
			case DEBUG_MADNESS_FORM_RESULT::REJECTED_WRONG_WORLD:
				m_debugMadnessFormStatus = "Server rejected the avatar change: the current world changed.";
				break;
			case DEBUG_MADNESS_FORM_RESULT::REJECTED_STALE_SEQUENCE:
				m_debugMadnessFormStatus = "Server rejected an old or duplicate avatar request.";
				break;
			case DEBUG_MADNESS_FORM_RESULT::REJECTED_PLAYER_STATE:
				m_debugMadnessFormStatus =
					"Server rejected the avatar change: player is dead, falling, captured or pattern-bound.";
				break;
			case DEBUG_MADNESS_FORM_RESULT::REJECTED_SAME_FORM:
				m_debugMadnessFormStatus = string("Server kept the avatar: already ") + pForm + ".";
				break;
			default:
				m_debugMadnessFormStatus = "Server returned an unsupported avatar result.";
				break;
			}
		}
#endif
	}

	if (Is_DebugPlayerPlacementPending() && !m_debugPlacementReplyDelayed &&
		std::chrono::steady_clock::now() - m_debugPlacementSentAt > std::chrono::seconds(5))
	{
		m_debugPlacementReplyDelayed = true;
		m_debugPlacementStatus = "Server reply delayed; placement is not yet confirmed.";
	}

	if (m_pLocalCharacter.expired() || nullptr == m_pCommandSink)
	{
		if (m_debugPlacementArmed || Is_DebugPlayerPlacementPending())
		{
			m_debugPlacementStatus = "Player placement ended: player connection is unavailable.";
		}

		m_debugPlacementArmed = false;
		m_pendingDebugPlacementSequence = 0u;
		return;
	}
#ifdef _DEBUG
	if (m_eInputAuthority != INPUT_AUTHORITY::DEBUG_PLACEMENT ||
		Is_PlayerControlCaptured(CCombatHUDViewModel::Get().Get_Player()))
	{
		Cancel_DebugPlayerPlacement();
		return;
	}
	if (!m_debugPlacementArmed || GetForegroundWindow() != g_hWnd)
	{
		return;
	}
	if (ImGui::GetIO().WantTextInput || CUIInputRouter::Get().Is_TextInputActive())
	{
		return;
	}
	if (CGameInstance::Get().Get_DIKeyPressedRaw(DIK_ESCAPE) ||
		0 != (CGameInstance::Get().Get_DIMouseStateRaw(Move_MouseButton()) & 0x80))
	{
		Cancel_DebugPlayerPlacement();
		return;
	}
	if (!leftPressed || ImGui::GetIO().WantCaptureMouse || CUIInputRouter::Get().Is_MouseClaimedThisFrame() ||
		CGameInstance::Get().IsMouseInputBlocked() ||
		0 == (CGameInstance::Get().Get_DIMouseState(Attack_MouseButton()) & 0x80))
	{
		return;
	}

	CGameInstance::Get().SetMouseButtonBlocked(Attack_MouseButton(), true);
	CUIInputRouter::Get().Claim_Mouse_This_Frame();
	m_BasicAttackResendGate.Suppress_UntilRelease();
	float4_t picked{};
	if (!CGameInstance::Get().Picking(picked) || !std::isfinite(picked.x) || !std::isfinite(picked.y) ||
		!std::isfinite(picked.z))
	{
		m_debugPlacementStatus = "No surface under cursor. Click visible ground or cancel.";
		return;
	}
	// 판단 2. 의도만 제출한다. 바닥 투영과 위치 초기화, 그 결과 스냅샷은 서버가 소유한다.
	if (!m_pCommandSink->Request_DebugTeleportToPosition(m_nextDebugPlacementSequence, picked.x, picked.y, picked.z))
	{
		m_debugPlacementStatus = "Could not send placement request. Click again to retry.";
		return;
	}
	m_pendingDebugPlacementSequence = m_nextDebugPlacementSequence;
	if (0u == ++m_nextDebugPlacementSequence)
	{
		m_nextDebugPlacementSequence = 1u;
	}
	m_debugPlacementSentAt = std::chrono::steady_clock::now();
	m_debugPlacementReplyDelayed = false;
	m_debugPlacementArmed = false;
	m_debugPlacementStatus = "Waiting for Server placement approval...";
#endif
}

// 호출 위치 · CPlayerController::Update_MarioControls
bool_t CPlayerController::Update_DebugMarioJump(const bool_t gameplayCommandsEnabled)
{
	// 마리오 밖이나 컷신·UI 중에도 물리 버튼 변화를 기록한다. 위 방향키를
	// 누른 채 게임플레이가 제어를 되찾으면 새 점프로 처리하지 않는다.
	const bool_t upDown = 0 != (CGameInstance::Get().Get_DIKeyStateRaw(DIK_UP) & 0x80);

	const bool_t upPressed = upDown && !m_wasDebugMarioUpDown;

	m_wasDebugMarioUpDown = upDown;

	// 판단 1. m_pCommandSink의 참조를 얻은 경우에만 멤버 Consume_DebugMarioJumpResult에 접근한다.
	if (nullptr != m_pCommandSink)
	{
		S2C_DEBUG_MARIO_JUMP_RESULT result{};

		while (m_pCommandSink->Consume_DebugMarioJumpResult(result))
		{
			if (0u == m_pendingDebugMarioJumpSequence || result.iClientSequence != m_pendingDebugMarioJumpSequence ||
				WORLD_ID::KOUKUSAYDON_ARENA != result.eWorldId)
			{
				continue;
			}

			m_pendingDebugMarioJumpSequence = 0u;

			switch (result.eResult)
			{
			case DEBUG_MARIO_JUMP_RESULT::ACCEPTED:
				m_debugMarioJumpStatus = "Server accepted the jump; release Up before the next jump.";
				break;
			case DEBUG_MARIO_JUMP_RESULT::REJECTED_DISABLED:
				m_debugMarioJumpStatus = "Jump requires an active raid participant.";
				break;
			case DEBUG_MARIO_JUMP_RESULT::REJECTED_WRONG_WORLD:
				m_debugMarioJumpStatus = "Jump requires the KoukuSaydon world.";
				break;
			case DEBUG_MARIO_JUMP_RESULT::REJECTED_PLAYER_STATE:
				m_debugMarioJumpStatus = "Cannot jump while airborne, acting, dead or captured.";
				break;
			case DEBUG_MARIO_JUMP_RESULT::REJECTED_STALE_SEQUENCE:
				m_debugMarioJumpStatus = "Server rejected an old jump request.";
				break;
			case DEBUG_MARIO_JUMP_RESULT::REJECTED_OUTSIDE_MARIO:
				m_debugMarioJumpStatus = "Jump requires a Server-approved Mario entry.";
				break;
			case DEBUG_MARIO_JUMP_RESULT::REJECTED_INVALID_TARGET:
				m_debugMarioJumpStatus = "Invalid jump direction. Press Left or Right to choose a direction.";
				break;
			case DEBUG_MARIO_JUMP_RESULT::REJECTED_NO_LANDING:
				m_debugMarioJumpStatus = "No clear landing within 4 m on this Mario floor.";
				break;
			default:
				m_debugMarioJumpStatus = "Server returned an unsupported jump result.";
				break;
			}
		}
	}

	if (0u != m_pendingDebugMarioJumpSequence &&
		std::chrono::steady_clock::now() - m_debugMarioJumpSentAt > std::chrono::seconds(5))
	{
		m_pendingDebugMarioJumpSequence = 0u;
		m_debugMarioJumpStatus = "No Server jump reply. Check the connection; press Up again to retry.";
	}
#ifdef _DEBUG
	const bool_t jumpEnabled = m_debugMarioJumpEnabled;
#else
	constexpr bool_t jumpEnabled = true;
#endif
	// 판단 2. m_pCommandSink의 멤버 Request_InteractTrigger에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!upPressed || !jumpEnabled || !gameplayCommandsEnabled || GetForegroundWindow() != g_hWnd ||
		CGameInstance::Get().IsKeyboardInputBlocked() || ImGui::GetIO().WantTextInput ||
		CUIInputRouter::Get().Is_TextInputActive() || m_GroundTargeting.Is_Active() ||
		0u != m_pendingDebugMarioJumpSequence || nullptr == m_pCommandSink)
	{
		return false;
	}

	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	if (!player.isValid || player.isPreview || 0u == player.iMarioStage || 0u == player.iCurrentHp ||
		PLAYER_ACTION_STATE::NONE != player.eAction || Is_PlayerControlCaptured(player))
	{
		return false;
	}

	// 긴 도약·높은 횡단에는 서버가 제안한 이동 트리거를 사용한다. 위 방향키는
	// 짧은 자유 점프보다 현재 제안에 먼저 응답하며 목적지를 임의로 만들지 않는다.
	const string& offered = CCombatHUDViewModel::Get().Get_InteractPromptTriggerId();

	if (!offered.empty())
	{
		if (!m_pCommandSink->Request_InteractTrigger(m_iNextActionSequence, offered))
		{
			m_debugMarioJumpStatus = "Could not send the offered crossing request.";
			return false;
		}

		if (0u == ++m_iNextActionSequence)
		{
			m_iNextActionSequence = 1u;
		}

		m_debugMarioJumpStatus = "Requested the Server-offered crossing with Up.";
		return true;
	}

	const MARIO_DIRECTION direction = m_iMarioFacing < 0 ? MARIO_DIRECTION::LEFT : MARIO_DIRECTION::RIGHT;

	if (!m_pCommandSink->Request_DebugMarioJump(m_nextDebugMarioJumpSequence, direction))
	{
		m_debugMarioJumpStatus = "Could not send the jump request.";
		return false;
	}

	m_pendingDebugMarioJumpSequence = m_nextDebugMarioJumpSequence;

	if (0u == ++m_nextDebugMarioJumpSequence)
	{
		m_nextDebugMarioJumpSequence = 1u;
	}

	m_debugMarioJumpSentAt = std::chrono::steady_clock::now();
	m_debugMarioJumpStatus = "Waiting for Server jump approval...";

	return true;
}
NS_END
