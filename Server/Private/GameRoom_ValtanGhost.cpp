// 발탄 유령 페이즈의 재등장·포탈을 진행하고, 본체에 종속된 보스의 생성·갱신·정리를 처리한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "BossCombatRuntime.h"
#include "GameRoom_Internal.h"
#include "Network/PacketMessages.h"

using namespace GameRoomDetail;

namespace ranges = std::ranges;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 월드 갱신이 부활 패턴을 마친 본체에 호출한다. 정의 검증을 끝낸 뒤 유령 체력과 반복 순서를 같은 entity에 적용한다.
// boss는 룸이 소유한 참조이며 새 보스를 만들지 않는다. 정의가 없으면 상태를 적용하기 전에 실패한다.
// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Activate_ValtanGhostPhaseLoop(SERVER_WORLD_ENTITY& boss, const CGameplayCatalog& catalog)
{
	if (WORLD_ID::VALTAN_ARENA != m_eWorldId || WORLD_BOOTSTRAP_KIND::BOSS != boss.eKind ||
		INVALID_NET_ENTITY_ID != boss.iOwnerBossNetEntityId || "BOSS_VALTAN" != boss.strArchetypeId ||
		"boss.valtan.center" != boss.strPlacementId || 3u != boss.iPhase || 0u == boss.iCurrentHp ||
		SERVER_ENTITY_ACTION::DEAD == boss.eAction)
	{
		m_strStatus = "Valtan ghost phase activation owner is invalid";
		return false;
	}

	// 정해진 부활 패턴이 끝난 뒤에만 기존 주 보스
	// 엔티티에 저작된 유령 체력 프로필을 적용해 부활시킨다.
	const BOSS_RUNTIME_PROFILE* ghostProfile = catalog.Find_Boss("BOSS_VALTAN_GHOST");

	// 판단 1. 유령 부활에는 유효한 최대 체력과 HP 줄 정보가 필요하다. 현재 보스에 쓸 부활 프로필이 없으면 전환을 시작하지 않는다.
	if (nullptr == ghostProfile || 0u == ghostProfile->iMaximumHp || 0u == ghostProfile->iMaximumHealthBars)
	{
		m_strStatus = "Valtan ghost revival health profile is unavailable";
		return false;
	}

	const auto* patterns = catalog.Find_BossPatterns(boss.strEncounterId);

	if (nullptr == patterns)
	{
		m_strStatus = "Valtan ghost phase loop definition is unavailable";
		return false;
	}

	auto finale = patterns->begin();

	for (; finale != patterns->end(); ++finale)
	{
		const BOSS_PATTERN_DEFINITION& definition = *finale;

		if ("VALTAN_GHOST_FINALE" == definition.strPatternId)
		{
			break;
		}
	}

	if (patterns->end() == finale || BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP != finale->Finale.eKind ||
		(4u != finale->Finale.GhostPatternIds.size() && 6u != finale->Finale.GhostPatternIds.size()))
	{
		m_strStatus = "Valtan ghost phase loop definition is unavailable";
		return false;
	}

	BOSS_PATTERN_SEQUENCE_DEFINITION sequence{};
	sequence.strEncounterId = boss.strEncounterId;
	sequence.strSequenceId = "sequence.valtan.ghost-phase.primary-loop";
	sequence.eMode = BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE;
	sequence.iExpectedStepCount = static_cast<uint32_t>(finale->Finale.GhostPatternIds.size());
	sequence.PatternIds = finale->Finale.GhostPatternIds;

	const auto* automatic = catalog.Find_BossPatternSequence(boss.strEncounterId);

	// 판단 2. 체력 줄 기반 자동 진행은 현재 시험 프리뷰가 있는지 먼저 보고 사용할 회전 구간을 고른다. 수동 재생과 게시된 순환을 혼동하지 않는다.
	if (nullptr != automatic && BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS == automatic->eMode)
	{
		const auto* preview = Resolve_ValtanBattlePreview(boss);
		const auto* rotation =
			nullptr != preview
				? preview->Find_Rotation(3u, ghostProfile->iMaximumHealthBars)
				: catalog.Find_BossPatternRotation(boss.strEncounterId, 3u, ghostProfile->iMaximumHealthBars);

		if (nullptr == rotation || BOSS_PATTERN_ROTATION_SELECTION_MODE::ORDERED_LOOP != rotation->eSelectionMode ||
			rotation->PatternIds.empty())
		{
			m_strStatus = "Valtan ghost revival has no ordered health rotation";
			return false;
		}

		sequence.PatternIds = rotation->PatternIds;
		sequence.iExpectedStepCount = static_cast<uint32_t>(sequence.PatternIds.size());
	}

	// 검증된 체력·순서를 반영하고 이전 유령 재배치 예약만 정리
	boss.iMaximumHp = ghostProfile->iMaximumHp;
	boss.iDamageReferenceHp = ghostProfile->iDamageReferenceHp;
	boss.iAttackPower = ghostProfile->iAttackPower;
	boss.fCollisionRadius = ghostProfile->fCollisionRadius;
	boss.fEngageDistance = ghostProfile->fEngageDistance;
	boss.fMoveSpeed = ghostProfile->fMoveSpeed;
	boss.iCurrentHp = ghostProfile->iMaximumHp;
	boss.iMaximumHealthBars = ghostProfile->iMaximumHealthBars;
	boss.iLastEvaluatedHealthBar = ghostProfile->iMaximumHealthBars;
	boss.GhostPhasePatternSequence = std::move(sequence);
	boss.bGhostPhasePatternLoopActive = true;
	boss.iGhostAuxiliaryOccurrenceSequence = 0u;
	boss.iGhostAuxiliaryNextSpawnTick = 0u;
	boss.strRotationId.clear();
	boss.iRotationStepIndex = 0u;
	boss.bAutomaticPatternSequenceStepRunning = false;
	boss.iAutomaticPatternSequenceInterStepPursuitTicks = 0u;
	boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
	boss.iGhostPortalLastSpawnTick = 0u;
	boss.iGhostPortalOccurrenceSequence = 0u;
	Clear_ValtanGhostRelocationState(boss);
	boss.iGhostRelocationSequence = 0u;

	return true;
}

