// 보스 단계의 대상 선택·전투 객체·플레이어 상태 변경을 준비·확정하고, 전투 이벤트와 전장 오브젝트 동기화를 처리한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

namespace ranges = std::ranges;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

bool CGameRoom::Admit_GrabSlamGround(
	const SERVER_PLAYER& player,
	const SERVER_WORLD_ENTITY& boss,
	const CServerNavigation& navigation,
	const CServerCollisionSystem& collision,
	SERVER_NAV_POINT& landing,
	const float maximumCorrectionM,
	const float maximumHeightDifferenceM,
	const float offsetX,
	const float offsetZ,
	const float desiredX,
	const float desiredZ,
	float& bestDistanceSquared,
	const float x,
	const float z)
{
	const float dx = x - desiredX, dz = z - desiredZ;
	const float distanceSquared = dx * dx + dz * dz;
	SERVER_NAV_POINT ground{};

	if (!std::isfinite(distanceSquared) || distanceSquared > maximumCorrectionM * maximumCorrectionM ||
		distanceSquared >= bestDistanceSquared ||
		(x - boss.fPositionX) * offsetX + (z - boss.fPositionZ) * offsetZ <= 0.f ||
		!navigation.Is_InSameNavigationGrid(boss.fPositionX, boss.fPositionZ, x, z) ||
		!navigation.Is_PointWalkableExact(x, z, boss.fPositionY) ||
		!navigation.Sample_Position(x, z, ground, boss.fPositionY) || !std::isfinite(ground.y) ||
		std::abs(ground.y - boss.fPositionY) > maximumHeightDifferenceM ||
		!navigation.Has_LineOfSight(boss.fPositionX, boss.fPositionZ, x, z, boss.fPositionY) ||
		!collision.Is_PlayerPositionClear(x, ground.y, z, player.iNetEntityId))
	{
		return false;
	}

	landing = ground;
	bestDistanceSquared = distanceSquared;

	return true;
}

// 호출 · CGameRoom::Prepare_GrabbedPlayerImpact
bool CGameRoom::Resolve_ValtanGrabSlamGround(
	const LostArk::Server::SERVER_PLAYER& player,
	const LostArk::Server::SERVER_WORLD_ENTITY& boss,
	const LostArk::Server::CServerNavigation& navigation,
	const LostArk::Server::CServerCollisionSystem& collision,
	LostArk::Server::SERVER_NAV_POINT& landing,
	string& status)
{
	// 설치된 mesh_att_battle_13_05-1의 원본 1500 ms 자세다. b_root
	// 이동을 제외하고 원본 배율 0.0001, 시각 yaw −90도, 액터 배율 1.4를
	// 적용했다. 클립이 몸을 180도 돌리므로 이 시점의 +Z 오프셋은 손바닥 뒤에 놓인다.
	constexpr float handRightM = 0.599339f;
	constexpr float handForwardM = -2.037886f;

	// 여유 공간 판정에는 실측한 원본 자세와 별도로 정한 게임플레이 경계를 쓴다.
	constexpr float maximumCorrectionM = 1.8f;
	constexpr float maximumHeightDifferenceM = 1.5f;

	if (!navigation.Is_Loaded() || !std::isfinite(boss.fPositionX) || !std::isfinite(boss.fPositionY) ||
		!std::isfinite(boss.fPositionZ) || !std::isfinite(boss.fYawDegrees))
	{
		status = "Valtan grab slam has no finite owner or loaded landing navigation";
		return false;
	}

	const float radians = boss.fYawDegrees * DEGREES_TO_RADIANS;
	const float sine = std::sin(radians), cosine = std::cos(radians);
	const float offsetX = handRightM * cosine + handForwardM * sine;
	const float offsetZ = -handRightM * sine + handForwardM * cosine;
	const float desiredX = boss.fPositionX + offsetX;
	const float desiredZ = boss.fPositionZ + offsetZ;
	float bestDistanceSquared = (numeric_limits<float>::max)();

	// 판단 1. 잡기 내려찍기 위치가 지면과 충돌 경계를 모두 만족하면 그 지점을 채택한다. 허용 보정 범위를 벗어나면 다른 착지 후보를 검토한다.
	if (Admit_GrabSlamGround(
			player,
			boss,
			navigation,
			collision,
			landing,
			maximumCorrectionM,
			maximumHeightDifferenceM,
			offsetX,
			offsetZ,
			desiredX,
			desiredZ,
			bestDistanceSquared,
			desiredX,
			desiredZ))
	{
		return true;
	}

	SERVER_NAV_POINT projected{};

	if (navigation.Project_PointOnSameLevel(desiredX, desiredZ, projected, boss.fPositionY))
	{
		(void)Admit_GrabSlamGround(
			player,
			boss,
			navigation,
			collision,
			landing,
			maximumCorrectionM,
			maximumHeightDifferenceM,
			offsetX,
			offsetZ,
			desiredX,
			desiredZ,
			bestDistanceSquared,
			projected.x,
			projected.z);
	}

	// 가장 가까운 보행 셀도 실제 충돌 몸체와 겹칠 수 있다. 보정은 손바닥
	// 주변의 제한된 범위에서만 찾고, 스폰 위치나 반대편 바닥으로 보내지 않는다.
	const float step = std::clamp(navigation.Get_CellSize(), 0.1f, 0.25f);
	const int radius = static_cast<int>(std::ceil(maximumCorrectionM / step));

	for (int z = -radius; z <= radius; ++z)
	{
		for (int x = -radius; x <= radius; ++x)
		{
			(void)Admit_GrabSlamGround(
				player,
				boss,
				navigation,
				collision,
				landing,
				maximumCorrectionM,
				maximumHeightDifferenceM,
				offsetX,
				offsetZ,
				desiredX,
				desiredZ,
				bestDistanceSquared,
				desiredX + static_cast<float>(x) * step,
				desiredZ + static_cast<float>(z) * step);
		}
	}

	if (bestDistanceSquared < (numeric_limits<float>::max)())
	{
		return true;
	}

	ostringstream detail;
	detail.precision(9);
	detail << "Valtan grab slam has no nearby same-level clear palm landing: target=" << player.iNetEntityId
		   << " bossXYZ=" << boss.fPositionX << ',' << boss.fPositionY << ',' << boss.fPositionZ
		   << " yaw=" << boss.fYawDegrees << " palmXZ=" << desiredX << ',' << desiredZ;
	status = detail.str();

	return false;
}

bool CGameRoom::Reject_BossPlayerBindGround(
	const SERVER_PLAYER& player,
	SERVER_NAV_POINT& ground,
	string& status,
	const bool activeBallistic,
	const float referenceY,
	bool& sampled,
	const char* reason)
{
	ostringstream detail;
	detail.precision(9);
	detail << "Boss player-bind restore pose is not navigable: reason=" << reason << " target=" << player.iNetEntityId
		   << " currentXYZ=" << player.fPositionX << ',' << player.fPositionY << ',' << player.fPositionZ
		   << " groundSampled=" << sampled << " groundY=";

	if (sampled)
	{
		detail << ground.y;
	}
	else
	{
		detail << "unavailable";
	}

	detail << " ballistic=" << player.bKnockbackBallistic << " activeBallistic=" << activeBallistic
		   << " remaining=" << player.fKnockbackRemainingSeconds << " supportY=" << player.fKnockbackSupportY
		   << " referenceY=" << referenceY << " action=" << static_cast<unsigned>(player.eAction)
		   << " canLeaveArena=" << player.bKnockbackCanLeaveArena << " arenaEjection=" << player.bArenaEjectionActive;
	status = detail.str();

	return false;
}

// 호출 · CGameRoom::Commit_BossPatternPlayerStageActions, CGameRoom::Stage_BossPatternStageActions
bool CGameRoom::Resolve_BossPlayerBindGround(
	const LostArk::Server::SERVER_PLAYER& player,
	const LostArk::Server::CServerNavigation& navigation,
	LostArk::Server::SERVER_NAV_POINT& ground,
	string& status)
{
	const bool activeBallistic = player.bKnockbackBallistic && player.fKnockbackRemainingSeconds > 0.f;
	const float referenceY = activeBallistic ? player.fKnockbackSupportY : player.fPositionY;
	bool sampled = false;

	if (!std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionY) || !std::isfinite(player.fPositionZ))
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"nonfinite-position");
	}

	if (player.bKnockbackBallistic && !std::isfinite(player.fKnockbackRemainingSeconds))
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"nonfinite-ballistic-time");
	}

	if (activeBallistic &&
		(player.eAction != PLAYER_ACTION_STATE::KNOCKDOWN || player.bKnockbackCanLeaveArena ||
		 player.bArenaEjectionActive || player.bWaterpangLaunch || !std::isfinite(player.fKnockbackVelocityY) ||
		 !std::isfinite(player.fKnockbackGravityMps2) || player.fKnockbackGravityMps2 <= 0.f))
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"invalid-bounded-ballistic-state");
	}

	if (!std::isfinite(referenceY))
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"nonfinite-reference-height");
	}

	if (!navigation.Is_Loaded())
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"navigation-unloaded");
	}

	if (!navigation.Is_PointWalkableExact(player.fPositionX, player.fPositionZ, referenceY))
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"nonwalkable-ground");
	}

	sampled = navigation.Sample_Position(player.fPositionX, player.fPositionZ, ground, referenceY);

	if (!sampled)
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"ground-sample-failed");
	}

	if (!std::isfinite(ground.x) || !std::isfinite(ground.y) || !std::isfinite(ground.z) ||
		!std::isfinite(ground.y + 5.f))
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"nonfinite-ground");
	}

	// 판단 1. 공중에 띄운 대상의 현재 Y는 궤적을 따라가므로 발사 전에 서 있던 바닥을
	// 기준으로 삼는다. 일반 대상과 부유 대상은 기존 현재 Y 검사와 허용 폭을 유지한다.
	if (std::abs(ground.y - referenceY) > 1.5f)
	{
		return Reject_BossPlayerBindGround(
			player,
			ground,
			status,
			activeBallistic,
			referenceY,
			sampled,
			"ground-height-mismatch");
	}

	return true;
}

