#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ColosseumCombatPolicy.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

// 카지노 의자는 공통 5m 낙하 판정면보다 높다. 강제 이동의 허용
// 단차보다 더 떨어져 받침을 벗어난 몸체는 이탈로 판정한다.

/* 강제 이동은 실제로 몸체를 받칠 바닥을 따른다. 걸을
   수 없는 표면도 밀린 몸을 받칠 수 있지만 아래층으로
   순간이동해 착지할 수는 없다. 이 직선 구간의 충돌은 이미
   풀었으므로 가까운 내비게이션 셀로 다시 보정하지 않는다. */
namespace ranges = std::ranges;

using namespace LostArk::Shared::WorldCollision;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Resolve_PlayerMoveSpeed(GameRoom_VehicleRiding.cpp)
float CGameRoom::Resolve_StanceMoveSpeedScale(const SERVER_PLAYER& player) const
{
	const PLAYER_RUNTIME_PROFILE* profile = m_GameplayCatalog.Find_Player(player.eCharacterClass);

	if (nullptr == profile || !CPlayerSkillSystem::Is_HoldingGaugedStance(player, *profile))
	{
		return 1.f;
	}

	return profile->fDefenseStanceMoveSpeedScale;
}

// 주요 호출 · CGameRoom::Begin_MarioTriggerMove(GameRoom.cpp), CGameRoom::Update_SupportBeforePlayers(GameRoom_FixedTick.cpp)
void CGameRoom::Refresh_PlayerBlockingBodies()
{
	vector<SERVER_BLOCKING_BODY> bodies;
	bodies.reserve(m_WorldEntities.size());

	for (const SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		// 판단 1. 에스더나 보스에 종속된 개체 등 플레이어의 길을 독립적으로 막지 않는 항목을 제외하고 방의 실제 장애물 목록을 갱신한다.
		if (entity.isEstherSummon || LostArk::Shared::INVALID_NET_ENTITY_ID != entity.iOwnerBossNetEntityId ||
			SERVER_ENTITY_ACTION::DEAD == entity.eAction ||
			(WORLD_BOOTSTRAP_KIND::NPC != entity.eKind && 0u == entity.iCurrentHp))
		{
			continue;
		}

		/* 스킬 피격 검사와 같은 몸체를 사용한다. 몬스터와
		보스는 프로필 반경을 읽고 마을 NPC는 전용 게임플레이
		반경이 생길 때까지 플레이어 크기의 직립 몸체를 쓴다. */
		float radius = entity.fCollisionRadius;
		float centerY = entity.fPositionY + radius;
		float halfHeight = radius;

		if (WORLD_BOOTSTRAP_KIND::BOSS == entity.eKind)
		{
			if (const BOSS_RUNTIME_PROFILE* bossProfile = m_GameplayCatalog.Find_Boss(entity.strArchetypeId))
			{
				radius = bossProfile->fCollisionRadius;
			}
		}
		else if (WORLD_BOOTSTRAP_KIND::NPC == entity.eKind)
		{
			radius = PLAYER_HALF_EXTENT_X;
			centerY = entity.fPositionY + PLAYER_CENTER_OFFSET_Y;
			halfHeight = PLAYER_HALF_EXTENT_Y;
		}
		else if (WORLD_BOOTSTRAP_KIND::MONSTER != entity.eKind)
		{
			continue;
		}

		if (radius <= 0.f)
		{
			continue;
		}

		if (WORLD_BOOTSTRAP_KIND::NPC != entity.eKind)
		{
			centerY = entity.fPositionY + radius;
			halfHeight = radius;
		}

		bodies.push_back(
			SERVER_BLOCKING_BODY{
				entity.fPositionX,
				entity.fPositionZ,
				radius,
				centerY,
				halfHeight,
				entity.iNetEntityId});
	}

	m_ServerCollisionSystem.Set_BlockingBodies(std::move(bodies));
}

// 주요 호출 · CGameRoom::Advance_PlayerKnockback, CGameRoom::Try_KoukuWalkOffFloor
void CGameRoom::Begin_PlayerFall(SERVER_PLAYER& player, const float fixedDeltaSeconds, const uint32_t updateTick)
{
	const float fallDepth = m_eWorldId == WORLD_ID::MAHARAKA
								? WATERPANG_FALL_DEPTH_M
								: (Resolve_KoukuFallCenter(player) ? KOUKU_CASINO_FALL_DEPTH_M : KOUKU_FALL_DEPTH_M);

	player.fFallDeathPlaneY = (player.bKnockbackBallistic ? player.fKnockbackSupportY : player.fPositionY) - fallDepth;
	player.eAction = PLAYER_ACTION_STATE::FALLING;
	player.bKoukuFallDeath = m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA && !player.iMarioStage;
	player.bWaterpangFall = false;
	player.bWaterpangLaunch = false;
	player.iActionStartTick = 0u == updateTick ? 1u : updateTick;
	player.iFallDeathTick = Add_ServerTicksSkippingReservedZero(player.iActionStartTick, FALL_DEATH_TICKS);
	player.fFallVelocityY = 0.f;
	/* 낙하가 중단시키는 동작을 여기서 함께 정리한다.
	착지해 사망한 뒤 중간 동작이 재개되는 것을 막는다. */
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.fActionElapsedSeconds = 0.f;
	player.hasAppliedSkillDamage = false;
	player.iAppliedHitMask = 0;
	player.iSpawnedProjectileMask = 0;
	player.Projectiles.clear();
	m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.PendingCommand.Clear();
	player.hasReleasedHold = false;
	player.TriggerMove = {};
	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0u;
	player.fKnockbackDirectionX = 0.f;
	player.fKnockbackDirectionZ = 0.f;
	player.fKnockbackSpeed = 0.f;
	player.fKnockbackRemainingSeconds = 0.f;
	/* 경계를 넘으면 튕겨 나가는 비행 단계를 끝내고 일반
	   FALLING 적분으로 넘긴다. 비행 플래그 두 개 중
	   하나라도 남으면 Update_PlayerFall이 매번 일찍
	   반환해 추락 사망 시각에 도달하지 못한다. */
	player.bArenaEjectionActive = false;
	player.iEjectionOwnerNetEntityId = INVALID_NET_ENTITY_ID;
	player.bKnockbackCanLeaveArena = false;
	player.bKnockbackBallistic = false;
	player.fKnockbackVelocityY = 0.f;
	player.fKnockbackLaunchY = 0.f;
	player.iKnockdownEndTick = 0u;
	player.Clear_Attachment();
	/* 보스와 몬스터가 대상 선정과 범위 피해에서
	공통으로 확인하는 전투 준비 플래그를
	내려 낙하 중인 몸체를 제외한다. */
	player.isCombatReady = false;
	m_ServerTriggerSystem.Remove_Player(player.iPlayerId);
	/* 구멍이 열리는 틱이 하강의 첫 틱이다. 옛 높이에서
	멈춘 FALLING 표본을 보내지 않도록 이번 틱부터
	적분한다. 사망 마감은 방금 FALL_DEATH_TICKS만큼
	뒤로 지정했으므로 이번 틱에는 만료되지 않는다. */
	player.fFallVelocityY -= FALL_GRAVITY_METERS_PER_SECOND_SQUARED * fixedDeltaSeconds;
	player.fPositionY += player.fFallVelocityY * fixedDeltaSeconds;
}

// 호출 · CGameRoom::Apply_KoukuLogicOutput(GameRoom_KoukuPlayerCommands.cpp), CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Capture_PlayerAttachment(
	const LostArk::Shared::NET_ENTITY_ID playerEntityId,
	const LostArk::Shared::NET_ENTITY_ID ownerEntityId,
	const LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot,
	const uint32_t serverTick,
	const uint32_t holdEndTick,
	const uint32_t sourcePatternSequence)
{
	// 판단 1. 잡히는 플레이어와 소유자는 서로 다른 유효 엔티티여야 한다. 자기 자신 또는 식별할 수 없는 대상에 부착하지 않는다.
	if (INVALID_NET_ENTITY_ID == playerEntityId || INVALID_NET_ENTITY_ID == ownerEntityId ||
		playerEntityId == ownerEntityId || 0u == serverTick ||
		(holdEndTick && (Has_ReachedServerTick(serverTick, holdEndTick) || holdEndTick - serverTick > 18001u)) ||
		PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND != slot)
	{
		return false;
	}

	const auto playerId = m_PlayerIdByEntityId.find(playerEntityId);

	if (m_PlayerIdByEntityId.end() == playerId)
	{
		return false;
	}

	const auto playerIter = m_Players.find(playerId->second);

	if (m_Players.end() == playerIter)
	{
		return false;
	}

	const auto liveOwner =
		ranges::find(m_WorldEntities.begin(), m_WorldEntities.end(), ownerEntityId, &SERVER_WORLD_ENTITY::iNetEntityId);
	auto* owner = sourcePatternSequence && m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA
					  ? Find_KoukuOccurrenceOwner(ownerEntityId, sourcePatternSequence)
					  : (liveOwner == m_WorldEntities.end() ? nullptr : &*liveOwner);

	if (nullptr == owner || WORLD_BOOTSTRAP_KIND::BOSS != owner->eKind ||
		SERVER_ENTITY_ACTION::DEAD == owner->eAction || 0u == owner->iCurrentHp || 0u == owner->iPatternSequence ||
		!std::isfinite(owner->fPositionX) || !std::isfinite(owner->fPositionY) || !std::isfinite(owner->fPositionZ) ||
		!std::isfinite(owner->fYawDegrees))
	{
		return false;
	}

	SERVER_PLAYER& player = playerIter->second;

	if (PLAYER_ACTION_STATE::GRABBED == player.eAction)
	{
		return player.iAttachmentOwnerNetEntityId == ownerEntityId && player.eAttachmentSlot == slot &&
			   player.iAttachmentPatternSequence == owner->iPatternSequence && player.iAttachmentEndTick == holdEndTick;
	}

	if (0u == player.iCurrentHp || !player.isCombatReady || player.Has_TimeStop(serverTick) ||
		PLAYER_ACTION_STATE::FEAR == player.eAction || PLAYER_ACTION_STATE::DEAD == player.eAction ||
		PLAYER_ACTION_STATE::FALLING == player.eAction || !std::isfinite(player.fPositionX) ||
		!std::isfinite(player.fPositionY) || !std::isfinite(player.fPositionZ) || !std::isfinite(player.fYawDegrees))
	{
		return false;
	}

	const float yawRadians = owner->fYawDegrees * DEGREES_TO_RADIANS;
	const float sine = std::sin(yawRadians);
	const float cosine = std::cos(yawRadians);
	const float deltaX = player.fPositionX - owner->fPositionX;
	const float deltaZ = player.fPositionZ - owner->fPositionZ;
	const float localX = deltaX * cosine - deltaZ * sine;
	const float localY = player.fPositionY - owner->fPositionY;
	const float localZ = deltaX * sine + deltaZ * cosine;
	const float localYaw = Wrap_Degrees(player.fYawDegrees - owner->fYawDegrees);

	if (!std::isfinite(localX) || !std::isfinite(localY) || !std::isfinite(localZ) || !std::isfinite(localYaw))
	{
		return false;
	}

	/* 붙잡기는 진행 중인 동작 전체를 중단한다. 입력이 잠긴
	몸체에 투사체와 전투 객체의 소유가 남지 않게 함께 정리한다. */
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.fActionElapsedSeconds = 0.f;
	player.hasAppliedSkillDamage = false;
	player.iAppliedHitMask = 0u;
	player.iSpawnedProjectileMask = 0u;
	player.Projectiles.clear();
	m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.PendingCommand.Clear();
	player.hasReleasedHold = false;
	player.TriggerMove = {};
	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0u;
	player.fKnockbackDirectionX = 0.f;
	player.fKnockbackDirectionZ = 0.f;
	player.fKnockbackSpeed = 0.f;
	player.fKnockbackRemainingSeconds = 0.f;
	player.iKnockdownEndTick = 0u;
	player.iHitReactionGraceEndTick = 0u;
	player.fFallVelocityY = 0.f;
	player.iFallDeathTick = 0u;
	player.Clear_Attachment();
	player.iAttachmentOwnerNetEntityId = ownerEntityId;
	player.eAttachmentSlot = slot;
	player.iAttachmentPatternSequence = owner->iPatternSequence;
	player.iAttachmentEndTick = holdEndTick;
	player.fAttachmentLocalOffsetX = localX;
	player.fAttachmentLocalOffsetY = localY;
	player.fAttachmentLocalOffsetZ = localZ;
	player.fAttachmentYawOffsetDegrees = localYaw;
	player.eAction = PLAYER_ACTION_STATE::GRABBED;
	player.iActionStartTick = serverTick;
	player.isCombatReady = false;
	m_ServerTriggerSystem.Remove_Player(player.iPlayerId);

	return true;
}