const BOSS_PATTERN_DEFINITION* CGameRoom::Find_GhostFinale(const vector<BOSS_PATTERN_DEFINITION>* patterns)
{
	auto found = patterns->begin();

	for (; found != patterns->end(); ++found)
	{
		const BOSS_PATTERN_DEFINITION& definition = *found;

		if ("VALTAN_GHOST_FINALE" == definition.strPatternId)
		{
			break;
		}
	}

	return found == patterns->end() ? nullptr : &*found;
}

bool CGameRoom::Has_GhostSpawnClearance(
	SERVER_WORLD_ENTITY& boss, const BOSS_RUNTIME_PROFILE* profile, const SERVER_NAV_POINT& center)
{
	/* 무작위 중심점이 유효하려면 보스의 발판 전체가 같은 층의
		보행 가능 영역에 있어야 한다. 기존 종속 유령과 같은 반
		셀 간격으로 표본을 검사한다. */
	const float radius = profile->fCollisionRadius;
	const float spacing = (std::max)(0.05f, m_ServerNavigation.Get_CellSize() * 0.5f);
	const uint32_t segments = (std::max)(1u, static_cast<uint32_t>(std::ceil(2.f * radius / spacing)));

	// 판단 1. 유령이 설 영역 전체를 격자로 훑는다. 가운데만 걸을 수 있어도 가장자리 표본의 지면이 없거나 보스의 기준 높이와 다르면 생성을 거절한다.
	for (uint32_t row = 0u; row <= segments; ++row)
	{
		for (uint32_t column = 0u; column <= segments; ++column)
		{
			const float x = center.x - radius + 2.f * radius * column / segments;
			const float z = center.z - radius + 2.f * radius * row / segments;
			SERVER_NAV_POINT ground{};

			if (!m_ServerNavigation.Is_PointWalkableExact(x, z) || !m_ServerNavigation.Sample_Position(x, z, ground) ||
				std::fabs(ground.y - boss.fSpawnPositionY) > 1.5f)
			{
				return false;
			}
		}
	}

	return true;
}

