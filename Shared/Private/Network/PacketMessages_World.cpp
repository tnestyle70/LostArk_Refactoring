#include "PacketMessageFields.h"

NS_BEGIN(LostArk::Shared)

// 월드 상태, 개체 복제와 시퀀스 재생
// PacketMessages.h에서 선언한 순서대로 송신과 수신을 한 쌍씩 확인한다.
using namespace PacketFields;

NS_BEGIN(PacketFields)

/* count가 지정한 buff만 읽는다. 사용하지 않은 snapshot slot은 먼저 비운다. */
// 호출 · Read_Message
bool Read_ActiveBuffs(CPacketReader& reader, PLAYER_SNAPSHOT& snapshot)
{
	// 판단 1. 새 플레이어 스냅샷의 활성 개수만큼만 덮어쓰므로 버프 슬롯 전체를 먼저 비워 이전에 남은 효과를 제거한다.
	for (ACTIVE_BUFF& slot : snapshot.ActiveBuffs)
	{
		slot = {};
	}

	for (uint8_t buffIndex = 0; buffIndex < snapshot.iActiveBuffCount; ++buffIndex)
	{
		if (!reader.Read_U32(snapshot.ActiveBuffs[buffIndex].iBuffId) ||
			!reader.Read_U32(snapshot.ActiveBuffs[buffIndex].iEndTick))
		{
			return false;
		}
	}

	return true;
}

// 호출 · Read_Message
bool Read_ActiveBuffs(CPacketReader& reader, WORLD_ENTITY_SNAPSHOT& entity)
{
	// 판단 1. 엔티티에 버프가 줄어든 틱도 이전 슬롯이 남지 않아야 한다. 고정 배열을 초기화한 후 수신한 개수만큼 채운다.
	for (ACTIVE_BUFF& slot : entity.ActiveBuffs)
	{
		slot = {};
	}

	for (uint8_t buffIndex = 0; buffIndex < entity.iActiveBuffCount; ++buffIndex)
	{
		if (!reader.Read_U32(entity.ActiveBuffs[buffIndex].iBuffId) ||
			!reader.Read_U32(entity.ActiveBuffs[buffIndex].iEndTick))
		{
			return false;
		}
	}

	return true;
}

// 호출 · Read_Message
bool Read_KoukuHudSlots(CPacketReader& reader, PLAYER_SNAPSHOT& snapshot)
{
	// 판단 1. 각 HUD 슬롯의 한 바이트를 차례로 해석해 빈 슬롯과 유효한 스킬 인덱스를 구분한다.
	for (size_t slot = 0u; slot < KOUKU_HUD_SLOT_COUNT; ++slot)
	{
		uint8_t encoded = 0u;

		if (!reader.Read_U8(encoded) || encoded > KOUKU_HUD_SLOT_COUNT)
		{
			return false;
		}

		snapshot.ModeSkillIndexBySlot[slot] = static_cast<int8_t>(static_cast<int>(encoded) - 1);
	}

	return true;
}

//유효한 플레이어 스냅샷인지 검증 - netentityid, position x y z, locomotion state
// 호출 · Read_Message, Write_Message
bool Is_Valid_PlayerSnapshot(const PLAYER_SNAPSHOT& snapshot)
{
	return snapshot.iNetEntityId != INVALID_NET_ENTITY_ID && Is_Known_Player_Control_Kind(snapshot.eControlKind) &&
		   (snapshot.strAvatarHeadItemId.empty() || Is_Valid_ItemId(snapshot.strAvatarHeadItemId)) &&
		   (snapshot.strAvatarOutfitItemId.empty() || Is_Valid_ItemId(snapshot.strAvatarOutfitItemId)) &&
		   Is_Supported_Playable_Character_Class(snapshot.eCharacterClass) && isfinite(snapshot.fPositionX) &&
		   isfinite(snapshot.fPositionY) && isfinite(snapshot.fPositionZ) && isfinite(snapshot.fYawDegrees) &&
		   isfinite(snapshot.fMoveSpeed) && snapshot.fMoveSpeed >= 0.f && isfinite(snapshot.fMoveWaypointX) &&
		   isfinite(snapshot.fMoveWaypointY) && isfinite(snapshot.fMoveWaypointZ) &&
		   (!snapshot.canPredictMove ||
			(snapshot.fMoveSpeed > 0.f && snapshot.iCurrentHp != 0u && PLAYER_ACTION_STATE::NONE == snapshot.eAction &&
			 !snapshot.isPatternBound && snapshot.iMarioStage == 0u && snapshot.CardMaze.transferStartTick == 0u)) &&
		   // 판단 1. 이동 목표가 있는 플레이어와 멈춰 있는 플레이어는 예측 이동에 필요한 필드 조합이 달라 따로 검사한다.
		   (snapshot.hasMoveGoal
				? (snapshot.canPredictMove && PLAYER_LOCOMOTION_STATE::MOVING == snapshot.eLocomotionState)
				: (snapshot.fMoveWaypointX == 0.f && snapshot.fMoveWaypointY == 0.f &&
				   snapshot.fMoveWaypointZ == 0.f)) &&
		   Is_Valid_Locomotion(snapshot.eLocomotionState) && Is_Valid_PlayerAction(snapshot.eAction) &&
		   (!snapshot.isKnockbackAirborne || snapshot.eAction == PLAYER_ACTION_STATE::KNOCKDOWN) &&
		   ((0u == snapshot.iWaterGunSkillId) == (0u == snapshot.iWaterGunCastTick)) &&
		   Is_Valid_Stance(snapshot.eStance) && Is_Valid_PlayerAttachmentSlot(snapshot.eAttachmentSlot) &&
		   isfinite(snapshot.fAttachmentLocalOffsetX) && isfinite(snapshot.fAttachmentLocalOffsetY) &&
		   isfinite(snapshot.fAttachmentLocalOffsetZ) && isfinite(snapshot.fAttachmentYawOffsetDegrees) &&
		   isfinite(snapshot.fSkillTargetX) && isfinite(snapshot.fSkillTargetY) && isfinite(snapshot.fSkillTargetZ) &&
		   (snapshot.hasSkillTarget
				? (PLAYER_ACTION_STATE::SKILL == snapshot.eAction)
				: (0.f == snapshot.fSkillTargetX && 0.f == snapshot.fSkillTargetY && 0.f == snapshot.fSkillTargetZ)) &&
		   0 != snapshot.iMaximumHp && snapshot.iCurrentHp <= snapshot.iMaximumHp && 0 != snapshot.iMaximumResource &&
		   snapshot.iCurrentResource <= snapshot.iMaximumResource &&
		   snapshot.iCurrentIdentity <= snapshot.iMaximumIdentity &&
		   static_cast<uint32_t>(snapshot.iEmberOrbs) + snapshot.iEmberLockedSockets <= snapshot.iEmberMaximumSockets &&
		   snapshot.iCurrentMadness <= snapshot.iMaximumMadness && Is_Valid_PlayerMadnessForm(snapshot.eMadnessForm) &&
		   snapshot.eVehicleFlightPhase < VEHICLE_FLIGHT_PHASE::END &&
		   isfinite(snapshot.fVehicleFlightPhaseDurationSeconds) &&
		   snapshot.fVehicleFlightPhaseDurationSeconds >= 0.f && snapshot.fVehicleFlightPhaseDurationSeconds <= 600.f &&
		   (snapshot.eVehicleFlightPhase == VEHICLE_FLIGHT_PHASE::GROUNDED
				? (snapshot.iVehicleFlightPhaseStartTick == 0u && snapshot.fVehicleFlightPhaseDurationSeconds == 0.f)
				: (snapshot.iVehicleId == ANCIENT_SEA_VEHICLE_ID &&
				   snapshot.eAction == PLAYER_ACTION_STATE::VEHICLE_SKILL &&
				   snapshot.iVehicleFlightPhaseStartTick != 0u &&
				   (snapshot.eVehicleFlightPhase == VEHICLE_FLIGHT_PHASE::FLYING ||
					snapshot.fVehicleFlightPhaseDurationSeconds > 0.f))) &&
		   (INVALID_VEHICLE_ID == snapshot.iVehicleId || (snapshot.iCurrentHp != 0u &&
														  (PLAYER_ACTION_STATE::NONE == snapshot.eAction ||
														   PLAYER_ACTION_STATE::VEHICLE_SKILL == snapshot.eAction) &&
														  PLAYER_MADNESS_FORM::NORMAL == snapshot.eMadnessForm &&
														  !snapshot.isPatternBound && snapshot.iMarioStage == 0u)) &&
		   Is_Valid_MechanicCardSymbol(snapshot.eMechanicCardSymbol) &&
		   Is_Valid_MechanicCardColor(snapshot.eMechanicCardColor) &&
		   ((MECHANIC_CARD_SYMBOL::NONE == snapshot.eMechanicCardSymbol) ==
			(MECHANIC_CARD_COLOR::NONE == snapshot.eMechanicCardColor)) &&
		   Is_Valid_KoukuHudMode(snapshot.eKoukuHudMode) && Is_Valid_KoukuHudSlots(snapshot) &&
		   snapshot.iMarioStage <= 4u && snapshot.iMarioLayoutVariant <= 3u &&
		   (snapshot.iMarioStage != 0u || snapshot.iMarioLayoutVariant == 0u) &&
		   snapshot.iMarioPoppedBallMask <= 0x0FFFu && snapshot.iMarioCurseReleasedMask <= 7u &&
		   snapshot.iMarioMarkerColor <= 3u && snapshot.iMarioRequiredColor <= 3u &&
		   snapshot.iMarioMatchingBallCount <= 3u &&
		   (snapshot.iMarioRequiredColor != 0u || snapshot.iMarioMatchingBallCount == 0u) &&
		   (snapshot.iMarioStage != 0u ||
			(snapshot.iMarioRequiredColor == 0u && snapshot.iMarioMatchingBallCount == 0u)) &&
		   (snapshot.iMarioStage != 0u ||
			(snapshot.iMarioPoppedBallMask == 0u && snapshot.iMarioCurseReleasedMask == 0u)) &&
		   snapshot.CardMaze.flags <= CARD_MAZE_VALID_FLAGS && isfinite(snapshot.CardMaze.exitX) &&
		   isfinite(snapshot.CardMaze.exitY) && isfinite(snapshot.CardMaze.exitZ) &&
		   ((snapshot.CardMaze.marchStartTick == 0u) == (snapshot.CardMaze.marchCycleMs == 0u)) &&
		   Is_Valid_CardMazeRole(snapshot.eCardMazeRole) && Is_Valid_MechanicCardSymbol(snapshot.eCardMazeSuit) &&
		   (CARD_MAZE_ROLE::NONE != snapshot.eCardMazeRole || MECHANIC_CARD_SYMBOL::NONE == snapshot.eCardMazeSuit) &&
		   (CARD_MAZE_ROLE::HUNTER != snapshot.eCardMazeRole || MECHANIC_CARD_SYMBOL::NONE != snapshot.eCardMazeSuit) &&
		   (MECHANIC_CARD_SYMBOL::NONE != snapshot.eCardMazeSuit
				? (0u != snapshot.iCardMazeKillTarget && snapshot.iCardMazeKills <= snapshot.iCardMazeKillTarget)
				: (0u == snapshot.iCardMazeKills && 0u == snapshot.iCardMazeKillTarget)) &&
		   ((0u == snapshot.iSilenceEndTick) == (0u == snapshot.iSilenceDurationTicks)) &&
		   snapshot.iSilenceDurationTicks <= 3600u &&
		   (PLAYER_ACTION_STATE::FEAR == snapshot.eAction
				? (snapshot.iFearEndTick != 0u && snapshot.iCurrentHp != 0u &&
				   static_cast<int32_t>(snapshot.iFearEndTick - snapshot.iActionStartTick) > 0 &&
				   snapshot.iFearEndTick - snapshot.iActionStartTick <= 18001u &&
				   Is_Valid_StableId(snapshot.strFearPresentationId, false) &&
				   PLAYER_LOCOMOTION_STATE::IDLE == snapshot.eLocomotionState)
				: (snapshot.iFearEndTick == 0u && snapshot.strFearPresentationId.empty())) &&
		   (snapshot.iInvulnerabilityZonePulseTick == 0u ||
			(snapshot.iCurrentHp != 0u && snapshot.isCombatReady && snapshot.eAction != PLAYER_ACTION_STATE::DEAD &&
			 snapshot.eAction != PLAYER_ACTION_STATE::FALLING && snapshot.eAction != PLAYER_ACTION_STATE::GRABBED)) &&
		   (snapshot.isPatternBound
				? (snapshot.iPatternBindEndTick != 0u && snapshot.iCurrentHp != 0u &&
				   // 패턴에 붙잡힌 동안에는 이동 입력을 잠근다. 이때도 피격 허용 여부는 전투 준비 상태에서 별도로 결정한다.
				   PLAYER_LOCOMOTION_STATE::IDLE == snapshot.eLocomotionState &&
				   PLAYER_ACTION_STATE::NONE == snapshot.eAction && INVALID_SKILL_ID == snapshot.iSkillId &&
				   0u == snapshot.iComboStage)
				: (0u == snapshot.iPatternBindEndTick)) &&
		   Is_Valid_Cooldowns(snapshot.Cooldowns) && snapshot.iComboStage <= MAX_COMBO_STAGES &&
		   (0 == snapshot.iComboStage || PLAYER_ACTION_STATE::SKILL == snapshot.eAction) &&
		   (PLAYER_ACTION_STATE::GRABBED == snapshot.eAction
				? (snapshot.iAttachmentOwnerNetEntityId != INVALID_NET_ENTITY_ID &&
				   snapshot.iAttachmentOwnerNetEntityId != snapshot.iNetEntityId &&
				   PLAYER_ATTACHMENT_SLOT::NONE != snapshot.eAttachmentSlot &&
				   abs(snapshot.fAttachmentLocalOffsetX) <= 1000.f && abs(snapshot.fAttachmentLocalOffsetY) <= 1000.f &&
				   abs(snapshot.fAttachmentLocalOffsetZ) <= 1000.f &&
				   abs(snapshot.fAttachmentYawOffsetDegrees) <= 180.f && !snapshot.isCombatReady &&
				   PLAYER_LOCOMOTION_STATE::IDLE == snapshot.eLocomotionState)
				: (snapshot.iAttachmentOwnerNetEntityId == INVALID_NET_ENTITY_ID &&
				   PLAYER_ATTACHMENT_SLOT::NONE == snapshot.eAttachmentSlot &&
				   0.f == snapshot.fAttachmentLocalOffsetX && 0.f == snapshot.fAttachmentLocalOffsetY &&
				   0.f == snapshot.fAttachmentLocalOffsetZ && 0.f == snapshot.fAttachmentYawOffsetDegrees)) &&
		   ((PLAYER_ACTION_STATE::SKILL == snapshot.eAction && snapshot.iSkillId != INVALID_SKILL_ID &&
			 0 != snapshot.iActionStartTick) ||
			((PLAYER_ACTION_STATE::TRIGGER_MOVE == snapshot.eAction ||
			  PLAYER_ACTION_STATE::WALL_CLIMB == snapshot.eAction) &&
			 snapshot.iSkillId == INVALID_SKILL_ID && 0 != snapshot.iActionStartTick) ||
			/* 늦게 받은 Client도 낙하 경과를 맞출 수 있도록 FALLING에는 유효한 시작 tick이 필요하다. */
			(PLAYER_ACTION_STATE::FALLING == snapshot.eAction && snapshot.iSkillId == INVALID_SKILL_ID &&
			 0 != snapshot.iActionStartTick) ||
			((PLAYER_ACTION_STATE::KNOCKDOWN == snapshot.eAction || PLAYER_ACTION_STATE::FEAR == snapshot.eAction) &&
			 snapshot.iSkillId == INVALID_SKILL_ID && 0 != snapshot.iActionStartTick) ||
			(PLAYER_ACTION_STATE::ESTHER_CAST == snapshot.eAction && snapshot.iSkillId == INVALID_SKILL_ID &&
			 0 != snapshot.iActionStartTick) ||
			(PLAYER_ACTION_STATE::GRABBED == snapshot.eAction && snapshot.iSkillId == INVALID_SKILL_ID &&
			 0 != snapshot.iActionStartTick) ||
			/* 상호작용은 skill ID 필드에 mode skill index를 싣고 시작 tick을 함께 보낸다. */
			(PLAYER_ACTION_STATE::INTERACTION == snapshot.eAction && snapshot.iSkillId < KOUKU_HUD_SLOT_COUNT &&
			 0 != snapshot.iActionStartTick) ||
			(PLAYER_ACTION_STATE::VEHICLE_SKILL == snapshot.eAction && snapshot.iSkillId != INVALID_SKILL_ID &&
			 snapshot.iVehicleId != INVALID_VEHICLE_ID && 0 != snapshot.iActionStartTick) ||
			((PLAYER_ACTION_STATE::SKILL != snapshot.eAction &&
			  PLAYER_ACTION_STATE::VEHICLE_SKILL != snapshot.eAction &&
			  PLAYER_ACTION_STATE::TRIGGER_MOVE != snapshot.eAction &&
			  PLAYER_ACTION_STATE::WALL_CLIMB != snapshot.eAction && PLAYER_ACTION_STATE::FALLING != snapshot.eAction &&
			  PLAYER_ACTION_STATE::KNOCKDOWN != snapshot.eAction && PLAYER_ACTION_STATE::FEAR != snapshot.eAction &&
			  PLAYER_ACTION_STATE::ESTHER_CAST != snapshot.eAction &&
			  PLAYER_ACTION_STATE::GRABBED != snapshot.eAction &&
			  PLAYER_ACTION_STATE::INTERACTION != snapshot.eAction) &&
			 snapshot.iSkillId == INVALID_SKILL_ID));
}