// 호출 · CGameRoom::Update_Players, CGameRoom::Update_GrabbedPlayers(GameRoom_FixedTick.cpp)
bool CGameRoom::Update_PlayerAttachment(SERVER_PLAYER& player, const uint32_t serverTick)
{
	if (PLAYER_ACTION_STATE::GRABBED != player.eAction)
	{
		// 판단 1. 붙잡힌 상태가 끝났는데 소유자나 슬롯이 남아 있으면 부착 정보를 비운다. 다음 복제에서 플레이어가 계속 보스 손에 따라가지 않게 한다.
		if (INVALID_NET_ENTITY_ID != player.iAttachmentOwnerNetEntityId ||
			PLAYER_ATTACHMENT_SLOT::NONE != player.eAttachmentSlot ||
			(0u != player.iAttachmentPatternSequence || 0u != player.iAttachmentEndTick))
		{
			player.Clear_Attachment();
		}

		return false;
	}

	const NET_ENTITY_ID ownerEntityId = player.iAttachmentOwnerNetEntityId;

	if (player.iCurrentHp == 0u ||
		(player.iAttachmentEndTick && Has_ReachedServerTick(serverTick, player.iAttachmentEndTick)))
	{
		(void)Release_PlayerAttachment(player, ownerEntityId, 0.f, 0u, false, 0u, serverTick ? serverTick : 1u);
		return player.eAction == PLAYER_ACTION_STATE::GRABBED;
	}

	const auto body =
		ranges::find(m_WorldEntities.begin(), m_WorldEntities.end(), ownerEntityId, &SERVER_WORLD_ENTITY::iNetEntityId);
	const auto* owner = m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA
							? Find_KoukuOccurrenceOwner(ownerEntityId, player.iAttachmentPatternSequence)
							: (body == m_WorldEntities.end() ? nullptr : &*body);
	const bool liveOwner = nullptr != owner && WORLD_BOOTSTRAP_KIND::BOSS == owner->eKind &&
						   SERVER_ENTITY_ACTION::DEAD != owner->eAction && 0u != owner->iCurrentHp &&
						   0u != owner->iPatternSequence &&
						   player.iAttachmentPatternSequence == owner->iPatternSequence;

	/* 플레이어를 운반하는 것은 보스 본이 아니라 월드
	객체다. 쿠크 Logic이 저작 영역을 따라 매 틱
	쓴 변환을 유지한다. 이 단계는 영역이 넘긴 마감과
	만료 후의 일반 해제만 담당한다. */
	if (PLAYER_ATTACHMENT_SLOT::WORLD_HOOK_TIP == player.eAttachmentSlot)
	{
		if (!liveOwner || 0u == player.iAttachmentReleaseTick ||
			CKoukuSaydonLogicRuntime::Has_ReachedTick(serverTick, player.iAttachmentReleaseTick))
		{
			(void)
				Release_PlayerAttachment(player, ownerEntityId, 0.f, 0u, false, 0u, 0u == serverTick ? 1u : serverTick);
			return player.eAction == PLAYER_ACTION_STATE::GRABBED;
		}

		player.isCombatReady = false;
		return true;
	}

	const bool validOwner =
		liveOwner && PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND == player.eAttachmentSlot &&
		std::isfinite(owner->fPositionX) && std::isfinite(owner->fPositionY) && std::isfinite(owner->fPositionZ) &&
		std::isfinite(owner->fYawDegrees) && std::isfinite(player.fAttachmentLocalOffsetX) &&
		std::isfinite(player.fAttachmentLocalOffsetY) && std::isfinite(player.fAttachmentLocalOffsetZ) &&
		std::isfinite(player.fAttachmentYawOffsetDegrees);

	if (!validOwner)
	{
		(void)Release_PlayerAttachment(player, ownerEntityId, 0.f, 0u, false, 0u, 0u == serverTick ? 1u : serverTick);
		return false;
	}

	const float yawRadians = owner->fYawDegrees * DEGREES_TO_RADIANS;
	const float sine = std::sin(yawRadians);
	const float cosine = std::cos(yawRadians);
	const float nextX =
		owner->fPositionX + player.fAttachmentLocalOffsetX * cosine + player.fAttachmentLocalOffsetZ * sine;
	const float nextY = owner->fPositionY + player.fAttachmentLocalOffsetY;
	const float nextZ =
		owner->fPositionZ - player.fAttachmentLocalOffsetX * sine + player.fAttachmentLocalOffsetZ * cosine;
	const float nextYaw = Wrap_Degrees(owner->fYawDegrees + player.fAttachmentYawOffsetDegrees);

	if (!std::isfinite(nextX) || !std::isfinite(nextY) || !std::isfinite(nextZ) || !std::isfinite(nextYaw))
	{
		(void)Release_PlayerAttachment(player, ownerEntityId, 0.f, 0u, false, 0u, 0u == serverTick ? 1u : serverTick);
		return false;
	}

	player.fPositionX = nextX;
	player.fPositionY = nextY;
	player.fPositionZ = nextZ;
	player.fYawDegrees = nextYaw;
	player.isCombatReady = false;

	return true;
}

bool CGameRoom::Is_ClearFloor(SERVER_PLAYER& player, SERVER_NAV_POINT& landing)
{
	return std::isfinite(landing.x) && std::isfinite(landing.y) && std::isfinite(landing.z) &&
		   m_ServerNavigation.Is_PointWalkableExact(landing.x, landing.z, landing.y) &&
		   m_ServerCollisionSystem.Is_PlayerPositionClear(landing.x, landing.y, landing.z, player.iNetEntityId);
}

bool CGameRoom::Find_NearbyFloor(SERVER_PLAYER& player, SERVER_NAV_POINT& landing, const float maximumDistance)
{
	return Is_ClearFloor(player, landing) && std::abs(landing.y - player.fPositionY) <= maximumDistance &&
		   std::hypot(landing.x - player.fPositionX, landing.z - player.fPositionZ) <= maximumDistance &&
		   m_ServerNavigation.Is_InSameNavigationGrid(player.fPositionX, player.fPositionZ, landing.x, landing.z);
}

// 주요 호출 · CGameRoom::Prepare_ArenaEjection, CGameRoom::Release_PlayerAttachments
bool CGameRoom::Release_PlayerAttachment(
	SERVER_PLAYER& player,
	const LostArk::Shared::NET_ENTITY_ID ownerEntityId,
	const float pushRangeM,
	const uint32_t pushMs,
	const bool knockdown,
	const uint32_t downMs,
	const uint32_t serverTick)
{
	if (PLAYER_ACTION_STATE::GRABBED != player.eAction || player.iAttachmentOwnerNetEntityId != ownerEntityId ||
		0u == serverTick || !std::isfinite(pushRangeM))
	{
		return false;
	}

	// 판단 1. 취소되거나 소유자가 사라진 경우에도 갈고리에서 내릴 때 먼저 착지한
	// 뒤 입력 잠금을 푼다. 공중 자세에서 회피가 시작되는 것을 막는다.
	if (player.iCurrentHp && !player.iMarioStage && Resolve_CurrentKoukuGate() == 3u &&
		player.eAttachmentSlot == PLAYER_ATTACHMENT_SLOT::WORLD_HOOK_TIP)
	{
		SERVER_NAV_POINT landing{};
		constexpr float maximumDistance = 2.f * WorldCollision::PLAYER_HALF_EXTENT_Y;

		bool grounded =
			m_ServerNavigation.Is_Loaded() && std::isfinite(player.fPositionX) && std::isfinite(player.fPositionY) &&
			std::isfinite(player.fPositionZ) &&
			((m_ServerNavigation
				  .Project_PointOnSameLevel(player.fPositionX, player.fPositionZ, landing, player.fPositionY) &&
			  Find_NearbyFloor(player, landing, maximumDistance)) ||
			 (m_ServerNavigation.Project_Point(player.fPositionX, player.fPositionZ, landing, player.fPositionY) &&
			  Find_NearbyFloor(player, landing, maximumDistance)));

		if (!grounded)
		{
			SERVER_NAV_POINT start{};
			float yaw = 0.f;
			grounded = m_ServerNavigation.Is_Loaded() && Resolve_KoukuRevivePosition(player, start, yaw) &&
					   m_ServerNavigation.Project_Point(start.x, start.z, landing, start.y) &&
					   Is_ClearFloor(player, landing) && std::abs(landing.y - start.y) <= maximumDistance &&
					   std::hypot(landing.x - start.x, landing.z - start.z) <= maximumDistance &&
					   m_ServerNavigation.Is_InSameNavigationGrid(start.x, start.z, landing.x, landing.z);
		}

		if (!grounded)
		{
			player.isCombatReady = false;
			m_strStatus = "Kouku hook release is waiting for a safe arena floor";
			return false;
		}

		player.fPositionX = landing.x;
		player.fPositionY = landing.y;
		player.fPositionZ = landing.z;
		player.fFallVelocityY = 0.f;
		player.iFallDeathTick = 0u;
	}

	float sourceX = player.fPositionX;
	float sourceZ = player.fPositionZ;
	const auto owner =
		ranges::find(m_WorldEntities.begin(), m_WorldEntities.end(), ownerEntityId, &SERVER_WORLD_ENTITY::iNetEntityId);

	if (m_WorldEntities.end() != owner && std::isfinite(owner->fPositionX) && std::isfinite(owner->fPositionZ))
	{
		sourceX = owner->fPositionX;
		sourceZ = owner->fPositionZ;
	}

	player.Clear_Attachment();
	player.eAction = 0u == player.iCurrentHp ? PLAYER_ACTION_STATE::DEAD : PLAYER_ACTION_STATE::NONE;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.iActionStartTick = 0u;
	player.fActionElapsedSeconds = 0.f;
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.PendingCommand.Clear();
	player.hasReleasedHold = false;
	player.TriggerMove = {};
	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0u;
	player.fKnockbackRemainingSeconds = 0.f;
	player.fKnockbackSpeed = 0.f;
	player.iKnockdownEndTick = 0u;
	player.iHitReactionGraceEndTick = 0u;
	player.isCombatReady = 0u != player.iCurrentHp;

	if (0u != player.iCurrentHp)
	{
		CPlayerSkillSystem::Arm_PlayerHitReaction(
			player,
			sourceX,
			sourceZ,
			pushRangeM,
			pushMs,
			knockdown,
			downMs,
			serverTick);
	}

	return true;
}