// 본체 갱신이 패턴 사이에 호출한다. 결정적 후보와 navigation·몸체 여유를 검사한 뒤 숨김/재등장 예약을 준비한다.
// 목적지 확보 실패는 현재 위치의 유효성과 재시도 계약을 따르며, 다른 기믹이 소유한 숨김·무적 flag를 덮지 않는다.
// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Begin_ValtanGhostRelocation(
	SERVER_WORLD_ENTITY& boss, const CGameplayCatalog& catalog, const uint32_t serverTick)
{
	// 판단 1. 유령 단계가 실제 실행 중이고 재배치가 이미 걸려 있지 않아야 새 위치 이동을 요청한다. 같은 패턴에서 두 재배치가 겹치지 않게 한다.
	if (!boss.bGhostPhasePatternLoopActive || boss.bGhostRepositionPending || WORLD_ID::VALTAN_ARENA != m_eWorldId ||
		WORLD_BOOTSTRAP_KIND::BOSS != boss.eKind || INVALID_NET_ENTITY_ID != boss.iOwnerBossNetEntityId ||
		"BOSS_VALTAN" != boss.strArchetypeId || "boss.valtan.center" != boss.strPlacementId || 3u != boss.iPhase ||
		0u == boss.iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss.eAction || 0u == serverTick ||
		!boss.strPatternId.empty() ||
		(boss.bGhostRelocationRetryPending && !Has_ReachedServerTick(serverTick, boss.iGhostRelocationRetryTick)))
	{
		m_strStatus = "Valtan ghost relocation owner is invalid";
		return false;
	}

	const auto* patterns = catalog.Find_BossPatterns(boss.strEncounterId);

	const auto finale = nullptr == patterns ? nullptr : Find_GhostFinale(patterns);
	const BOSS_RUNTIME_PROFILE* profile = catalog.Find_Boss(boss.strArchetypeId);

	if (nullptr == finale || BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP != finale->Finale.eKind ||
		(4u != finale->Finale.GhostPatternIds.size() && 6u != finale->Finale.GhostPatternIds.size()) ||
		nullptr == profile || !std::isfinite(finale->Finale.fSpawnHalfExtentsX) ||
		!std::isfinite(finale->Finale.fSpawnHalfExtentsZ) || finale->Finale.fSpawnHalfExtentsX <= 0.f ||
		finale->Finale.fSpawnHalfExtentsZ <= 0.f || !std::isfinite(profile->fCollisionRadius) ||
		profile->fCollisionRadius <= 0.f)
	{
		m_strStatus = "Valtan ghost relocation definition is unavailable";
		return false;
	}

	if (CBossCombatRuntime::Has_Flag(boss.BossCombat, SERVER_BOSS_COMBAT_FLAG::GHOST_HIDDEN) ||
		CBossCombatRuntime::Has_Flag(boss.BossCombat, SERVER_BOSS_COMBAT_FLAG::INVULNERABLE))
	{
		m_strStatus = "Valtan ghost relocation inherited an unclosed combat flag";
		return false;
	}

	uint32_t relocationSequence =
		(numeric_limits<uint32_t>::max)() == boss.iGhostRelocationSequence ? 1u : boss.iGhostRelocationSequence + 1u;

	if (0u == relocationSequence)
	{
		relocationSequence = 1u;
	}

	const uint64_t seed = Mix_DeterministicRandom(
		(static_cast<uint64_t>(boss.iNetEntityId) << 32u) ^ static_cast<uint64_t>(relocationSequence) ^
		static_cast<uint64_t>(serverTick));
	SERVER_NAV_POINT spawn{};
	bool foundSpawn = false;

	for (uint32_t attempt = 0u; attempt < 128u && !foundSpawn; ++attempt)
	{
		const float x = boss.fSpawnPositionX +
						(2.f * DeterministicUnitFloat(seed + attempt * 2u) - 1.f) * finale->Finale.fSpawnHalfExtentsX;
		const float z = boss.fSpawnPositionZ + (2.f * DeterministicUnitFloat(seed + attempt * 2u + 1u) - 1.f) *
												   finale->Finale.fSpawnHalfExtentsZ;

		foundSpawn = m_ServerNavigation.Is_PointWalkableExact(x, z) &&
					 m_ServerNavigation.Sample_Position(x, z, spawn) &&
					 std::fabs(spawn.y - boss.fSpawnPositionY) <= 1.5f && Has_GhostSpawnClearance(boss, profile, spawn);
	}

	if (!foundSpawn)
	{
		/* 공격이 끝나는 고정 틱에 아레나 지형도 변할 수 있다. 제한
		횟수 안에 무작위 후보를 찾지 못하면 현재 발판이 유효한
		동안 유지하고, 시작 기준점이 검사를 통과했을 때만 그곳으로
		이동한다. 다음 틱을 결정적 난수 시드에 반영해 다시 시도한다. */
		const SERVER_NAV_POINT currentPose{boss.fPositionX, boss.fPositionY, boss.fPositionZ};
		SERVER_NAV_POINT currentGround{};
		const bool currentPoseValid = std::isfinite(currentPose.x) && std::isfinite(currentPose.y) &&
									  std::isfinite(currentPose.z) &&
									  m_ServerNavigation.Is_PointWalkableExact(currentPose.x, currentPose.z) &&
									  m_ServerNavigation.Sample_Position(currentPose.x, currentPose.z, currentGround) &&
									  std::fabs(currentPose.y - currentGround.y) <= 1.5f &&
									  std::fabs(currentGround.y - boss.fSpawnPositionY) <= 1.5f &&
									  Has_GhostSpawnClearance(boss, profile, currentGround);
		SERVER_NAV_POINT fallback = currentPose;
		bool fallbackValid = currentPoseValid;
		bool fallbackRequiresCommit = false;

		if (!fallbackValid)
		{
			fallback = {boss.fSpawnPositionX, boss.fSpawnPositionY, boss.fSpawnPositionZ};
			fallbackValid = std::isfinite(fallback.x) && std::isfinite(fallback.y) && std::isfinite(fallback.z) &&
							m_ServerNavigation.Is_PointWalkableExact(fallback.x, fallback.z) &&
							m_ServerNavigation.Sample_Position(fallback.x, fallback.z, fallback) &&
							std::fabs(fallback.y - boss.fSpawnPositionY) <= 1.5f &&
							Has_GhostSpawnClearance(boss, profile, fallback);
			fallbackRequiresCommit = fallbackValid;
		}

		if (fallbackRequiresCommit)
		{
			boss.fPositionX = fallback.x;
			boss.fPositionY = fallback.y;
			boss.fPositionZ = fallback.z;
		}

		boss.bGhostRelocationRetryPending = true;
		boss.iGhostRelocationRetryTick = Add_ServerTicksSkippingReservedZero(serverTick, 1u);
		boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
		m_strStatus = fallbackValid ? "Valtan ghost relocation retry pending from a validated pose"
									: "Valtan ghost relocation retry pending while preserving its current pose";
		return true;
	}

	// 기존 전투 상태의 사본에서 숨김·무적 조합을 검증한 뒤 예약 상태와 함께 적용
	SERVER_BOSS_COMBAT_STATE stagedCombat = boss.BossCombat;

	if (!CBossCombatRuntime::Set_Flag(stagedCombat, SERVER_BOSS_COMBAT_FLAG::INVULNERABLE, true) ||
		!CBossCombatRuntime::Set_Flag(stagedCombat, SERVER_BOSS_COMBAT_FLAG::GHOST_HIDDEN, true))
	{
		m_strStatus = "Valtan ghost relocation flags could not be staged";
		return false;
	}

	/* 자세·복제 플래그·한 틱의 상태 표식을 함께 확정한다. 최초
	스폰 자세는 포털 삼각형의 변하지 않는 기준점이다. */
	boss.fPositionX = spawn.x;
	boss.fPositionY = spawn.y;
	boss.fPositionZ = spawn.z;
	boss.BossCombat = std::move(stagedCombat);
	boss.bGhostRepositionPending = true;
	boss.iGhostReappearTick = Add_ServerTicksSkippingReservedZero(serverTick, 1u);
	boss.iGhostRelocationSequence = relocationSequence;
	boss.bGhostRelocationRetryPending = false;
	boss.iGhostRelocationRetryTick = 0u;
	boss.bGhostRelocationOwnsHiddenFlag = true;
	boss.bGhostRelocationOwnsInvulnerableFlag = true;
	boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;

	return true;
}

bool CGameRoom::Has_PortalRunner(vector<SERVER_WORLD_ENTITY>& entries, SERVER_WORLD_ENTITY& boss)
{
	for (const auto& candidate : entries)
	{
		if (SERVER_DEPENDENT_BOSS_ROLE::PORTAL_RUNNER == candidate.eDependentBossRole &&
			candidate.iOwnerBossNetEntityId == boss.iNetEntityId)
		{
			return true;
		}
	}

	return false;
}