// 호출 · Read_Message, Write_Message
bool Is_SameOrForwardTick(const uint32_t current, const uint32_t start) noexcept
{
	return current == start || static_cast<int32_t>(current - start) > 0;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_WorldEntitySnapshot(const WORLD_ENTITY_SNAPSHOT& snapshot)
{
	return snapshot.iNetEntityId != INVALID_NET_ENTITY_ID && Is_Valid_WorldEntityAction(snapshot.eAction) &&
		   Is_Valid_StableId(snapshot.strPatternId, true) &&
		   (0u == snapshot.iPatternStartTick || (!snapshot.strPatternId.empty() && 0u != snapshot.iPatternSequence)) &&
		   Is_Valid_StableId(snapshot.strActionId, true) &&
		   // 판단 1. 표현 패턴 ID가 비어 있으면 연관된 액션과 표현 순번도 없는 상태여야 한다. 남아 있는 이전 패턴의 연출 정보가 섞이지 않게 한다.
		   (snapshot.strPresentationPatternId.empty()
				? (snapshot.strPresentationActionId.empty() && snapshot.iPresentationPatternStartTick == 0u &&
				   snapshot.iPresentationActionStartTick == 0u && snapshot.iPresentationPatternStageIndex == 0u)
				: (snapshot.hasBossCombatState && !snapshot.strPatternId.empty() && snapshot.iPatternStartTick != 0u &&
				   Is_Valid_StableId(snapshot.strPresentationPatternId, false) &&
				   Is_Valid_StableId(snapshot.strPresentationActionId, false) &&
				   snapshot.iPresentationPatternStartTick != 0u && snapshot.iPresentationActionStartTick != 0u)) &&
		   isfinite(snapshot.fPositionX) && isfinite(snapshot.fPositionY) && isfinite(snapshot.fPositionZ) &&
		   isfinite(snapshot.fYawDegrees) && 0 != snapshot.iMaximumHp && snapshot.iMaximumHp <= MAX_BOSS_HP &&
		   snapshot.iCurrentHp <= snapshot.iMaximumHp && 0 != snapshot.iPhase &&
		   snapshot.iBrokenArmorMask < (1u << MAX_WORLD_ENTITY_ARMOR_PLATES) &&
		   (snapshot.hasBossCombatState || snapshot.iPatternTargetNetEntityId == INVALID_NET_ENTITY_ID) &&
		   (snapshot.hasBossCombatState || !snapshot.PortalRushRoute.isValid) &&
		   (snapshot.PortalRushRoute.isValid ? Is_Valid_PortalRushRouteSnapshot(snapshot.PortalRushRoute)
											 : Is_Default_PortalRushRouteSnapshot(snapshot.PortalRushRoute)) &&
		   (snapshot.PatternLanding.isValid
				? (snapshot.hasBossCombatState && !snapshot.strPatternId.empty() && snapshot.iPatternSequence != 0u &&
				   snapshot.iPatternStartTick != 0u &&
				   (snapshot.eAction == WORLD_ENTITY_ACTION::PATTERN_WINDUP ||
					snapshot.eAction == WORLD_ENTITY_ACTION::PATTERN_ACTIVE ||
					snapshot.eAction == WORLD_ENTITY_ACTION::PATTERN_RECOVERY) &&
				   isfinite(snapshot.PatternLanding.fPositionX) && isfinite(snapshot.PatternLanding.fPositionY) &&
				   isfinite(snapshot.PatternLanding.fPositionZ))
				: (snapshot.PatternLanding.fPositionX == 0.f && snapshot.PatternLanding.fPositionY == 0.f &&
				   snapshot.PatternLanding.fPositionZ == 0.f)) &&
		   (snapshot.hasBossCombatState ? (Is_Valid_BossCombatSnapshot(snapshot.BossCombat) &&
										   snapshot.iPhase == snapshot.BossCombat.iGameplayPhase)
										: Is_Default_BossCombatSnapshot(snapshot.BossCombat)) &&
		   snapshot.PinnedDefinitionRevision.Is_Valid();
}

// 피해 0은 무력화 기여·counter/무력화 성공 또는 무적 판정일 때 허용한다. 일반 타격은 양수 피해가 필요하다.
// 호출 · Read_Message, Write_Message
bool Is_Valid_DamageEvent(const DAMAGE_EVENT& damage)
{
	return damage.iTargetNetEntityId != INVALID_NET_ENTITY_ID &&
		   (0 != damage.iAmount || 0 != damage.iStaggerAmount || damage.isCounterSuccess || damage.isStaggerSuccess ||
			damage.eHitFlag == DAMAGE_HIT_FLAG::INVINCIBLE) &&
		   Is_Valid_DamageHitFlag(damage.eHitFlag) &&
		   static_cast<uint8_t>(damage.eMarioHitSource) < static_cast<uint8_t>(MARIO_HIT_SOURCE::END) &&
		   (damage.eMarioHitSource == MARIO_HIT_SOURCE::NONE ||
			(!damage.isOutgoing && damage.iAmount && damage.eHitFlag != DAMAGE_HIT_FLAG::HEAL)) &&
		   /* 회복은 대상의 증가량이며 무력화·counter 기여를 함께 싣지 않는다. */
		   (DAMAGE_HIT_FLAG::HEAL != damage.eHitFlag || (damage.isOutgoing && 0 == damage.iStaggerAmount &&
														 !damage.isCounterSuccess && !damage.isStaggerSuccess)) &&
		   /* 무적으로 막힌 outgoing 타격은 판정만 보내며 피해·무력화·기믹 기여는 0이다. */
		   (DAMAGE_HIT_FLAG::INVINCIBLE != damage.eHitFlag ||
			(damage.isOutgoing && 0u == damage.iAmount && 0u == damage.iStaggerAmount && !damage.isCounterSuccess &&
			 !damage.isStaggerSuccess && damage.eCardMazeSuit == MECHANIC_CARD_SYMBOL::NONE &&
			 damage.eMarioHitSource == MARIO_HIT_SOURCE::NONE)) &&
		   /* 보호막 흡수 사건에는 양수인 흡수량만 싣고 무력화·카운터·카드 조각 기여는 함께 보내지 않는다. */
		   (DAMAGE_HIT_FLAG::ABSORB != damage.eHitFlag ||
			(0u != damage.iAmount && 0u == damage.iStaggerAmount && !damage.isCounterSuccess &&
			 !damage.isStaggerSuccess && damage.eCardMazeSuit == MECHANIC_CARD_SYMBOL::NONE)) &&
		   ((damage.eHitFlag != DAMAGE_HIT_FLAG::DAMAGE_REDUCED &&
			 damage.eHitFlag != DAMAGE_HIT_FLAG::CRITICAL_DAMAGE_REDUCED) ||
			(damage.isOutgoing && damage.iAmount && damage.eCardMazeSuit == MECHANIC_CARD_SYMBOL::NONE)) &&
		   /* 무력화 수치·무력화 성공·카운터 성공은 플레이어가 보스에게 낸 결과이므로 공격자 쪽 사건에서만 허용한다. */
		   ((0 == damage.iStaggerAmount && !damage.isCounterSuccess && !damage.isStaggerSuccess) ||
			damage.isOutgoing) &&
		   Is_Valid_MechanicCardSymbol(damage.eCardMazeSuit) &&
		   /* 카드 조각은 사냥꾼이 얻은 결과이므로 조각 무늬가 있는 사건은 항상 획득자 쪽에서 보낸 결과로 표시한다. */
		   (MECHANIC_CARD_SYMBOL::NONE == damage.eCardMazeSuit || damage.isOutgoing) && isfinite(damage.fPositionX) &&
		   isfinite(damage.fPositionY) && isfinite(damage.fPositionZ);
}

// 호출 · Read_Message, Write_Message
bool Are_BossCombatEventsCanonical(const vector<BOSS_COMBAT_EVENT>& events)
{
	for (size_t index = 0; index < events.size(); ++index)
	{
		// 판단 1. 보스 전투 이벤트는 행마다 유효해야 하고 앞선 이벤트와 정해진 순서를 지켜야 같은 틱의 변경을 일관되게 재생할 수 있다.
		if (!Is_Valid_BossCombatEvent(events[index]) ||
			(0u != index && !(events[index - 1u].iEventSequence < events[index].iEventSequence)))
		{
			return false;
		}
	}

	return true;
}

// 이벤트와 전투 오브젝트가 이번 스냅샷에 실린 엔티티를 가리키는지 확인할 때 사용한다.
template <class T> static const T* Find_SnapshotEntity(const vector<T>& entities, NET_ENTITY_ID id)
{
	for (const T& entity : entities)
	{
		// 판단 1. 스냅샷에서 찾는 대상은 배열의 위치가 아니라 네트워크 엔티티 ID다. 일치한 행만 다른 참조의 대상이 된다.
		if (entity.iNetEntityId == id)
		{
			return &entity;
		}
	}

	return nullptr;
}

// 호출 · Read_Message, Write_Message
bool Are_BossCombatEventsConsistent(
	const vector<WORLD_ENTITY_SNAPSHOT>& entities, const vector<BOSS_COMBAT_EVENT>& events)
{
	for (const BOSS_COMBAT_EVENT& event : events)
	{
		const auto* boss = Find_SnapshotEntity(entities, event.iBossNetEntityId);

		// 판단 1. 이벤트가 참조한 보스가 같은 스냅샷에 있고 실제 전투 상태가 있어야 현재 부위 상태와 사건을 대조할 수 있다.
		if (boss == nullptr || !boss->hasBossCombatState || 0u != (boss->BossCombat.iAlivePartMask & event.iPartMask))
		{
			return false;
		}
	}

	return true;
}

// 호출 · Read_Message, Write_Message
bool Are_CombatObjectSnapshotsCanonical(const vector<COMBAT_OBJECT_SNAPSHOT>& objects)
{
	for (size_t index = 0; index < objects.size(); ++index)
	{
		// 판단 1. 전투 오브젝트 행은 각자 유효하고 정해진 ID 순서여야 한다. 겹치거나 역순인 행을 같은 스냅샷으로 받지 않는다.
		if (!Is_Valid_CombatObjectSnapshot(objects[index]) ||
			(0u != index && !(objects[index - 1u].iCombatObjectId < objects[index].iCombatObjectId)))
		{
			return false;
		}
	}

	return true;
}

// 호출 · Read_Message, Write_Message
bool Are_CombatObjectSourcesPresent(
	const vector<PLAYER_SNAPSHOT>& players,
	const vector<WORLD_ENTITY_SNAPSHOT>& entities,
	const vector<COMBAT_OBJECT_SNAPSHOT>& objects)
{
	for (const COMBAT_OBJECT_SNAPSHOT& object : objects)
	{
		const bool hasPlayerSource = Find_SnapshotEntity(players, object.iSourceNetEntityId) != nullptr;
		const bool hasEntitySource = Find_SnapshotEntity(entities, object.iSourceNetEntityId) != nullptr;

		// 판단 1. 전투 오브젝트의 주체가 플레이어·월드 엔티티 어느 쪽에서도 발견되지 않으면 이 스냅샷 안에서 소유자를 해석할 수 없다.
		if (!hasPlayerSource && !hasEntitySource)
		{
			return false;
		}
	}

	return true;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_CombatRuntimeRevision(const string& revision)
{
	// 판단 1. 전투 리비전 문자열은 고정된 길이를 사용한다. 길이가 다르면 개별 16진 문자를 검사하기 전에 거절한다.
	if (MAX_COMBAT_RUNTIME_REVISION_BYTES != revision.size())
	{
		return false;
	}

	bool hasNonZeroDigit = false;

	for (const unsigned char character : revision)
	{
		if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
		{
			return false;
		}

		hasNonZeroDigit = hasNonZeroDigit || character != '0';
	}

	return hasNonZeroDigit;
}

// 호출 · PacketFields::Are_DestructionStatesCanonical, PacketFields::Read_DestructionStateWire
bool Is_Valid_DestructionStateWire(const WORLD_DESTRUCTION_STATE_WIRE& state)
{
	return Is_Valid_StableId(state.strGroupId, false) && Is_Valid_DestructionState(state.eState) &&
		   0 != state.iStateVersion && 0 != state.iStateStartTick &&
		   ((WORLD_DESTRUCTION_RUNTIME_STATE::BREAKING == state.eState && 0 != state.iCommitTick) ||
			(WORLD_DESTRUCTION_RUNTIME_STATE::BREAKING != state.eState && 0 == state.iCommitTick));
}

// 호출 · Read_Message, Write_Message
bool Are_DestructionStatesCanonical(const vector<WORLD_DESTRUCTION_STATE_WIRE>& states)
{
	for (size_t i = 0; i < states.size(); ++i)
	{
		// 판단 1. 파괴 그룹 상태를 한 목록으로 적용하려면 각 행과 인접한 그룹 ID 순서가 모두 유효해야 한다.
		if (!Is_Valid_DestructionStateWire(states[i]) || (0 != i && !(states[i - 1].strGroupId < states[i].strGroupId)))
		{
			return false;
		}
	}

	return true;
}

// 호출 · PacketFields::Are_DestructionEventsCanonical, PacketFields::Read_DestructionEventWire
bool Is_Valid_DestructionEventWire(const WORLD_DESTRUCTION_EVENT_WIRE& event)
{
	// 판단 1. 파괴 이벤트는 비어 있지 않은 그룹 ID와 이벤트 순번으로 식별한다. 누락된 키로 다른 파괴 사건을 대체하지 않는다.
	if (0 == event.iEventSequence || !Is_Valid_StableId(event.strGroupId, false) ||
		!Is_Valid_StableId(event.strMutationId, false) || !Is_Valid_StableId(event.strBindingId, false) ||
		0 == event.iPatternSequence || 0 == event.iSourceNetEntityId || 0 == event.iServerTick ||
		!isfinite(event.fImpactOriginX) || !isfinite(event.fImpactOriginY) || !isfinite(event.fImpactOriginZ) ||
		!isfinite(event.fImpactDirectionX) || !isfinite(event.fImpactDirectionY) || !isfinite(event.fImpactDirectionZ))
	{
		return false;
	}

	const float directionLengthSquared = event.fImpactDirectionX * event.fImpactDirectionX +
										 event.fImpactDirectionY * event.fImpactDirectionY +
										 event.fImpactDirectionZ * event.fImpactDirectionZ;

	return directionLengthSquared > 0.f && fabs(directionLengthSquared - 1.f) <= 0.001f;
}

// 호출 · Read_Message, Write_Message
bool Are_DestructionEventsCanonical(const vector<WORLD_DESTRUCTION_EVENT_WIRE>& events)
{
	for (size_t i = 0; i < events.size(); ++i)
	{
		// 판단 1. 같은 encounter epoch의 event sequence는 재사용하지 않고 엄격히 증가한다. UINT64_MAX 재사용 전 epoch를 바꿔야 한다.
		if (!Is_Valid_DestructionEventWire(events[i]) ||
			(0 != i && !(events[i - 1].iEventSequence < events[i].iEventSequence)))
		{
			return false;
		}
	}

	return true;
}

// 호출 · Write_Message
bool Write_DestructionStateWire(CPacketWriter& writer, const WORLD_DESTRUCTION_STATE_WIRE& state)
{
	// 판단 1. 파괴 그룹 ID가 필드의 바이트 한도를 넘으면 뒤의 상태·버전을 붙이지 않고 해당 행의 쓰기를 실패로 끝낸다.
	if (!writer.Write_String(state.strGroupId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(state.eState));
	writer.Write_U32(state.iStateVersion);
	writer.Write_U32(state.iStateStartTick);
	writer.Write_U32(state.iCommitTick);

	return true;
}

// 호출 · Read_Message
bool Read_DestructionStateWire(CPacketReader& reader, WORLD_DESTRUCTION_STATE_WIRE& state)
{
	WORLD_DESTRUCTION_STATE_WIRE decoded{};
	uint8_t rawState = 0;

	if (!reader.Read_String(decoded.strGroupId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(rawState) ||
		!reader.Read_U32(decoded.iStateVersion) || !reader.Read_U32(decoded.iStateStartTick) ||
		!reader.Read_U32(decoded.iCommitTick))
	{
		return false;
	}

	decoded.eState = static_cast<WORLD_DESTRUCTION_RUNTIME_STATE>(rawState);

	// 판단 1. 그룹 상태를 지역 행에 복원한 뒤 값 전체가 허용된 파괴 상태여야 호출자의 출력을 교체한다.
	if (!Is_Valid_DestructionStateWire(decoded))
	{
		return false;
	}

	state = move(decoded);

	return true;
}

// 호출 · Write_Message
bool Write_DestructionEventWire(CPacketWriter& writer, const WORLD_DESTRUCTION_EVENT_WIRE& event)
{
	Write_U64(writer, event.iEventSequence);

	// 판단 1. 파괴 이벤트의 그룹과 관련 식별 문자열을 순서대로 기록한다. 하나라도 담을 수 없으면 뒤 필드를 이어 쓰지 않는다.
	if (!writer.Write_String(event.strGroupId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(event.strMutationId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(event.strBindingId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(event.iPatternSequence);
	Write_U64(writer, event.iSourceNetEntityId);
	writer.Write_U32(event.iServerTick);
	writer.Write_F32(event.fImpactOriginX);
	writer.Write_F32(event.fImpactOriginY);
	writer.Write_F32(event.fImpactOriginZ);
	writer.Write_F32(event.fImpactDirectionX);
	writer.Write_F32(event.fImpactDirectionY);
	writer.Write_F32(event.fImpactDirectionZ);
	writer.Write_U32(event.iRandomSeed);

	return true;
}

// 호출 · Read_Message
bool Read_DestructionEventWire(CPacketReader& reader, WORLD_DESTRUCTION_EVENT_WIRE& event)
{
	WORLD_DESTRUCTION_EVENT_WIRE decoded{};

	// 판단 1. 이벤트 순번과 그룹 식별 정보를 완성할 수 없는 본문은 실행 가능한 파괴 이벤트로 넘기지 않는다.
	//   이벤트 순번과 그룹·변경·바인딩 ID를 먼저 읽고 패턴 회차·원인 개체·서버 틱을 받는다. 그 뒤에 충돌 원점과 방향의 XYZ, 난수 시드가 온다.
	//   전체를 읽고도 이벤트 자체의 값 조합이 틀릴 수 있다. 그때 reader는 이미 끝까지 전진했지만 호출자의 event는 갱신하지 않는다. 중간 읽기 실패면 그 이후 필드는 소비하지 않는다.
	if (!Read_U64(reader, decoded.iEventSequence) ||
		!reader.Read_String(decoded.strGroupId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strMutationId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strBindingId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iPatternSequence) || !Read_U64(reader, decoded.iSourceNetEntityId) ||
		!reader.Read_U32(decoded.iServerTick) || !reader.Read_F32(decoded.fImpactOriginX) ||
		!reader.Read_F32(decoded.fImpactOriginY) || !reader.Read_F32(decoded.fImpactOriginZ) ||
		!reader.Read_F32(decoded.fImpactDirectionX) || !reader.Read_F32(decoded.fImpactDirectionY) ||
		!reader.Read_F32(decoded.fImpactDirectionZ) || !reader.Read_U32(decoded.iRandomSeed) ||
		!Is_Valid_DestructionEventWire(decoded))
	{
		return false;
	}

	event = move(decoded);

	return true;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_EncounterPropSlots(const vector<ENCOUNTER_PROP_SLOT_WIRE>& slots)
{
	// 판단 1. slot ID는 중복 없는 엄격한 오름차순이어야 한다.
	for (size_t index = 0; index < slots.size(); ++index)
	{
		const ENCOUNTER_PROP_SLOT_WIRE& slot = slots[index];

		if (slot.strSlotId.empty() || slot.strSlotId.size() > MAX_STABLE_NETWORK_ID_BYTES ||
			slot.eState >= ENCOUNTER_PROP_STATE::END || 0u == slot.iStateVersion)
		{
			return false;
		}

		if (index > 0 && slots[index - 1].strSlotId >= slot.strSlotId)
		{
			return false;
		}
	}

	return true;
}

// 호출 · Write_Message
void Write_DestructionDiagnostics(CPacketWriter& writer, const WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS& diagnostics)
{
	writer.Write_U32(diagnostics.iActiveWallCollisionCount);
	writer.Write_U32(diagnostics.iActiveNavBlockerRegionCount);
	Write_U64(writer, diagnostics.iNavigationRevision);
	Write_U64(writer, diagnostics.iLastEventSequence);
}

// 호출 · Read_Message
bool Read_DestructionDiagnostics(CPacketReader& reader, WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS& diagnostics)
{
	WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS decoded{};

	// 판단 1. 충돌 벽 수를 비롯한 진단 카운터들을 한 시점의 묶음으로 읽는다. 중간에서 잘린 자료는 진단 상태로 채택하지 않는다.
	if (!reader.Read_U32(decoded.iActiveWallCollisionCount) || !reader.Read_U32(decoded.iActiveNavBlockerRegionCount) ||
		!Read_U64(reader, decoded.iNavigationRevision) || !Read_U64(reader, decoded.iLastEventSequence))
	{
		return false;
	}

	diagnostics = decoded;

	return true;
}

// 호출 · Read_Message, Write_Message
bool Are_Valid_WorldPickups(const S2C_WORLD_SNAPSHOT& snapshot)
{
	if (snapshot.WorldPickups.size() > MAX_WORLD_PICKUPS ||
		(snapshot.eWorldId != WORLD_ID::VALTAN_ARENA && !snapshot.WorldPickups.empty()))
	{
		return false;
	}

	string_view previous;

	for (const WORLD_PICKUP_SNAPSHOT& pickup : snapshot.WorldPickups)
	{
		// 판단 1. 월드 픽업은 배치 ID 순서로 정리되고 같은 배치를 반복하지 않아야 한다. 행을 읽은 순서가 스냅샷마다 뒤섞이지 않게 검사한다.
		if (!Is_Valid_StableId(pickup.strPlacementId, false) ||
			(!previous.empty() && previous >= pickup.strPlacementId) || pickup.eState >= WORLD_PICKUP_STATE::END ||
			pickup.iStateStartTick == 0u || !isfinite(pickup.fPositionX) || !isfinite(pickup.fPositionY) ||
			!isfinite(pickup.fPositionZ) || fabs(pickup.fPositionX) > 100000.f || fabs(pickup.fPositionY) > 100000.f ||
			fabs(pickup.fPositionZ) > 100000.f)
		{
			return false;
		}

		previous = pickup.strPlacementId;
	}

	for (const PLAYER_SNAPSHOT& player : snapshot.Players)
	{
		if ((player.bRonaunGuard && player.iRonaunGrantTick == 0u) ||
			((player.bRonaunGuard || player.iRonaunGrantTick != 0u) &&
			 (snapshot.eWorldId != WORLD_ID::VALTAN_ARENA || player.iCurrentHp == 0u ||
			  player.eAction == PLAYER_ACTION_STATE::DEAD || player.eControlKind != PLAYER_CONTROL_KIND::HUMAN)))
		{
			return false;
		}
	}

	return true;
}

NS_END

// 호출 · CGameRoom::Build_WorldEntitySpawnedPayload(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_WORLD_ENTITY_SPAWNED& spawned)
{
	// 판단 1. 월드 엔티티는 고유 네트워크 ID와 종류에 맞는 소유 관계를 가져야 생성 통지에 포함할 수 있다.
	//   엔티티 ID·종류가 유효하고 부모 보스가 지정됐다면 자기 자신이 아닌 보스형 자식이어야 한다. 이어서 아키타입 필수 ID와 선택 ID들을 확인한다.
	//   위치·yaw·반경이 유한하고 고정 버전이 유효해야 한다. NPC 반경은 정확히 0, 다른 종류는 양수여야 하며 실패 시 출현 메시지를 쓰지 않는다.
	if (spawned.iNetEntityId == INVALID_NET_ENTITY_ID || !Is_Valid_WorldEntityKind(spawned.eKind) ||
		(INVALID_NET_ENTITY_ID != spawned.iOwnerBossNetEntityId &&
		 (WORLD_ENTITY_KIND::BOSS != spawned.eKind || spawned.iOwnerBossNetEntityId == spawned.iNetEntityId)) ||
		!Is_Valid_StableId(spawned.strArchetypeId, false) || !Is_Valid_StableId(spawned.strEncounterId, true) ||
		!Is_Valid_StableId(spawned.strPlacementId, true) || !Is_Valid_StableId(spawned.strActionId, true) ||
		!isfinite(spawned.fPositionX) || !isfinite(spawned.fPositionY) || !isfinite(spawned.fPositionZ) ||
		!isfinite(spawned.fYawDegrees) || !isfinite(spawned.fCollisionRadius) ||
		!spawned.PinnedDefinitionRevision.Is_Valid() ||
		(WORLD_ENTITY_KIND::NPC == spawned.eKind && 0.f != spawned.fCollisionRadius) ||
		(WORLD_ENTITY_KIND::NPC != spawned.eKind && spawned.fCollisionRadius <= 0.f))
	{
		return false;
	}

	writer.Write_U32(spawned.iNetEntityId);
	writer.Write_U32(spawned.iOwnerBossNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(spawned.eKind));

	if (!writer.Write_String(spawned.strArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(spawned.strEncounterId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(spawned.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(spawned.strActionId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_F32(spawned.fPositionX);
	writer.Write_F32(spawned.fPositionY);
	writer.Write_F32(spawned.fPositionZ);
	writer.Write_F32(spawned.fYawDegrees);
	writer.Write_F32(spawned.fCollisionRadius);

	return Write_GameplayDataRevision(writer, spawned.PinnedDefinitionRevision);
}

// 호출 · CNetworkManager::Handle_WorldEntitySpawned(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_WORLD_ENTITY_SPAWNED& spawned)
{
	S2C_WORLD_ENTITY_SPAWNED decoded{};
	uint8_t rawKind = 0;

	if (!reader.Read_U32(decoded.iNetEntityId) || !reader.Read_U32(decoded.iOwnerBossNetEntityId) ||
		!reader.Read_U8(rawKind) || !reader.Read_String(decoded.strArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strEncounterId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strActionId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_F32(decoded.fPositionX) ||
		!reader.Read_F32(decoded.fPositionY) || !reader.Read_F32(decoded.fPositionZ) ||
		!reader.Read_F32(decoded.fYawDegrees) || !reader.Read_F32(decoded.fCollisionRadius) ||
		!Read_GameplayDataRevision(reader, decoded.PinnedDefinitionRevision))
	{
		return false;
	}

	decoded.eKind = static_cast<WORLD_ENTITY_KIND>(rawKind);

	// 판단 1. 생성 원본과 소유자를 모두 읽고 엔티티 종류에 따른 조합을 검증해 월드의 새 엔티티로 넘긴다.
	//   앞에서 읽은 ID와 종류를 확인하고, 부모 ID가 있으면 자기 자신이 아닌 보스형인지 본다. 필수 아키타입과 선택 ID들이 문법에 맞아야 한다.
	//   좌표·yaw·반경과 고정 리비전 뒤에 NPC의 0 반경 또는 다른 종류의 양의 반경을 요구한다. 이 단계에서 거절해도 이미 소비한 본문은 되감지 않으며 기존 spawned를 교체하지 않는다.
	if (decoded.iNetEntityId == INVALID_NET_ENTITY_ID || !Is_Valid_WorldEntityKind(decoded.eKind) ||
		(INVALID_NET_ENTITY_ID != decoded.iOwnerBossNetEntityId &&
		 (WORLD_ENTITY_KIND::BOSS != decoded.eKind || decoded.iOwnerBossNetEntityId == decoded.iNetEntityId)) ||
		!Is_Valid_StableId(decoded.strArchetypeId, false) || !Is_Valid_StableId(decoded.strEncounterId, true) ||
		!Is_Valid_StableId(decoded.strPlacementId, true) || !Is_Valid_StableId(decoded.strActionId, true) ||
		!isfinite(decoded.fPositionX) || !isfinite(decoded.fPositionY) || !isfinite(decoded.fPositionZ) ||
		!isfinite(decoded.fYawDegrees) || !isfinite(decoded.fCollisionRadius) ||
		!decoded.PinnedDefinitionRevision.Is_Valid() ||
		(WORLD_ENTITY_KIND::NPC == decoded.eKind && 0.f != decoded.fCollisionRadius) ||
		(WORLD_ENTITY_KIND::NPC != decoded.eKind && decoded.fCollisionRadius <= 0.f))
	{
		return false;
	}

	spawned = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_WorldEntityDespawned(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_WORLD_ENTITY_DESPAWNED& despawned)
{
	// 판단 1. 월드 엔티티 제거는 기존 네트워크 ID와 허용된 제거 사유로만 보낸다.
	if (INVALID_NET_ENTITY_ID == despawned.iNetEntityId || (despawned.eReason != WORLD_ENTITY_DESPAWN_REASON::REMOVED &&
															despawned.eReason != WORLD_ENTITY_DESPAWN_REASON::DEAD))
	{
		return false;
	}

	writer.Write_U32(despawned.iNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(despawned.eReason));

	return true;
}

// 호출 · CNetworkManager::Handle_WorldEntityDespawned(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_WORLD_ENTITY_DESPAWNED& despawned)
{
	S2C_WORLD_ENTITY_DESPAWNED decoded{};
	uint8_t reason = 0u;

	// 판단 1. 대상 ID와 사유를 함께 확인해 어떤 월드 엔티티를 왜 제거하는지 전달한다.
	if (!reader.Read_U32(decoded.iNetEntityId) || !reader.Read_U8(reason) ||
		INVALID_NET_ENTITY_ID == decoded.iNetEntityId ||
		reason >= static_cast<uint8_t>(WORLD_ENTITY_DESPAWN_REASON::END))
	{
		return false;
	}

	decoded.eReason = static_cast<WORLD_ENTITY_DESPAWN_REASON>(reason);
	despawned = decoded;

	return true;
}

// 호출 · CGameRoom::Broadcast_CombatObjectLifecycle(GameRoom_Replication.cpp), CGameRoom::Send_CombatObjectSpawned(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_COMBAT_OBJECT_SPAWNED& spawned)
{
	// 판단 1. 전투 오브젝트의 생성 ID·생성 주체·시점을 함께 보낼 수 있어야 이후 타격·종료를 같은 실행에 연결한다.
	if (INVALID_COMBAT_OBJECT_ID == spawned.iCombatObjectId || INVALID_NET_ENTITY_ID == spawned.iSourceNetEntityId ||
		0u == spawned.iSpawnTick || 0u == spawned.iServerTick ||
		!Is_SameOrForwardTick(spawned.iServerTick, spawned.iSpawnTick) ||
		!Is_Valid_StableId(spawned.strCombatObjectArchetypeId, false) ||
		!Is_Valid_StableId(spawned.strClientVisualId, false) || !isfinite(spawned.fPositionX) ||
		!isfinite(spawned.fPositionY) || !isfinite(spawned.fPositionZ) || !isfinite(spawned.fYawDegrees) ||
		!isfinite(spawned.fUniformScale) || spawned.fUniformScale < .01f || spawned.fUniformScale > 10.f ||
		!spawned.PinnedDefinitionRevision.Is_Valid())
	{
		return false;
	}

	Write_U64(writer, spawned.iCombatObjectId);
	writer.Write_U32(spawned.iSourceNetEntityId);
	writer.Write_U32(spawned.iSpawnTick);
	writer.Write_U32(spawned.iServerTick);

	if (!writer.Write_String(spawned.strCombatObjectArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(spawned.strClientVisualId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_F32(spawned.fPositionX);
	writer.Write_F32(spawned.fPositionY);
	writer.Write_F32(spawned.fPositionZ);
	writer.Write_F32(spawned.fYawDegrees);
	writer.Write_F32(spawned.fUniformScale);

	return Write_GameplayDataRevision(writer, spawned.PinnedDefinitionRevision);
}

// 호출 · CNetworkManager::Handle_CombatObjectSpawned(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_COMBAT_OBJECT_SPAWNED& spawned)
{
	S2C_COMBAT_OBJECT_SPAWNED decoded{};

	// 판단 1. 생성 ID부터 서버가 정한 실행 정보까지 읽고 유효성을 확인해 하나의 전투 오브젝트 생성으로 전달한다.
	//   64비트 오브젝트 번호·원인과 생성/서버 틱, 아키타입·화면 ID, 위치·yaw·배율·고정 리비전을 송신 순서대로 임시 결과로 읽는다.
	//   두 ID와 두 틱을 재확인하고 현재 틱이 생성보다 뒤이거나 같아야 한다. 이름·유한 좌표·0.01~10 배율·유효 리비전까지 검사한다.
	//   중간 반환 시 다음 읽기는 수행하지 않는다. 원래 spawned에는 대입하지 않지만 앞에서 소비한 헤더나 문자열 길이까지 reader 위치를 복구하지는 않는다.
	if (!Read_U64(reader, decoded.iCombatObjectId) || !reader.Read_U32(decoded.iSourceNetEntityId) ||
		!reader.Read_U32(decoded.iSpawnTick) || !reader.Read_U32(decoded.iServerTick) ||
		!reader.Read_String(decoded.strCombatObjectArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strClientVisualId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_F32(decoded.fPositionX) || !reader.Read_F32(decoded.fPositionY) ||
		!reader.Read_F32(decoded.fPositionZ) || !reader.Read_F32(decoded.fYawDegrees) ||
		!reader.Read_F32(decoded.fUniformScale) ||
		!Read_GameplayDataRevision(reader, decoded.PinnedDefinitionRevision) ||
		INVALID_COMBAT_OBJECT_ID == decoded.iCombatObjectId || INVALID_NET_ENTITY_ID == decoded.iSourceNetEntityId ||
		0u == decoded.iSpawnTick || 0u == decoded.iServerTick ||
		!Is_SameOrForwardTick(decoded.iServerTick, decoded.iSpawnTick) ||
		!Is_Valid_StableId(decoded.strCombatObjectArchetypeId, false) ||
		!Is_Valid_StableId(decoded.strClientVisualId, false) || !isfinite(decoded.fPositionX) ||
		!isfinite(decoded.fPositionY) || !isfinite(decoded.fPositionZ) || !isfinite(decoded.fYawDegrees) ||
		!isfinite(decoded.fUniformScale) || decoded.fUniformScale < .01f || decoded.fUniformScale > 10.f ||
		!decoded.PinnedDefinitionRevision.Is_Valid())
	{
		return false;
	}

	spawned = move(decoded);

	return true;
}

// 호출 · CGameRoom::Broadcast_CombatObjectLifecycle(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_COMBAT_OBJECT_DESPAWNED& despawned)
{
	// 판단 1. 종료할 전투 오브젝트를 64비트 생성 ID로 지정한다. 기본값이면 어느 실행도 가리키지 않는다.
	if (INVALID_COMBAT_OBJECT_ID == despawned.iCombatObjectId)
	{
		return false;
	}

	Write_U64(writer, despawned.iCombatObjectId);

	return true;
}

// 호출 · CNetworkManager::Handle_CombatObjectDespawned(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_COMBAT_OBJECT_DESPAWNED& despawned)
{
	S2C_COMBAT_OBJECT_DESPAWNED decoded{};

	// 판단 1. 64비트 ID가 완전히 도착했고 유효할 때만 해당 전투 오브젝트의 종료로 넘긴다.
	if (!Read_U64(reader, decoded.iCombatObjectId) || INVALID_COMBAT_OBJECT_ID == decoded.iCombatObjectId)
	{
		return false;
	}

	despawned = decoded;

	return true;
}

// 호출 · CGameRoom::Broadcast_CombatObjectLifecycle(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event)
{
	// 판단 1. 전투 표현 이벤트는 어느 오브젝트의 어떤 서버 틱·순번인지 구별돼야 중복 재생을 관리할 수 있다.
	if (0u == event.iEventSequence || 0u == event.iServerTick || INVALID_COMBAT_OBJECT_ID == event.iCombatObjectId ||
		INVALID_NET_ENTITY_ID == event.iSourceNetEntityId ||
		COMBAT_OBJECT_PRESENTATION_EVENT_KIND::HIT_PULSE != event.eKind ||
		!Is_Valid_StableId(event.strCombatObjectArchetypeId, false) ||
		!Is_Valid_StableId(event.strOwnerPatternId, false) || !Is_Valid_StableId(event.strOwnerStageActionId, false) ||
		!Is_Valid_StableId(event.strHitId, false) || event.iRepeatIndex >= 64u || !isfinite(event.fPositionX) ||
		!isfinite(event.fPositionY) || !isfinite(event.fPositionZ) || !isfinite(event.fYawDegrees) ||
		!event.PinnedDefinitionRevision.Is_Valid())
	{
		return false;
	}

	Write_U64(writer, event.iEventSequence);
	writer.Write_U32(event.iServerTick);
	Write_U64(writer, event.iCombatObjectId);
	writer.Write_U32(event.iSourceNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(event.eKind));

	if (!writer.Write_String(event.strCombatObjectArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(event.strOwnerPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(event.strOwnerStageActionId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(event.strHitId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(event.iRepeatIndex);
	writer.Write_F32(event.fPositionX);
	writer.Write_F32(event.fPositionY);
	writer.Write_F32(event.fPositionZ);
	writer.Write_F32(event.fYawDegrees);

	return Write_GameplayDataRevision(writer, event.PinnedDefinitionRevision);
}

// 호출 · CNetworkManager::Handle_CombatObjectPresentationEvent(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event)
{
	S2C_COMBAT_OBJECT_PRESENTATION_EVENT decoded{};
	uint8_t rawKind = 0u;

	// 판단 1. 이벤트 순번·틱·오브젝트와 원인 개체·발동 종류, 아키타입·소유 패턴/단계·명중 ID를 먼저 읽어 어떤 발생의 표현인지 특정한다.
	//   반복 순번·위치·yaw·고정 정의 리비전까지 완전히 읽은 뒤에야 형태를 검사한다. 실패하면 기존 event를 유지하고 reader는 성공한 읽기만큼 전진해 있다.
	if (!Read_U64(reader, decoded.iEventSequence) || !reader.Read_U32(decoded.iServerTick) ||
		!Read_U64(reader, decoded.iCombatObjectId) || !reader.Read_U32(decoded.iSourceNetEntityId) ||
		!reader.Read_U8(rawKind) ||
		!reader.Read_String(decoded.strCombatObjectArchetypeId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strOwnerPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strOwnerStageActionId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strHitId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U32(decoded.iRepeatIndex) ||
		!reader.Read_F32(decoded.fPositionX) || !reader.Read_F32(decoded.fPositionY) ||
		!reader.Read_F32(decoded.fPositionZ) || !reader.Read_F32(decoded.fYawDegrees) ||
		!Read_GameplayDataRevision(reader, decoded.PinnedDefinitionRevision))
	{
		return false;
	}

	decoded.eKind = static_cast<COMBAT_OBJECT_PRESENTATION_EVENT_KIND>(rawKind);

	// 판단 2. 오브젝트 ID와 이벤트 식별 정보가 유효해야 해당 오브젝트의 표현 알림으로 연결한다.
	if (0u == decoded.iEventSequence || 0u == decoded.iServerTick ||
		INVALID_COMBAT_OBJECT_ID == decoded.iCombatObjectId || INVALID_NET_ENTITY_ID == decoded.iSourceNetEntityId ||
		COMBAT_OBJECT_PRESENTATION_EVENT_KIND::HIT_PULSE != decoded.eKind ||
		!Is_Valid_StableId(decoded.strCombatObjectArchetypeId, false) ||
		!Is_Valid_StableId(decoded.strOwnerPatternId, false) ||
		!Is_Valid_StableId(decoded.strOwnerStageActionId, false) || !Is_Valid_StableId(decoded.strHitId, false) ||
		decoded.iRepeatIndex >= 64u || !isfinite(decoded.fPositionX) || !isfinite(decoded.fPositionY) ||
		!isfinite(decoded.fPositionZ) || !isfinite(decoded.fYawDegrees) || !decoded.PinnedDefinitionRevision.Is_Valid())
	{
		return false;
	}

	event = move(decoded);

	return true;
}

// 월드 스냅샷 송신이 선검증한 플레이어 한 명을 기록한다. 조건부 필드와 가변 길이 배열은 수신부와 같은 순서를 따른다.
static bool Write_PlayerSnapshotFields(CPacketWriter& writer, const PLAYER_SNAPSHOT& player)
{
	writer.Write_U32(player.iNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(player.eCharacterClass));
	writer.Write_U8(static_cast<uint8_t>(player.eControlKind));
	writer.Write_F32(player.fPositionX);
	writer.Write_F32(player.fPositionY);
	writer.Write_F32(player.fPositionZ);
	writer.Write_F32(player.fYawDegrees);
	writer.Write_U8(static_cast<uint8_t>(player.eLocomotionState));
	writer.Write_U8(static_cast<uint8_t>(player.eAction));
	writer.Write_U8(static_cast<uint8_t>(player.eStance));
	writer.Write_U32(player.iSkillId);
	writer.Write_U32(player.iActionStartTick);
	writer.Write_U8(player.isKnockbackAirborne ? 1u : 0u);
	writer.Write_U8(player.isWaterpangArmed ? 1u : 0u);
	writer.Write_U32(player.iWaterGunSkillId);
	writer.Write_U32(player.iWaterGunCastTick);
	writer.Write_U32(player.iAttachmentOwnerNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(player.eAttachmentSlot));
	writer.Write_F32(player.fAttachmentLocalOffsetX);
	writer.Write_F32(player.fAttachmentLocalOffsetY);
	writer.Write_F32(player.fAttachmentLocalOffsetZ);
	writer.Write_F32(player.fAttachmentYawOffsetDegrees);
	writer.Write_U8(player.hasSkillTarget ? 1u : 0u);
	writer.Write_F32(player.fSkillTargetX);
	writer.Write_F32(player.fSkillTargetY);
	writer.Write_F32(player.fSkillTargetZ);
	writer.Write_U32(player.iCurrentHp);
	writer.Write_U32(player.iMaximumHp);
	writer.Write_U32(player.iShield);
	writer.Write_U8(player.iActiveBuffCount);

	// 판단 1. 버프 배열 전체가 아니라 현재 활성 개수만큼 각 버프 ID와 종료 정보를 보낸다.
	for (uint8_t buffIndex = 0; buffIndex < player.iActiveBuffCount; ++buffIndex)
	{
		writer.Write_U32(player.ActiveBuffs[buffIndex].iBuffId);
		writer.Write_U32(player.ActiveBuffs[buffIndex].iEndTick);
	}

	writer.Write_U32(player.iCurrentResource);
	writer.Write_U32(player.iMaximumResource);
	writer.Write_U32(player.iCurrentIdentity);
	writer.Write_U32(player.iMaximumIdentity);
	writer.Write_U8(player.iEmberOrbs);
	writer.Write_U8(player.iEmberLockedSockets);
	writer.Write_U8(player.iEmberMaximumSockets);
	writer.Write_U32(player.iCurrentMadness);
	writer.Write_U32(player.iMaximumMadness);
	writer.Write_U8(static_cast<uint8_t>(player.eMadnessForm));
	writer.Write_U8(static_cast<uint8_t>(player.eMechanicCardSymbol));
	writer.Write_U8(static_cast<uint8_t>(player.eMechanicCardColor));
	writer.Write_U8(static_cast<uint8_t>(player.eKoukuHudMode));

	for (size_t slot = 0u; slot < KOUKU_HUD_SLOT_COUNT; ++slot)
	{
		/* 빈 슬롯의 내부 값 -1을 패킷에서는 0으로 표시해 부호 없는 1바이트로 보낸다. */
		writer.Write_U8(static_cast<uint8_t>(static_cast<int>(player.ModeSkillIndexBySlot[slot]) + 1));
	}

	writer.Write_U8(player.iMarioStage);
	writer.Write_U32(player.iKoukuMinigameEndTick);
	writer.Write_U8(player.iMarioLayoutVariant);
	writer.Write_U16(player.iMarioPoppedBallMask);
	writer.Write_U8(player.iMarioCurseReleasedMask);
	writer.Write_U8(player.iMarioMarkerColor);
	writer.Write_U8(player.iMarioRequiredColor);
	writer.Write_U8(player.iMarioMatchingBallCount);
	writer.Write_U8(static_cast<uint8_t>(player.eCardMazeRole));
	writer.Write_U8(static_cast<uint8_t>(player.eCardMazeSuit));
	writer.Write_U8(player.iCardMazeKills);
	writer.Write_U8(player.iCardMazeKillTarget);
	writer.Write_U8(player.CardMaze.flags);
	writer.Write_F32(player.CardMaze.exitX);
	writer.Write_F32(player.CardMaze.exitY);
	writer.Write_F32(player.CardMaze.exitZ);
	writer.Write_U32(player.CardMaze.marchStartTick);
	writer.Write_U32(player.CardMaze.marchCycleMs);
	writer.Write_U32(player.CardMaze.transferStartTick);
	writer.Write_U8(player.isCombatReady ? 1u : 0u);
	writer.Write_U8(player.isPatternBound ? 1u : 0u);
	writer.Write_U32(player.iPatternBindEndTick);
	writer.Write_U32(player.iFearEndTick);

	if (!writer.Write_String(player.strFearPresentationId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(player.iInvulnerabilityZonePulseTick);
	writer.Write_U8(player.bRonaunGuard ? 1u : 0u);
	writer.Write_U32(player.iRonaunGrantTick);
	writer.Write_U32(player.iSilenceEndTick);
	writer.Write_U32(player.iSilenceDurationTicks);
	writer.Write_U8(player.iComboStage);

	if (player.eCooldownMode >= COOLDOWN_MODE::END)
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(player.eCooldownMode));
	writer.Write_U8(static_cast<uint8_t>(player.Cooldowns.size()));

	for (const SKILL_COOLDOWN_SNAPSHOT& cooldown : player.Cooldowns)
	{
		writer.Write_U32(cooldown.iSkillId);
		writer.Write_U32(cooldown.iCooldownEndTick);
		writer.Write_U32(cooldown.iCooldownDurationTicks);
	}

	writer.Write_U32(player.iLastProcessedMoveSequence);
	writer.Write_F32(player.fMoveSpeed);
	writer.Write_U8(player.canPredictMove ? 1u : 0u);
	writer.Write_U8(player.hasMoveGoal ? 1u : 0u);
	writer.Write_F32(player.fMoveWaypointX);
	writer.Write_F32(player.fMoveWaypointY);
	writer.Write_F32(player.fMoveWaypointZ);
	writer.Write_U32(player.iVehicleId);
	writer.Write_U8(static_cast<uint8_t>(player.eVehicleFlightPhase));
	writer.Write_U32(player.iVehicleFlightPhaseStartTick);
	writer.Write_F32(player.fVehicleFlightPhaseDurationSeconds);
	writer.Write_U32(player.iHonorTitleId);

	if (!writer.Write_String(player.strAvatarHeadItemId, MAX_ITEM_ID_BYTES))
	{
		return false;
	}

	if (!writer.Write_String(player.strAvatarOutfitItemId, MAX_ITEM_ID_BYTES))
	{
		return false;
	}

	return true;
}

// 수신 중인 임시 플레이어에만 쓴다. 끝 필드와 게임 상태 검사를 모두 통과한 행만 호출자가 스냅샷에 넣는다.
static bool Read_PlayerSnapshotFields(CPacketReader& reader, PLAYER_SNAPSHOT& player)
{
	uint8_t rawControlKind = 0u;
	uint8_t rawCharacterClass = 0;
	uint8_t rawLocomotion = 0;
	uint8_t rawAction = 0;
	uint8_t rawStance = 0;
	uint8_t rawAttachmentSlot = 0;
	uint8_t rawKnockbackAirborne = 0u;
	uint8_t rawWaterpangArmed = 0u;
	uint8_t rawHasSkillTarget = 0;
	uint8_t rawCombatReady = 0;
	uint8_t rawRonaunGuard = 0;
	uint8_t rawPatternBound = 0;
	uint8_t rawMadnessForm = 0;
	uint8_t rawCardSymbol = 0;
	uint8_t rawCardColor = 0;
	uint8_t rawHudMode = 0;
	uint8_t rawCardMazeRole = 0;
	uint8_t rawCardMazeSuit = 0;
	uint8_t rawCooldownMode = 0;
	uint8_t cooldownCount = 0;

	// 판단 1. 플레이어 ID·직업/조작 종류·위치/자세·스킬을 읽고 넉백/물총 플래그를 즉시 검사한다. 부착과 목표 위치를 읽은 뒤 HP·쉴드와 상한 안의 버프 목록을 소비한다.
	//   자원·아이덴티티·불씨·광기 다음에는 변신·카드·HUD의 enum과 슬롯을 확인한다. 마리오 단계·레이아웃·풍선/저주 마스크·색과 개수는 단계가 없을 때 남을 수 없다.
	//   미로 역할/무늬·처치 수·플래그와 유한한 출구 좌표를 읽는다. 행진 시작과 주기 쌍, 역할별 무늬와 목표 처치 수가 맞아야 전투 가능·속박·공포 등 상태와 콤보·쿨다운 개수까지 간다.
	//   실패 전까지 reader와 인자로 받은 임시 player의 필드는 이미 변했다. 상위 스냅숏 판독기는 그 플레이어를 목록에 넣지 않고 실패를 반환한다.
	if (!reader.Read_U32(player.iNetEntityId) || !reader.Read_U8(rawCharacterClass) ||
		!reader.Read_U8(rawControlKind) || !reader.Read_F32(player.fPositionX) || !reader.Read_F32(player.fPositionY) ||
		!reader.Read_F32(player.fPositionZ) || !reader.Read_F32(player.fYawDegrees) || !reader.Read_U8(rawLocomotion) ||
		!reader.Read_U8(rawAction) || !reader.Read_U8(rawStance) || !reader.Read_U32(player.iSkillId) ||
		!reader.Read_U32(player.iActionStartTick) || !reader.Read_U8(rawKnockbackAirborne) ||
		rawKnockbackAirborne > 1u || !reader.Read_U8(rawWaterpangArmed) || rawWaterpangArmed > 1u ||
		!reader.Read_U32(player.iWaterGunSkillId) || !reader.Read_U32(player.iWaterGunCastTick) ||
		!reader.Read_U32(player.iAttachmentOwnerNetEntityId) || !reader.Read_U8(rawAttachmentSlot) ||
		!reader.Read_F32(player.fAttachmentLocalOffsetX) || !reader.Read_F32(player.fAttachmentLocalOffsetY) ||
		!reader.Read_F32(player.fAttachmentLocalOffsetZ) || !reader.Read_F32(player.fAttachmentYawOffsetDegrees) ||
		!reader.Read_U8(rawHasSkillTarget) || rawHasSkillTarget > 1u || !reader.Read_F32(player.fSkillTargetX) ||
		!reader.Read_F32(player.fSkillTargetY) || !reader.Read_F32(player.fSkillTargetZ) ||
		!reader.Read_U32(player.iCurrentHp) || !reader.Read_U32(player.iMaximumHp) ||
		!reader.Read_U32(player.iShield) || !reader.Read_U8(player.iActiveBuffCount) ||
		player.iActiveBuffCount > MAX_ACTIVE_BUFFS || !Read_ActiveBuffs(reader, player) ||
		!reader.Read_U32(player.iCurrentResource) || !reader.Read_U32(player.iMaximumResource) ||
		!reader.Read_U32(player.iCurrentIdentity) || !reader.Read_U32(player.iMaximumIdentity) ||
		!reader.Read_U8(player.iEmberOrbs) || !reader.Read_U8(player.iEmberLockedSockets) ||
		!reader.Read_U8(player.iEmberMaximumSockets) || !reader.Read_U32(player.iCurrentMadness) ||
		!reader.Read_U32(player.iMaximumMadness) || !reader.Read_U8(rawMadnessForm) ||
		rawMadnessForm >= static_cast<uint8_t>(PLAYER_MADNESS_FORM::END) || !reader.Read_U8(rawCardSymbol) ||
		!reader.Read_U8(rawCardColor) || rawCardColor >= static_cast<uint8_t>(MECHANIC_CARD_COLOR::END) ||
		rawCardSymbol >= static_cast<uint8_t>(MECHANIC_CARD_SYMBOL::END) || !reader.Read_U8(rawHudMode) ||
		rawHudMode >= static_cast<uint8_t>(KOUKU_HUD_MODE::END) || !Read_KoukuHudSlots(reader, player) ||
		!reader.Read_U8(player.iMarioStage) || player.iMarioStage > 4u ||
		!reader.Read_U32(player.iKoukuMinigameEndTick) || !reader.Read_U8(player.iMarioLayoutVariant) ||
		player.iMarioLayoutVariant > 3u || (player.iMarioStage == 0u && player.iMarioLayoutVariant != 0u) ||
		!reader.Read_U16(player.iMarioPoppedBallMask) || player.iMarioPoppedBallMask > 0x0FFFu ||
		!reader.Read_U8(player.iMarioCurseReleasedMask) || player.iMarioCurseReleasedMask > 7u ||
		!reader.Read_U8(player.iMarioMarkerColor) || player.iMarioMarkerColor > 3u ||
		!reader.Read_U8(player.iMarioRequiredColor) || player.iMarioRequiredColor > 3u ||
		!reader.Read_U8(player.iMarioMatchingBallCount) || player.iMarioMatchingBallCount > 3u ||
		(player.iMarioRequiredColor == 0u && player.iMarioMatchingBallCount != 0u) ||
		(player.iMarioStage == 0u && (player.iMarioRequiredColor != 0u || player.iMarioMatchingBallCount != 0u)) ||
		(player.iMarioStage == 0u && (player.iMarioPoppedBallMask != 0u || player.iMarioCurseReleasedMask != 0u)) ||
		!reader.Read_U8(rawCardMazeRole) || rawCardMazeRole >= static_cast<uint8_t>(CARD_MAZE_ROLE::END) ||
		!reader.Read_U8(rawCardMazeSuit) || rawCardMazeSuit >= static_cast<uint8_t>(MECHANIC_CARD_SYMBOL::END) ||
		!reader.Read_U8(player.iCardMazeKills) || !reader.Read_U8(player.iCardMazeKillTarget) ||
		!reader.Read_U8(player.CardMaze.flags) || player.CardMaze.flags > CARD_MAZE_VALID_FLAGS ||
		!reader.Read_F32(player.CardMaze.exitX) || !isfinite(player.CardMaze.exitX) ||
		!reader.Read_F32(player.CardMaze.exitY) || !isfinite(player.CardMaze.exitY) ||
		!reader.Read_F32(player.CardMaze.exitZ) || !isfinite(player.CardMaze.exitZ) ||
		!reader.Read_U32(player.CardMaze.marchStartTick) || !reader.Read_U32(player.CardMaze.marchCycleMs) ||
		((player.CardMaze.marchStartTick == 0u) != (player.CardMaze.marchCycleMs == 0u)) ||
		!reader.Read_U32(player.CardMaze.transferStartTick) || (0u == rawCardMazeRole && 0u != rawCardMazeSuit) ||
		(static_cast<uint8_t>(CARD_MAZE_ROLE::HUNTER) == rawCardMazeRole && 0u == rawCardMazeSuit) ||
		(0u != rawCardMazeSuit
			 ? (0u == player.iCardMazeKillTarget || player.iCardMazeKills > player.iCardMazeKillTarget)
			 : (0u != player.iCardMazeKills || 0u != player.iCardMazeKillTarget)) ||
		!reader.Read_U8(rawCombatReady) || rawCombatReady > 1u || !reader.Read_U8(rawPatternBound) ||
		rawPatternBound > 1u || !reader.Read_U32(player.iPatternBindEndTick) || !reader.Read_U32(player.iFearEndTick) ||
		!reader.Read_String(player.strFearPresentationId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(player.iInvulnerabilityZonePulseTick) || !reader.Read_U8(rawRonaunGuard) ||
		rawRonaunGuard > 1u || !reader.Read_U32(player.iRonaunGrantTick) || !reader.Read_U32(player.iSilenceEndTick) ||
		!reader.Read_U32(player.iSilenceDurationTicks) || !reader.Read_U8(player.iComboStage) ||
		player.iComboStage > MAX_COMBO_STAGES || !reader.Read_U8(rawCooldownMode) ||
		rawCooldownMode >= static_cast<uint8_t>(COOLDOWN_MODE::END) || !reader.Read_U8(cooldownCount) ||
		cooldownCount > MAX_PLAYER_COOLDOWNS)
	{
		return false;
	}

	player.eLocomotionState = static_cast<PLAYER_LOCOMOTION_STATE>(rawLocomotion);
	player.eCharacterClass = static_cast<CHARACTER_CLASS_ID>(rawCharacterClass);
	player.eControlKind = static_cast<PLAYER_CONTROL_KIND>(rawControlKind);
	player.eAction = static_cast<PLAYER_ACTION_STATE>(rawAction);
	player.isKnockbackAirborne = rawKnockbackAirborne != 0u;
	player.isWaterpangArmed = rawWaterpangArmed != 0u;
	player.eStance = static_cast<PLAYER_STANCE_ID>(rawStance);
	player.eAttachmentSlot = static_cast<PLAYER_ATTACHMENT_SLOT>(rawAttachmentSlot);
	player.hasSkillTarget = 0u != rawHasSkillTarget;
	player.isCombatReady = 0u != rawCombatReady;
	player.bRonaunGuard = 0u != rawRonaunGuard;
	player.isPatternBound = 0u != rawPatternBound;
	player.eMadnessForm = static_cast<PLAYER_MADNESS_FORM>(rawMadnessForm);
	player.eMechanicCardSymbol = static_cast<MECHANIC_CARD_SYMBOL>(rawCardSymbol);
	player.eMechanicCardColor = static_cast<MECHANIC_CARD_COLOR>(rawCardColor);
	player.eKoukuHudMode = static_cast<KOUKU_HUD_MODE>(rawHudMode);
	player.eCardMazeRole = static_cast<CARD_MAZE_ROLE>(rawCardMazeRole);
	player.eCardMazeSuit = static_cast<MECHANIC_CARD_SYMBOL>(rawCardMazeSuit);
	player.eCooldownMode = static_cast<COOLDOWN_MODE>(rawCooldownMode);
	player.Cooldowns.reserve(cooldownCount);

	for (uint8_t cooldownIndex = 0; cooldownIndex < cooldownCount; ++cooldownIndex)
	{
		SKILL_COOLDOWN_SNAPSHOT cooldown{};

		if (!reader.Read_U32(cooldown.iSkillId) || !reader.Read_U32(cooldown.iCooldownEndTick) ||
			!reader.Read_U32(cooldown.iCooldownDurationTicks))
		{
			return false;
		}

		player.Cooldowns.push_back(cooldown);
	}

	uint8_t rawVehicleFlightPhase = 0u;
	uint8_t rawCanPredictMove = 0u;
	uint8_t rawHasMoveGoal = 0u;

	if (!reader.Read_U32(player.iLastProcessedMoveSequence) || !reader.Read_F32(player.fMoveSpeed) ||
		!reader.Read_U8(rawCanPredictMove) || rawCanPredictMove > 1u || !reader.Read_U8(rawHasMoveGoal) ||
		rawHasMoveGoal > 1u || !reader.Read_F32(player.fMoveWaypointX) || !reader.Read_F32(player.fMoveWaypointY) ||
		!reader.Read_F32(player.fMoveWaypointZ) || !reader.Read_U32(player.iVehicleId) ||
		!reader.Read_U8(rawVehicleFlightPhase) || !reader.Read_U32(player.iVehicleFlightPhaseStartTick) ||
		!reader.Read_F32(player.fVehicleFlightPhaseDurationSeconds) || !reader.Read_U32(player.iHonorTitleId) ||
		!reader.Read_String(player.strAvatarHeadItemId, MAX_ITEM_ID_BYTES) ||
		!reader.Read_String(player.strAvatarOutfitItemId, MAX_ITEM_ID_BYTES))
	{
		return false;
	}

	player.eVehicleFlightPhase = static_cast<VEHICLE_FLIGHT_PHASE>(rawVehicleFlightPhase);
	player.canPredictMove = rawCanPredictMove != 0u;
	player.hasMoveGoal = rawHasMoveGoal != 0u;

	// 판단 2. 예측 이동·행동·버프 등 각 필드를 읽은 뒤 한 플레이어 상태로 양립하는 값인지 최종 검사한다.
	if (!Is_Valid_PlayerSnapshot(player))
	{
		return false;
	}

	return true;
}

// 월드 개체의 자세, 패턴 시각과 선택적 보스 상태를 기록한다. 정의 세대가 마지막 필드다.
static bool Write_WorldEntitySnapshotFields(CPacketWriter& writer, const WORLD_ENTITY_SNAPSHOT& entity)
{
	writer.Write_U32(entity.iNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(entity.eAction));

	if (!writer.Write_String(entity.strPatternId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	if (!writer.Write_String(entity.strActionId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_F32(entity.fPositionX);
	writer.Write_F32(entity.fPositionY);
	writer.Write_F32(entity.fPositionZ);
	writer.Write_F32(entity.fYawDegrees);
	writer.Write_U32(entity.iActionStartTick);
	writer.Write_U32(entity.iPatternSequence);
	writer.Write_U32(entity.iPatternStartTick);
	writer.Write_U32(entity.iPatternStageIndex);

	if (!writer.Write_String(entity.strPresentationPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(entity.strPresentationActionId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(entity.iPresentationPatternStartTick);
	writer.Write_U32(entity.iPresentationActionStartTick);
	writer.Write_U32(entity.iPresentationPatternStageIndex);
	writer.Write_U32(entity.iPatternTargetNetEntityId);
	writer.Write_U8(entity.PortalRushRoute.isValid ? 1u : 0u);

	// 판단 1. 포털 돌진 경로가 유효한 엔티티에만 시작·목표 위치 등의 경로 본문을 붙인다. 경로가 없으면 다음 필드를 바로 기록한다.
	if (entity.PortalRushRoute.isValid)
	{
		writer.Write_F32(entity.PortalRushRoute.fStartX);
		writer.Write_F32(entity.PortalRushRoute.fStartY);
		writer.Write_F32(entity.PortalRushRoute.fStartZ);
		writer.Write_F32(entity.PortalRushRoute.fEndX);
		writer.Write_F32(entity.PortalRushRoute.fEndY);
		writer.Write_F32(entity.PortalRushRoute.fEndZ);
	}

	writer.Write_U8(entity.PatternLanding.isValid ? 1u : 0u);

	if (entity.PatternLanding.isValid)
	{
		writer.Write_F32(entity.PatternLanding.fPositionX);
		writer.Write_F32(entity.PatternLanding.fPositionY);
		writer.Write_F32(entity.PatternLanding.fPositionZ);
	}

	writer.Write_U64(entity.iCurrentHp);
	writer.Write_U64(entity.iMaximumHp);
	writer.Write_U8(entity.iActiveBuffCount);

	for (uint8_t buffIndex = 0; buffIndex < entity.iActiveBuffCount; ++buffIndex)
	{
		writer.Write_U32(entity.ActiveBuffs[buffIndex].iBuffId);
		writer.Write_U32(entity.ActiveBuffs[buffIndex].iEndTick);
	}

	writer.Write_U8(entity.iPhase);
	writer.Write_U8(entity.iBrokenArmorMask);
	writer.Write_U8(entity.hasBossCombatState ? 1u : 0u);

	// 판단 2. 보스 전투 상태가 있는 개체에만 상태 revision과 부위·플래그를 추가한다. 일반 개체에도 이 바이트를 쓰면 다음 개체의 필드 시작점이 달라진다.
	if (entity.hasBossCombatState)
	{
		writer.Write_U32(entity.BossCombat.iStateRevision);
		writer.Write_U32(entity.BossCombat.iAlivePartMask);
		writer.Write_U16(entity.BossCombat.iFlags);
		writer.Write_U32(entity.BossCombat.iCurrentStagger);
		writer.Write_U32(entity.BossCombat.iMaximumStagger);
		writer.Write_U32(entity.BossCombat.iCurrentShield);
		writer.Write_U32(entity.BossCombat.iMaximumShield);
		writer.Write_U32(entity.BossCombat.iResponseProgress);
		writer.Write_U32(entity.BossCombat.iResponseThreshold);
		writer.Write_U8(static_cast<uint8_t>(entity.BossCombat.eMechanicGaugeKind));
		writer.Write_U64(entity.BossCombat.iCurrentMechanicGauge);
		writer.Write_U64(entity.BossCombat.iMaximumMechanicGauge);
		writer.Write_U8(entity.BossCombat.iGameplayPhase);
	}

	if (!Write_GameplayDataRevision(writer, entity.PinnedDefinitionRevision))
	{
		return false;
	}

	return true;
}

// 개체의 조건부 경로, 착지, 보스 상태를 송신 순서대로 복원한다. 실패한 임시 행은 호출자가 폐기한다.
static bool Read_WorldEntitySnapshotFields(CPacketReader& reader, WORLD_ENTITY_SNAPSHOT& entity)
{
	uint8_t rawAction = 0;
	uint8_t rawHasPortalRushRoute = 0;
	uint8_t rawHasPatternLanding = 0;
	uint8_t rawHasBossCombatState = 0;

	// 판단 1. 엔티티·행동·패턴/액션 ID, 위치·yaw와 실행 틱/회차/단계를 읽는다. 서버 판정과 별도로 화면 패턴·액션·시작 틱·단계도 전송 순서대로 복원한다.
	//   대상 번호 뒤의 포털 돌진 경로 표시가 0/1이어야 다음 선택 필드를 해석할 수 있다. 실패 시 reader와 임시 entity는 부분적으로 변했으며 상위 판독기가 그 행을 폐기한다.
	if (!reader.Read_U32(entity.iNetEntityId) || !reader.Read_U8(rawAction) ||
		!reader.Read_String(entity.strPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(entity.strActionId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_F32(entity.fPositionX) ||
		!reader.Read_F32(entity.fPositionY) || !reader.Read_F32(entity.fPositionZ) ||
		!reader.Read_F32(entity.fYawDegrees) || !reader.Read_U32(entity.iActionStartTick) ||
		!reader.Read_U32(entity.iPatternSequence) || !reader.Read_U32(entity.iPatternStartTick) ||
		!reader.Read_U32(entity.iPatternStageIndex) ||
		!reader.Read_String(entity.strPresentationPatternId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(entity.strPresentationActionId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(entity.iPresentationPatternStartTick) ||
		!reader.Read_U32(entity.iPresentationActionStartTick) ||
		!reader.Read_U32(entity.iPresentationPatternStageIndex) || !reader.Read_U32(entity.iPatternTargetNetEntityId) ||
		!reader.Read_U8(rawHasPortalRushRoute) || rawHasPortalRushRoute > 1u)
	{
		return false;
	}

	entity.PortalRushRoute.isValid = 0u != rawHasPortalRushRoute;

	if (entity.PortalRushRoute.isValid &&
		(!reader.Read_F32(entity.PortalRushRoute.fStartX) || !reader.Read_F32(entity.PortalRushRoute.fStartY) ||
		 !reader.Read_F32(entity.PortalRushRoute.fStartZ) || !reader.Read_F32(entity.PortalRushRoute.fEndX) ||
		 !reader.Read_F32(entity.PortalRushRoute.fEndY) || !reader.Read_F32(entity.PortalRushRoute.fEndZ)))
	{
		return false;
	}

	if (!reader.Read_U8(rawHasPatternLanding) || rawHasPatternLanding > 1u)
	{
		return false;
	}

	entity.PatternLanding.isValid = 0u != rawHasPatternLanding;

	if (entity.PatternLanding.isValid &&
		(!reader.Read_F32(entity.PatternLanding.fPositionX) || !reader.Read_F32(entity.PatternLanding.fPositionY) ||
		 !reader.Read_F32(entity.PatternLanding.fPositionZ)))
	{
		return false;
	}

	if (!reader.Read_U64(entity.iCurrentHp) || !reader.Read_U64(entity.iMaximumHp) ||
		!reader.Read_U8(entity.iActiveBuffCount) || entity.iActiveBuffCount > MAX_ACTIVE_BUFFS ||
		!Read_ActiveBuffs(reader, entity) || !reader.Read_U8(entity.iPhase) ||
		!reader.Read_U8(entity.iBrokenArmorMask) || !reader.Read_U8(rawHasBossCombatState) ||
		rawHasBossCombatState > 1u)
	{
		return false;
	}

	entity.hasBossCombatState = 0u != rawHasBossCombatState;
	uint8_t rawMechanicGaugeKind = 0u;

	if (entity.hasBossCombatState &&
		(!reader.Read_U32(entity.BossCombat.iStateRevision) || !reader.Read_U32(entity.BossCombat.iAlivePartMask) ||
		 !reader.Read_U16(entity.BossCombat.iFlags) || !reader.Read_U32(entity.BossCombat.iCurrentStagger) ||
		 !reader.Read_U32(entity.BossCombat.iMaximumStagger) || !reader.Read_U32(entity.BossCombat.iCurrentShield) ||
		 !reader.Read_U32(entity.BossCombat.iMaximumShield) || !reader.Read_U32(entity.BossCombat.iResponseProgress) ||
		 !reader.Read_U32(entity.BossCombat.iResponseThreshold) || !reader.Read_U8(rawMechanicGaugeKind) ||
		 !reader.Read_U64(entity.BossCombat.iCurrentMechanicGauge) ||
		 !reader.Read_U64(entity.BossCombat.iMaximumMechanicGauge) ||
		 !reader.Read_U8(entity.BossCombat.iGameplayPhase)))
	{
		return false;
	}

	if (!Read_GameplayDataRevision(reader, entity.PinnedDefinitionRevision))
	{
		return false;
	}

	entity.BossCombat.eMechanicGaugeKind = static_cast<BOSS_MECHANIC_GAUGE_KIND>(rawMechanicGaugeKind);
	entity.eAction = static_cast<WORLD_ENTITY_ACTION>(rawAction);

	// 판단 2. 엔티티의 조건부 경로·착지·보스 상태와 고정 리비전을 읽은 뒤 전체 월드 엔티티 스냅샷이 유효한지 확인한다.
	if (!Is_Valid_WorldEntitySnapshot(entity))
	{
		return false;
	}

	return true;
}

// 호출 · CGameRoom::Broadcast_WorldSnapshot(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_WORLD_SNAPSHOT& message)
{
	// 개수 한도와 행 사이의 참조가 유효한지 먼저 검사한 뒤 패킷 헤더부터 기록한다.
	// 판단 1. 월드 스냅샷은 서버 틱·월드와 각 행의 개수 및 참조 관계가 맞아야 하나의 상태로 전달할 수 있다.
	if (0 == message.iServerTick || !Is_Known_World_Id(message.eWorldId) || message.Players.empty() ||
		message.Players.size() > MAX_WORLD_SNAPSHOT_PLAYERS || message.Entities.size() > MAX_WORLD_SNAPSHOT_ENTITIES ||
		message.DamageEvents.size() > MAX_DAMAGE_EVENTS || message.BossCombatEvents.size() > MAX_BOSS_COMBAT_EVENTS ||
		message.CombatObjects.size() > MAX_COMBAT_OBJECTS_PER_SNAPSHOT || !Is_Valid_BingoBoardSnapshot(message.Bingo) ||
		!Are_Valid_WorldPickups(message) ||
		!Are_Valid_RequiredPinnedRevisions(message.ActiveGameplayRevision, message.RequiredPinnedGameplayRevisions) ||
		// 최대 gauge가 0이면 현재 값도 0이어야 한다. 현재 gauge는 최대값을 넘을 수 없다.
		(0 == message.iEstherGaugeMaximum && 0 != message.iEstherGauge) ||
		message.iEstherGauge > message.iEstherGaugeMaximum)
	{
		return false;
	}

	for (const PLAYER_SNAPSHOT& player : message.Players)
	{
		if (!Is_Valid_PlayerSnapshot(player))
		{
			return false;
		}
	}

	for (const WORLD_ENTITY_SNAPSHOT& entity : message.Entities)
	{
		if (!Is_Valid_WorldEntitySnapshot(entity))
		{
			return false;
		}
	}

	for (const DAMAGE_EVENT& damage : message.DamageEvents)
	{
		if (!Is_Valid_DamageEvent(damage))
		{
			return false;
		}
	}

	if (!Are_BossCombatEventsCanonical(message.BossCombatEvents) ||
		!Are_BossCombatEventsConsistent(message.Entities, message.BossCombatEvents))
	{
		return false;
	}

	if (!Are_CombatObjectSnapshotsCanonical(message.CombatObjects) ||
		!Are_CombatObjectSourcesPresent(message.Players, message.Entities, message.CombatObjects))
	{
		return false;
	}

	writer.Write_U32(message.iServerTick);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U16(static_cast<uint16_t>(message.Players.size()));
	writer.Write_U16(static_cast<uint16_t>(message.Entities.size()));
	// 한 틱의 피해 사건 수는 MAX_DAMAGE_EVENTS로 제한되어 255보다 작으므로 U8 하나에 기록한다.
	writer.Write_U8(static_cast<uint8_t>(message.DamageEvents.size()));
	writer.Write_U8(static_cast<uint8_t>(message.BossCombatEvents.size()));
	writer.Write_U8(static_cast<uint8_t>(message.CombatObjects.size()));
	writer.Write_U32(message.iEstherGauge);
	writer.Write_U32(message.iEstherGaugeMaximum);

	for (const PLAYER_SNAPSHOT& player : message.Players)
	{
		if (!Write_PlayerSnapshotFields(writer, player))
		{
			return false;
		}
	}

	for (const WORLD_ENTITY_SNAPSHOT& entity : message.Entities)
	{
		if (!Write_WorldEntitySnapshotFields(writer, entity))
		{
			return false;
		}
	}

	for (const DAMAGE_EVENT& damage : message.DamageEvents)
	{
		writer.Write_U32(damage.iTargetNetEntityId);
		writer.Write_U64(damage.iAmount);
		writer.Write_F32(damage.fPositionX);
		writer.Write_F32(damage.fPositionY);
		writer.Write_F32(damage.fPositionZ);
		writer.Write_U8(damage.isOutgoing ? 1u : 0u);
		writer.Write_U8(static_cast<uint8_t>(damage.eCardMazeSuit));
		writer.Write_U32(damage.iSourcePlayerId);
		writer.Write_U32(damage.iStaggerAmount);
		writer.Write_U8(damage.isCounterSuccess ? 1u : 0u);
		writer.Write_U8(damage.isStaggerSuccess ? 1u : 0u);
		writer.Write_U8(static_cast<uint8_t>(damage.eMarioHitSource));
		writer.Write_U8(static_cast<uint8_t>(damage.eHitFlag));
	}

	writer.Write_U32(message.Bingo.iWhiteMask);
	writer.Write_U32(message.Bingo.iRedMask);
	writer.Write_U8(message.Bingo.iBombCount);

	for (uint8_t bombIndex = 0u; bombIndex < message.Bingo.iBombCount; ++bombIndex)
	{
		const BINGO_BOMB_SNAPSHOT& bomb = message.Bingo.Bombs[bombIndex];
		writer.Write_U32(bomb.iCarrierNetEntityId);
		writer.Write_F32(bomb.fPositionX);
		writer.Write_F32(bomb.fPositionZ);
		writer.Write_U8(static_cast<uint8_t>(bomb.ePhase));
	}

	writer.Write_U32(static_cast<uint32_t>(message.Bingo.Hammer.iAnchor));
	writer.Write_U32(message.Bingo.Hammer.iPhaseStartTick);
	writer.Write_U32(message.Bingo.Hammer.iPhaseEndTick);
	writer.Write_U8(static_cast<uint8_t>(message.Bingo.Hammer.ePhase));

	for (const BOSS_COMBAT_EVENT& event : message.BossCombatEvents)
	{
		Write_U64(writer, event.iEventSequence);
		writer.Write_U32(event.iEventTick);
		writer.Write_U32(event.iBossNetEntityId);
		writer.Write_U8(static_cast<uint8_t>(event.eKind));
		writer.Write_U32(event.iPartMask);
	}

	for (const COMBAT_OBJECT_SNAPSHOT& object : message.CombatObjects)
	{
		Write_U64(writer, object.iCombatObjectId);
		writer.Write_U32(object.iSourceNetEntityId);
		writer.Write_F32(object.fPositionX);
		writer.Write_F32(object.fPositionY);
		writer.Write_F32(object.fPositionZ);
		writer.Write_F32(object.fYawDegrees);

		if (!Write_GameplayDataRevision(writer, object.PinnedDefinitionRevision))
		{
			return false;
		}
	}

	writer.Write_U8(static_cast<uint8_t>(message.WorldPickups.size()));

	for (const WORLD_PICKUP_SNAPSHOT& pickup : message.WorldPickups)
	{
		if (!writer.Write_String(pickup.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES))
		{
			return false;
		}

		writer.Write_U8(static_cast<uint8_t>(pickup.eState));
		writer.Write_F32(pickup.fPositionX);
		writer.Write_F32(pickup.fPositionY);
		writer.Write_F32(pickup.fPositionZ);
		writer.Write_U32(pickup.iStateStartTick);
	}

	return Write_RequiredPinnedRevisions(
		writer,
		message.ActiveGameplayRevision,
		message.RequiredPinnedGameplayRevisions);
}

// 호출 · CNetworkManager::Handle_WorldSnapshot(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_WORLD_SNAPSHOT& message)
{
	uint32_t serverTick = 0;
	uint16_t rawWorldId = 0;
	uint16_t playerCount = 0;
	uint16_t entityCount = 0;
	uint8_t damageEventCount = 0;
	uint8_t bossCombatEventCount = 0;
	uint8_t combatObjectCount = 0;
	uint32_t estherGauge = 0;
	uint32_t estherGaugeMaximum = 0;

	if (!reader.Read_U32(serverTick) || !reader.Read_U16(rawWorldId) || !reader.Read_U16(playerCount) ||
		!reader.Read_U16(entityCount) || !reader.Read_U8(damageEventCount) || !reader.Read_U8(bossCombatEventCount) ||
		!reader.Read_U8(combatObjectCount) || !reader.Read_U32(estherGauge) || !reader.Read_U32(estherGaugeMaximum))
	{
		return false;
	}

	if (0 == serverTick || !Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)) || 0 == playerCount ||
		playerCount > MAX_WORLD_SNAPSHOT_PLAYERS || entityCount > MAX_WORLD_SNAPSHOT_ENTITIES ||
		damageEventCount > MAX_DAMAGE_EVENTS || bossCombatEventCount > MAX_BOSS_COMBAT_EVENTS ||
		combatObjectCount > MAX_COMBAT_OBJECTS_PER_SNAPSHOT || (0 == estherGaugeMaximum && 0 != estherGauge) ||
		estherGauge > estherGaugeMaximum)
	{
		return false;
	}

	S2C_WORLD_SNAPSHOT decoded{};
	decoded.iServerTick = serverTick;
	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);
	decoded.iEstherGauge = estherGauge;
	decoded.iEstherGaugeMaximum = estherGaugeMaximum;
	decoded.Players.reserve(playerCount);
	decoded.Entities.reserve(entityCount);
	decoded.DamageEvents.reserve(damageEventCount);
	decoded.BossCombatEvents.reserve(bossCombatEventCount);
	decoded.CombatObjects.reserve(combatObjectCount);

	for (uint16_t i = 0; i < playerCount; ++i)
	{
		PLAYER_SNAPSHOT player{};

		if (!Read_PlayerSnapshotFields(reader, player))
		{
			return false;
		}

		decoded.Players.push_back(player);
	}

	for (uint16_t i = 0; i < entityCount; ++i)
	{
		WORLD_ENTITY_SNAPSHOT entity{};

		if (!Read_WorldEntitySnapshotFields(reader, entity))
		{
			return false;
		}

		decoded.Entities.push_back(move(entity));
	}

	for (uint8_t i = 0; i < damageEventCount; ++i)
	{
		DAMAGE_EVENT damage{};
		uint8_t rawOutgoing = 0;
		uint8_t rawShardSuit = 0;
		uint8_t rawCounter = 0;
		uint8_t rawStagger = 0;
		uint8_t rawMarioHit = 0;
		uint8_t rawHitFlag = 0;

		if (!reader.Read_U32(damage.iTargetNetEntityId) || !reader.Read_U64(damage.iAmount) ||
			!reader.Read_F32(damage.fPositionX) || !reader.Read_F32(damage.fPositionY) ||
			!reader.Read_F32(damage.fPositionZ) || !reader.Read_U8(rawOutgoing) || rawOutgoing > 1u ||
			!reader.Read_U8(rawShardSuit) || rawShardSuit >= static_cast<uint8_t>(MECHANIC_CARD_SYMBOL::END) ||
			!reader.Read_U32(damage.iSourcePlayerId) || !reader.Read_U32(damage.iStaggerAmount) ||
			!reader.Read_U8(rawCounter) || rawCounter > 1u || !reader.Read_U8(rawStagger) || rawStagger > 1u ||
			!reader.Read_U8(rawMarioHit) || rawMarioHit >= static_cast<uint8_t>(MARIO_HIT_SOURCE::END) ||
			!reader.Read_U8(rawHitFlag) || rawHitFlag >= static_cast<uint8_t>(DAMAGE_HIT_FLAG::END))
		{
			return false;
		}

		damage.isOutgoing = 0u != rawOutgoing;
		damage.eCardMazeSuit = static_cast<MECHANIC_CARD_SYMBOL>(rawShardSuit);
		damage.isCounterSuccess = 0u != rawCounter;
		damage.isStaggerSuccess = 0u != rawStagger;
		damage.eMarioHitSource = static_cast<MARIO_HIT_SOURCE>(rawMarioHit);
		damage.eHitFlag = static_cast<DAMAGE_HIT_FLAG>(rawHitFlag);

		if (!Is_Valid_DamageEvent(damage))
		{
			return false;
		}

		decoded.DamageEvents.push_back(damage);
	}

	uint8_t bingoBombCount = 0u;

	if (!reader.Read_U32(decoded.Bingo.iWhiteMask) || !reader.Read_U32(decoded.Bingo.iRedMask) ||
		!reader.Read_U8(bingoBombCount) || static_cast<int32_t>(bingoBombCount) > KOUKU_BINGO_MAX_BOMBS)
	{
		return false;
	}

	decoded.Bingo.iBombCount = bingoBombCount;

	for (uint8_t bombIndex = 0u; bombIndex < bingoBombCount; ++bombIndex)
	{
		BINGO_BOMB_SNAPSHOT& bomb = decoded.Bingo.Bombs[bombIndex];
		uint8_t rawBombPhase = 0u;

		if (!reader.Read_U32(bomb.iCarrierNetEntityId) || !reader.Read_F32(bomb.fPositionX) ||
			!reader.Read_F32(bomb.fPositionZ) || !reader.Read_U8(rawBombPhase))
		{
			return false;
		}

		bomb.ePhase = static_cast<BINGO_BOMB_PHASE>(rawBombPhase);
	}

	uint8_t rawHammerPhase = 0u;
	uint32_t rawHammerAnchor = 0u;

	if (!reader.Read_U32(rawHammerAnchor) || !reader.Read_U32(decoded.Bingo.Hammer.iPhaseStartTick) ||
		!reader.Read_U32(decoded.Bingo.Hammer.iPhaseEndTick) || !reader.Read_U8(rawHammerPhase))
	{
		return false;
	}

	decoded.Bingo.Hammer.iAnchor = static_cast<int32_t>(rawHammerAnchor);
	decoded.Bingo.Hammer.ePhase = static_cast<BINGO_HAMMER_PHASE>(rawHammerPhase);

	if (!Is_Valid_BingoBoardSnapshot(decoded.Bingo))
	{
		return false;
	}

	for (uint8_t index = 0; index < bossCombatEventCount; ++index)
	{
		BOSS_COMBAT_EVENT event{};
		uint8_t rawKind = 0;

		if (!Read_U64(reader, event.iEventSequence) || !reader.Read_U32(event.iEventTick) ||
			!reader.Read_U32(event.iBossNetEntityId) || !reader.Read_U8(rawKind) || !reader.Read_U32(event.iPartMask))
		{
			return false;
		}

		event.eKind = static_cast<BOSS_COMBAT_EVENT_KIND>(rawKind);
		decoded.BossCombatEvents.push_back(event);
	}

	if (!Are_BossCombatEventsCanonical(decoded.BossCombatEvents) ||
		!Are_BossCombatEventsConsistent(decoded.Entities, decoded.BossCombatEvents))
	{
		return false;
	}

	for (uint8_t index = 0; index < combatObjectCount; ++index)
	{
		COMBAT_OBJECT_SNAPSHOT object{};

		if (!Read_U64(reader, object.iCombatObjectId) || !reader.Read_U32(object.iSourceNetEntityId) ||
			!reader.Read_F32(object.fPositionX) || !reader.Read_F32(object.fPositionY) ||
			!reader.Read_F32(object.fPositionZ) || !reader.Read_F32(object.fYawDegrees) ||
			!Read_GameplayDataRevision(reader, object.PinnedDefinitionRevision))
		{
			return false;
		}

		decoded.CombatObjects.push_back(object);
	}

	if (!Are_CombatObjectSnapshotsCanonical(decoded.CombatObjects) ||
		!Are_CombatObjectSourcesPresent(decoded.Players, decoded.Entities, decoded.CombatObjects))
	{
		return false;
	}

	uint8_t pickupCount = 0u;

	if (!reader.Read_U8(pickupCount) || pickupCount > MAX_WORLD_PICKUPS)
	{
		return false;
	}

	for (uint8_t index = 0u; index < pickupCount; ++index)
	{
		WORLD_PICKUP_SNAPSHOT pickup{};
		uint8_t state = 0u;

		if (!reader.Read_String(pickup.strPlacementId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(state) ||
			!reader.Read_F32(pickup.fPositionX) || !reader.Read_F32(pickup.fPositionY) ||
			!reader.Read_F32(pickup.fPositionZ) || !reader.Read_U32(pickup.iStateStartTick))
		{
			return false;
		}

		pickup.eState = static_cast<WORLD_PICKUP_STATE>(state);
		decoded.WorldPickups.push_back(move(pickup));
	}

	if (!Are_Valid_WorldPickups(decoded))
	{
		return false;
	}

	// 판단 1. 마지막으로 활성 세대와 유지할 리비전 목록을 읽어 해당 틱의 상태를 같은 데이터 기준으로 해석하게 한다.
	if (!Read_RequiredPinnedRevisions(reader, decoded.ActiveGameplayRevision, decoded.RequiredPinnedGameplayRevisions))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_WorldDestructionFullSync(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_WORLD_DESTRUCTION_FULL_SYNC& message)
{
	// 판단 1. 파괴 상태 전체 동기화에는 적용할 전투 데이터 리비전과 각 파괴 그룹의 현재 상태가 필요하다.
	if (!Is_Valid_CombatRuntimeRevision(message.strCombatRuntimeRevision) || 0 == message.iServerTick ||
		0 == message.iEncounterEpoch || message.GroupStates.empty() ||
		message.GroupStates.size() > MAX_WORLD_DESTRUCTION_GROUPS ||
		!Are_DestructionStatesCanonical(message.GroupStates))
	{
		return false;
	}

	if (!writer.Write_String(message.strCombatRuntimeRevision, MAX_COMBAT_RUNTIME_REVISION_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iServerTick);
	writer.Write_U32(message.iEncounterEpoch);
	writer.Write_U16(static_cast<uint16_t>(message.GroupStates.size()));

	for (const WORLD_DESTRUCTION_STATE_WIRE& state : message.GroupStates)
	{
		if (!Write_DestructionStateWire(writer, state))
		{
			return false;
		}
	}

	Write_DestructionDiagnostics(writer, message.Diagnostics);

	return true;
}

// 호출 · CNetworkManager::Handle_WorldDestructionFullSync(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_WORLD_DESTRUCTION_FULL_SYNC& message)
{
	S2C_WORLD_DESTRUCTION_FULL_SYNC decoded{};
	uint16_t groupCount = 0;

	if (!reader.Read_String(decoded.strCombatRuntimeRevision, MAX_COMBAT_RUNTIME_REVISION_BYTES) ||
		!reader.Read_U32(decoded.iServerTick) || !reader.Read_U32(decoded.iEncounterEpoch) ||
		!reader.Read_U16(groupCount) || !Is_Valid_CombatRuntimeRevision(decoded.strCombatRuntimeRevision) ||
		0 == decoded.iServerTick || 0 == decoded.iEncounterEpoch || 0 == groupCount ||
		groupCount > MAX_WORLD_DESTRUCTION_GROUPS)
	{
		return false;
	}

	decoded.GroupStates.reserve(groupCount);

	for (uint16_t i = 0; i < groupCount; ++i)
	{
		WORLD_DESTRUCTION_STATE_WIRE state{};

		if (!Read_DestructionStateWire(reader, state))
		{
			return false;
		}

		decoded.GroupStates.push_back(move(state));
	}

	// 판단 1. 모든 그룹 상태가 정해진 순서를 지키고 진단 자료도 완성돼야 전체 동기화를 넘긴다.
	if (!Are_DestructionStatesCanonical(decoded.GroupStates) ||
		!Read_DestructionDiagnostics(reader, decoded.Diagnostics))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Broadcast_WorldDestructionDelta(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_WORLD_DESTRUCTION_DELTA& message)
{
	// 판단 1. 파괴 증분은 어느 전투 리비전의 변경분인지 지정해야 이전 상태에 이어 적용할 수 있다.
	if (!Is_Valid_CombatRuntimeRevision(message.strCombatRuntimeRevision) || 0 == message.iServerTick ||
		0 == message.iEncounterEpoch || (message.ChangedStates.empty() && message.LiveEvents.empty()) ||
		message.ChangedStates.size() > MAX_WORLD_DESTRUCTION_CHANGED_STATES ||
		message.LiveEvents.size() > MAX_WORLD_DESTRUCTION_EVENTS ||
		!Are_DestructionStatesCanonical(message.ChangedStates) || !Are_DestructionEventsCanonical(message.LiveEvents))
	{
		return false;
	}

	if (!writer.Write_String(message.strCombatRuntimeRevision, MAX_COMBAT_RUNTIME_REVISION_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iServerTick);
	writer.Write_U32(message.iEncounterEpoch);
	writer.Write_U16(static_cast<uint16_t>(message.ChangedStates.size()));
	writer.Write_U16(static_cast<uint16_t>(message.LiveEvents.size()));

	for (const WORLD_DESTRUCTION_STATE_WIRE& state : message.ChangedStates)
	{
		if (!Write_DestructionStateWire(writer, state))
		{
			return false;
		}
	}

	for (const WORLD_DESTRUCTION_EVENT_WIRE& event : message.LiveEvents)
	{
		if (!Write_DestructionEventWire(writer, event))
		{
			return false;
		}
	}

	Write_DestructionDiagnostics(writer, message.Diagnostics);

	return true;
}

// 호출 · CNetworkManager::Handle_WorldDestructionDelta(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_WORLD_DESTRUCTION_DELTA& message)
{
	S2C_WORLD_DESTRUCTION_DELTA decoded{};
	uint16_t changedStateCount = 0;
	uint16_t eventCount = 0;

	if (!reader.Read_String(decoded.strCombatRuntimeRevision, MAX_COMBAT_RUNTIME_REVISION_BYTES) ||
		!reader.Read_U32(decoded.iServerTick) || !reader.Read_U32(decoded.iEncounterEpoch) ||
		!reader.Read_U16(changedStateCount) || !reader.Read_U16(eventCount) ||
		!Is_Valid_CombatRuntimeRevision(decoded.strCombatRuntimeRevision) || 0 == decoded.iServerTick ||
		0 == decoded.iEncounterEpoch || (0 == changedStateCount && 0 == eventCount) ||
		changedStateCount > MAX_WORLD_DESTRUCTION_CHANGED_STATES || eventCount > MAX_WORLD_DESTRUCTION_EVENTS)
	{
		return false;
	}

	decoded.ChangedStates.reserve(changedStateCount);
	decoded.LiveEvents.reserve(eventCount);

	for (uint16_t i = 0; i < changedStateCount; ++i)
	{
		WORLD_DESTRUCTION_STATE_WIRE state{};

		if (!Read_DestructionStateWire(reader, state))
		{
			return false;
		}

		decoded.ChangedStates.push_back(move(state));
	}

	for (uint16_t i = 0; i < eventCount; ++i)
	{
		WORLD_DESTRUCTION_EVENT_WIRE event{};

		if (!Read_DestructionEventWire(reader, event))
		{
			return false;
		}

		decoded.LiveEvents.push_back(move(event));
	}

	// 판단 1. 바뀐 그룹과 이번 실행의 이벤트가 각각 정해진 순서를 지키는지 검사해 증분 결과를 인계한다.
	if (!Are_DestructionStatesCanonical(decoded.ChangedStates) || !Are_DestructionEventsCanonical(decoded.LiveEvents) ||
		!Read_DestructionDiagnostics(reader, decoded.Diagnostics))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_EncounterPropSync(GameRoom_BossStageActions.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_ENCOUNTER_PROP_SYNC& message)
{
	// 판단 1. 전투 소품 동기화는 어떤 소품 집합의 슬롯들인지 식별해야 한다. 집합 ID가 비어 있으면 전송하지 않는다.
	if (message.strPropSetId.empty() || message.strPropSetId.size() > MAX_STABLE_NETWORK_ID_BYTES ||
		0 == message.iServerTick || 0 == message.iEncounterEpoch || message.Slots.empty() ||
		message.Slots.size() > MAX_ENCOUNTER_PROP_SLOTS || !Is_Valid_EncounterPropSlots(message.Slots))
	{
		return false;
	}

	if (!writer.Write_String(message.strPropSetId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iServerTick);
	writer.Write_U32(message.iEncounterEpoch);
	writer.Write_U16(static_cast<uint16_t>(message.Slots.size()));

	for (const ENCOUNTER_PROP_SLOT_WIRE& slot : message.Slots)
	{
		if (!writer.Write_String(slot.strSlotId, MAX_STABLE_NETWORK_ID_BYTES))
		{
			return false;
		}

		writer.Write_U8(static_cast<uint8_t>(slot.eState));
		writer.Write_U32(slot.iStateVersion);
		writer.Write_U32(slot.iStateStartTick);
		writer.Write_U32(slot.iOccurrenceSequence);
	}

	return true;
}

// 호출 · CNetworkManager::Handle_EncounterPropSync(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_ENCOUNTER_PROP_SYNC& message)
{
	S2C_ENCOUNTER_PROP_SYNC decoded{};
	uint16_t slotCount = 0;

	if (!reader.Read_String(decoded.strPropSetId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iServerTick) || !reader.Read_U32(decoded.iEncounterEpoch) ||
		!reader.Read_U16(slotCount) || decoded.strPropSetId.empty() || 0 == decoded.iServerTick ||
		0 == decoded.iEncounterEpoch || 0 == slotCount || slotCount > MAX_ENCOUNTER_PROP_SLOTS)
	{
		return false;
	}

	decoded.Slots.reserve(slotCount);

	for (uint16_t index = 0; index < slotCount; ++index)
	{
		ENCOUNTER_PROP_SLOT_WIRE slot{};
		uint8_t rawState = 0;

		if (!reader.Read_String(slot.strSlotId, MAX_STABLE_NETWORK_ID_BYTES) || !reader.Read_U8(rawState) ||
			!reader.Read_U32(slot.iStateVersion) || !reader.Read_U32(slot.iStateStartTick) ||
			!reader.Read_U32(slot.iOccurrenceSequence) || rawState >= static_cast<uint8_t>(ENCOUNTER_PROP_STATE::END))
		{
			return false;
		}

		slot.eState = static_cast<ENCOUNTER_PROP_STATE>(rawState);
		decoded.Slots.push_back(move(slot));
	}

	// 판단 1. 슬롯을 모두 받은 뒤 ID 순서와 중복을 확인해 같은 슬롯이 두 번 반영되지 않게 한다.
	if (!Is_Valid_EncounterPropSlots(decoded.Slots))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_InteractPrompt(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_INTERACT_PROMPT& message)
{
	// 판단 1. 상호작용 안내는 어느 트리거의 프롬프트인지 배치 ID로 구별한다. 빈 ID를 유효한 안내로 보내지 않는다.
	if (message.strTriggerPlacementId.empty() || message.strTriggerPlacementId.size() > MAX_NPC_PLACEMENT_ID_BYTES)
	{
		return false;
	}

	if (!writer.Write_String(message.strTriggerPlacementId, MAX_NPC_PLACEMENT_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(message.bAvailable ? 1u : 0u);

	return true;
}

// 호출 · CNetworkManager::Handle_InteractPrompt(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_INTERACT_PROMPT& message)
{
	S2C_INTERACT_PROMPT decoded{};
	uint8_t available = 0u;

	// 판단 1. 트리거 ID와 사용 가능 여부를 함께 읽고 0·1 외 값을 활성 상태로 해석하지 않는다.
	if (!reader.Read_String(decoded.strTriggerPlacementId, MAX_NPC_PLACEMENT_ID_BYTES) || !reader.Read_U8(available) ||
		available > 1u || decoded.strTriggerPlacementId.empty())
	{
		return false;
	}

	decoded.bAvailable = 1u == available;
	message = move(decoded);

	return true;
}

// 주요 호출 · Read_Message, CGameRoom::Handle_UseItem(GameRoom_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_WORLD_SEQUENCE_PLAY& message)
{
	const bool stop = message.eOperation == WORLD_SEQUENCE_OPERATION::STOP_OWNER ||
					  message.eOperation == WORLD_SEQUENCE_OPERATION::FINISH_OWNER;
	const bool stopCue = message.eOperation == WORLD_SEQUENCE_OPERATION::STOP_CUE;

	if (message.iCombatBodyNetEntityId != INVALID_NET_ENTITY_ID &&
		(message.eOperation != WORLD_SEQUENCE_OPERATION::PLAY || message.iRunEpoch == 0u ||
		 message.iBossNetEntityId == INVALID_NET_ENTITY_ID ||
		 message.iCombatBodyNetEntityId == message.iBossNetEntityId || message.strOccurrenceId.empty() ||
		 !message.strTargetSequenceInstanceId.empty() || !message.strTargetCueId.empty()))
	{
		return false;
	}

	const bool transportControl =
		message.eOperation == WORLD_SEQUENCE_OPERATION::REPLAY || message.eOperation == WORLD_SEQUENCE_OPERATION::STOP;

	// 판단 1. viewer 재생·정지는 run epoch·개별 owned cue를 대상으로 하는 명령과 구분한다.
	if ((transportControl && (message.iRunEpoch != 0u || !message.strTargetSequenceInstanceId.empty() ||
							  !message.strTargetCueId.empty())) ||
		(message.eOperation != WORLD_SEQUENCE_OPERATION::PLAY &&
		 (!message.strTargetSequenceInstanceId.empty() || !message.strTargetCueId.empty())))
	{
		return false;
	}

	const bool identityPlacement = message.fWorldPositionX == 0.f && message.fWorldPositionY == 0.f &&
								   message.fWorldPositionZ == 0.f && message.fWorldRotationXDegrees == 0.f &&
								   message.fWorldRotationYDegrees == 0.f && message.fWorldRotationZDegrees == 0.f &&
								   message.fWorldScaleX == 1.f && message.fWorldScaleY == 1.f &&
								   message.fWorldScaleZ == 1.f;

	for (const float value : {message.fWorldPositionX, message.fWorldPositionY, message.fWorldPositionZ})
	{
		if (!isfinite(value) || abs(value) > 100000.f)
		{
			return false;
		}
	}

	for (const float value :
		 {message.fWorldRotationXDegrees, message.fWorldRotationYDegrees, message.fWorldRotationZDegrees})
	{
		if (!isfinite(value) || abs(value) > 36000.f)
		{
			return false;
		}
	}

	for (const float value : {message.fWorldScaleX, message.fWorldScaleY, message.fWorldScaleZ})
	{
		if (!isfinite(value) || value < .001f || value > 1000.f)
		{
			return false;
		}
	}

	if ((!message.bHasPlacement && !identityPlacement) ||
		(message.bHasPlacement &&
		 (stop || stopCue || !message.strTargetSequenceInstanceId.empty() || !message.strTargetCueId.empty() ||
		  message.iRunEpoch == 0u || message.strOccurrenceId.empty() || message.fPositionOffsetX != 0.f ||
		  message.fPositionOffsetY != 0.f || message.fPositionOffsetZ != 0.f)) ||
		((stop || stopCue) &&
		 (message.fPositionOffsetX != 0.f || message.fPositionOffsetY != 0.f || message.fPositionOffsetZ != 0.f)))
	{
		return false;
	}

	if ((message.bUntilDestroyed && (message.eOperation != WORLD_SEQUENCE_OPERATION::PLAY || message.iRunEpoch == 0u ||
									 message.iDurationMs != 0u || !message.strTargetSequenceInstanceId.empty() ||
									 message.strOccurrenceId.empty())) ||
		(stopCue && (message.iRunEpoch == 0u || message.strMemberId.empty() || message.strCueId.empty() ||
					 message.strOccurrenceId.empty() || message.iDurationMs != 0u)))
	{
		return false;
	}

	// 판단 2. 재생 연산에는 유효한 인스턴스 ID, 소유자 중지에는 실행 세대와 빈 인스턴스 ID가 필요하다. 대상 인스턴스와 멤버·큐·발생 ID는 해당 연산의 선택 여부대로 확인한다.
	//   실행 소유의 일반 재생에는 보스와 시작 틱이 필요하다. 마지막으로 재생속도 0.05~16, 유한한 위치 오프셋, 600000ms 이하 길이를 검사하고 위반 시 이 메시지를 쓰지 않는다.
	if (message.eOperation >= WORLD_SEQUENCE_OPERATION::END ||
		(!stop && !Is_Valid_SequenceInstanceId(message.strSequenceInstanceId)) ||
		(stop && (message.iRunEpoch == 0u || !message.strSequenceInstanceId.empty())) ||
		(!message.strTargetSequenceInstanceId.empty() &&
		 !Is_Valid_SequenceInstanceId(message.strTargetSequenceInstanceId)) ||
		!Is_Valid_StableId(message.strMemberId, stop || message.iRunEpoch == 0u) ||
		!Is_Valid_StableId(message.strCueId, stop || message.iRunEpoch == 0u) ||
		!Is_Valid_StableId(message.strTargetCueId, true) || !Is_Valid_StableId(message.strOccurrenceId, true) ||
		(!stop && !stopCue && message.iRunEpoch != 0u &&
		 (message.iBossNetEntityId == INVALID_NET_ENTITY_ID || message.iStartTick == 0u)) ||
		!isfinite(message.fPlaybackSpeed) || message.fPlaybackSpeed < .05f || message.fPlaybackSpeed > 16.f ||
		!isfinite(message.fPositionOffsetX) || !isfinite(message.fPositionOffsetY) ||
		!isfinite(message.fPositionOffsetZ) || message.iDurationMs > 600000u)
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eOperation));

	if (!writer.Write_String(message.strSequenceInstanceId, MAX_SEQUENCE_INSTANCE_ID_BYTES))
	{
		return false;
	}

	writer.Write_F32(message.fPlaybackSpeed);
	writer.Write_F32(message.fPositionOffsetX);
	writer.Write_F32(message.fPositionOffsetY);
	writer.Write_F32(message.fPositionOffsetZ);
	writer.Write_U32(message.iDurationMs);

	if (!writer.Write_String(message.strTargetSequenceInstanceId, MAX_SEQUENCE_INSTANCE_ID_BYTES) ||
		!writer.Write_String(message.strMemberId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strCueId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strOccurrenceId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!writer.Write_String(message.strTargetCueId, MAX_STABLE_NETWORK_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iRunEpoch);
	writer.Write_U32(message.iStartTick);
	writer.Write_U32(message.iServerTick);
	writer.Write_U32(message.iBossNetEntityId);
	writer.Write_U32(message.iPatternSequence);
	writer.Write_U8(message.bHasPlacement ? 1u : 0u);
	writer.Write_F32(message.fWorldPositionX);
	writer.Write_F32(message.fWorldPositionY);
	writer.Write_F32(message.fWorldPositionZ);
	writer.Write_F32(message.fWorldRotationXDegrees);
	writer.Write_F32(message.fWorldRotationYDegrees);
	writer.Write_F32(message.fWorldRotationZDegrees);
	writer.Write_F32(message.fWorldScaleX);
	writer.Write_F32(message.fWorldScaleY);
	writer.Write_F32(message.fWorldScaleZ);
	writer.Write_U8(message.bUntilDestroyed ? 1u : 0u);
	writer.Write_U32(message.iCombatBodyNetEntityId);

	return true;
}

// 호출 · CNetworkManager::Handle_WorldSequencePlay(NetworkManager_World.cpp)
bool Read_Message(CPacketReader& reader, S2C_WORLD_SEQUENCE_PLAY& message)
{
	S2C_WORLD_SEQUENCE_PLAY decoded{};
	uint8_t operation = 0u, hasPlacement = 0u, untilDestroyed = 0u;

	// 판단 1. 연산과 재생 인스턴스, 속도·오프셋·지속시간을 읽은 후 대상 인스턴스와 멤버·큐·발생·대상 큐 ID를 각각 제한 길이로 받는다.
	//   실행 세대·틱·보스·패턴 회차 뒤 배치 플래그가 0/1인지 확인한다. 월드 위치·회전·배율을 읽고 파괴 시까지 유지 플래그와 전투 몸체 번호에서 이 묶음을 끝낸다.
	//   어느 필드에서 끊겨도 이후 읽기는 생략한다. 앞선 reader 위치는 되감지 않고 호출자가 가진 기존 재생 메시지는 교체하지 않는다.
	if (!reader.Read_U8(operation) ||
		!reader.Read_String(decoded.strSequenceInstanceId, MAX_SEQUENCE_INSTANCE_ID_BYTES) ||
		!reader.Read_F32(decoded.fPlaybackSpeed) || !reader.Read_F32(decoded.fPositionOffsetX) ||
		!reader.Read_F32(decoded.fPositionOffsetY) || !reader.Read_F32(decoded.fPositionOffsetZ) ||
		!reader.Read_U32(decoded.iDurationMs) ||
		!reader.Read_String(decoded.strTargetSequenceInstanceId, MAX_SEQUENCE_INSTANCE_ID_BYTES) ||
		!reader.Read_String(decoded.strMemberId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strCueId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strOccurrenceId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(decoded.strTargetCueId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_U32(decoded.iRunEpoch) || !reader.Read_U32(decoded.iStartTick) ||
		!reader.Read_U32(decoded.iServerTick) || !reader.Read_U32(decoded.iBossNetEntityId) ||
		!reader.Read_U32(decoded.iPatternSequence) || !reader.Read_U8(hasPlacement) || hasPlacement > 1u ||
		!reader.Read_F32(decoded.fWorldPositionX) || !reader.Read_F32(decoded.fWorldPositionY) ||
		!reader.Read_F32(decoded.fWorldPositionZ) || !reader.Read_F32(decoded.fWorldRotationXDegrees) ||
		!reader.Read_F32(decoded.fWorldRotationYDegrees) || !reader.Read_F32(decoded.fWorldRotationZDegrees) ||
		!reader.Read_F32(decoded.fWorldScaleX) || !reader.Read_F32(decoded.fWorldScaleY) ||
		!reader.Read_F32(decoded.fWorldScaleZ) || !reader.Read_U8(untilDestroyed) || untilDestroyed > 1u ||
		!reader.Read_U32(decoded.iCombatBodyNetEntityId))
	{
		return false;
	}

	decoded.bHasPlacement = hasPlacement == 1u;
	decoded.bUntilDestroyed = untilDestroyed == 1u;
	decoded.eOperation = static_cast<WORLD_SEQUENCE_OPERATION>(operation);
	CPacketWriter validation;

	// 판단 2. 각종 선택 필드를 모두 복원해 송신과 동일한 규칙으로 검증한 뒤 월드 재생 명령을 공개한다.
	if (!Write_Message(validation, decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

NS_END