// 주요 호출 · CGameRoom::Handle_DespawnAllWorldEntities(GameRoom_Inventory.cpp), CGameRoom::Despawn_KoukuSaydonArenaDebugEntities(GameRoom_Inventory.cpp)
size_t CGameRoom::Release_PlayerAttachments(
	const LostArk::Shared::NET_ENTITY_ID ownerEntityId,
	const float pushRangeM,
	const uint32_t pushMs,
	const bool knockdown,
	const uint32_t downMs,
	const uint32_t serverTick)
{
	size_t released = 0u;

	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;

		if (Release_PlayerAttachment(player, ownerEntityId, pushRangeM, pushMs, knockdown, downMs, serverTick))
		{
			++released;
		}
	}

	return released;
}

// 호출 · CGameRoom::Advance_PlayerKnockback
LostArk::Server::CGameRoom::FORCED_SURFACE_RESULT CGameRoom::Trace_ForcedSurface(
	const LostArk::Server::CServerNavigation& navigation,
	const LostArk::Server::SERVER_NAV_POINT& from,
	const float toX,
	const float toZ,
	LostArk::Server::SERVER_NAV_POINT& outPoint)
{
	outPoint = from;

	const float distance = std::hypot(toX - from.x, toZ - from.z);
	const float sampleStep = std::clamp(navigation.Get_CellSize() * 0.5f, 0.01f, 0.25f);

	if (!std::isfinite(distance) || !std::isfinite(from.y) || !std::isfinite(sampleStep) ||
		distance / sampleStep > 4096.f)
	{
		return FORCED_SURFACE_RESULT::BLOCKED;
	}

	/* 예전 내비게이션 정책이 보행 높이를 제한하지 않는 값 0을 사용하더라도
	   강제 이동의 발판 높이에는 상한을 둔다. */
	const float authoredStep = navigation.Get_MaximumTraversalStepHeight();
	const float maximumStep = authoredStep > 0.f ? (std::min)(authoredStep, 1.f) : 1.f;
	const auto count = static_cast<uint32_t>((std::max)(1.f, std::ceil(distance / sampleStep)));

	for (uint32_t sample = 0u; sample <= count; ++sample)
	{
		const float ratio = static_cast<float>(sample) / static_cast<float>(count);
		const float x = from.x + (toX - from.x) * ratio;
		const float z = from.z + (toZ - from.z) * ratio;
		LostArk::Server::SERVER_NAV_POINT ground{};

		// 판단 1. 강제 이동 경로를 따라 마지막 지면 높이와 다음 표본을 비교한다. 지면이 없어지거나 허용 단차보다 낮으면 그 XZ를 추락 지점으로 남긴다.
		if (!navigation.Sample_SurfacePosition(x, z, ground) || !std::isfinite(ground.y) ||
			ground.y < outPoint.y - maximumStep)
		{
			outPoint.x = x;
			outPoint.z = z;
			return FORCED_SURFACE_RESULT::FALL;
		}

		if (ground.y > outPoint.y + maximumStep)
		{
			return FORCED_SURFACE_RESULT::BLOCKED;
		}

		outPoint = ground;
	}

	return FORCED_SURFACE_RESULT::SUPPORTED;
}

NS_END

/* 한 플레이어에 대해 발밑 지형이 사라지면
추락을 시작하고, 진행 중인 추락을 갱신해 기존
부활 경로가 아는 사망 상태로 끝낸다.
true를 반환한 틱에는 트리거 이동·스킬·일반
이동을 건너뛴다. */
NS_BEGIN(LostArk::Server)

bool CGameRoom::Is_FloorSupported(SERVER_PLAYER& player, SERVER_NAV_POINT& surface, const float px, const float pz)
{
	return m_ServerNavigation.Sample_SurfacePosition(px, pz, surface) &&
		   surface.y >= player.fPositionY - m_ServerNavigation.Get_MaximumTraversalStepHeight();
}

// 호출 · CGameRoom::Advance_PlayerKnockback, CGameRoom::Update_Players
bool CGameRoom::Try_KoukuWalkOffFloor(
	SERVER_PLAYER& player, const float x, const float z, const float fixedDeltaSeconds, const uint32_t updateTick)
{
	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || !m_ServerNavigation.Is_Loaded() || !player.iCurrentHp ||
		player.TriggerMove.isActive || player.bArenaEjectionActive ||
		(player.iVehicleId == ANCIENT_SEA_VEHICLE_ID && player.eAction == PLAYER_ACTION_STATE::VEHICLE_SKILL &&
		 player.eVehicleFlightPhase != VEHICLE_FLIGHT_PHASE::GROUNDED))
	{
		return false;
	}

	const auto* gate2 = Resolve_KoukuFallCenter(player);
	const bool casino = nullptr != gate2;

	if (!player.iMarioStage && !casino)
	{
		return false;
	}

	SERVER_NAV_POINT surface{};

	// 장애물은 물리적 받침이 될 수 있다. 걸을 수 없는 칸이라는
	// 이유만으로 구멍으로 처리하지 않는다.

	if (Is_FloorSupported(player, surface, x, z))
	{
		return false;
	}

	float resolvedX{}, resolvedY{}, resolvedZ{};
	bool blocked = false;

	// 판단 1. 목적지에 지면이 없어도 실제 충돌이 이동을 막거나 해결된 위치에 발판이 남으면 낙하를 시작할 수 없다. 충돌 해소 뒤의 위치로 다시 판정한다.
	if (!m_ServerCollisionSystem
			 .Resolve_PlayerMove(player, x, player.fPositionY, z, resolvedX, resolvedY, resolvedZ, blocked) ||
		blocked || Is_FloorSupported(player, surface, resolvedX, resolvedZ))
	{
		return false;
	}

	if (casino && !player.iMarioStage)
	{
		SERVER_NAV_POINT center{};

		if (!m_ServerNavigation.Project_Point(gate2->fPositionX, gate2->fPositionZ, center, gate2->fPositionY))
		{
			return false;
		}

		player.KoukuFallRevivePosition = array<float, 3u>{center.x, center.y, center.z};
	}

	player.fPositionX = resolvedX;
	player.fPositionZ = resolvedZ;
	Begin_PlayerFall(player, fixedDeltaSeconds, updateTick);

	return true;
}

// 주요 호출 · CGameRoom::Advance_PlayerKnockback, CGameRoom::Begin_PlayerFall
const LostArk::Server::WORLD_BOOTSTRAP_PLACEMENT* CGameRoom::Resolve_KoukuFallCenter(const SERVER_PLAYER& player) const
{
	if (m_eWorldId != LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA || player.iMarioStage ||
		player.eKoukuAreaHudMode == LostArk::Shared::KOUKU_HUD_MODE::MAZE)
	{
		return nullptr;
	}

	// 세분화 격자의 사각형은 굽기 범위이며 카지노 전장은 기본
	// 격자까지 이어진다. 분리된 저작 Stage는 Gate2Fine의
	// 작은 사각형 대신 각 스폰 기준점으로 구분한다.
	const WORLD_BOOTSTRAP_PLACEMENT* nearest = nullptr;
	float distance = (numeric_limits<float>::max)();

	// 판단 1. 다섯 플레이어 스폰 중 실제 존재하는 마커만 거리로 비교한다. 가장 가까운 마커가 sl03일 때에만 이 낙하 중심을 사용한다.
	for (const char* id :
		 {"stage.kouku.sl01", "stage.kouku.sl02", "stage.kouku.sl03", "stage.kouku.sl04", "stage.kouku.sl05"})
	{
		const auto* marker = Find_Placement(id);

		if (!marker || marker->eKind != WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN)
		{
			continue;
		}

		const float dx = player.fPositionX - marker->fPositionX;
		const float dz = player.fPositionZ - marker->fPositionZ;
		const float candidate = dx * dx + dz * dz;

		if (candidate < distance)
		{
			nearest = marker;
			distance = candidate;
		}
	}

	return nearest && nearest->strPlacementId == "stage.kouku.sl03" ? nearest : nullptr;
}