// 종속 보스 갱신이 호출한다. 유령 본체의 시간표에 맞춰 삼각형 변을 달리는 세 배우와 stage action을 준비한다.
// 후보 spawn payload까지 확인한 뒤 룸 목록에 추가한다. 추가 중 vector 재할당이 가능하므로 owner는 ID로 다시 찾는다.
// 호출 · CGameRoom::Update_DependentBosses
bool CGameRoom::Update_ValtanGhostPortalScheduler(
	SERVER_WORLD_ENTITY& boss, const CGameplayCatalog& catalog, const uint32_t serverTick)
{
	constexpr uint32_t PORTAL_RUNNER_START_DELAY_MS = 300u;
	constexpr float TRIANGLE_CIRCUMRADIUS_M = 13.5f;
	constexpr float TRIANGLE_EDGE_LENGTH_M = 23.3826859022f;
	constexpr float PORTAL_RUNNER_SPEED_MPS = 17.9866814632f;
	constexpr float TRIANGLE_START_ANGLE_DEGREES = 30.f;
	constexpr float TRIANGLE_ANGLE_STEP_DEGREES = 120.f;

	if (!boss.bGhostPhasePatternLoopActive)
	{
		return true;
	}

	if (WORLD_ID::VALTAN_ARENA != m_eWorldId || WORLD_BOOTSTRAP_KIND::BOSS != boss.eKind ||
		INVALID_NET_ENTITY_ID != boss.iOwnerBossNetEntityId || "BOSS_VALTAN" != boss.strArchetypeId ||
		3u != boss.iPhase || 0u == boss.iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss.eAction)
	{
		return true;
	}

	const auto* patterns = catalog.Find_BossPatterns(boss.strEncounterId);

	if (nullptr == patterns)
	{
		m_strStatus = "Valtan ghost portal occurrence definition is unavailable";
		return false;
	}

	auto finale = patterns->begin();

	for (; finale != patterns->end(); ++finale)
	{
		const BOSS_PATTERN_DEFINITION& p = *finale;

		if (p.strPatternId == "VALTAN_GHOST_FINALE")
		{
			break;
		}
	}

	if (patterns->end() == finale || BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP != finale->Finale.eKind)
	{
		m_strStatus = "Valtan ghost portal interval owner is unavailable";
		return false;
	}

	// 판단 1. 값이 0이면 삼각형의 예약 실행만 끈다. 독립된 보조 유령은 계속 진행한다.
	if (0u == finale->Finale.iPortalSpawnIntervalMs)
	{
		return true;
	}

	if (0u != boss.iGhostPortalLastSpawnTick &&
		Elapsed_ServerTicksSkippingReservedZero(boss.iGhostPortalLastSpawnTick, serverTick) <
			DurationMillisecondsToServerTicks(finale->Finale.iPortalSpawnIntervalMs))
	{
		return true;
	}

	const bool runnerStillActive = Has_PortalRunner(m_WorldEntities, boss);

	if (runnerStillActive)
	{
		return true;
	}

	auto portal = patterns->begin();

	for (; portal != patterns->end(); ++portal)
	{
		const BOSS_PATTERN_DEFINITION& definition = *portal;

		if ("VALTAN_GHOST_PORTAL_ONCE" == definition.strPatternId)
		{
			break;
		}
	}

	if (patterns->end() == portal || 1u != portal->Stages.size() ||
		"valtan.ghost.portal-once.active" != portal->Stages.front().strActionId ||
		1900u != portal->Stages.front().iDurationMs)
	{
		m_strStatus = "Valtan ghost portal occurrence definition is unavailable";
		return false;
	}

	uint32_t occurrenceSequence = (numeric_limits<uint32_t>::max)() == boss.iGhostPortalOccurrenceSequence
									  ? 1u
									  : boss.iGhostPortalOccurrenceSequence + 1u;

	if (0u == occurrenceSequence)
	{
		occurrenceSequence = 1u;
	}

	/* 전투 객체 변경을 시작하기 전에 저작된 월드 공간의 삼각형을 검증해
	준비한다. VALTAN_WARP처럼 판정용 대리 객체와 화면의 질주
	유령은 걸어서 이동하지 않으므로 변이 내비게이션이 없는 곳을 지나도 된다.
	세 꼭짓점은 전투 시작 기준점의 고정 Y를 유지한다. */
	array<SERVER_NAV_POINT, 3u> vertices{};

	for (size_t ordinal = 0u; ordinal < vertices.size(); ++ordinal)
	{
		const float degrees = TRIANGLE_START_ANGLE_DEGREES + TRIANGLE_ANGLE_STEP_DEGREES * static_cast<float>(ordinal);
		const float radians = degrees * DEGREES_TO_RADIANS;
		const float x = boss.fSpawnPositionX + std::sin(radians) * TRIANGLE_CIRCUMRADIUS_M;
		const float z = boss.fSpawnPositionZ + std::cos(radians) * TRIANGLE_CIRCUMRADIUS_M;

		if (!std::isfinite(x) || !std::isfinite(boss.fSpawnPositionY) || !std::isfinite(z))
		{
			m_strStatus = "Valtan ghost portal triangle vertex is not finite";
			return false;
		}

		vertices[ordinal] = {x, boss.fSpawnPositionY, z};
	}

	for (size_t ordinal = 0u; ordinal < vertices.size(); ++ordinal)
	{
		const SERVER_NAV_POINT& start = vertices[ordinal];
		const SERVER_NAV_POINT& end = vertices[(ordinal + 1u) % vertices.size()];
		const float routeLength = std::hypot(end.x - start.x, end.z - start.z);

		if (!std::isfinite(routeLength) || std::fabs(routeLength - TRIANGLE_EDGE_LENGTH_M) > 0.001f)
		{
			m_strStatus = "Valtan ghost portal triangle edge geometry is invalid";
			return false;
		}
	}

	// 세 runner와 다음 entity ID는 지역 후보로 유지해 부분 생성이 룸에 노출되지 않게 준비
	vector<SERVER_WORLD_ENTITY> stagedRunners;
	stagedRunners.reserve(vertices.size());
	NET_ENTITY_ID nextId = m_iNextNetEntityId;

	for (size_t ordinal = 0u; ordinal < vertices.size(); ++ordinal)
	{
		if (INVALID_NET_ENTITY_ID == nextId)
		{
			m_strStatus = "Portal runner entity ID space is exhausted";
			return false;
		}

		const SERVER_NAV_POINT& start = vertices[ordinal];
		const SERVER_NAV_POINT& end = vertices[(ordinal + 1u) % vertices.size()];
		const float yawDegrees = std::atan2(end.x - start.x, end.z - start.z) * RADIANS_TO_DEGREES;
		WORLD_BOOTSTRAP_PLACEMENT placement{};
		placement.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		placement.strPlacementId = boss.strPlacementId + ".portal-runner." + std::to_string(occurrenceSequence) + "." +
								   std::to_string(ordinal);
		placement.strArchetypeId = "BOSS_VALTAN_GHOST";
		placement.strEncounterId = boss.strEncounterId;
		/* 검증된 전투 시작 기준점에서 유령을 만든 뒤 삼각형 변의 정확한 자세를
		적용한다. 공통 보스 생성기가 질주 유령의 꼭짓점을 내비게이션 위로 되돌리지
		않게 하기 위해서다. */
		placement.fPositionX = boss.fSpawnPositionX;
		placement.fPositionY = boss.fSpawnPositionY;
		placement.fPositionZ = boss.fSpawnPositionZ;
		placement.fYawDegrees = yawDegrees;
		SERVER_WORLD_ENTITY runner{};

		if (!Build_WorldEntity(placement, nextId, runner, &catalog, boss.iNetEntityId))
		{
			return false;
		}

		runner.eDependentBossRole = SERVER_DEPENDENT_BOSS_ROLE::PORTAL_RUNNER;
		runner.fPositionX = runner.fSpawnPositionX = start.x;
		runner.fPositionY = runner.fSpawnPositionY = start.y;
		runner.fPositionZ = runner.fSpawnPositionZ = start.z;
		runner.fYawDegrees = yawDegrees;
		runner.eAction = SERVER_ENTITY_ACTION::PATTERN_ACTIVE;
		runner.strPatternId = portal->strPatternId;
		runner.strPatternStageId = portal->Stages.front().strStageId;
		runner.strActionId = portal->Stages.front().strActionId;
		runner.iActionStartTick = serverTick;
		runner.iPatternSequence = occurrenceSequence;
		runner.iPatternStageIndex = 0u;
		runner.iPatternStageDurationMs = portal->Stages.front().iDurationMs;
		runner.iPatternStageFirstEvaluationTick = serverTick;
		runner.PinnedDefinitionRevision = catalog.Get_ActiveRevision();
		runner.ProductSequencePinnedDefinitionRevision = runner.PinnedDefinitionRevision;
		runner.bIntroPatternConsumed = true;
		runner.iPhase = boss.iPhase;
		runner.bPortalMotionActive = true;
		runner.bPortalRushTargetLocked = true;
		runner.iPortalRushRetargetDelayMs = PORTAL_RUNNER_START_DELAY_MS;
		runner.fPortalRushSpeedMps = PORTAL_RUNNER_SPEED_MPS;
		runner.fPortalRushDistanceM = TRIANGLE_EDGE_LENGTH_M;
		runner.fPortalStartX = start.x;
		runner.fPortalStartZ = start.z;
		runner.fPortalEndX = end.x;
		runner.fPortalEndZ = end.z;
		runner.fPortalLastHitSampleX = start.x;
		runner.fPortalLastHitSampleZ = start.z;
		runner.ePatternStageMotionKind = BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH;
		vector<uint8_t> payload;

		if (!Build_WorldEntitySpawnedPayload(runner, payload))
		{
			m_strStatus = "Portal runner spawn wire admission failed";
			return false;
		}

		stagedRunners.push_back(std::move(runner));
		++nextId;
	}

	const NET_ENTITY_ID ownerId = boss.iNetEntityId;
	SERVER_WORLD_ENTITY synthetic = boss;
	synthetic.strPatternId = portal->strPatternId;
	synthetic.strPatternStageId = portal->Stages.front().strStageId;
	synthetic.strActionId = portal->Stages.front().strActionId;
	synthetic.iPatternSequence = occurrenceSequence;
	synthetic.iPatternStageIndex = 0u;
	synthetic.iActionStartTick = serverTick;
	synthetic.PinnedDefinitionRevision = catalog.Get_ActiveRevision();
	synthetic.ProductSequencePinnedDefinitionRevision = catalog.Get_ActiveRevision();
	/* 삼각형 세 변에서 동시에 발생하는 피해 대리 객체는 방사형 일제 공격 한 건으로
	함께 확정한다. 주 유령과 보조 유령은 각자의 행동 시계를 유지한다. */
	synthetic.fPositionX = boss.fSpawnPositionX;
	synthetic.fPositionY = boss.fSpawnPositionY;
	synthetic.fPositionZ = boss.fSpawnPositionZ;
	synthetic.fYawDegrees = 0.f;
	/* 중앙 일제 공격을 확정하기 전에 공간을 예약한다. 준비한 유령
	세 개를 추가한 뒤에는 stable ID로 소유자를 다시 찾아,
	벡터의 재할당으로 포털만 일부 생성되는 일을 막는다. */
	m_WorldEntities.reserve(m_WorldEntities.size() + stagedRunners.size());

	if (!Apply_BossPatternStageActions(
			synthetic,
			portal->strPatternId,
			portal->Stages.front().strActionId,
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
			serverTick))
	{
		return false;
	}

	for (SERVER_WORLD_ENTITY& runner : stagedRunners)
	{
		m_WorldEntities.push_back(std::move(runner));
		Broadcast_WorldEntitySpawned(m_WorldEntities.back());
	}

	m_iNextNetEntityId = nextId;

	const auto committedOwner =
		ranges::find(m_WorldEntities.begin(), m_WorldEntities.end(), ownerId, &SERVER_WORLD_ENTITY::iNetEntityId);

	if (m_WorldEntities.end() == committedOwner)
	{
		m_strStatus = "Portal runner owner disappeared during commit";
		return false;
	}

	committedOwner->iGhostPortalOccurrenceSequence = occurrenceSequence;
	committedOwner->iGhostPortalLastSpawnTick = serverTick;

	return true;
}