// 호출 · CGameRoom::Apply_BossPatternStageActions(GameRoom_WorldEntities.cpp), CGameRoom::Apply_BossPatternStageTransition(GameRoom_WorldEntities.cpp)
bool CGameRoom::Stage_BossPatternStageActions(
	const SERVER_WORLD_ENTITY& boss,
	const CGameplayCatalog& catalog,
	const string& patternId,
	const string& actionId,
	const BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
	const uint32_t serverTick,
	SERVER_BOSS_COMBAT_STATE& stagedCombat,
	uint8_t& stagedGameplayPhase,
	SERVER_COMBAT_OBJECT_TRANSACTION& combatObjectTransaction,
	const uint32_t spawnWaveOrdinal,
	const bool scheduledSpawnWave)
{
	// 판단 1. 실행할 패턴이나 행동 ID가 없는 전환에는 준비할 단계 행동도 없다. 장부를 건드리지 않고 성공으로 마친다.
	if (patternId.empty() || actionId.empty())
	{
		return true;
	}

	const auto* patterns = catalog.Find_BossPatterns(boss.strEncounterId);

	if (nullptr == patterns)
	{
		m_strStatus = "Boss stage action encounter is missing";
		return false;
	}

	const auto pattern =
		ranges::find(patterns->begin(), patterns->end(), patternId, &BOSS_PATTERN_DEFINITION::strPatternId);

	if (patterns->end() == pattern)
	{
		m_strStatus = "Boss stage action pattern is missing: " + patternId;
		return false;
	}

	const auto stage = ranges::find(
		pattern->Stages.begin(),
		pattern->Stages.end(),
		actionId,
		&BOSS_PATTERN_STAGE_DEFINITION::strActionId);

	if (pattern->Stages.end() == stage)
	{
		m_strStatus = "Boss stage action owner is missing: " + actionId;
		return false;
	}

	// 판단 2. 이륙 전에 앵커로 이동하는 첫 단계에서만 착지점의 보행 가능 여부를 미리 확인한다. 이동 시작 후에야 앵커가 맵 밖임을 발견하지 않게 한다.
	if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger && stage == pattern->Stages.begin() &&
		pattern->Motion.bMoveToAnchorBeforeTakeoff)
	{
		SERVER_NAV_POINT anchor{};

		if (!m_ServerNavigation.Is_PointWalkableExact(pattern->Motion.fLandingX, pattern->Motion.fLandingZ) ||
			!m_ServerNavigation.Sample_Position(pattern->Motion.fLandingX, pattern->Motion.fLandingZ, anchor) ||
			std::fabs(anchor.y - pattern->Motion.fLandingY) > 1.5f)
		{
			m_strStatus = "Pre-takeoff arena anchor is not on the live arena deck";
			return false;
		}
	}

	const BOSS_PATTERN_STAGE_ACTION* scheduledVolleyClock = nullptr;

	// 판단 3. 첫 단계에 진입하기 전에 연사가 그 단계의 지속시간 안에 모두 발생할 수 있는지 확인한다.
	for (const BOSS_PATTERN_STAGE_ACTION& action : stage->Actions)
	{
		if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != action.eTrigger ||
			BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY != action.eKind)
		{
			continue;
		}

		const uint64_t lastSpawnOffsetMs =
			static_cast<uint64_t>(action.Volley.iFirstSpawnOffsetMs) +
			static_cast<uint64_t>(0u == action.Volley.iSpawnCount ? 0u : action.Volley.iSpawnCount - 1u) *
				action.Volley.iSpawnIntervalMs;

		// 판단 3-1. 첫 발을 낼 수 없거나 마지막 발이 단계 종료에 걸치면 정상적인 연사 일정이 아니다. 예약을 만들기 전에 거절한다.
		if (0u == action.Volley.iSpawnCount || lastSpawnOffsetMs >= stage->iDurationMs)
		{
			m_strStatus = "Boss scheduled volley leaves its stage clock";
			return false;
		}

		if (0u == action.Volley.iFirstSpawnOffsetMs && action.Volley.iSpawnCount <= 1u)
		{
			continue;
		}

		if (nullptr != scheduledVolleyClock &&
			(scheduledVolleyClock->Volley.iFirstSpawnOffsetMs != action.Volley.iFirstSpawnOffsetMs ||
			 scheduledVolleyClock->Volley.iSpawnCount != action.Volley.iSpawnCount ||
			 scheduledVolleyClock->Volley.iSpawnIntervalMs != action.Volley.iSpawnIntervalMs))
		{
			m_strStatus = "Boss scheduled volleys do not share one clock";
			return false;
		}

		scheduledVolleyClock = &action;
	}

	for (const BOSS_PATTERN_STAGE_ACTION& action : stage->Actions)
	{
		if (action.eTrigger != trigger)
		{
			continue;
		}

		const bool isTypedVolley = BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY == action.eKind;
		const bool isScheduledVolley =
			isTypedVolley && (0u != action.Volley.iFirstSpawnOffsetMs || action.Volley.iSpawnCount > 1u);

		if (scheduledSpawnWave && (!isScheduledVolley || BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != trigger ||
								   spawnWaveOrdinal >= action.Volley.iSpawnCount))
		{
			continue;
		}

		if (!scheduledSpawnWave && isTypedVolley && BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger &&
			0u != action.Volley.iFirstSpawnOffsetMs)
		{
			continue;
		}

		if (0u != action.iDurationMs && BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS != action.eKind &&
			BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_BIND != action.eKind &&
			BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE != action.eKind)
		{
			m_strStatus = "Unsupported boss stage action: " + action.strTargetId;
			return false;
		}

		switch (action.eKind)
		{
		case BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG:
		{
			if (action.iValue > 1u)
			{
				m_strStatus = "Boss flag stage action value is invalid: " + action.strTargetId;
				return false;
			}

			SERVER_BOSS_COMBAT_FLAG flag{};

			if ("boss.flag.groggy" == action.strTargetId)
			{
				flag = SERVER_BOSS_COMBAT_FLAG::GROGGY;
			}
			else if ("boss.flag.invulnerable" == action.strTargetId)
			{
				flag = SERVER_BOSS_COMBAT_FLAG::INVULNERABLE;
			}
			else if ("boss.flag.counterable" == action.strTargetId)
			{
				flag = SERVER_BOSS_COMBAT_FLAG::COUNTERABLE;
			}
			else
			{
				m_strStatus = "Unknown boss flag stage action: " + action.strTargetId;
				return false;
			}

			(void)CBossCombatRuntime::Set_Flag(stagedCombat, flag, 0u != action.iValue);
			break;
		}
		case BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE:
			if ("boss.gauge.stagger" != action.strTargetId)
			{
				m_strStatus = "Unknown boss stagger gauge target: " + action.strTargetId;
				return false;
			}
			(void)CBossCombatRuntime::Set_StaggerGauge(
				stagedCombat,
				action.iValue && Uses_RaidStaggerPolicy(boss) && m_GameplayCatalog.Active().Get_RaidStaggerMaximum()
					? m_GameplayCatalog.Active().Get_RaidStaggerMaximum()
					: action.iValue);
			break;
		case BOSS_PATTERN_STAGE_ACTION_KIND::SET_SHIELD:
			if ("boss.gauge.shield" != action.strTargetId)
			{
				m_strStatus = "Unknown boss shield gauge target: " + action.strTargetId;
				return false;
			}
			(void)CBossCombatRuntime::Set_Shield(stagedCombat, action.iValue);
			break;
		case BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_BIND:
		{
			const bool entering = BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger;

			if ("player.status.bind" != action.strTargetId ||
				(entering ? (5000u != action.iValue || action.iDurationMs < 100u || action.iDurationMs > 120000u)
						  : (0u != action.iValue || 0u != action.iDurationMs)))
			{
				m_strStatus = "Boss player-bind stage action is invalid";
				return false;
			}

			if (!entering)
			{
				break;
			}

			auto target = m_Players.begin();

			for (; target != m_Players.end(); ++target)
			{
				const auto& entry = *target;

				if (entry.second.iNetEntityId == boss.iPatternTargetEntityId)
				{
					break;
				}
			}

			if (m_Players.end() == target || INVALID_NET_ENTITY_ID == boss.iPatternTargetEntityId ||
				0u == target->second.iCurrentHp || !target->second.isCombatReady || target->second.Is_Guide() ||
				target->second.bPatternBound || PLAYER_ACTION_STATE::DEAD == target->second.eAction ||
				PLAYER_ACTION_STATE::FALLING == target->second.eAction ||
				PLAYER_ACTION_STATE::GRABBED == target->second.eAction)
			{
				m_strStatus = "Boss player-bind target is not an admitted alive target";
				return false;
			}

			SERVER_NAV_POINT ground{};

			if (!Resolve_BossPlayerBindGround(target->second, m_ServerNavigation, ground, m_strStatus))
			{
				return false;
			}

			break;
		}
		case BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE:
		{
			if ("player.status.silence" != action.strTargetId || BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != trigger ||
				1u != action.iValue || action.iDurationMs < stage->iDurationMs || action.iDurationMs < 100u ||
				action.iDurationMs > 120000u)
			{
				m_strStatus = "Boss player-silence stage action is invalid";
				return false;
			}

			break;
		}
		case BOSS_PATTERN_STAGE_ACTION_KIND::SET_GAMEPLAY_PHASE:
		{
			const BOSS_RUNTIME_PROFILE* profile = catalog.Find_Boss(boss.strArchetypeId);
			const bool isValtan = "BOSS_VALTAN" == boss.strArchetypeId && "ENCOUNTER_VALTAN" == boss.strEncounterId;

			if (nullptr == profile || BOSS_PHASE_POLICY_KIND::AUTHORED_PATTERN_EVENT != profile->PhasePolicy.eKind ||
				"boss.phase.gameplay" != action.strTargetId || action.iValue < 2u || action.iValue > 3u ||
				(isValtan && BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger &&
				 !(("VALTAN_ARENA_BREAK_109" == patternId && "valtan.mechanic.arena-break-109.impact" == actionId &&
					2u == action.iValue) ||
				   ("VALTAN_GHOST_RESPAWN_AUDITION" == patternId && "valtan.sequence.respawn.step-01" == actionId &&
					3u == action.iValue))) ||
				(isValtan && BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != trigger) ||
				action.iValue < stagedGameplayPhase)
			{
				m_strStatus = "Boss gameplay phase stage action is invalid";
				return false;
			}

			SERVER_WORLD_ENTITY stagedPhaseBoss{};
			stagedPhaseBoss.iPhase = stagedGameplayPhase;
			stagedPhaseBoss.BossCombat = stagedCombat;
			(void)CBossCombatRuntime::Set_GameplayPhase(stagedPhaseBoss, static_cast<uint8_t>(action.iValue));
			stagedGameplayPhase = stagedPhaseBoss.iPhase;
			stagedCombat = std::move(stagedPhaseBoss.BossCombat);
			break;
		}
		case BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT:
		case BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY:
		{
			const bool isTypedVolley = BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY == action.eKind;
			const BOSS_COMBAT_OBJECT_DEFINITION* definition = catalog.Find_BossCombatObject(action.strTargetId);

			if (nullptr == definition || definition->strEncounterId != boss.strEncounterId ||
				definition->strOwnerPatternId != patternId || definition->strOwnerStageActionId != actionId)
			{
				m_strStatus = "Boss combat object owner is invalid: " + action.strTargetId;
				return false;
			}

			const bool perAlivePlayerVolley =
				isTypedVolley && BOSS_COMBAT_OBJECT_VOLLEY_POLICY::PER_ALIVE_PLAYER == action.Volley.ePolicy;
			const bool bossRelativeVolley =
				isTypedVolley && BOSS_COMBAT_OBJECT_VOLLEY_POLICY::BOSS_RELATIVE == action.Volley.ePolicy;
			const bool arenaCenterVolley =
				isTypedVolley && BOSS_COMBAT_OBJECT_VOLLEY_POLICY::ARENA_CENTER == action.Volley.ePolicy;
			const bool navIndependentPortalVolley =
				"BOSS_VALTAN" == boss.strArchetypeId && bossRelativeVolley && "VALTAN_GHOST_PORTAL_ONCE" == patternId &&
				"valtan.ghost.portal-once.active" == actionId &&
				"combatobject.valtan.ghost.portal-charge" == definition->strCombatObjectArchetypeId;

			if (isTypedVolley &&
				((!perAlivePlayerVolley && !bossRelativeVolley && !arenaCenterVolley) ||
				 (perAlivePlayerVolley &&
				  BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER != definition->eOriginPolicy) ||
				 ((bossRelativeVolley || arenaCenterVolley) &&
				  BOSS_COMBAT_OBJECT_ORIGIN_POLICY::BOSS_POSITION != definition->eOriginPolicy) ||
				 action.Volley.iSpawnCount < 1u || spawnWaveOrdinal >= action.Volley.iSpawnCount ||
				 action.Volley.iMaximumTotalObjects > 64u))
			{
				m_strStatus = "Boss combat object volley policy is invalid: " + action.strTargetId;
				return false;
			}

			SERVER_COMBAT_OBJECT_LOCKED_TARGET lockedTarget{};
			const SERVER_COMBAT_OBJECT_LOCKED_TARGET* resolvedLockedTarget = nullptr;

			if (BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_UNTIL_FIRST_PULSE == definition->eOriginPolicy)
			{
				for (const auto& [playerId, player] : m_Players)
				{
					(void)playerId;

					// 판단 4. 현재 패턴의 표적 개체와 일치해야 플레이어 유효성을 검사할 대상이 된다. 같은 방의 다른 사람에게 표적 지정 동작이 적용되지 않게 한다.
					if (player.iNetEntityId == boss.iPatternTargetEntityId)
					{
						if (player.Is_Human() && 0u != player.iCurrentHp && player.isCombatReady &&
							LostArk::Shared::PLAYER_ACTION_STATE::DEAD != player.eAction &&
							LostArk::Shared::PLAYER_ACTION_STATE::FALLING != player.eAction)
						{
							lockedTarget.iNetEntityId = player.iNetEntityId;
							lockedTarget.fPositionX = player.fPositionX;
							lockedTarget.fPositionY = player.fPositionY;
							lockedTarget.fPositionZ = player.fPositionZ;
							resolvedLockedTarget = &lockedTarget;
						}

						break;
					}
				}

				if (nullptr == resolvedLockedTarget && boss.bHasPatternTargetLastPosition &&
					LostArk::Shared::INVALID_NET_ENTITY_ID != boss.iPatternTargetEntityId)
				{
					lockedTarget.iNetEntityId = boss.iPatternTargetEntityId;
					lockedTarget.fPositionX = boss.fPatternTargetLastPositionX;
					lockedTarget.fPositionY = boss.fPatternTargetLastPositionY;
					lockedTarget.fPositionZ = boss.fPatternTargetLastPositionZ;
					resolvedLockedTarget = &lockedTarget;
				}

				/* 유효 대상을 한 번도 얻지 못한 패턴은 객체를 생성하지 않고 스테이지에
				진입한다. 이미 고정했던 대상이 사라지면 저장한 마지막 자세를 사용한다. */
				if (nullptr == resolvedLockedTarget)
				{
					break;
				}
			}

			if (bossRelativeVolley || arenaCenterVolley)
			{
				const uint32_t count = action.Volley.iCountPerResolvedTarget;

				/* ARENA_CENTER는 보스 생성 배치에 저작된 아레나 중심과 월드 기준
				   각도를 쓴다. BOSS_RELATIVE는 현재 보스의 위치와 yaw를 따른다.
				   Stage_BossCombatObject도 같은 원점을 사용한다. */
				const float volleyOriginX = arenaCenterVolley ? boss.fSpawnPositionX : boss.fPositionX;
				const float volleyOriginZ = arenaCenterVolley ? boss.fSpawnPositionZ : boss.fPositionZ;
				const float volleyYawBasisDegrees = arenaCenterVolley ? 0.f : boss.fYawDegrees;

				/* 네 바위 연출은 가장자리에서 방사형으로 펼쳐질 때 경계를
				   넘을 수 있다. 부위 파괴는 돌진 벽에서 시작하고
				   Six Pizza와 Struggling은 중심 기준의
				   모서리 배치를 유지한다. 지정한 소유 패턴 ID의 피해 목록이
				   비어 있을 때만 예외를 허용한다. 적중 판정을 추가하면
				   내비게이션 검사를 다시 적용한다. */
				const bool visualCardinalRocksMayStartOffNavigation =
					BOSS_COMBAT_OBJECT_KIND::FIXED_AREA == definition->eKind &&
					BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NONE == definition->eDirectionPolicy &&
					definition->Hits.empty() && !definition->PresentationPulses.empty() &&
					(("combatobject.valtan.ground-roar.rock" == definition->strCombatObjectArchetypeId &&
					  "VALTAN_GROUND_ROAR" == patternId && "valtan.sequence.sequence.400440.0.step-01" == actionId) ||
					 ("combatobject.valtan.part-break.rock" == definition->strCombatObjectArchetypeId &&
					  "VALTAN_PART_BREAK" == patternId && "valtan.reaction.part-break.recovery" == actionId) ||
					 ("combatobject.valtan.six-pizza.rock-pillar" == definition->strCombatObjectArchetypeId &&
					  "VALTAN_SIX_PIZZA_106" == patternId &&
					  "valtan.sequence.center-six-pizza-charge.step-01" == actionId) ||
					 ("combatobject.valtan.struggling.rock-pillar" == definition->strCombatObjectArchetypeId &&
					  "VALTAN_STRUGGLING" == patternId &&
					  "valtan.sequence.warp-jump-four-hand-twohand-roar-roar-dead.step-04" == actionId)) &&
					4u == count;

				/* 유령 포털에서 질주하는 액터는 보행 경로 대신 저작된 월드
				변환을 따른다. 표현 전용 바위와 달리 실제 피격을 소유할 수
				있으며, 저작된 꼭짓점이 내비게이션 없는 곳을 지나도 유효하다. */
				const bool authoredVolleyMayStartOffNavigation =
					visualCardinalRocksMayStartOffNavigation || navIndependentPortalVolley;
				const bool damagingCoverVolleyMayProject =
					BOSS_COMBAT_OBJECT_KIND::FIXED_AREA == definition->eKind &&
					BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NONE == definition->eDirectionPolicy &&
					definition->fCoverRadiusM > 0.f && !definition->Hits.empty();

				if (count < 2u || count > 8u || action.iValue != count ||
					BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL != action.Volley.eLayout || action.Volley.fRadiusM <= 0.f ||
					action.Volley.bAllowOverlap || 1u != action.Volley.iSpawnCount ||
					0u != action.Volley.iArenaRandomCount ||
					(!navIndependentPortalVolley && !m_ServerNavigation.Is_Loaded()))
				{
					m_strStatus = "Boss-relative combat object volley is invalid";
					return false;
				}

				array<pair<float, float>, 8u> points{};
				array<SERVER_NAV_POINT, 8u> resolvedPoints{};
				bool skipVolley = false;

				for (uint32_t ordinal = 0u; ordinal < count; ++ordinal)
				{
					const float degrees = volleyYawBasisDegrees + action.Volley.fStartAngleDegrees +
										  action.Volley.fAngleStepDegrees * static_cast<float>(ordinal);
					const float radians = degrees * DEGREES_TO_RADIANS;
					const float x = volleyOriginX + std::sin(radians) * action.Volley.fRadiusM;
					const float z = volleyOriginZ + std::cos(radians) * action.Volley.fRadiusM;
					SERVER_NAV_POINT resolvedPoint{x, arenaCenterVolley ? boss.fSpawnPositionY : boss.fPositionY, z};

					if (std::isfinite(x) && std::isfinite(z) && damagingCoverVolleyMayProject &&
						!m_ServerNavigation.Is_PointWalkableExact(x, z))
					{
						SERVER_NAV_POINT projected{};
						const bool hasProjection = m_ServerNavigation.Project_PointOnSameLevel(x, z, projected);
						float projectionDistance = hasProjection ? std::hypot(projected.x - x, projected.z - z)
																 : (numeric_limits<float>::max)();
						constexpr float MAX_COVER_PROJECTION_METERS = 2.f;

						/* Project_PointOnSameLevel은 통행
						   가능한 셀의 중심을 반환한다. 중심이 저작 한도인
						   2m를 조금 넘으면 같은 셀 안에서 원본 지점 쪽으로
						   이동해 실제 변위를 2m로 맞춘다. 더 먼 셀을
						   허용하지 않고 셀 중심 양자화 오차만 보정한다. */
						if (hasProjection && projectionDistance > MAX_COVER_PROJECTION_METERS)
						{
							const float ratio = MAX_COVER_PROJECTION_METERS / projectionDistance;
							const float boundedX = x + (projected.x - x) * ratio;
							const float boundedZ = z + (projected.z - z) * ratio;

							if (m_ServerNavigation.Is_PointWalkableExact(boundedX, boundedZ))
							{
								projected.x = boundedX;
								projected.z = boundedZ;
								projectionDistance = MAX_COVER_PROJECTION_METERS;
							}
						}

						// 판단 5. 엄폐 공격의 투영 위치가 없거나 원래 지점에서 2m 넘게 벗어나면 해당 발사를 거절한다. 먼 보행면에 임의로 판정 중심을 옮기지 않는다.
						if (!hasProjection || projectionDistance > 2.f)
						{
							m_strStatus =
								"Damaging cover volley has no nearby navigation projection: patternId=" + patternId +
								" actionId=" + actionId + " combatObject=" + definition->strCombatObjectArchetypeId +
								" ordinal=" + std::to_string(ordinal) + " authoredX=" + std::to_string(x) +
								" authoredZ=" + std::to_string(z) + " projectedX=" + std::to_string(projected.x) +
								" projectedZ=" + std::to_string(projected.z) +
								" projectionDistance=" + std::to_string(projectionDistance);
							std::cerr << "[DamagingCoverVolleySkipped] " << m_strStatus << '\n';
							skipVolley = true;
							break;
						}

						resolvedPoint = projected;
					}

					if (!std::isfinite(resolvedPoint.x) || !std::isfinite(resolvedPoint.y) ||
						!std::isfinite(resolvedPoint.z) ||
						(!authoredVolleyMayStartOffNavigation &&
						 !m_ServerNavigation.Is_PointWalkableExact(resolvedPoint.x, resolvedPoint.z)))
					{
						m_strStatus =
							"Boss-relative combat object leaves navigable arena: patternId=" + patternId +
							" actionId=" + actionId + " combatObject=" + definition->strCombatObjectArchetypeId +
							" ordinal=" + std::to_string(ordinal) + " bossX=" + std::to_string(boss.fPositionX) +
							" bossZ=" + std::to_string(boss.fPositionZ) + " spawnX=" + std::to_string(x) +
							" spawnZ=" + std::to_string(z);

						/* 피격 없이 시각적 파동만 내는 객체에는
						   피해·내비게이션 권한이 없다. 그 생성점이 아직
						   서 있는 벽 안에 있으면 이번 차수만 생성하지
						   않고 m_strStatus와 서버 로그에
						   원인을 남긴다. 차수는 증가시켜 매 틱 재시도하거나
						   방 전체가 실패해 연결이 닫히지 않게
						   한다. 피격이 하나라도 정의된 경우에는 기존의
						   방 실패 처리를 유지한다. */
						if (std::isfinite(resolvedPoint.x) && std::isfinite(resolvedPoint.z) &&
							definition->Hits.empty() && !definition->PresentationPulses.empty())
						{
							std::cerr << "[PresentationVolleySkipped] " << m_strStatus << '\n';
							skipVolley = true;
							break;
						}

						return false;
					}

					for (uint32_t existingOrdinal = 0u; existingOrdinal < ordinal; ++existingOrdinal)
					{
						const auto& [existingX, existingZ] = points[existingOrdinal];
						const float deltaX = resolvedPoint.x - existingX;
						const float deltaZ = resolvedPoint.z - existingZ;

						if (deltaX * deltaX + deltaZ * deltaZ <= VOLLEY_SPACING_EPSILON)
						{
							m_strStatus = "Boss-relative combat object positions overlap";
							return false;
						}
					}

					points[ordinal] = {resolvedPoint.x, resolvedPoint.z};
					resolvedPoints[ordinal] = resolvedPoint;
				}

				if (skipVolley)
				{
					break;
				}

				const size_t firstStagedObject = combatObjectTransaction.Objects.size();
				const size_t firstStagedSpawn = combatObjectTransaction.Spawned.size();

				if (!m_CombatObjectRuntime.Stage_BossCombatObject(
						combatObjectTransaction,
						boss,
						nullptr,
						*definition,
						&action.Volley,
						catalog,
						count,
						serverTick,
						m_strStatus))
				{
					return false;
				}

				if (combatObjectTransaction.Objects.size() != firstStagedObject + count ||
					combatObjectTransaction.Spawned.size() != firstStagedSpawn + count)
				{
					m_strStatus = "Boss-relative combat object staging count is invalid";
					return false;
				}

				for (uint32_t ordinal = 0u; ordinal < count; ++ordinal)
				{
					SERVER_COMBAT_OBJECT& staged = combatObjectTransaction.Objects[firstStagedObject + ordinal];
					staged.LiveState.CurrentPose.fPositionX = resolvedPoints[ordinal].x;
					staged.LiveState.CurrentPose.fPositionY = resolvedPoints[ordinal].y;
					staged.LiveState.CurrentPose.fPositionZ = resolvedPoints[ordinal].z;
					staged.LiveState.PreviousPose = staged.LiveState.CurrentPose;
					auto& spawned = combatObjectTransaction.Spawned[firstStagedSpawn + ordinal];
					spawned.fPositionX = resolvedPoints[ordinal].x;
					spawned.fPositionY = resolvedPoints[ordinal].y;
					spawned.fPositionZ = resolvedPoints[ordinal].z;
				}

				break;
			}

			if (BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER == definition->eOriginPolicy)
			{
				if (!isTypedVolley && action.iValue > 1u)
				{
					m_strStatus = "Multi-object per-player spawn requires typed volley layout";
					return false;
				}

				/* 이 전환 시점에 살아 있는 플레이어마다 그때 서
				있던 위치에 객체 하나를 고정한다. 모두 같은 트랜잭션으로
				준비하므로 하나라도 실패하면 일괄 취소한다. */
				vector<const SERVER_PLAYER*> aliveTargets;

				for (const auto& [volleyPlayerId, volleyPlayer] : m_Players)
				{
					(void)volleyPlayerId;

					if (0u == volleyPlayer.iCurrentHp || !volleyPlayer.isCombatReady || volleyPlayer.Is_Guide() ||
						LostArk::Shared::PLAYER_ACTION_STATE::DEAD == volleyPlayer.eAction ||
						LostArk::Shared::PLAYER_ACTION_STATE::FALLING == volleyPlayer.eAction)
					{
						continue;
					}

					aliveTargets.push_back(&volleyPlayer);
				}

				const uint32_t countPerTarget = isTypedVolley ? action.Volley.iCountPerResolvedTarget : action.iValue;

				if (0u == countPerTarget || countPerTarget > 8u || (isTypedVolley && action.iValue != countPerTarget))
				{
					m_strStatus = "Boss combat object volley count is out of range";
					return false;
				}

				const uint32_t maximumTotal = isTypedVolley ? action.Volley.iMaximumTotalObjects : 32u;
				const uint64_t requestedTotal = static_cast<uint64_t>(aliveTargets.size()) * countPerTarget +
												(isTypedVolley ? action.Volley.iArenaRandomCount : 0u);

				if (maximumTotal < countPerTarget || requestedTotal > maximumTotal || requestedTotal > 64u)
				{
					m_strStatus = "Boss combat object volley total is out of range";
					return false;
				}

				/* 움직이지 않는 단일 영역은 플레이어가 실제로 선 바닥에
				놓는다. 충돌 보정 후 서 있는 셀이 경로 탐색에서는 막혀
				있어도 위험 영역을 놓을 바닥으로는 유효하다. 방사형
				배치와 이동 객체는 정확한 보행 가능 여부를 계속 검사한다. */
				const bool groundAtPlayerSurface =
					isTypedVolley && BOSS_COMBAT_OBJECT_LAYOUT_KIND::SINGLE == action.Volley.eLayout &&
					1u == countPerTarget && BOSS_COMBAT_OBJECT_KIND::FIXED_AREA == definition->eKind &&
					0.f == definition->fOffsetForwardM && 0.f == definition->fOffsetRightM &&
					0.f == definition->fSpeedMps && 0.f == definition->fMaximumDistanceM;
				map<NET_ENTITY_ID, SERVER_NAV_POINT> targetSurfaces;

				// CGameRoom::Stage_BossPatternStageActions에서 연속 타격 판정을 배치할 월드 평면의 XZ 한 점이다. 같은 실행에서 처리할 지점들을 위치 쌍으로 유지한다.
				struct VOLLEY_POINT final
				{
					float fX = 0.f;
					float fZ = 0.f;
				};

				vector<VOLLEY_POINT> resolvedPoints;
				resolvedPoints.reserve(static_cast<size_t>(requestedTotal));

				if (isTypedVolley && !m_ServerNavigation.Is_Loaded())
				{
					m_strStatus = "Boss combat object volley navigation is unavailable";
					return false;
				}

				if (isTypedVolley)
				{
					for (const SERVER_PLAYER* volleyPlayer : aliveTargets)
					{
						const size_t targetPointBegin = resolvedPoints.size();

						for (uint32_t ordinal = 0u; ordinal < countPerTarget; ++ordinal)
						{
							float x = volleyPlayer->fPositionX;
							float z = volleyPlayer->fPositionZ;

							if (BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL == action.Volley.eLayout)
							{
								const float degrees = action.Volley.fStartAngleDegrees +
													  action.Volley.fAngleStepDegrees * static_cast<float>(ordinal);
								const float radians = degrees * DEGREES_TO_RADIANS;
								x += std::sin(radians) * action.Volley.fRadiusM;
								z += std::cos(radians) * action.Volley.fRadiusM;
							}

							SERVER_NAV_POINT surface{};
							const bool supported = groundAtPlayerSurface
													   ? (m_ServerNavigation.Sample_SurfacePosition(x, z, surface) &&
														  std::isfinite(surface.y))
													   : m_ServerNavigation.Is_PointWalkableExact(x, z);

							if (!std::isfinite(x) || !std::isfinite(z) || !supported)
							{
								m_strStatus = "Boss combat object volley leaves navigable arena";
								return false;
							}

							if (groundAtPlayerSurface)
							{
								targetSurfaces.emplace(volleyPlayer->iNetEntityId, surface);
							}

							resolvedPoints.push_back({x, z});
						}

						/* 배치는 선택한 대상 하나에 속한다. 플레이어끼리는
						겹칠 수 있으므로 같은 대상 주위에 배정된 순번끼리만 겹침을
						검사한다. */
						if (!action.Volley.bAllowOverlap)
						{
							const float minimumSpacing = Resolve_VolleyMinimumSpacing(*definition);
							const float minimumSpacingSquared = minimumSpacing * minimumSpacing;

							for (size_t left = targetPointBegin; left < resolvedPoints.size(); ++left)
							{
								for (size_t right = left + 1u; right < resolvedPoints.size(); ++right)
								{
									const float deltaX = resolvedPoints[left].fX - resolvedPoints[right].fX;
									const float deltaZ = resolvedPoints[left].fZ - resolvedPoints[right].fZ;

									if (deltaX * deltaX + deltaZ * deltaZ + VOLLEY_SPACING_EPSILON <
										minimumSpacingSquared)
									{
										m_strStatus = "Boss combat object volley spacing is invalid";
										return false;
									}
								}
							}
						}
					}
				}

				vector<SERVER_COMBAT_OBJECT_LOCKED_TARGET> arenaOrigins;

				if (isTypedVolley &&
					!Resolve_ArenaRandomVolleyOrigins(boss, action, *definition, spawnWaveOrdinal, arenaOrigins))
				{
					return false;
				}

				for (const SERVER_PLAYER* volleyPlayer : aliveTargets)
				{
					SERVER_COMBAT_OBJECT_LOCKED_TARGET volleyTarget{};
					volleyTarget.iNetEntityId = volleyPlayer->iNetEntityId;
					volleyTarget.fPositionX = volleyPlayer->fPositionX;
					volleyTarget.fPositionY = groundAtPlayerSurface ? targetSurfaces.at(volleyPlayer->iNetEntityId).y
																	: volleyPlayer->fPositionY;
					volleyTarget.fPositionZ = volleyPlayer->fPositionZ;
					volleyTarget.bTrackUntilFirstPulse = false;

					if (!m_CombatObjectRuntime.Stage_BossCombatObject(
							combatObjectTransaction,
							boss,
							&volleyTarget,
							*definition,
							isTypedVolley ? &action.Volley : nullptr,
							catalog,
							countPerTarget,
							serverTick,
							m_strStatus))
					{
						return false;
					}
				}

				for (const SERVER_COMBAT_OBJECT_LOCKED_TARGET& arenaOrigin : arenaOrigins)
				{
					if (!m_CombatObjectRuntime.Stage_BossCombatObject(
							combatObjectTransaction,
							boss,
							&arenaOrigin,
							*definition,
							nullptr,
							catalog,
							1u,
							serverTick,
							m_strStatus))
					{
						return false;
					}
				}

				/* 대상이 없는 아레나에서는 보스 위치를 대체값으로 사용하지 않고
				대상용 객체 생성을 생략한다. 저작된 아레나 추가 배치는 플레이어 수와
				별도로 처리한다. */
				break;
			}

			if (!m_CombatObjectRuntime.Stage_BossCombatObject(
					combatObjectTransaction,
					boss,
					resolvedLockedTarget,
					*definition,
					nullptr,
					catalog,
					action.iValue,
					serverTick,
					m_strStatus))
			{
				return false;
			}

			break;
		}
		case BOSS_PATTERN_STAGE_ACTION_KIND::RETURN_TO_ARENA_CENTER:
		{
			SERVER_NAV_POINT center{};

			if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != trigger || "boss.arena.center" != action.strTargetId ||
				1u != action.iValue || !Resolve_ArenaCenter(boss, center))
			{
				return false;
			}

			break;
		}
		case BOSS_PATTERN_STAGE_ACTION_KIND::RETARGET_RANDOM_ALIVE:
			if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != trigger ||
				("boss.target.pattern" != action.strTargetId && "boss.target.nearest" != action.strTargetId) ||
				1u != action.iValue || 0u != action.iDurationMs ||
				BOSS_GRABBED_RELEASE_MODE::NONE != action.eReleaseMode || 0.f != action.fReleaseSpeedMps ||
				0.f != action.fReleaseYawOffsetDegrees)
			{
				m_strStatus = "Boss retarget stage action is invalid";
				return false;
			}
			break;
		case BOSS_PATTERN_STAGE_ACTION_KIND::SUPPRESS_INTER_STEP_PURSUIT:
			if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT != trigger ||
				"boss.sequence.inter-step-pursuit" != action.strTargetId || 0u != action.iValue ||
				0u != action.iDurationMs || "VALTAN_GHOST_DEATH_AUDITION" != patternId ||
				"valtan.sequence.dead.step-01" != actionId ||
				SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED != boss.PatternTerminalReceipt.eResult ||
				0u == boss.iPatternSequence || boss.PatternTerminalReceipt.iPatternSequence != boss.iPatternSequence)
			{
				m_strStatus = "Boss inter-step pursuit suppression edge is invalid";
				return false;
			}
			break;
		case BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS:
		case BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS:
		{
			map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER> stagedPlayers;
			vector<LostArk::Shared::DAMAGE_EVENT> stagedDamageEvents;

			if (!Prepare_GrabbedPlayerImpact(boss, catalog, action, serverTick, stagedPlayers, stagedDamageEvents))
			{
				return false;
			}

			break;
		}
		case BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS:
		{
			const bool hold = BOSS_GRABBED_RELEASE_MODE::HOLD == action.eReleaseMode &&
							  0.f == action.fReleaseSpeedMps && 0u == action.iDurationMs &&
							  0.f == action.fReleaseYawOffsetDegrees;
			const bool knockback = (BOSS_GRABBED_RELEASE_MODE::OPPOSITE_KNOCKBACK == action.eReleaseMode ||
									BOSS_GRABBED_RELEASE_MODE::ARENA_EJECTION == action.eReleaseMode) &&
								   action.fReleaseSpeedMps > 0.f && action.fReleaseSpeedMps <= 50.f &&
								   action.iDurationMs > 0u && action.iDurationMs <= 5000u &&
								   (BOSS_GRABBED_RELEASE_MODE::ARENA_EJECTION == action.eReleaseMode ||
									0.f == action.fReleaseYawOffsetDegrees);

			if ("boss.attachment.left-hand" != action.strTargetId || 0u != action.iValue ||
				!std::isfinite(action.fReleaseSpeedMps) || !std::isfinite(action.fReleaseYawOffsetDegrees) ||
				std::abs(action.fReleaseYawOffsetDegrees) > 180.f || (!hold && !knockback))
			{
				m_strStatus = "Boss grabbed-player release action is invalid";
				return false;
			}

			for (const auto& [playerId, player] : m_Players)
			{
				(void)playerId;

				if (player.iAttachmentOwnerNetEntityId != boss.iNetEntityId)
				{
					continue;
				}

				SERVER_PLAYER staged = player;
				const float distance =
					knockback ? action.fReleaseSpeedMps * (static_cast<float>(action.iDurationMs) / 1000.f) : 0.f;
				const bool prepared = BOSS_GRABBED_RELEASE_MODE::ARENA_EJECTION == action.eReleaseMode
										  ? Prepare_ArenaEjection(staged, boss, action, serverTick)
										  : Release_PlayerAttachment(
												staged,
												boss.iNetEntityId,
												distance,
												action.iDurationMs,
												false,
												0u,
												serverTick);

				if (!prepared)
				{
					m_strStatus = "Boss grabbed-player release target is invalid";
					return false;
				}
			}

			break;
		}
		default:
			m_strStatus = "Unsupported boss stage action kind";
			return false;
		}
	}

	return true;
}