// 호출 · CGameRoom::Advance_PlayerKnockback, CGameRoom::Update_Players
bool CGameRoom::Update_PlayerFall(SERVER_PLAYER& player, const float fixedDeltaSeconds, const uint32_t updateTick)
{
	if ((player.bArenaEjectionActive || (player.bKnockbackBallistic && player.fKnockbackRemainingSeconds > 0.f)) &&
		0u != player.iCurrentHp)
	{
		return false;
	}

	const auto gate = Resolve_CurrentKoukuGate();
	const bool gateFence = !player.iMarioStage && (gate == 1u || gate == 3u);

	// 판단 1. 관문 경계에서 살아 있는 플레이어의 낙하는 일반 사망 복귀와 다르다. 시작 위치와 지면을 찾을 수 있는 동안에만 전용 복구를 적용한다.
	if (gateFence && player.iCurrentHp && player.eAction == PLAYER_ACTION_STATE::FALLING)
	{
		SERVER_NAV_POINT start{}, ground{};
		float yaw = 0.f;

		// 판단 1-1. 쿠크 복귀점을 찾고 필요한 지면 투영까지 성공하면 그 점에서 낙하를 끝낸다. 내비게이션이 없는 경우에는 이미 얻은 시작점을 그대로 사용한다.
		if (Resolve_KoukuRevivePosition(player, start, yaw) &&
			(!m_ServerNavigation.Is_Loaded() || m_ServerNavigation.Project_Point(start.x, start.z, ground, start.y)))
		{
			if (!m_ServerNavigation.Is_Loaded())
			{
				ground = start;
			}

			player.fPositionX = ground.x;
			player.fPositionY = ground.y;
			player.fPositionZ = ground.z;
			player.fFallVelocityY = 0.f;
			player.iFallDeathTick = 0u;
			player.eAction = PLAYER_ACTION_STATE::NONE;
			player.isCombatReady = true;
		}

		return true;
	}

	if (PLAYER_ACTION_STATE::FALLING == player.eAction)
	{
		player.fFallVelocityY -= FALL_GRAVITY_METERS_PER_SECOND_SQUARED * fixedDeltaSeconds;
		player.fPositionY += player.fFallVelocityY * fixedDeltaSeconds;

		/* 틱 카운터가 최댓값을 지나도 쿨다운 마감과 같은 선후 관계를 유지하도록 두 틱의
		차를 부호 있는 값으로 비교한다. */
		const int32_t sinceDeadline = static_cast<int32_t>(updateTick - player.iFallDeathTick);
		const bool reachedDeath =
			(m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA || (m_eWorldId == WORLD_ID::MAHARAKA && player.bWaterpangFall))
				? (!std::isfinite(player.fFallDeathPlaneY) || player.fPositionY <= player.fFallDeathPlaneY)
				: sinceDeadline >= 0;

		if (!std::isfinite(player.fPositionY) || reachedDeath)
		{
			/* 워터팡 낙하는 하강을 보여준 뒤 낙하 지점에서 가장 가까운 점프
			   상자에 생존 상태로 복귀시켜 다시 전장으로 건너갈 수 있게 한다. */
			if (player.bWaterpangFall && player.iCurrentHp)
			{
				const WORLD_BOOTSTRAP_PLACEMENT* nearest = nullptr;
				float nearestDistance = (numeric_limits<float>::max)();

				for (const char* id : {"jump1", "jump2"})
				{
					const auto* box = Find_Placement(id);

					if (!box)
					{
						continue;
					}

					const float dx = player.fPositionX - box->fPositionX;
					const float dz = player.fPositionZ - box->fPositionZ;

					if (dx * dx + dz * dz < nearestDistance)
					{
						nearest = box;
						nearestDistance = dx * dx + dz * dz;
					}
				}

				SERVER_NAV_POINT ground{};

				// 판단 2. 가까운 스폰을 찾아도 그 높이에서 지면에 투영되는 경우에만 좌표와 낙하 속도를 복구한다. 단지 수평 거리가 가깝다는 이유로 다른 층에 놓지 않는다.
				if (nearest &&
					m_ServerNavigation
						.Project_Point(nearest->fPositionX, nearest->fPositionZ, ground, nearest->fPositionY))
				{
					player.fPositionX = ground.x;
					player.fPositionY = ground.y;
					player.fPositionZ = ground.z;
					player.fFallVelocityY = 0.f;
					player.iFallDeathTick = 0u;
					player.eAction = PLAYER_ACTION_STATE::NONE;
					player.iActionStartTick = 0u;
					player.isCombatReady = true;
					player.bWaterpangFall = false;
					return true;
				}
			}

			player.iCurrentHp = 0u;
			player.eAction = PLAYER_ACTION_STATE::DEAD;
			player.iCurrentSkillId = INVALID_SKILL_ID;
			player.Clear_SkillTarget();
			player.iActionStartTick = 0u == updateTick ? 1u : updateTick;
			player.fFallVelocityY = 0.f;
			player.iFallDeathTick = 0u;
			Update_MarioControlState(player);
		}

		return true;
	}

	// 판단 3. 저작 점프와 입장·퇴장 이전은 각자 공중 궤적을 결정한다.
	if (player.TriggerMove.isActive ||
		(player.iVehicleId == ANCIENT_SEA_VEHICLE_ID && player.eAction == PLAYER_ACTION_STATE::VEHICLE_SKILL &&
		 player.eVehicleFlightPhase != VEHICLE_FLIGHT_PHASE::GROUNDED))
	{
		return false;
	}

	// 섬의 정적 내비게이션에는 경기 전 외곽 링이 남아 있다. 붕괴 중인 링은
	// 더 이상 몸을 받치지 않으므로 워터팡 넉백과 같은 추락·부활 경로를 따른다.
	if (m_eWorldId == WORLD_ID::MAHARAKA && m_MaharakaWaterpangIntro && player.iCurrentHp &&
		player.fPositionY >= MAHARAKA_WATERPANG_DECK_MIN_Y_M &&
		Is_MaharakaWaterpangMissingRing(
			static_cast<int32_t>(updateTick - m_MaharakaWaterpangIntro->iStartTick),
			player.fPositionX,
			player.fPositionZ))
	{
		Begin_PlayerFall(player, fixedDeltaSeconds, updateTick);
		player.bWaterpangFall = true;
		return true;
	}

	if (gateFence || !m_ServerNavigation.Is_Loaded() || 0u == player.iCurrentHp ||
		PLAYER_ACTION_STATE::DEAD == player.eAction ||
		!m_ServerNavigation.Is_PointInVoidRegion(player.fPositionX, player.fPositionZ))
	{
		return false;
	}

	Begin_PlayerFall(player, fixedDeltaSeconds, updateTick);

	return true;
}

// 호출 · CGameRoom::Update_Players, CGameRoom::Commit_BossPatternPlayerStageActions(GameRoom_BossStageActions.cpp)
bool CGameRoom::Restore_PatternBoundPlayer(SERVER_PLAYER& player)
{
	float restoreX = player.fPatternBindRestoreX;
	float restoreY = player.fPatternBindRestoreY;
	float restoreZ = player.fPatternBindRestoreZ;
	bool resolved = std::isfinite(restoreX) && std::isfinite(restoreY) && std::isfinite(restoreZ);

	if (m_ServerNavigation.Is_Loaded())
	{
		resolved = false;
		SERVER_NAV_POINT ground{};

		// 판단 1. 저장한 복귀 좌표가 유한하고 현재 격자에서도 지지받는 경우에만 그 위치를 사용한다. 속박 중 지형이 바뀐 경우의 대안을 남긴다.
		if (std::isfinite(player.fPatternBindRestoreX) && std::isfinite(player.fPatternBindRestoreZ) &&
			m_ServerNavigation.Is_PointWalkableExact(player.fPatternBindRestoreX, player.fPatternBindRestoreZ) &&
			m_ServerNavigation.Sample_Position(player.fPatternBindRestoreX, player.fPatternBindRestoreZ, ground) &&
			std::isfinite(ground.x) && std::isfinite(ground.y) && std::isfinite(ground.z))
		{
			restoreX = player.fPatternBindRestoreX;
			restoreY = ground.y;
			restoreZ = player.fPatternBindRestoreZ;
			resolved = true;
		}
		else if (
			std::isfinite(player.fPatternBindRestoreX) && std::isfinite(player.fPatternBindRestoreZ) &&
			(m_ServerNavigation
				 .Project_PointOnSameLevel(player.fPatternBindRestoreX, player.fPatternBindRestoreZ, ground) ||
			 m_ServerNavigation.Project_Point(player.fPatternBindRestoreX, player.fPatternBindRestoreZ, ground)) &&
			std::isfinite(ground.x) && std::isfinite(ground.y) && std::isfinite(ground.z))
		{
			restoreX = ground.x;
			restoreY = ground.y;
			restoreZ = ground.z;
			resolved = true;
		}

		if (!resolved && std::isfinite(player.fPositionX) && std::isfinite(player.fPositionZ) &&
			m_ServerNavigation.Is_PointWalkableExact(player.fPositionX, player.fPositionZ) &&
			m_ServerNavigation.Sample_Position(player.fPositionX, player.fPositionZ, ground) &&
			std::isfinite(ground.x) && std::isfinite(ground.y) && std::isfinite(ground.z))
		{
			restoreX = player.fPositionX;
			restoreY = ground.y;
			restoreZ = player.fPositionZ;
			resolved = true;
		}

		// 판단 2. 결박 해제 지점을 아직 못 찾았을 때 플레이어의 스폰 배치 ID를 후순위로 사용한다. 이미 구한 유효한 지점을 무조건 스폰으로 덮지 않는다.
		if (!resolved && !player.strSpawnPlacementId.empty())
		{
			const WORLD_BOOTSTRAP_PLACEMENT* spawn = Find_Placement(player.strSpawnPlacementId);

			if (nullptr != spawn && m_ServerNavigation.Is_PointWalkableExact(spawn->fPositionX, spawn->fPositionZ) &&
				m_ServerNavigation.Sample_Position(spawn->fPositionX, spawn->fPositionZ, ground) &&
				std::isfinite(ground.x) && std::isfinite(ground.y) && std::isfinite(ground.z))
			{
				restoreX = spawn->fPositionX;
				restoreY = ground.y;
				restoreZ = spawn->fPositionZ;
				resolved = true;
			}
		}
	}

	if (!resolved)
	{
		return false;
	}

	const float restoreYaw = std::isfinite(player.fPatternBindRestoreYawDegrees)
								 ? player.fPatternBindRestoreYawDegrees
								 : (std::isfinite(player.fYawDegrees) ? player.fYawDegrees : 0.f);

	player.fPositionX = restoreX;
	player.fPositionY = restoreY;
	player.fPositionZ = restoreZ;
	player.fYawDegrees = restoreYaw;
	player.eAction = 0u == player.iCurrentHp ? LostArk::Shared::PLAYER_ACTION_STATE::DEAD
											 : LostArk::Shared::PLAYER_ACTION_STATE::NONE;
	player.isCombatReady = 0u != player.iCurrentHp && player.bPatternBindRestoreCombatReady;
	player.Clear_PatternBindStatus();

	return true;
}