const BOSS_PATTERN_FINALE* CGameRoom::Find_DependentFinale(const SERVER_WORLD_ENTITY& owner)
{
	// 판단 1. 종속 보스 또는 죽은 보스에는 다음 피날레의 소유권이 없다. 살아 있는 원본 보스에서만 현재 패턴이나 3단계 피날레 정의를 찾는다.
	if (WORLD_BOOTSTRAP_KIND::BOSS != owner.eKind || INVALID_NET_ENTITY_ID != owner.iOwnerBossNetEntityId ||
		0u == owner.iCurrentHp || SERVER_ENTITY_ACTION::DEAD == owner.eAction || owner.bMechanicLedgerRequiresReset)
	{
		return nullptr;
	}

	const bool phaseThreeFinaleController = owner.bGhostPhasePatternLoopActive && 3u == owner.iPhase &&
											"BOSS_VALTAN" == owner.strArchetypeId &&
											"boss.valtan.center" == owner.strPlacementId;

	if (!phaseThreeFinaleController && owner.strPatternId.empty())
	{
		return nullptr;
	}

	const CGameplayCatalog* catalog = Resolve_ValtanGameplayCatalog(owner);
	const auto* patterns = nullptr == catalog ? nullptr : catalog->Find_BossPatterns(owner.strEncounterId);

	if (nullptr == patterns)
	{
		return nullptr;
	}

	const string finalePatternId = phaseThreeFinaleController ? string("VALTAN_GHOST_FINALE") : owner.strPatternId;
	const auto pattern =
		ranges::find(patterns->begin(), patterns->end(), finalePatternId, &BOSS_PATTERN_DEFINITION::strPatternId);

	return pattern != patterns->end() && BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP == pattern->Finale.eKind
			   ? &pattern->Finale
			   : nullptr;
}