bool CGameRoom::Matches_EligibleTargets(
	const SERVER_WORLD_ENTITY& boss, const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry)
{
	const auto& player = entry.second;

	return player.eAction == PLAYER_ACTION_STATE::GRABBED && player.iCurrentHp &&
		   player.iAttachmentOwnerNetEntityId == boss.iNetEntityId &&
		   player.eAttachmentSlot == PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND &&
		   player.iAttachmentPatternSequence == boss.iPatternSequence;
}

std::ptrdiff_t CGameRoom::Count_EligibleTargets(
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, const SERVER_WORLD_ENTITY& boss)
{
	std::ptrdiff_t count = 0;

	for (const auto& entry : entries)
	{
		if (Matches_EligibleTargets(boss, entry))
		{
			++count;
		}
	}

	return count;
}

// 호출 · CGameRoom::Commit_BossPatternPlayerStageActions, CGameRoom::Stage_BossPatternStageActions
bool CGameRoom::Prepare_GrabbedPlayerImpact(
	const SERVER_WORLD_ENTITY& boss,
	const CGameplayCatalog& catalog,
	const BOSS_PATTERN_STAGE_ACTION& action,
	const uint32_t serverTick,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& stagedPlayers,
	vector<LostArk::Shared::DAMAGE_EVENT>& stagedDamageEvents)
{
	stagedPlayers.clear();
	stagedDamageEvents.clear();

	const bool execution = BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS == action.eKind;
	const bool damage = BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS == action.eKind;

	if ((!execution && !damage) || 0u == serverTick || 0u == boss.iPatternSequence || 0u == boss.iCurrentHp ||
		SERVER_ENTITY_ACTION::DEAD == boss.eAction || BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != action.eTrigger ||
		0u != action.iValue || 0u != action.iDurationMs || BOSS_GRABBED_RELEASE_MODE::NONE != action.eReleaseMode ||
		0.f != action.fReleaseSpeedMps || 0.f != action.fReleaseYawOffsetDegrees ||
		(execution && "boss.attachment.left-hand" != action.strTargetId))
	{
		m_strStatus = "Grabbed-player impact action or owner is invalid";
		return false;
	}

	const SERVER_BOSS_GRAB_ROSTER roster = CValtanBrain::Classify_GrabbedPlayers(boss, m_Players);

	// 판단 1. 붙잡은 플레이어 전원을 대상으로 한 처형은 현재 명단의 분류도 전원 포획이어야 한다. 일부만 붙잡은 상태에서 처형으로 넘어가지 않는다.
	if (execution && SERVER_BOSS_GRAB_CLASSIFICATION::ALL != roster.eClassification)
	{
		m_strStatus = "Grab execution requires every living participant in this occurrence";
		return false;
	}

	const auto impactTargets = static_cast<size_t>(Count_EligibleTargets(m_Players, boss));

	if (m_TickDamageEvents.size() > MAX_DAMAGE_EVENTS || impactTargets > MAX_DAMAGE_EVENTS - m_TickDamageEvents.size())
	{
		m_strStatus = "Grabbed-player impact damage event capacity is exhausted";
		return false;
	}

	const BOSS_RUNTIME_PROFILE* bossProfile = catalog.Find_Boss(boss.strArchetypeId);
	const uint32_t rate = damage ? catalog.Find_DamageRatePercent(action.strTargetId) : 0u;

	if (damage && (nullptr == bossProfile || 0u == rate))
	{
		m_strStatus = "Grabbed-player impact damage definition is missing";
		return false;
	}

	const uint32_t rawDamage = damage ? CGameplayCatalog::Resolve_Damage(bossProfile->iAttackPower, rate) : 0u;

	for (const auto& [playerId, player] : m_Players)
	{
		if (PLAYER_ACTION_STATE::GRABBED != player.eAction || player.iAttachmentOwnerNetEntityId != boss.iNetEntityId ||
			PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND != player.eAttachmentSlot ||
			player.iAttachmentPatternSequence != boss.iPatternSequence || 0u == player.iCurrentHp)
		{
			continue;
		}

		const auto identity = m_PlayerIdByEntityId.find(player.iNetEntityId);
		const PLAYER_RUNTIME_PROFILE* profile = catalog.Find_Player(player.eCharacterClass);

		if (INVALID_NET_ENTITY_ID == player.iNetEntityId || m_PlayerIdByEntityId.end() == identity ||
			identity->second != playerId || player.iPlayerId != playerId || nullptr == profile ||
			!std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionY) ||
			!std::isfinite(player.fPositionZ) || !std::isfinite(player.fYawDegrees))
		{
			m_strStatus = "Grabbed-player impact target identity or transform is invalid";
			return false;
		}

		SERVER_PLAYER staged = player;
		const uint32_t amount =
			execution ? player.iCurrentHp
					  : (std::min)(player.iCurrentHp, CGameplayCatalog::Apply_Defense(rawDamage, profile->iDefense));

		staged.iCurrentHp -= amount;

		const bool valtanPalmSlam =
			damage && staged.iCurrentHp > 0u && boss.strArchetypeId == "BOSS_VALTAN" &&
			boss.strPatternStageId == "CATCH_SLAM" &&
			(boss.strPatternId == "VALTAN_TRASH" || boss.strPatternId == "VALTAN_TRASH_CATCH_SUCCESS" ||
			 boss.strPatternId == "VALTAN_TRASH_CATCH_IF");

		// 판단 2. 발탄 손바닥 찍기는 잡힌 플레이어를 해제하기 전에 실제 지면과 충돌을 고려한 착지점을 찾는다. 착지 표본이 없으면 공중 좌표로 찍기를 확정하지 않는다.
		if (valtanPalmSlam)
		{
			SERVER_NAV_POINT landing{};

			if (!Resolve_ValtanGrabSlamGround(
					player,
					boss,
					m_ServerNavigation,
					m_ServerCollisionSystem,
					landing,
					m_strStatus))
			{
				return false;
			}

			staged.fPositionX = landing.x;
			staged.fPositionY = landing.y;
			staged.fPositionZ = landing.z;
		}

		if (!Release_PlayerAttachment(staged, boss.iNetEntityId, 0.f, 0u, false, 0u, serverTick))
		{
			m_strStatus = "Grabbed-player impact detach could not be prepared";
			return false;
		}

		staged.iActionStartTick = 0u == staged.iCurrentHp ? serverTick : 0u;
		staged.Projectiles.clear();
		staged.iSpawnedProjectileMask = 0u;
		staged.iAppliedHitMask = 0u;
		staged.HitWindowTargets.clear();
		staged.hasAppliedSkillDamage = false;
		staged.fFallVelocityY = 0.f;
		staged.iFallDeathTick = 0u;
		stagedPlayers.emplace(playerId, std::move(staged));
		DAMAGE_EVENT event{};
		event.iTargetNetEntityId = player.iNetEntityId;
		event.iAmount = amount;
		event.fPositionX = stagedPlayers.at(playerId).fPositionX;
		event.fPositionY = stagedPlayers.at(playerId).fPositionY;
		event.fPositionZ = stagedPlayers.at(playerId).fPositionZ;
		event.isOutgoing = false;
		stagedDamageEvents.push_back(event);
	}

	if (stagedPlayers.size() != impactTargets)
	{
		m_strStatus = "Grabbed-player impact roster changed during preparation";
		return false;
	}

	return true;
}