bool CGameRoom::Has_LiveOwnerPattern(
	vector<SERVER_WORLD_ENTITY>& entries,
	const LostArk::Shared::NET_ENTITY_ID ownerEntityId,
	const uint32_t patternSequence)
{
	for (const auto& entity : entries)
	{
		if (entity.iNetEntityId == ownerEntityId && entity.iPatternSequence == patternSequence &&
			0u != entity.iCurrentHp && SERVER_ENTITY_ACTION::DEAD != entity.eAction)
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Owns_LivePatternOccurrence(
	const LostArk::Shared::NET_ENTITY_ID ownerEntityId, const uint32_t patternSequence)
{
	return Has_LiveOwnerPattern(m_WorldEntities, ownerEntityId, patternSequence);
}

// 호출 · CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_Players(const float fixedDeltaSeconds)
{
	vector<SERVER_PLAYER*> colosseumPlayers;
	SERVER_COLOSSEUM_COMBAT_CONTEXT colosseumContext{
		m_eWorldId,
		m_iColosseumMatchId,
		m_eColosseumPhase == LostArk::Shared::COLOSSEUM_MATCH_PHASE::ACTIVE,
		{}};

	if (m_iColosseumMatchId != 0u)
	{
		colosseumPlayers.reserve(m_Players.size());

		for (auto& [id, player] : m_Players)
		{
			colosseumPlayers.push_back(&player);
		}

		colosseumContext.Players = colosseumPlayers;
	}

	const uint32_t updateTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;

		if (player.iColosseumMatchId && !player.bColosseumCombatActive &&
			!(m_eColosseumPhase == LostArk::Shared::COLOSSEUM_MATCH_PHASE::RECRUITING && player.Is_Human()))
		{
			continue;
		}

		// 판단 1. 베른 개인 가이드는 소유자가 자리를 비우거나 항해하는 동안 마지막 자세와 위치를 그대로 유지한다.
		if (m_eWorldId == LostArk::Shared::WORLD_ID::BERN && player.Is_Guide() && !player.isCombatReady)
		{
			continue;
		}

		if (player.CardMaze.transferStartTick && player.iCurrentHp)
		{
			continue;
		}

		if (!player.iCurrentHp || !player.Has_TimeStop(updateTick))
		{
			player.iTimeStopEndTick = 0u;
		}

		if (!player.iCurrentHp || !player.Has_HolyCharmProtection(updateTick))
		{
			player.iHolyCharmProtectionEndTick = 0u;
		}

		(void)CKoukuSaydonLogicRuntime::Update_PlayerFear(player, updateTick);
		Update_MarioControlState(player);
		Update_MarioBombContacts(player, updateTick);
		Update_MarioBouncingBallContacts(player, updateTick);
		Update_MaharakaWaterpangHazards(player, updateTick);

		// 판단 2. 쿠크 아레나에서 살아 있고 별도 강제 이동 중이 아닌 플레이어만 전용 낙하 중심을 검사한다. 마리오 레일이나 다른 이동 중의 좌표에 이 보정을 겹치지 않는다.
		if (m_eWorldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA && player.iCurrentHp && !player.iMarioStage &&
			!player.TriggerMove.isActive && player.eAction != LostArk::Shared::PLAYER_ACTION_STATE::FALLING)
		{
			const auto* center = Resolve_KoukuFallCenter(player);

			if (center)
			{
				SERVER_NAV_POINT ground{};

				if (m_ServerNavigation
						.Project_Point(center->fPositionX, center->fPositionZ, ground, center->fPositionY))
				{
					player.KoukuFallRevivePosition = array<float, 3u>{ground.x, ground.y, ground.z};
				}
			}
			else if (player.eAction == LostArk::Shared::PLAYER_ACTION_STATE::NONE)
			{
				player.KoukuFallRevivePosition.reset();
			}
		}

		/* 피격·구속·사망으로 중단된 노래의 도착 예약을 지운다. 정상 종료 시각을 채운 노래만
		플레이어를 이동시킨다. */
		if (0u != player.iSquareHoleId && LostArk::Shared::PLAYER_ACTION_STATE::SQUAREHOLE_SONG != player.eAction)
		{
			player.iSquareHoleId = 0u;
		}

		if (0u == player.iCurrentHp || LostArk::Shared::PLAYER_ACTION_STATE::DEAD == player.eAction)
		{
			/* 피해를 받아 사망한 플레이어의 복제 몸체가 아레나 5 m 위에
			남지 않게 한다. DEAD와 전투 불가 상태를 유지한 채 검증한
			자세를 먼저 복원하고 두 실행의 소유권을 해제한다. */
			if (player.bPatternBound)
			{
				(void)Restore_PatternBoundPlayer(player);
			}

			player.Clear_SilenceStatus();
		}
		else
		{
			if (player.bPatternBound &&
				(Has_ReachedServerTick(updateTick, player.iPatternBindEndTick) ||
				 !Owns_LivePatternOccurrence(player.iPatternBindOwnerNetEntityId, player.iPatternBindSequence)))
			{
				(void)Restore_PatternBoundPlayer(player);
			}

			if (0u != player.iSilenceEndTick && Has_ReachedServerTick(updateTick, player.iSilenceEndTick))
			{
				player.Clear_SilenceStatus();
			}
		}

		// 판단 3. 발탄 타임라인 시험 중에는 소유자가 현재 단계에서 조작할 수 있는지 구분한다. 같은 방의 다른 플레이어까지 시험의 입력 권한을 얻지 않는다.
		if (LostArk::Shared::WORLD_ID::VALTAN_ARENA == m_eWorldId &&
			VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase)
		{
			const bool driverMayPlay =
				player.iPlayerId == m_ValtanTimelineTest.iOwnerPlayerId &&
				VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH == m_ValtanTimelineTest.ePhase;

			if (!driverMayPlay)
			{
				m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
				Freeze_TimelineTestPlayer(player);
				continue;
			}
		}

		if (player.bPatternBound)
		{
			player.eAction = LostArk::Shared::PLAYER_ACTION_STATE::NONE;
			player.iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
			player.iActionStartTick = 0u;
			player.hasMoveGoal = false;
			player.MovePath.clear();
			player.iMovePathIndex = 0u;
			player.PendingCommand.Clear();
			// 구속은 입력을 잠근다. 살아 있는 포로는 다른
			// 참가자와 동일한 서버 피격 검사를 받는다.
			player.isCombatReady = player.bPatternBindRestoreCombatReady;
			continue;
		}

		if (LostArk::Shared::PLAYER_ACTION_STATE::FEAR == player.eAction)
		{
			continue;
		}

		if (Update_PlayerAttachment(player, updateTick))
		{
			continue;
		}

		if (Update_PlayerFall(player, fixedDeltaSeconds, updateTick))
		{
			continue;
		}

		if (player.Has_TimeStop(updateTick))
		{
			CServerBuffRuntime::Expire(player.ActiveBuffs, updateTick);
			continue;
		}

		const string authoredMoveSource = player.TriggerMove.strSourcePlacementId;

		// 저장된 점프 상자를 유지한다. 경기 진행 중 도착점이 없는
		// 경우에만 공중 경로를 안쪽으로 연장해 복귀 중 반복 낙하를 막는다.
		if (m_eWorldId == LostArk::Shared::WORLD_ID::MAHARAKA && m_MaharakaWaterpangIntro &&
			player.TriggerMove.isActive && LostArk::Shared::Is_MaharakaWaterpangJumpTrigger(authoredMoveSource) &&
			LostArk::Shared::Is_MaharakaWaterpangMissingRing(
				static_cast<int32_t>(updateTick - m_MaharakaWaterpangIntro->iStartTick),
				player.TriggerMove.fTargetX,
				player.TriggerMove.fTargetZ))
		{
			const float dx = player.TriggerMove.fTargetX - MAHARAKA_WATERPANG_CANNON_X;
			const float dz = player.TriggerMove.fTargetZ - MAHARAKA_WATERPANG_CANNON_Z;
			const float scale = MAHARAKA_WATERPANG_COLLAPSED_LANDING_RADIUS_M / std::hypot(dx, dz);
			SERVER_NAV_POINT landing{};

			if (m_ServerNavigation.Sample_Position(
					MAHARAKA_WATERPANG_CANNON_X + dx * scale,
					MAHARAKA_WATERPANG_CANNON_Z + dz * scale,
					landing,
					player.TriggerMove.fTargetY) &&
				landing.y >= MAHARAKA_WATERPANG_DECK_MIN_Y_M)
			{
				player.TriggerMove.fTargetX = landing.x;
				player.TriggerMove.fTargetY = landing.y;
				player.TriggerMove.fTargetZ = landing.z;
			}
		}

		if (m_ServerTriggerSystem.Update_PlayerMotion(player, fixedDeltaSeconds))
		{
			if (authoredMoveSource.empty())
			{
				Project_MarioRailPoint(player, player.fPositionX, player.fPositionZ);
			}

			if (0u != player.iMarioStage && !player.TriggerMove.isActive && !authoredMoveSource.empty())
			{
				(void)Configure_MarioRail(player, authoredMoveSource);
			}

			Update_MarioControlState(player);

			if (!player.TriggerMove.isActive && !authoredMoveSource.empty())
			{
				Complete_KoukuMarioReturn(player, authoredMoveSource, updateTick);
			}

			/* 워터팡의 jump1/jump2/jump3에서 착지하면 잠시 무적
			   틱을 적용한다. 이 동안 대포·폭포·물총 피격도 기존 무적
			   판정에서 막아 즉시 다시 밀리거나 추락하지 않게 한다. */
			if (LostArk::Shared::WORLD_ID::MAHARAKA == m_eWorldId && !player.TriggerMove.isActive &&
				player.iCurrentHp && LostArk::Shared::Is_MaharakaWaterpangJumpTrigger(authoredMoveSource))
			{
				const uint32_t protectUntil = Add_ServerTicksSkippingReservedZero(
					updateTick,
					LostArk::Shared::MAHARAKA_WATERPANG_JUMP_INVULNERABLE_TICKS);

				if (!player.iInvulnerableEndTick || Has_ReachedServerTick(protectUntil, player.iInvulnerableEndTick))
				{
					player.iInvulnerableEndTick = protectUntil;
				}
			}

			if (!player.TriggerMove.isActive && player.Is_Human())
			{
				// 베른 성·도서관의 저작 이동은 암전 대기와 변위
				// 적용이 끝난 뒤 스퀘어홀과 같은 도착 처리를 사용한다.
				Guide_AnchorArrived(
					player,
					m_eWorldId == LostArk::Shared::WORLD_ID::BERN && !authoredMoveSource.empty());
			}

			continue;
		}

		const bool wasKnockbackActive = player.fKnockbackRemainingSeconds > 0.f;

		Advance_PlayerKnockback(player, fixedDeltaSeconds);

		if (wasKnockbackActive)
		{
			continue;
		}

		// 판단 4. 넘어짐 종료 틱에 도달하면 행동과 기술 ID를 함께 정리한다. 남은 피격 상태 때문에 새 이동이나 기술이 계속 막히지 않게 한다.
		if (LostArk::Shared::PLAYER_ACTION_STATE::KNOCKDOWN == player.eAction &&
			static_cast<int32_t>(updateTick - player.iKnockdownEndTick) >= 0)
		{
			player.eAction = LostArk::Shared::PLAYER_ACTION_STATE::NONE;
			player.iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
			player.Clear_SkillTarget();
			player.iActionStartTick = 0u;
			player.fActionElapsedSeconds = 0.f;
			player.iKnockdownEndTick = 0u;
			player.iHitReactionGraceEndTick =
				player.bPushOnlyHitReaction ? 0u : updateTick + PLAYER_HIT_REACTION_GRACE_TICKS;
			player.bPushOnlyHitReaction = false;
			player.PendingCommand.Clear();
		}

		/* 에스더 호출은 지속 시간이 고정된 조작 잠금이고 소환물은
		로스터가 관리한다. 여기서는 호출 클립이 끝났을 때 시전자만 풀어
		준다. 틱 차는 부호 있게 비교해 카운터가 최댓값을 넘어도
		순서를 유지한다. */
		const bool estherCastElapsed =
			LostArk::Shared::PLAYER_ACTION_STATE::ESTHER_CAST == player.eAction &&
			static_cast<int32_t>(updateTick - (player.iActionStartTick + ESTHER_CAST_TICKS)) >= 0;

		/* 스퀘어홀 잠금에는 연주와 암전 유지 시간이 들어 있다. 연주 틱이 끝나
		화면이 완전히 검어진 뒤 유지 구간 중 플레이어를 이동시킨다. */
		const bool squareHoleSongElapsed =
			LostArk::Shared::PLAYER_ACTION_STATE::SQUAREHOLE_SONG == player.eAction &&
			static_cast<int32_t>(updateTick - (player.iActionStartTick + SQUAREHOLE_LOCK_TICKS)) >= 0;

		if (squareHoleSongElapsed)
		{
			Finish_SquareHoleSong(player);
		}

		/* 탈출 순간이동도 INTERACTION과 시작 틱을 사용하므로
		실제 망치 입력에서만 휘두르기를 판정한다. */
		const bool mazeHammerPress = LostArk::Shared::PLAYER_ACTION_STATE::INTERACTION == player.eAction &&
									 LostArk::Shared::KOUKU_HUD_MODE::MAZE == player.eKoukuHudMode &&
									 0u == player.CardMaze.transferStartTick;

		/* 미로 망치는 입력 동작 중간에 타격한다. 해당 틱에 한
		번만 현재 미로 실행의 표적이 플레이어 전방에 있는지 검사한다. */
		if (mazeHammerPress &&
			updateTick == player.iActionStartTick + CKoukuCardMazeRuntime::Hammer_HitTickOffset(player.iCurrentSkillId))
		{
			Resolve_CardMazeHammerHit(player, updateTick);
		}

		if (LostArk::Shared::PLAYER_ACTION_STATE::INTERACTION == player.eAction &&
			LostArk::Shared::KOUKU_HUD_MODE::MARIO == player.eKoukuHudMode && 0u == player.iCurrentSkillId &&
			updateTick == player.iActionStartTick + CKoukuCardMazeRuntime::HAMMER_HIT_TICK_OFFSET)
		{
			Resolve_MarioHammerHit(player, updateTick);
		}

		/* 쿠크 상호작용은 누른 슬롯의 클립 길이에
		맞춰 잠금을 풀어 마지막 프레임 정지를
		막는다. 같은 동작을 빌리는 탈출 순간이동은
		INVALID_SKILL_ID와 슬롯 0의
		값이 겹치므로 이전 틱 정보로 구분한다. */
		const uint32_t interactionTicks =
			0u == player.CardMaze.transferStartTick
				? CKoukuSaydonLogicRuntime::Ticks_FromMs(
					  LostArk::Shared::Kouku_InteractionActionMs(player.eKoukuHudMode, player.iCurrentSkillId))
				: KOUKU_INTERACTION_TICKS;
		const bool interactionElapsed =
			LostArk::Shared::PLAYER_ACTION_STATE::INTERACTION == player.eAction &&
			static_cast<int32_t>(updateTick - (player.iActionStartTick + interactionTicks)) >= 0;

		if (estherCastElapsed || squareHoleSongElapsed || interactionElapsed)
		{
			player.eAction = LostArk::Shared::PLAYER_ACTION_STATE::NONE;
			player.iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
			player.iActionStartTick = 0u;
			player.fActionElapsedSeconds = 0.f;
			player.PendingCommand.Clear();
		}

		CServerBuffRuntime::Expire(player.ActiveBuffs, updateTick);
		CServerBuffRuntime::Settle_Shield(m_GameplayCatalog.Active(), player);
		Update_VehicleSkill(player, fixedDeltaSeconds);
		m_PlayerSkillSystem.Update(
			player,
			m_WorldEntities,
			m_GameplayCatalog,
			m_ServerNavigation.Is_Loaded() ? &m_ServerNavigation : nullptr,
			&m_ServerCollisionSystem,
			fixedDeltaSeconds,
			updateTick,
			m_TickDamageEvents,
			m_iColosseumMatchId != 0u ? &colosseumContext : nullptr);

		if (LostArk::Shared::PLAYER_ACTION_STATE::NONE == player.eAction &&
			PLAYER_PENDING_COMMAND_KIND::NONE != player.PendingCommand.eKind)
		{
			Commit_PendingPlayerCommand(player, updateTick);
		}

		if (LostArk::Shared::PLAYER_ACTION_STATE::NONE != player.eAction)
		{
			continue;
		}

		Update_MarioMoveGoal(player, updateTick);

		if (!player.hasMoveGoal)
		{
			continue;
		}

		/* 경로를 만든 뒤 플레이어가
		이동했으므로 현재 위치에서 다시 직선을
		검사해 보이는 가장 먼 경유점을
		겨냥한다. 가까운 인접 칸을 반복해서
		바라보면 우클릭 유지 중 경로를 갱신할
		때 방향이 좌우로 흔들린다. */
		if (!player.MovePath.empty() && m_ServerNavigation.Is_Loaded())
		{
			for (size_t candidate = player.MovePath.size(); candidate > player.iMovePathIndex + 1u; --candidate)
			{
				const SERVER_NAV_POINT& ahead = player.MovePath[candidate - 1u];

				if (m_ServerNavigation
						.Has_LineOfSight(player.fPositionX, player.fPositionZ, ahead.x, ahead.z, player.fPositionY))
				{
					player.iMovePathIndex = candidate - 1u;
					break;
				}
			}
		}

		float targetX = player.fMoveGoalX;
		float targetY = player.fPositionY;
		float targetZ = player.fMoveGoalZ;

		if (player.iMovePathIndex < player.MovePath.size())
		{
			const SERVER_NAV_POINT& pathPoint = player.MovePath[player.iMovePathIndex];
			targetX = pathPoint.x;
			targetY = pathPoint.y;
			targetZ = pathPoint.z;
		}

		/* 완화한 경로의 중간점은 모서리를 도는 곳이다. 마지막
		점에서만 정지 위치와 최종 방향을 맞춘다. */
		const bool targetIsDestination = player.iMovePathIndex + 1u >= player.MovePath.size();
		const float deltaX = targetX - player.fPositionX;
		const float deltaZ = targetZ - player.fPositionZ;
		const float distance = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);
		const bool reachedPathPoint = distance <= MOVE_STOP_DISTANCE;
		float proposedX = targetX;
		float proposedY = targetY;
		float proposedZ = targetZ;

		if (!reachedPathPoint)
		{
			const float desiredYaw = std::atan2(deltaX, deltaZ) * RADIANS_TO_DEGREES;
			const float yawDifference = Wrap_Degrees(desiredYaw - player.fYawDegrees);
			const float maxYawStep =
				(LostArk::Shared::INVALID_VEHICLE_ID != player.iVehicleId ? VEHICLE_TURN_DEGREES_PER_SECOND
																		  : PLAYER_TURN_DEGREES_PER_SECOND) *
				fixedDeltaSeconds;

			/* 목적지 가까이에서는 회전 반경이 남지 않아
			제자리 주변을 돌지 않도록 방향을 즉시 맞춘다.
			중간 모서리에는 이 보정을 적용하지 않는다. */
			if (0u != player.iMarioStage || (targetIsDestination && distance <= DIRECT_BEARING_DISTANCE) ||
				std::abs(yawDifference) <= maxYawStep)
			{
				player.fYawDegrees = desiredYaw;
			}
			else
			{
				player.fYawDegrees =
					Wrap_Degrees(player.fYawDegrees + (yawDifference > 0.f ? maxYawStep : -maxYawStep));
			}

			const float moveDistance = (std::min)(Resolve_PlayerMoveSpeed(player) * fixedDeltaSeconds, distance);
			const float moveRatio = moveDistance / distance;

			// 요청한 경로로 즉시 이동하고 몸의 방향은 별도로 따라잡는다.
			// 반대쪽을 눌렀을 때 처음에 옆으로 걷는 현상을 막는다.
			const float stepX = deltaX * moveRatio;
			const float stepZ = deltaZ * moveRatio;
			proposedX = player.fPositionX + stepX;
			proposedY = player.fPositionY + (targetY - player.fPositionY) * moveRatio;
			proposedZ = player.fPositionZ + stepZ;
		}

		Project_MarioRailPoint(player, proposedX, proposedZ);

		if (Try_KoukuWalkOffFloor(player, proposedX, proposedZ, fixedDeltaSeconds, updateTick))
		{
			continue;
		}

		/* 완화한 경로는 여러 칸을 건너뛴다. 먼 경유점
		높이로 보간하면 XZ가 아직 아래층에 있는데
		몸이 떠오르므로, 양쪽 XZ를 내비게이션에서
		확인하고 해당 지면 높이만 사용한다. */
		if (m_ServerNavigation.Is_Loaded())
		{
			SERVER_NAV_POINT proposedGround{};

			if (!m_ServerNavigation.Resolve_TraversalStep(
					player.fPositionX,
					player.fPositionZ,
					proposedX,
					proposedZ,
					proposedGround,
					player.fPositionY))
			{
				player.hasMoveGoal = false;
				player.MovePath.clear();
				player.iMovePathIndex = 0u;
				continue;
			}

			proposedY = proposedGround.y;
		}

		float resolvedX = player.fPositionX;
		float resolvedY = player.fPositionY;
		float resolvedZ = player.fPositionZ;
		bool wasBlocked = false;

		if (!m_ServerCollisionSystem.Resolve_PlayerMove(
				player,
				proposedX,
				proposedY,
				proposedZ,
				resolvedX,
				resolvedY,
				resolvedZ,
				wasBlocked))
		{
			player.hasMoveGoal = false;
			player.MovePath.clear();
			player.iMovePathIndex = 0;
			continue;
		}

		Project_MarioRailPoint(player, resolvedX, resolvedZ);

		/* 충돌 보정으로 마지막 XZ 위치가 미끄러져 위에서 확인한 지점과
		달라질 수 있다. 최종 위치와 바닥 높이를 다시 확인한 뒤
		서버 좌표를 확정한다. */
		if (m_ServerNavigation.Is_Loaded())
		{
			SERVER_NAV_POINT resolvedGround{};

			if (!m_ServerNavigation.Resolve_TraversalStep(
					player.fPositionX,
					player.fPositionZ,
					resolvedX,
					resolvedZ,
					resolvedGround,
					player.fPositionY))
			{
				player.hasMoveGoal = false;
				player.MovePath.clear();
				player.iMovePathIndex = 0u;
				continue;
			}

			resolvedY = resolvedGround.y;
		}

		// 접선을 따라 이동하면 wasBlocked가 풀려도 진행 방향이 꺾인 순간 몸체에
		// 닿았다는 사실은 유지한다. 목표가 그 몸체 내부라면 여기서 이동을 끝낸다.
		const bool reachedGoalBody = (wasBlocked || resolvedX != proposedX || resolvedZ != proposedZ) &&
									 m_ServerCollisionSystem.Is_PlayerMoveBlockedAtGoalBody(
										 player,
										 proposedX,
										 proposedY,
										 proposedZ,
										 player.MovePath.empty() ? player.fPositionY : player.MovePath.back().y);

		player.fPositionX = resolvedX;
		player.fPositionY = resolvedY;
		player.fPositionZ = resolvedZ;

		if (reachedGoalBody)
		{
			player.hasMoveGoal = false;
			player.MovePath.clear();
			player.iMovePathIndex = 0u;
			continue;
		}

		if (wasBlocked)
		{
			/* 몸체가 내비게이션 격자에 없는
			collisionBox나 다른 몸체와 부딪히면
			목적지는 보관하고 우회한다. 이전에는 스칠
			때마다 이동이 취소돼 50 ms 뒤의
			재입력이 다른 시작 셀에서 경로를 찾아,
			우클릭을 유지하면 첫 경유점이

			좌우로 흔들렸다. 연속 충돌 때는 경로
			재탐색 횟수를 제한하고 그 사이에는 기존
			이동과 미끄러짐을 이어간다. */
			const bool mayReroute =
				m_ServerNavigation.Is_Loaded() && updateTick - player.iMoveRerouteTick >= MOVE_REROUTE_MIN_TICKS;

			if (!mayReroute)
			{
				continue;
			}

			player.iMoveRerouteTick = updateTick;
			vector<SERVER_NAV_POINT> reroute;

			if (m_ServerNavigation.Find_Path(
					player.fPositionX,
					player.fPositionZ,
					player.fMoveGoalX,
					player.fMoveGoalZ,
					reroute,
					player.fPositionY))
			{
				m_ServerNavigation.Smooth_Path(
					player.fPositionX,
					player.fPositionZ,
					player.fMoveGoalX,
					player.fMoveGoalZ,
					reroute,
					player.fPositionY);
				player.MovePath = std::move(reroute);
				player.iMovePathIndex = 0;
				continue;
			}

			player.hasMoveGoal = false;
			player.MovePath.clear();
			player.iMovePathIndex = 0;
			continue;
		}

		// 판단 5. 길점에 실제 도달한 뒤 경로 인덱스를 올린다. 마지막 점까지 소모했는지 확인하므로 더 그린 프레임 수만큼 목적지가 먼저 완료되지 않는다.
		if (reachedPathPoint)
		{
			if (player.iMovePathIndex < player.MovePath.size())
			{
				++player.iMovePathIndex;
			}

			if (player.iMovePathIndex >= player.MovePath.size())
			{
				player.hasMoveGoal = false;
				player.MovePath.clear();
				player.iMovePathIndex = 0;
			}

			continue;
		}
	}
}