std::ptrdiff_t CGameRoom::Count_AuxiliaryBosses(vector<SERVER_WORLD_ENTITY>& entries, SERVER_WORLD_ENTITY& owner)
{
	std::ptrdiff_t count = 0;

	for (const auto& child : entries)
	{
		if (SERVER_DEPENDENT_BOSS_ROLE::AUXILIARY == child.eDependentBossRole &&
			child.iOwnerBossNetEntityId == owner.iNetEntityId)
		{
			++count;
		}
	}

	return count;
}

bool CGameRoom::Has_DependentSpawnClearance(
	SERVER_WORLD_ENTITY& owner, const BOSS_RUNTIME_PROFILE* ghostProfile, const SERVER_NAV_POINT& center)
{
	/* 원 둘레까지 몸체의 정사각형 영역 전체를 보수적으로 검사한다. 반 셀
			간격으로 표본을 취해 한 셀 크기의 내비게이션 구멍을 건너뛰지 않는다. */
	const float radius = ghostProfile->fCollisionRadius;
	const float spacing = (std::max)(0.05f, m_ServerNavigation.Get_CellSize() * 0.5f);
	const uint32_t segments = (std::max)(1u, static_cast<uint32_t>(std::ceil(2.f * radius / spacing)));

	for (uint32_t row = 0u; row <= segments; ++row)
	{
		for (uint32_t column = 0u; column <= segments; ++column)
		{
			const float x = center.x - radius + 2.f * radius * column / segments;
			const float z = center.z - radius + 2.f * radius * row / segments;
			SERVER_NAV_POINT ground{};

			// 판단 1. 종속 개체가 차지할 격자 표본마다 주인 보스의 시작 높이와 비교한다. 한 표본만 걸을 수 없거나 다른 층에 있어도 배치 후보 전체를 버린다.
			if (!m_ServerNavigation.Is_PointWalkableExact(x, z) || !m_ServerNavigation.Sample_Position(x, z, ground) ||
				std::fabs(ground.y - owner.fSpawnPositionY) > 1.5f)
			{
				return false;
			}
		}
	}

	return true;
}