size_t CGameRoom::Remove_PreviousTarget(vector<SERVER_PLAYER*>& entries, const SERVER_WORLD_ENTITY& boss)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& player = *it;

		// 판단 1. 바로 전 대상의 네트워크 번호를 가진 플레이어만 후보에서 빼고 나머지 순서를 유지한다. 대상 교대에서 동일 플레이어를 반복 선택하지 않게 한다.
		if (player->iNetEntityId == boss.iPatternTargetEntityId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

bool CGameRoom::Is_CloserToBoss(const SERVER_WORLD_ENTITY& boss, const SERVER_PLAYER* left, const SERVER_PLAYER* right)
{
	const float leftDx = left->fPositionX - boss.fPositionX;
	const float leftDz = left->fPositionZ - boss.fPositionZ;
	const float rightDx = right->fPositionX - boss.fPositionX;
	const float rightDz = right->fPositionZ - boss.fPositionZ;
	const float leftDistanceSquared = leftDx * leftDx + leftDz * leftDz;
	const float rightDistanceSquared = rightDx * rightDx + rightDz * rightDz;

	if (leftDistanceSquared != rightDistanceSquared)
	{
		return leftDistanceSquared < rightDistanceSquared;
	}

	return left->iNetEntityId < right->iNetEntityId;
}

auto CGameRoom::Find_ClosestToBoss(vector<SERVER_PLAYER*>& entries, const SERVER_WORLD_ENTITY& boss)
{
	auto best = entries.begin();

	for (auto it = best; it != entries.end(); ++it)
	{
		if (Is_CloserToBoss(boss, *it, *best))
		{
			best = it;
		}
	}

	return best;
}

// 주요 호출 · CGameRoom::Commit_BossPatternPlayerStageActions, CGameRoom::Commit_KoukuAlbionAirborne(GameRoom_KoukuMechanics.cpp)
LostArk::Server::SERVER_PLAYER* CGameRoom::Select_BossRandomAliveTarget(
	const SERVER_WORLD_ENTITY& boss, const string& actionId, const string& targetId, const uint32_t serverTick)
{
	vector<SERVER_PLAYER*> candidates;
	candidates.reserve(m_Players.size());

	for (auto& [playerId, player] : m_Players)
	{
		// 판단 1. 서버가 실제로 공격할 수 있는 생존 참가자만 무작위 후보가 된다. 가이드나 마리오에 분리된 참가자는 같은 대상 추첨을 받지 않는다.
		if (player.Is_Guide() || player.iCurrentHp == 0u || !player.isCombatReady || player.iMarioStage != 0u ||
			player.eAction == PLAYER_ACTION_STATE::GRABBED || player.eAction == PLAYER_ACTION_STATE::DEAD ||
			player.eAction == PLAYER_ACTION_STATE::FALLING)
		{
			continue;
		}

		candidates.push_back(&player);
	}

	if (candidates.empty())
	{
		return nullptr;
	}

	if ("boss.target.random.next" == targetId && candidates.size() > 1u)
	{
		Remove_PreviousTarget(candidates, boss);
	}

	if ("boss.target.nearest" == targetId)
	{
		return *Find_ClosestToBoss(candidates, boss);
	}

	const uint64_t seed = Mix_DeterministicRandom(
		Hash_StableId(actionId) ^ Hash_StableId(targetId) ^ (static_cast<uint64_t>(boss.iNetEntityId) << 32u) ^
		static_cast<uint64_t>(boss.iPatternSequence) ^ (static_cast<uint64_t>(serverTick) << 1u));

	return candidates[static_cast<size_t>(seed % candidates.size())];
}

// 주요 호출 · CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp), CGameRoom::Update_KoukuSaydonBoss(GameRoom_KoukuSimulation.cpp)
bool CGameRoom::Commit_BossPatternPlayerStageActions(
	SERVER_WORLD_ENTITY& boss,
	const CGameplayCatalog& catalog,
	const string& patternId,
	const string& actionId,
	const BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
	const uint32_t serverTick,
	const uint32_t spawnWaveOrdinal)
{
	// 판단 1. 후속 연사 회차는 플레이어 단계 행동을 다시 실행할 시점이 아니다. 첫 진입·이탈에서만 잡기나 이동 같은 상태를 변경한다.
	if (patternId.empty() || actionId.empty() || spawnWaveOrdinal > 0u)
	{
		return true;
	}

	const auto* patterns = catalog.Find_BossPatterns(boss.strEncounterId);

	if (nullptr == patterns)
	{
		return false;
	}

	const auto pattern =
		ranges::find(patterns->begin(), patterns->end(), patternId, &BOSS_PATTERN_DEFINITION::strPatternId);

	if (patterns->end() == pattern)
	{
		return false;
	}

	const auto stage = ranges::find(
		pattern->Stages.begin(),
		pattern->Stages.end(),
		actionId,
		&BOSS_PATTERN_STAGE_DEFINITION::strActionId);

	if (pattern->Stages.end() == stage)
	{
		return false;
	}

	// 판단 2. 현재 단계의 행동 중 이번 트리거와 맞는 것만 선택한다. 진입 시 호출로 이탈 시점의 플레이어 처리까지 앞당기지 않는다.
	for (const BOSS_PATTERN_STAGE_ACTION& action : stage->Actions)
	{
		if (action.eTrigger != trigger)
		{
			continue;
		}

		if (BOSS_PATTERN_STAGE_ACTION_KIND::SUPPRESS_INTER_STEP_PURSUIT == action.eKind)
		{
			if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT != trigger ||
				"boss.sequence.inter-step-pursuit" != action.strTargetId || 0u != action.iValue ||
				0u != action.iDurationMs || "VALTAN_GHOST_DEATH_AUDITION" != patternId ||
				"valtan.sequence.dead.step-01" != actionId ||
				SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED != boss.PatternTerminalReceipt.eResult ||
				boss.PatternTerminalReceipt.iPatternSequence != boss.iPatternSequence)
			{
				return false;
			}

			/* FinishPattern이 이미 순서 커서를 전진시키고 기본
			지연을 예약했다. 여기서는 그 지연만 소비한다. 디버그
			COMPLETED_HOLD와 패턴 흐름의 수명은 각각의 상태 기계가 관리한다. */
			boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
			continue;
		}

		if (BOSS_PATTERN_STAGE_ACTION_KIND::RETURN_TO_ARENA_CENTER == action.eKind)
		{
			SERVER_NAV_POINT center{};

			// 판단 2-1. 중앙 복귀 명령은 실제 경기장의 중심을 알아야 한다. 찾지 못했으면 기본 좌표로 플레이어 또는 보스를 보내지 않는다.
			if (!Resolve_ArenaCenter(boss, center))
			{
				return false;
			}

			boss.fPositionX = center.x;
			boss.fPositionY = center.y;
			boss.fPositionZ = center.z;
			boss.MovePath.clear();
			boss.PatternStageRootMotion.clear();
			boss.fPatternForcedMotionSpeed = 0.f;
			continue;
		}

		if (BOSS_PATTERN_STAGE_ACTION_KIND::RETARGET_RANDOM_ALIVE == action.eKind)
		{
			if (boss.Has_KoukuPresentationAim())
			{
				continue;
			}

			auto* target = Select_BossRandomAliveTarget(boss, actionId, action.strTargetId, serverTick);

			if (!target)
			{
				boss.iPatternTargetEntityId = INVALID_NET_ENTITY_ID;
				boss.bHasPatternTargetLastPosition = false;
				continue;
			}

			SERVER_PLAYER& selected = *target;
			boss.iTargetEntityId = selected.iNetEntityId;
			boss.iPatternTargetEntityId = selected.iNetEntityId;
			boss.bHasPatternTargetLastPosition = true;
			boss.fPatternTargetLastPositionX = selected.fPositionX;
			boss.fPatternTargetLastPositionY = selected.fPositionY;
			boss.fPatternTargetLastPositionZ = selected.fPositionZ;

			if (BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH != stage->Motion.eKind)
			{
				const float deltaX = selected.fPositionX - boss.fPositionX;
				const float deltaZ = selected.fPositionZ - boss.fPositionZ;

				if (deltaX * deltaX + deltaZ * deltaZ > 0.000001f)
				{
					boss.fYawDegrees = std::atan2(deltaX, deltaZ) * RADIANS_TO_DEGREES;

					// 2관문 두 몸체는 모델의 +X 방향으로 공격을 저작했고 yaw 기준축은 +Z를 본다.
					if (boss.strArchetypeId == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON" ||
						boss.strArchetypeId == "BOSS_KOUKUSAYDON_G2_KOUKU")
					{
						boss.fYawDegrees -= 90.f;
					}
				}
			}

			continue;
		}

		// 판단 2-2. 결박을 걸고 푸는 단계는 플레이어 사본에 변경을 준비한다. 대상과 결박 소유자를 먼저 확인해 다른 패턴의 상태를 건드리지 않는다.
		if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_BIND == action.eKind)
		{
			map<PLAYER_ID, SERVER_PLAYER> stagedPlayers;

			// 판단 2-2-1. 결박 진입은 지정 표적을 현재 룸에서 찾아야 한다. 이탈 시의 정리와 달리 새로 결박할 수 있는 살아 있는 플레이어를 확인한다.
			if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger)
			{
				auto target = m_Players.begin();

				for (; target != m_Players.end(); ++target)
				{
					const auto& entry = *target;

					if (entry.second.iNetEntityId == boss.iPatternTargetEntityId)
					{
						break;
					}
				}

				if (m_Players.end() == target)
				{
					return false;
				}

				SERVER_NAV_POINT ground{};

				if (!Resolve_BossPlayerBindGround(target->second, m_ServerNavigation, ground, m_strStatus))
				{
					return false;
				}

				SERVER_PLAYER staged = target->second;
				const float restoreX = ground.x;
				const float restoreY = ground.y;
				const float restoreZ = ground.z;
				const float restoreYaw = staged.fYawDegrees;
				const bool restoreCombatReady = staged.isCombatReady;

				Cancel_PlayerActionForPatternStatus(staged);
				staged.bPatternBound = true;
				staged.iPatternBindOwnerNetEntityId = boss.iNetEntityId;
				staged.iPatternBindSequence = boss.iPatternSequence;
				staged.iPatternBindEndTick = Add_ServerTicksSkippingReservedZero(
					0u == serverTick ? 1u : serverTick,
					DurationMillisecondsToServerTicks(action.iDurationMs));
				staged.fPatternBindRestoreX = restoreX;
				staged.fPatternBindRestoreY = restoreY;
				staged.fPatternBindRestoreZ = restoreZ;
				staged.fPatternBindRestoreYawDegrees = restoreYaw;
				staged.bPatternBindRestoreCombatReady = restoreCombatReady;
				staged.fPositionX = restoreX;
				staged.fPositionZ = restoreZ;
				staged.fPositionY = restoreY + static_cast<float>(action.iValue) / 1000.f;
				stagedPlayers.emplace(target->first, std::move(staged));
			}
			else
			{
				for (const auto& [playerId, player] : m_Players)
				{
					if (!player.bPatternBound || player.iPatternBindOwnerNetEntityId != boss.iNetEntityId ||
						player.iPatternBindSequence != boss.iPatternSequence)
					{
						continue;
					}

					SERVER_PLAYER staged = player;

					if (!Restore_PatternBoundPlayer(staged))
					{
						return false;
					}

					stagedPlayers.emplace(playerId, std::move(staged));
				}
			}

			for (auto& [playerId, staged] : stagedPlayers)
			{
				m_CombatObjectRuntime.Cancel_Source(staged.iNetEntityId);
				m_Players.at(playerId) = std::move(staged);
			}

			continue;
		}

		// 판단 2-3. 침묵은 적용 가능한 플레이어를 골라 지역 사본에서 상태를 바꾼다. 같은 단계의 여러 대상에 적용할 변경을 한데 모아 반영한다.
		if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE == action.eKind)
		{
			map<PLAYER_ID, SERVER_PLAYER> stagedPlayers;

			for (const auto& [playerId, player] : m_Players)
			{
				if (0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction)
				{
					continue;
				}

				SERVER_PLAYER staged = player;
				staged.iSilenceOwnerNetEntityId = boss.iNetEntityId;
				staged.iSilencePatternSequence = boss.iPatternSequence;
				staged.iSilenceEndTick = Add_ServerTicksSkippingReservedZero(
					0u == serverTick ? 1u : serverTick,
					DurationMillisecondsToServerTicks(action.iDurationMs));
				staged.iSilenceDurationTicks = DurationMillisecondsToServerTicks(action.iDurationMs);

				if (PLAYER_PENDING_COMMAND_KIND::SKILL == staged.PendingCommand.eKind)
				{
					staged.PendingCommand.Clear();
				}

				stagedPlayers.emplace(playerId, std::move(staged));
			}

			for (auto& [playerId, staged] : stagedPlayers)
			{
				m_Players.at(playerId) = std::move(staged);
			}

			continue;
		}

		if (BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS == action.eKind ||
			BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS == action.eKind)
		{
			map<PLAYER_ID, SERVER_PLAYER> stagedPlayers;
			vector<DAMAGE_EVENT> stagedDamageEvents;

			if (!Prepare_GrabbedPlayerImpact(boss, catalog, action, serverTick, stagedPlayers, stagedDamageEvents))
			{
				return false;
			}

			/* 플레이어 상태 사본을 반영하기 전에 필요한 공간을 확보한다. 이후 이동과 단순
			이벤트 복사에서 일부 참가자만 처리한 상태가 드러나지 않도록 한다. */
			m_TickDamageEvents.reserve(m_TickDamageEvents.size() + stagedDamageEvents.size());

			for (auto& [playerId, staged] : stagedPlayers)
			{
				m_CombatObjectRuntime.Cancel_Source(staged.iNetEntityId);
				m_Players.at(playerId) = std::move(staged);
			}

			m_TickDamageEvents.insert(m_TickDamageEvents.end(), stagedDamageEvents.begin(), stagedDamageEvents.end());

			if (BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS == action.eKind)
			{
				boss.iGrabExecutionCommittedPatternSequence = boss.iPatternSequence;
				boss.iGrabExecutionCommittedStageIndex = boss.iPatternStageIndex;
			}

			continue;
		}

		// 판단 2-4. 잡기 해제는 행동이 지정한 해제 방식으로 방향·거리·시간을 선택한다. 단순 분리와 반대 방향 넉백을 같은 충격으로 처리하지 않는다.
		if (BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS == action.eKind)
		{
			const float distance = BOSS_GRABBED_RELEASE_MODE::OPPOSITE_KNOCKBACK == action.eReleaseMode
									   ? action.fReleaseSpeedMps * (static_cast<float>(action.iDurationMs) / 1000.f)
									   : 0.f;
			map<PLAYER_ID, SERVER_PLAYER> stagedPlayers;

			for (const auto& [playerId, player] : m_Players)
			{
				if (player.iAttachmentOwnerNetEntityId != boss.iNetEntityId)
				{
					continue;
				}

				SERVER_PLAYER staged = player;
				const bool prepared = BOSS_GRABBED_RELEASE_MODE::ARENA_EJECTION == action.eReleaseMode
										  ? Prepare_ArenaEjection(staged, boss, action, serverTick)
										  : Release_PlayerAttachment(
												staged,
												boss.iNetEntityId,
												distance,
												action.iDurationMs,
												false,
												0u,
												serverTick);

				if (!prepared)
				{
					return false;
				}

				stagedPlayers.emplace(playerId, std::move(staged));
			}

			for (auto& [playerId, staged] : stagedPlayers)
			{
				m_Players.at(playerId) = std::move(staged);
			}
		}
	}

	if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger &&
		BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == stage->Motion.eKind)
	{
		if (!CValtanBrain::Lock_PortalTargetRushAtStageStart(boss))
		{
			m_strStatus = "Portal target rush Stage entered without a valid locked route";
			return false;
		}
	}
	else if (
		BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger &&
		BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_CROSS_ARENA == stage->Motion.eKind)
	{
		CValtanBrain::Configure_PortalMotion(boss, *stage);
	}

	return true;
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
void CGameRoom::Drain_BossCombatEvents()
{
	for (SERVER_WORLD_ENTITY& boss : m_WorldEntities)
	{
		// 판단 1. 전투 이벤트 장부는 보스가 소유한다. 일반 몬스터나 월드 오브젝트를 보스 이벤트의 출처로 읽지 않는다.
		if (WORLD_BOOTSTRAP_KIND::BOSS != boss.eKind)
		{
			continue;
		}

		auto& pending = boss.BossCombat.PendingPartBreakEdges;

		while (!pending.empty() && m_TickBossCombatEvents.size() < MAX_BOSS_COMBAT_EVENTS)
		{
			const SERVER_BOSS_PART_BREAK_EDGE edge = pending.front();
			BOSS_COMBAT_EVENT event{};
			event.iEventSequence = m_iNextBossCombatEventSequence;
			event.iEventTick = edge.iServerTick;
			event.iBossNetEntityId = boss.iNetEntityId;
			event.eKind = BOSS_COMBAT_EVENT_KIND::PART_BROKEN;
			event.iPartMask = edge.iPartMask;
			m_TickBossCombatEvents.push_back(event);
			pending.erase(pending.begin());
			m_iNextBossCombatEventSequence = (numeric_limits<uint64_t>::max)() == m_iNextBossCombatEventSequence
												 ? 1u
												 : m_iNextBossCombatEventSequence + 1u;
		}
	}
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
bool CGameRoom::Commit_DueEncounterProps(const uint32_t serverTick)
{
	if (!m_EncounterPropRuntime.Is_Initialized() || 0u == serverTick)
	{
		return true;
	}

	CEncounterPropRuntime staged = m_EncounterPropRuntime;
	bool broadcast = false;
	string status;
	const bool breakDue = 0u != m_iPillarTestBreakTick && Has_ReachedServerTick(serverTick, m_iPillarTestBreakTick);

	// 판단 1. 파괴 예정 시점이 된 경우에만 소품의 파괴 전환을 별도 준비한다. 경과 틱이 아직 부족한 소품은 현재 모습을 유지한다.
	if (breakDue)
	{
		ENCOUNTER_PROP_TRANSACTION breakTransaction{};
		const auto prepared =
			staged.Prepare_Break(staged.Get_OccurrenceSequence(), serverTick, breakTransaction, status);

		if (ENCOUNTER_PROP_PREPARE_RESULT::REJECTED == prepared ||
			(ENCOUNTER_PROP_PREPARE_RESULT::READY == prepared && !staged.Commit(breakTransaction, status)))
		{
			m_strStatus = "Encounter prop break commit failed: " + status;
			return false;
		}

		if (ENCOUNTER_PROP_PREPARE_RESULT::READY == prepared)
		{
			broadcast = true;
		}
	}

	ENCOUNTER_PROP_TRANSACTION transaction{};
	const auto prepared = staged.Prepare_DueRemoval(serverTick, PILLAR_BREAKING_TICKS, transaction, status);

	if (ENCOUNTER_PROP_PREPARE_RESULT::REJECTED == prepared ||
		(ENCOUNTER_PROP_PREPARE_RESULT::READY == prepared && !staged.Commit(transaction, status)))
	{
		m_strStatus = "Encounter prop removal commit failed: " + status;
		return false;
	}

	broadcast = broadcast || ENCOUNTER_PROP_PREPARE_RESULT::READY == prepared;

	if (breakDue)
	{
		m_iPillarTestBreakTick = 0u;
	}

	if (broadcast)
	{
		m_EncounterPropRuntime = std::move(staged);
		Broadcast_EncounterPropSync();
	}

	return true;
}

// 호출 · CGameRoom::Broadcast_EncounterPropSync
bool CGameRoom::Send_EncounterPropSync(const shared_ptr<CClientSession>& session)
{
	/* 늦게 들어온 참가자에게는 현재 슬롯 상태를 전달한다. 이미 있던
	   참가자가 본 상승·파괴의 일회성 연출은 다시 보내지 않는다. */
	// 판단 1. 소품 런타임이 없는 월드에는 별도 동기화가 필요하지 않다. 보낼 세션이 없는 경우에도 입장 자체를 소품 오류로 만들지 않는다.
	if (!m_EncounterPropRuntime.Is_Initialized() || nullptr == session)
	{
		return true;
	}

	S2C_ENCOUNTER_PROP_SYNC message{};
	message.strPropSetId = m_EncounterPropRuntime.Get_PropSetId();
	message.iServerTick = 0u == m_iServerTick ? 1u : m_iServerTick;
	message.iEncounterEpoch = m_EncounterPropRuntime.Get_EncounterEpoch();

	for (const ENCOUNTER_PROP_SLOT_STATE& slot : m_EncounterPropRuntime.Get_SlotStates())
	{
		ENCOUNTER_PROP_SLOT_WIRE wire{};
		wire.strSlotId = slot.strSlotId;
		wire.eState = slot.eState;
		wire.iStateVersion = slot.iStateVersion;
		wire.iStateStartTick = slot.iStateStartTick;
		wire.iOccurrenceSequence = slot.iOccurrenceSequence;
		message.Slots.push_back(std::move(wire));
	}

	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	return session->Send_Frame(PACKET_TYPE::S2C_ENCOUNTER_PROP_SYNC, writer.Get_Buffer());
}

// 주요 호출 · CGameRoom::Commit_DueEncounterProps, CGameRoom::Reset_ValtanTestState(GameRoom_ValtanTest.cpp)
void CGameRoom::Broadcast_EncounterPropSync()
{
	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		if (nullptr != session && !Send_EncounterPropSync(session))
		{
			session->Request_Close();
		}
	}
}

NS_END