// 호출 · CGameRoom::Commit_BossPatternPlayerStageActions(GameRoom_BossStageActions.cpp), CGameRoom::Stage_BossPatternStageActions(GameRoom_BossStageActions.cpp)
bool CGameRoom::Prepare_ArenaEjection(
	SERVER_PLAYER& staged,
	const SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_STAGE_ACTION& action,
	const uint32_t serverTick)
{
	if (BOSS_GRABBED_RELEASE_MODE::ARENA_EJECTION != action.eReleaseMode || !m_ServerNavigation.Is_Loaded() ||
		!std::isfinite(action.fReleaseSpeedMps) || action.fReleaseSpeedMps <= 0.f || action.fReleaseSpeedMps > 50.f ||
		0u == action.iDurationMs || action.iDurationMs > 5000u || !std::isfinite(action.fReleaseYawOffsetDegrees) ||
		std::abs(action.fReleaseYawOffsetDegrees) > 180.f || !std::isfinite(boss.fYawDegrees))
	{
		m_strStatus = "Arena ejection policy or navigation is invalid";
		return false;
	}

	const float yaw = (boss.fYawDegrees + action.fReleaseYawOffsetDegrees) * DEGREES_TO_RADIANS;
	const float directionX = -std::sin(yaw);
	const float directionZ = -std::cos(yaw);
	constexpr float maximumDistance = 128.f;
	constexpr float outsideMargin = 2.f;
	const float sampleStep = std::clamp(m_ServerNavigation.Get_CellSize(), 0.1f, 0.5f);
	float lastArenaGround = 0.f;

	/* 작은 구멍이나 이음새 이후까지 검사한다. 경기장 외부
	   목적지는 광선이 지난 같은 층의 마지막 지면 너머에 둔다. */
	for (float distance = 0.f; distance <= maximumDistance; distance += sampleStep)
	{
		const float x = staged.fPositionX + directionX * distance;
		const float z = staged.fPositionZ + directionZ * distance;
		SERVER_NAV_POINT ground{};

		// 판단 1. 투척 방향으로 표본을 찍어 보스의 시작 높이와 맞는 마지막 보행 지면 거리를 보관한다. 이후 이 경계 바깥에 도착점을 정할 수 있어야 부착을 해제한다.
		if (m_ServerNavigation.Is_PointWalkableExact(x, z) && m_ServerNavigation.Sample_Position(x, z, ground) &&
			std::fabs(ground.y - boss.fSpawnPositionY) <= 1.5f)
		{
			lastArenaGround = distance;
		}
	}

	const float minimumDistance = action.fReleaseSpeedMps * (static_cast<float>(action.iDurationMs) / 1000.f);
	const float distance = (std::max)(minimumDistance, lastArenaGround + outsideMargin);

	if (!std::isfinite(distance) || distance > maximumDistance ||
		!Release_PlayerAttachment(staged, boss.iNetEntityId, 0.f, 0u, false, 0u, serverTick))
	{
		m_strStatus = "Arena ejection has no bounded exterior destination";
		return false;
	}

	if (0u == staged.iCurrentHp)
	{
		return true;
	}

	staged.fKnockbackDirectionX = directionX;
	staged.fKnockbackDirectionZ = directionZ;
	staged.fKnockbackSpeed = action.fReleaseSpeedMps;
	staged.fKnockbackRemainingSeconds = distance / action.fReleaseSpeedMps;
	staged.bArenaEjectionActive = true;
	staged.iEjectionOwnerNetEntityId = boss.iNetEntityId;
	staged.isCombatReady = false;

	return true;
}