// Update_WorldEntities가 본체 순회 전후에 호출한다. 기존 자식의 수명·경로를 진행하고 본체별 추가 소환을 처리한다.
// m_WorldEntities는 룸 스레드가 직렬 소유한다. 순회 중 무효화하지 않도록 소환 후보는 별도 vector에 모아 뒤에서 추가한다.
// 생성·lifecycle 전송 실패의 false는 호출자가 룸의 runtime failure로 처리한다.
// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
bool CGameRoom::Update_DependentBosses(const uint32_t serverTick)
{
	constexpr uint32_t PORTAL_RUNNER_START_DELAY_MS = 300u;
	constexpr uint32_t PORTAL_RUNNER_TRAVEL_MS = 1300u;
	constexpr uint32_t PORTAL_RUNNER_DESPAWN_MS = 1600u;

	for (auto child = m_WorldEntities.begin(); child != m_WorldEntities.end();)
	{
		// 판단 1. 소유 보스가 없는 독립 개체와 전용 갱신 경로를 쓰는 응시 분신은 건너뛴다. 일반 종속 보스 루프가 같은 개체를 다시 진행하지 않게 한다.
		if (INVALID_NET_ENTITY_ID == child->iOwnerBossNetEntityId || child->bKoukuGazeClone)
		{
			++child;
			continue;
		}

		auto owner = m_WorldEntities.begin();

		for (; owner != m_WorldEntities.end(); ++owner)
		{
			const SERVER_WORLD_ENTITY& candidate = *owner;

			if (candidate.iNetEntityId == child->iOwnerBossNetEntityId)
			{
				break;
			}
		}

		const bool ownerLive = owner != m_WorldEntities.end() && nullptr != Find_DependentFinale(*owner) &&
							   owner->strEncounterId == child->strEncounterId;

		if (SERVER_DEPENDENT_BOSS_ROLE::PORTAL_RUNNER == child->eDependentBossRole)
		{
			const uint64_t elapsedTicks = Elapsed_ServerTicksSkippingReservedZero(child->iActionStartTick, serverTick);

			/* 정확히 1,600 ms 시점의 최종 자세를 서버 표본 한 번에
			남긴다. Client는 같은 시각에 경로 연출의 질주 유령을
			숨기고, 다음 고정 틱에서 서버가 네트워크 식별자를 정리한다. */
			if (ownerLive && elapsedTicks <= DurationMillisecondsToServerTicks(PORTAL_RUNNER_DESPAWN_MS))
			{
				const float elapsedMs = static_cast<float>(elapsedTicks) * 1000.f / static_cast<float>(SERVER_TICK_HZ);
				const float routeRatio = std::clamp(
					(elapsedMs - static_cast<float>(PORTAL_RUNNER_START_DELAY_MS)) /
						static_cast<float>(PORTAL_RUNNER_TRAVEL_MS),
					0.f,
					1.f);

				child->fPositionX = child->fPortalStartX + (child->fPortalEndX - child->fPortalStartX) * routeRatio;
				child->fPositionY = child->fSpawnPositionY;
				child->fPositionZ = child->fPortalStartZ + (child->fPortalEndZ - child->fPortalStartZ) * routeRatio;
				child->fActionElapsedSeconds = elapsedMs / 1000.f;
				++child;
				continue;
			}

			m_CombatObjectRuntime.Cancel_Source(child->iNetEntityId);

			if (!Broadcast_CombatObjectLifecycle())
			{
				return false;
			}

			Broadcast_WorldEntityDespawned(child->iNetEntityId);
			child = m_WorldEntities.erase(child);
			continue;
		}

		if (SERVER_DEPENDENT_BOSS_ROLE::AUXILIARY != child->eDependentBossRole)
		{
			m_strStatus = "Dependent boss runtime role is invalid";
			return false;
		}

		const bool finished = child->strPatternId.empty() &&
							  child->iRotationStepIndex >= child->DependentPatternSequence.PatternIds.size();

		if (ownerLive && child->bMechanicLedgerRequiresReset)
		{
			m_strStatus = "Dependent boss attack failed and requires an encounter reset";
			return false;
		}

		if (ownerLive && !finished && 0u != child->iCurrentHp && !child->bMechanicLedgerRequiresReset)
		{
			++child;
			continue;
		}

		if (ownerLive)
		{
			/* 보조 유령이 사라진 순간부터 다음 등장까지의 저작 지연을 센다. 보조 유령의
			수명은 선택한 스킬이 정하며, 소멸과 다음 등장이 적어도 한 고정 틱만큼 떨어지게 한다. */
			const auto* finale = Find_DependentFinale(*owner);
			const uint32_t replacementDelayTicks =
				(std::max)(1u, DurationMillisecondsToServerTicks(finale->iAuxiliarySpawnIntervalMs));

			owner->iGhostAuxiliaryNextSpawnTick =
				Add_ServerTicksSkippingReservedZero(serverTick, replacementDelayTicks);
		}

		m_CombatObjectRuntime.Cancel_Source(child->iNetEntityId);

		if (!Broadcast_CombatObjectLifecycle())
		{
			return false;
		}

		Broadcast_WorldEntityDespawned(child->iNetEntityId);
		child = m_WorldEntities.erase(child);
	}

	/* 포털 하나가 질주 유령 셋을 추가하므로 월드 엔티티 반복자를
	사용하지 않는 지점에서만 생성한다. 예약으로 벡터가 재배치될 수 있어
	호출할 때마다 stable ID로 소유자를 다시 찾는다. */
	// 스케줄러가 entity 목록을 늘릴 수 있으므로 본체 참조 대신 ID 목록을 먼저 수집
	vector<NET_ENTITY_ID> portalOwnerIds;

	for (const SERVER_WORLD_ENTITY& candidate : m_WorldEntities)
	{
		if (candidate.bGhostPhasePatternLoopActive && INVALID_NET_ENTITY_ID == candidate.iOwnerBossNetEntityId)
		{
			portalOwnerIds.push_back(candidate.iNetEntityId);
		}
	}

	for (const NET_ENTITY_ID ownerId : portalOwnerIds)
	{
		auto owner =
			ranges::find(m_WorldEntities.begin(), m_WorldEntities.end(), ownerId, &SERVER_WORLD_ENTITY::iNetEntityId);

		if (m_WorldEntities.end() == owner)
		{
			continue;
		}

		const CGameplayCatalog* catalog = Resolve_ValtanGameplayCatalog(*owner);

		if (nullptr == catalog || !Update_ValtanGhostPortalScheduler(*owner, *catalog, serverTick))
		{
			return false;
		}
	}

	// owner 순회가 끝난 뒤 추가할 유령 후보와 아직 소비하지 않은 entity ID
	vector<SERVER_WORLD_ENTITY> stagedGhosts;
	NET_ENTITY_ID nextId = m_iNextNetEntityId;

	for (SERVER_WORLD_ENTITY& owner : m_WorldEntities)
	{
		const BOSS_PATTERN_FINALE* finale = Find_DependentFinale(owner);

		if (nullptr == finale || m_Players.empty())
		{
			continue;
		}

		if (0u != owner.iGhostAuxiliaryNextSpawnTick &&
			!Has_ReachedServerTick(serverTick, owner.iGhostAuxiliaryNextSpawnTick))
		{
			continue;
		}

		const auto activeCount = Count_AuxiliaryBosses(m_WorldEntities, owner);

		if (activeCount >= finale->iMaximumActiveGhosts)
		{
			continue;
		}

		if (INVALID_NET_ENTITY_ID == nextId)
		{
			m_strStatus = "Dependent boss entity ID space is exhausted";
			return false;
		}

		const CGameplayCatalog* catalog = Resolve_ValtanGameplayCatalog(owner);

		if (nullptr == catalog)
		{
			return false;
		}

		const BOSS_RUNTIME_PROFILE* ghostProfile = catalog->Find_Boss(finale->strGhostArchetypeId);

		if (nullptr == ghostProfile)
		{
			m_strStatus = "Ghost finale profile disappeared from its pinned generation";
			return false;
		}

		const uint32_t auxiliaryOccurrenceSequence =
			(numeric_limits<uint32_t>::max)() == owner.iGhostAuxiliaryOccurrenceSequence
				? 1u
				: owner.iGhostAuxiliaryOccurrenceSequence + 1u;
		const uint64_t auxiliaryIdentity =
			(static_cast<uint64_t>(owner.iNetEntityId) << 32u) ^ static_cast<uint64_t>(auxiliaryOccurrenceSequence);
		const uint64_t skillSeed =
			Mix_DeterministicRandom(auxiliaryIdentity ^ Hash_StableId("valtan.ghost-phase.auxiliary.skill"));
		const string& selectedPatternId =
			finale->GhostPatternIds[static_cast<size_t>(skillSeed % finale->GhostPatternIds.size())];

		SERVER_NAV_POINT spawn{};
		bool foundSpawn = false;
		const uint64_t seed =
			Mix_DeterministicRandom(auxiliaryIdentity ^ Hash_StableId("valtan.ghost-phase.auxiliary.spawn"));

		for (uint32_t attempt = 0u; attempt < 128u && !foundSpawn; ++attempt)
		{
			const float x = owner.fSpawnPositionX +
							(2.f * DeterministicUnitFloat(seed + attempt * 2u) - 1.f) * finale->fSpawnHalfExtentsX;
			const float z = owner.fSpawnPositionZ +
							(2.f * DeterministicUnitFloat(seed + attempt * 2u + 1u) - 1.f) * finale->fSpawnHalfExtentsZ;

			foundSpawn = m_ServerNavigation.Is_PointWalkableExact(x, z) &&
						 m_ServerNavigation.Sample_Position(x, z, spawn) &&
						 std::fabs(spawn.y - owner.fSpawnPositionY) <= 1.5f &&
						 Has_DependentSpawnClearance(owner, ghostProfile, spawn);
		}

		if (!foundSpawn)
		{
			/* 지형 파괴 때문에 후보 위치가 일시적으로 모두 사라질
			수 있다. 실행 식별자와 엔티티 ID를 보존하고 다음 고정
			틱에 같은 후보 집합을 같은 순서로 다시 검사한다. */
			owner.iGhostAuxiliaryNextSpawnTick = Add_ServerTicksSkippingReservedZero(serverTick, 1u);
			m_strStatus = "Ghost finale auxiliary spawn retry deferred: no live same-deck footprint";
			continue;
		}

		WORLD_BOOTSTRAP_PLACEMENT placement{};
		placement.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		placement.strPlacementId = owner.strPlacementId + ".ghost." + std::to_string(nextId);
		placement.strArchetypeId = finale->strGhostArchetypeId;
		placement.strEncounterId = owner.strEncounterId;
		placement.fPositionX = spawn.x;
		placement.fPositionY = spawn.y;
		placement.fPositionZ = spawn.z;
		placement.fYawDegrees = owner.fYawDegrees;
		SERVER_WORLD_ENTITY child{};

		if (!Build_WorldEntity(placement, nextId, child, catalog, owner.iNetEntityId))
		{
			return false;
		}

		child.eDependentBossRole = SERVER_DEPENDENT_BOSS_ROLE::AUXILIARY;
		/* Build_WorldEntity는 정적 배치를 셀 중앙에 보정하지만, 이 후보는
		현재의 정확한 위치에서 충돌 여유 검사를 이미 통과했으므로 검증된 자세를 유지한다. */
		child.fPositionX = child.fSpawnPositionX = spawn.x;
		child.fPositionY = child.fSpawnPositionY = spawn.y;
		child.fPositionZ = child.fSpawnPositionZ = spawn.z;
		child.PinnedDefinitionRevision = catalog->Get_ActiveRevision();
		child.ProductSequencePinnedDefinitionRevision = child.PinnedDefinitionRevision;
		child.bIntroPatternConsumed = true;
		child.iPhase = owner.iPhase;
		child.DependentPatternSequence.strEncounterId = owner.strEncounterId;
		child.DependentPatternSequence.strSequenceId = "sequence.valtan.ghost-phase.auxiliary";
		child.DependentPatternSequence.PatternIds = {selectedPatternId};
		child.DependentPatternSequence.iExpectedStepCount = 1u;
		vector<uint8_t> payload;

		if (!Build_WorldEntitySpawnedPayload(child, payload))
		{
			m_strStatus = "Dependent boss spawn wire admission failed";
			return false;
		}

		stagedGhosts.push_back(std::move(child));
		/* 무작위 실행은 생성 전제 조건과 패킷 표현 가능 여부를 모두
		통과한 뒤에만 확정한다. */
		owner.iGhostAuxiliaryOccurrenceSequence = auxiliaryOccurrenceSequence;
		owner.iGhostAuxiliaryNextSpawnTick = 0u;
		++nextId;
	}

	/* 월드 엔티티 순회가 끝난 뒤에만 추가해 그동안 사용 중인 주 보스와 자식의 참조를 보존한다. */
	m_WorldEntities.reserve(m_WorldEntities.size() + stagedGhosts.size());

	for (SERVER_WORLD_ENTITY& child : stagedGhosts)
	{
		m_WorldEntities.push_back(std::move(child));
		Broadcast_WorldEntitySpawned(m_WorldEntities.back());
	}

	m_iNextNetEntityId = nextId;

	return true;
}

NS_END