// 호출 · CGameRoom::Commit_BossPatternPlayerStageActions(GameRoom_BossStageActions.cpp), CGameRoom::Stage_BossPatternStageActions(GameRoom_BossStageActions.cpp)
bool CGameRoom::Resolve_ArenaCenter(const SERVER_WORLD_ENTITY& boss, SERVER_NAV_POINT& point)
{
	const bool exact = m_ServerNavigation.Is_PointWalkableExact(boss.fSpawnPositionX, boss.fSpawnPositionZ) &&
					   m_ServerNavigation.Sample_Position(boss.fSpawnPositionX, boss.fSpawnPositionZ, point);

	if (!m_ServerNavigation.Is_Loaded() ||
		(!exact && !m_ServerNavigation.Project_PointOnSameLevel(boss.fSpawnPositionX, boss.fSpawnPositionZ, point)) ||
		!m_ServerNavigation.Is_PointWalkableExact(point.x, point.z) ||
		std::fabs(point.y - boss.fSpawnPositionY) > 1.5f ||
		std::hypot(point.x - boss.fSpawnPositionX, point.z - boss.fSpawnPositionZ) > 8.f)
	{
		m_strStatus = "Arena center has no nearby walkable same-level recovery point";
		return false;
	}

	return true;
}

// 호출 · CGameRoom::Update_Players
void CGameRoom::Advance_PlayerKnockback(SERVER_PLAYER& player, const float fixedDeltaSeconds)
{
	if (!std::isfinite(fixedDeltaSeconds) || fixedDeltaSeconds <= 0.f || player.fKnockbackRemainingSeconds <= 0.f)
	{
		return;
	}

	if (0u == player.iCurrentHp || LostArk::Shared::PLAYER_ACTION_STATE::DEAD == player.eAction)
	{
		player.Clear_Attachment();
		player.fKnockbackRemainingSeconds = 0.f;
		player.fKnockbackSpeed = 0.f;
		player.bWaterpangLaunch = false;
		return;
	}

	const float step = (std::min)(fixedDeltaSeconds, player.fKnockbackRemainingSeconds);
	float desiredX = player.fPositionX + player.fKnockbackDirectionX * player.fKnockbackSpeed * step;
	float desiredZ = player.fPositionZ + player.fKnockbackDirectionZ * player.fKnockbackSpeed * step;
	const auto gate = Resolve_CurrentKoukuGate();
	const bool gateFence = !player.iMarioStage && (gate == 1u || gate == 3u);

	if (gateFence)
	{
		player.bKnockbackCanLeaveArena = false;
	}

	// 워터팡 경기가 시작되면 밀치기로 전장 밖까지 이동할 수 있다.
	const uint32_t knockbackTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;
	const bool waterpangMatch =
		m_eWorldId == LostArk::Shared::WORLD_ID::MAHARAKA &&
		((m_MaharakaWaterpangIntro && Has_ReachedServerTick(knockbackTick, m_MaharakaWaterpangIntro->iStartTick)) ||
		 Is_MaharakaWaterpangDebugEventLive(knockbackTick));
	const bool waterpangPush =
		waterpangMatch && LostArk::Shared::Is_MaharakaWaterpangArenaFootprint(player.fPositionX, player.fPositionZ) &&
		m_ServerNavigation.Is_PointWalkableInRegion(
			LostArk::Shared::MAHARAKA_WATERPANG_REGION_ID,
			player.fPositionX,
			player.fPositionZ,
			player.fPositionY);

	if (waterpangPush)
	{
		player.bKnockbackCanLeaveArena = true;
	}

	if (player.bKnockbackBallistic)
	{
		// 아레나 안에 제한된 발사는 저작된 Y 포물선을 유지한다. 지면에 투영된
		// 위치는 일반 이동과 같은 내비게이션·울타리 충돌 검사를 받는다.
		const bool bounded = !player.bKnockbackCanLeaveArena && !player.bWaterpangLaunch;

		// 판단 1. 범위를 제한하는 넉백은 이번 목표를 지면과 몸체 충돌에 맞춰 보정한 뒤 좌표를 확정한다. 의도한 거리 전부가 실제로 이동한 거리라고 가정하지 않는다.
		if (bounded)
		{
			SERVER_NAV_POINT reachable{desiredX, player.fKnockbackSupportY, desiredZ};
			bool clamped = false;

			if (m_ServerNavigation.Is_Loaded())
			{
				CPlayerSkillSystem::Clamp_StepToWalkable(
					m_ServerNavigation,
					player.fPositionX,
					player.fPositionZ,
					desiredX,
					desiredZ,
					reachable,
					clamped,
					player.fKnockbackSupportY);
			}

			SERVER_PLAYER groundBody = player;
			groundBody.fPositionY = player.fKnockbackSupportY;
			float x = player.fPositionX, y = player.fKnockbackSupportY, z = player.fPositionZ;
			bool blocked = false;

			if (!m_ServerCollisionSystem
					 .Resolve_PlayerMove(groundBody, reachable.x, reachable.y, reachable.z, x, y, z, blocked))
			{
				x = player.fPositionX;
				z = player.fPositionZ;
				blocked = true;
			}

			SERVER_NAV_POINT valid{};

			if (m_ServerNavigation.Is_Loaded() &&
				(!m_ServerNavigation.Has_LineOfSight(player.fPositionX, player.fPositionZ, x, z) ||
				 !m_ServerNavigation.Resolve_TraversalStep(player.fPositionX, player.fPositionZ, x, z, valid)))
			{
				x = player.fPositionX;
				z = player.fPositionZ;
				blocked = true;
			}

			SERVER_NAV_POINT support{};

			if (m_ServerNavigation.Is_Loaded() && (!m_ServerNavigation.Sample_SurfacePosition(x, z, support) ||
												   std::abs(support.y - player.fKnockbackSupportY) > 1.f))
			{
				x = player.fPositionX;
				z = player.fPositionZ;
				blocked = true;
			}

			desiredX = x;
			desiredZ = z;

			if (clamped || blocked)
			{
				player.fKnockbackSpeed = 0.f;
			}
		}

		player.fPositionX = desiredX;
		player.fPositionZ = desiredZ;
		player.fPositionY += player.fKnockbackVelocityY * step - 0.5f * player.fKnockbackGravityMps2 * step * step;
		player.fKnockbackVelocityY -= player.fKnockbackGravityMps2 * step;
		player.fKnockbackRemainingSeconds = (std::max)(0.f, player.fKnockbackRemainingSeconds - step);

		/* 워터팡 폭포가 띄운 플레이어는 지나치는 갑판·부두·수영장
		   바닥에 착지하지 않고 워터팡 낙하로 이어진다. */
		if (player.bWaterpangLaunch)
		{
			if (player.fKnockbackRemainingSeconds > 0.00001f)
			{
				return;
			}

			const float velocityY = player.fKnockbackVelocityY;
			const uint32_t tick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

			Begin_PlayerFall(player, 0.f, tick);
			player.fFallVelocityY = velocityY;
			player.bWaterpangFall = true;
			return;
		}

		const float fallDepth = Resolve_KoukuFallCenter(player) ? KOUKU_CASINO_FALL_DEPTH_M : KOUKU_FALL_DEPTH_M;

		if (!bounded && m_eWorldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA &&
			player.fPositionY <= player.fKnockbackSupportY - fallDepth)
		{
			const uint32_t tick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

			Begin_PlayerFall(player, 0.f, tick);
			(void)Update_PlayerFall(player, 0.f, tick);
			return;
		}

		SERVER_NAV_POINT floor{desiredX, player.fKnockbackLaunchY, desiredZ};
		bool hasFloor =
			!m_ServerNavigation.Is_Loaded() || m_ServerNavigation.Sample_SurfacePosition(desiredX, desiredZ, floor);

		/* 아래층에서 발사된 플레이어가 겹친
		   위층을 가로질러도 그 바닥에 붙이지
		   않는다. 위로 순간이동하는 현상을
		   막고, 아래층은 기존 중력·낙하 경로에서
		   처리한다. */
		constexpr float maximumLandingRiseM = 0.01f;

		if (hasFloor && std::isfinite(floor.y) && floor.y > player.fKnockbackLaunchY + maximumLandingRiseM)
		{
			hasFloor = false;
		}

		if (bounded && (!hasFloor || std::abs(floor.y - player.fKnockbackSupportY) > 1.f))
		{
			floor = {desiredX, player.fKnockbackSupportY, desiredZ};
			hasFloor = true;
		}

		if (hasFloor && m_eWorldId == LostArk::Shared::WORLD_ID::MAHARAKA && m_MaharakaWaterpangIntro &&
			floor.y >= LostArk::Shared::MAHARAKA_WATERPANG_DECK_MIN_Y_M &&
			LostArk::Shared::Is_MaharakaWaterpangMissingRing(
				static_cast<int32_t>(knockbackTick - m_MaharakaWaterpangIntro->iStartTick),
				desiredX,
				desiredZ))
		{
			hasFloor = false;
		}

		// 판단 2. 내려오는 중 실제 지면에 닿았을 때만 높이를 지면으로 맞추고 남은 넉백을 끝낸다. 위쪽으로 움직이는 동안 발판 높이를 통과했다고 바로 착지하지 않는다.
		if (player.fKnockbackVelocityY <= 0.f && hasFloor && player.fPositionY <= floor.y + 0.0001f)
		{
			player.fPositionY = floor.y;
			player.fKnockbackRemainingSeconds = player.fKnockbackSpeed = player.fKnockbackVelocityY = 0.f;
			player.bKnockbackBallistic = player.bKnockbackCanLeaveArena = false;

			const auto landingTick = Add_ServerTicksSkippingReservedZero(m_iServerTick, 1u);
			const auto recoveryEnd = Add_ServerTicksSkippingReservedZero(
				landingTick,
				CKoukuSaydonLogicRuntime::Ticks_FromMs(PLAYER_HIT_LANDING_RECOVERY_MS));

			if (player.eAction == LostArk::Shared::PLAYER_ACTION_STATE::KNOCKDOWN &&
				static_cast<int32_t>(recoveryEnd - player.iKnockdownEndTick) > 0)
			{
				player.iKnockdownEndTick = recoveryEnd;
			}
		}
		else if (player.fKnockbackRemainingSeconds <= 0.00001f)
		{
			if (hasFloor)
			{
				// 낮은 층은 같은 높이의 예상 비행 시간보다 늦게 닿는다.
				// 끝점에서 지면 높이로 순간이동시키지 않고 계속 하강시킨다.
				player.fKnockbackSpeed = 0.f;
				player.fKnockbackRemainingSeconds = fixedDeltaSeconds;
			}
			else
			{
				const float velocityY = player.fKnockbackVelocityY;

				// 발사된 몸체는 비행 완료 전에 갑판을 떠나므로 현재 경기 상태로만 판정한다.
				const bool waterpangFall = waterpangMatch && player.bKnockbackCanLeaveArena;
				const uint32_t tick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

				Begin_PlayerFall(player, 0.f, tick);
				player.fFallVelocityY = velocityY;
				player.bWaterpangFall = waterpangFall;
			}
		}

		return;
	}

	Project_MarioRailPoint(player, desiredX, desiredZ);

	// 판단 3. 일반 넉백과 아레나 밀치기는 기존의 범위 제한 또는 연속 바닥 검사
	// 이동으로 넘긴다. 저작된 마리오 출구만 레일의 보행 바닥 검사를 사용한다.
	if (player.iMarioStage && player.bKnockbackCanLeaveArena &&
		Try_KoukuWalkOffFloor(
			player,
			desiredX,
			desiredZ,
			fixedDeltaSeconds,
			Add_ServerTicksSkippingReservedZero(m_iServerTick, 1u)))
	{
		return;
	}

	// 판단 4. 아레나 밖으로 내던지는 상태는 일반 보행면에 붙이는 넉백과 다른 궤적을 따른다. 정해진 수평 위치를 진행시키며 남은 비행 시간을 줄인다.
	if (player.bArenaEjectionActive)
	{
		player.fPositionX = desiredX;
		player.fPositionZ = desiredZ;
		player.fKnockbackRemainingSeconds = (std::max)(0.f, player.fKnockbackRemainingSeconds - step);

		auto owner = m_WorldEntities.begin();

		for (; owner != m_WorldEntities.end(); ++owner)
		{
			const SERVER_WORLD_ENTITY& boss = *owner;

			if (boss.iNetEntityId == player.iEjectionOwnerNetEntityId)
			{
				break;
			}
		}

		if (player.fKnockbackRemainingSeconds <= 0.00001f || owner == m_WorldEntities.end() ||
			0u == owner->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == owner->eAction)
		{
			const uint32_t updateTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

			Begin_PlayerFall(player, fixedDeltaSeconds, updateTick);
		}

		return;
	}

	if (m_ServerNavigation.Is_Loaded() && (m_eWorldId == LostArk::Shared::WORLD_ID::VALTAN_ARENA || waterpangPush ||
										   (m_eWorldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA &&
											player.bKnockbackCanLeaveArena && !player.iMarioStage)))
	{
		/* 발탄 타격과 쿠크의 저작된 전장 이탈 타격은 보행 경계를 넘어간다.
		   실제 벽·몸체와의 충돌은 유지하고 보행 경로
		   탐색이나 칸 보정은 생략한다. 밀림은 직선 한
		   구간으로 검사해 지면 판정에도 같은 구간을 쓴다. */
		float resolvedX = player.fPositionX;
		float resolvedY = player.fPositionY;
		float resolvedZ = player.fPositionZ;
		bool wasBlocked = false;

		if (!m_ServerCollisionSystem.Resolve_CircleMove(
				player.fPositionX,
				player.fPositionY,
				player.fPositionZ,
				desiredX,
				player.fPositionY,
				desiredZ,
				PLAYER_HALF_EXTENT_X,
				PLAYER_HALF_EXTENT_Y,
				PLAYER_CENTER_OFFSET_Y,
				resolvedX,
				resolvedY,
				resolvedZ,
				wasBlocked,
				player.iNetEntityId,
				false))
		{
			player.fKnockbackRemainingSeconds = player.fKnockbackSpeed = 0.f;
			return;
		}

		SERVER_NAV_POINT supported{};
		const FORCED_SURFACE_RESULT support = Trace_ForcedSurface(
			m_ServerNavigation,
			{player.fPositionX, player.fPositionY, player.fPositionZ},
			resolvedX,
			resolvedZ,
			supported);

		player.fPositionX = supported.x;
		player.fPositionY = supported.y;
		player.fPositionZ = supported.z;

		if (FORCED_SURFACE_RESULT::FALL == support)
		{
			const uint32_t updateTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

			Begin_PlayerFall(player, fixedDeltaSeconds, updateTick);
			player.bWaterpangFall = waterpangPush;
			return;
		}

		player.fKnockbackRemainingSeconds = wasBlocked || FORCED_SURFACE_RESULT::BLOCKED == support
												? 0.f
												: (std::max)(0.f, player.fKnockbackRemainingSeconds - step);

		if (player.fKnockbackRemainingSeconds <= 0.f)
		{
			player.fKnockbackSpeed = 0.f;
			player.bKnockbackCanLeaveArena = false;
		}

		return;
	}

	SERVER_NAV_POINT reachable{desiredX, player.fPositionY, desiredZ};
	bool wasClamped = false;

	if (m_ServerNavigation.Is_Loaded())
	{
		CPlayerSkillSystem::Clamp_StepToWalkable(
			m_ServerNavigation,
			player.fPositionX,
			player.fPositionZ,
			desiredX,
			desiredZ,
			reachable,
			wasClamped,
			player.fPositionY);
	}

	Project_MarioRailPoint(player, reachable.x, reachable.z);

	// 판단 5. 마리오 스테이지 안의 밀림은 레일이 준비돼 있고 다음 보행 표본이 이어져야 이동을 허용한다. 일반 월드 지면에 투영해 레일 밖으로 새지 않게 한다.
	if (0u != player.iMarioStage)
	{
		SERVER_NAV_POINT railGround{};

		if (!player.bMarioRailReady ||
			!m_ServerNavigation
				 .Resolve_TraversalStep(player.fPositionX, player.fPositionZ, reachable.x, reachable.z, railGround))
		{
			player.fKnockbackRemainingSeconds = player.fKnockbackSpeed = 0.f;
			return;
		}

		reachable.y = railGround.y;
	}

	float resolvedX = player.fPositionX;
	float resolvedY = player.fPositionY;
	float resolvedZ = player.fPositionZ;
	bool wasBlocked = false;

	if (!m_ServerCollisionSystem.Resolve_PlayerMove(
			player,
			reachable.x,
			reachable.y,
			reachable.z,
			resolvedX,
			resolvedY,
			resolvedZ,
			wasBlocked))
	{
		player.fKnockbackRemainingSeconds = 0.f;
		player.fKnockbackSpeed = 0.f;
		return;
	}

	Project_MarioRailPoint(player, resolvedX, resolvedZ);

	// 판단 6. 마리오 영역에서 최종 넉백 좌표를 적용할 때도 이전 위치에서 해당 레일 지면까지의 이동이 가능한지 다시 본다.
	if (0u != player.iMarioStage)
	{
		SERVER_NAV_POINT railGround{};

		if (!m_ServerNavigation
				 .Resolve_TraversalStep(player.fPositionX, player.fPositionZ, resolvedX, resolvedZ, railGround))
		{
			player.fKnockbackRemainingSeconds = player.fKnockbackSpeed = 0.f;
			return;
		}

		resolvedY = railGround.y;
	}

	// 판단 7. 관문 울타리에서는 강제 이동 표면을 직접 따라가며 지면 유지·차단·추락을 가른다. XZ만 맞는 다른 발판을 착지점으로 쓰지 않는다.
	if (gateFence && m_ServerNavigation.Is_Loaded())
	{
		SERVER_NAV_POINT supported{};
		const auto support = Trace_ForcedSurface(
			m_ServerNavigation,
			{player.fPositionX, player.fPositionY, player.fPositionZ},
			resolvedX,
			resolvedZ,
			supported);

		if (support != FORCED_SURFACE_RESULT::SUPPORTED)
		{
			player.fKnockbackRemainingSeconds = player.fKnockbackSpeed = 0.f;
			return;
		}

		resolvedY = supported.y;
	}

	player.fPositionX = resolvedX;
	player.fPositionY = resolvedY;
	player.fPositionZ = resolvedZ;
	player.fKnockbackRemainingSeconds = (wasClamped || wasBlocked) ? 0.f : player.fKnockbackRemainingSeconds - step;

	if (player.fKnockbackRemainingSeconds <= 0.f)
	{
		player.fKnockbackRemainingSeconds = 0.f;
		player.fKnockbackSpeed = 0.f;
		player.bKnockbackCanLeaveArena = false;
	}
}

NS_END
