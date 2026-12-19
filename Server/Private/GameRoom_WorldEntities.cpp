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

// sessionId로 입장 작업에 연결된 플레이어를 찾아 정리하는 복구 함수다.
void CGameRoom::Rollback_Join(const SESSION_ID sessionId)
{
	const auto sessionPlayerIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionPlayerIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const PLAYER_ID playerId = sessionPlayerIter->second;
	const auto playerIter = m_Players.find(playerId);

	// 판단 1. 플레이어 생성까지 진행된 입장만 개체 ID 색인도 갖는다. 그 단계까지 생긴 연결을 지운 뒤 세션의 바인딩도 해제한다.
	if (playerIter != m_Players.end())
	{
		m_PlayerIdByEntityId.erase(playerIter->second.iNetEntityId);
		m_Players.erase(playerIter);
	}

	m_PlayerIdBySessionId.erase(sessionPlayerIter);

	if (const shared_ptr<CClientSession> session = Find_Session(sessionId))
	{
		session->Bind_PlayerId(INVALID_PLAYER_ID);
	}
}

// 호출 · CGameRoom::Join(GameRoom_Admission.cpp)
bool CGameRoom::Is_PlayerAdmissionFull() const
{
	if (LostArk::Shared::WORLD_ID::VALTAN_ARENA == m_eWorldId &&
		Count_HumanPlayers() >= LostArk::Shared::MAX_VALTAN_RAID_PLAYERS)
	{
		return true;
	}

	return nullptr == Find_AvailablePlayerSpawn();
}

// 호출 · CGameRoom::Is_PlayerAdmissionFull, CGameRoom::CGameRoom(GameRoom.cpp)
const LostArk::Server::WORLD_BOOTSTRAP_PLACEMENT* CGameRoom::Find_AvailablePlayerSpawn() const
{
	for (const WORLD_BOOTSTRAP_PLACEMENT& placement : m_WorldBootstrap.Get_Placements())
	{
		if (!placement.isEnabled || placement.eKind != WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN)
		{
			continue;
		}

		bool isUsed = false;

		for (const auto& [playerId, player] : m_Players)
		{
			if (player.strSpawnPlacementId == placement.strPlacementId)
			{
				isUsed = true;
				break;
			}
		}

		// 판단 1. 활성 스폰 중 현재 플레이어가 쓰지 않는 첫 배치를 반환한다. 빈자리를 판단하는 키는 위치 좌표가 아니라 플레이어에 기록된 스폰 배치 ID다.
		if (!isUsed)
		{
			return &placement;
		}
	}

	return nullptr;
}

// 주요 호출 · CGameRoom::Stage_PlayerEntry(GameRoom_Admission.cpp), CGameRoom::Transfer_ColosseumMatchTo(GameRoom_Colosseum.cpp)
const LostArk::Server::WORLD_BOOTSTRAP_PLACEMENT* CGameRoom::Find_Placement(const string& placementId) const
{
	const auto& placements = m_WorldBootstrap.Get_Placements();
	const auto iter =
		ranges::find(placements.begin(), placements.end(), placementId, &WORLD_BOOTSTRAP_PLACEMENT::strPlacementId);

	return placements.end() != iter ? &*iter : nullptr;
}

// 분신을 실제로 만들 수 있는 트리거만 소유 보스의 소환 근거로 인정한다.
static bool Can_SpawnClone(const BOSS_PATTERN_MECHANIC_TRIGGER& trigger)
{
	return BOSS_PATTERN_MECHANIC_TRIGGER_KIND::REAL_GAZE_TELEPORT == trigger.eKind ||
		   (BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CROSS_DIRECTION_CLONES == trigger.eKind &&
			trigger.DirectionPatternIds.size() == 4u) ||
		   (BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SUMMON_PATTERNS == trigger.eKind && !trigger.PatternSpawns.empty());
}

// 소유 보스가 현재 실행하는 패턴과 생성할 개체의 원형을 함께 대조한다.
static bool Allows_DependentSpawn(
	const BOSS_PATTERN_DEFINITION& pattern,
	const SERVER_WORLD_ENTITY& owner,
	const SERVER_WORLD_ENTITY& staged,
	bool isKoukuClone)
{
	const bool isCurrentPattern = pattern.strPatternId == owner.strPatternId;

	if (isKoukuClone)
	{
		return isCurrentPattern && owner.strArchetypeId == staged.strArchetypeId &&
			   std::any_of(pattern.MechanicTriggers.begin(), pattern.MechanicTriggers.end(), Can_SpawnClone);
	}

	const bool phaseThreeFinaleController =
		owner.bGhostPhasePatternLoopActive && 3u == owner.iPhase && "BOSS_VALTAN" == owner.strArchetypeId &&
		"boss.valtan.center" == owner.strPlacementId && "VALTAN_GHOST_FINALE" == pattern.strPatternId;

	return (isCurrentPattern || phaseThreeFinaleController) &&
		   BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP == pattern.Finale.eKind &&
		   pattern.Finale.strGhostArchetypeId == staged.strArchetypeId;
}

// 주요 호출 · CGameRoom::Initialize_WorldEntities, CGameRoom::Advance_Gate(GameRoom_GateProgress.cpp)
bool CGameRoom::Build_WorldEntity(
	const WORLD_BOOTSTRAP_PLACEMENT& placement,
	const LostArk::Shared::NET_ENTITY_ID netEntityId,
	SERVER_WORLD_ENTITY& outEntity,
	const CGameplayCatalog* definitionCatalog,
	const LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId,
	const uint32_t ownerPatternSequence)
{
	const CGameplayCatalog& catalog = nullptr == definitionCatalog ? m_GameplayCatalog.Active() : *definitionCatalog;

	if (LostArk::Shared::INVALID_NET_ENTITY_ID == netEntityId ||
		WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN == placement.eKind || WORLD_BOOTSTRAP_KIND::TRIGGER_BOX == placement.eKind ||
		WORLD_BOOTSTRAP_KIND::COLLISION_BOX == placement.eKind ||
		WORLD_BOOTSTRAP_KIND::WORLD_OBJECT == placement.eKind || WORLD_BOOTSTRAP_KIND::END == placement.eKind ||
		(LostArk::Shared::INVALID_NET_ENTITY_ID != ownerBossNetEntityId &&
		 (WORLD_BOOTSTRAP_KIND::BOSS != placement.eKind || ownerBossNetEntityId == netEntityId)))
	{
		m_strStatus = "World entity placement is invalid";
		return false;
	}

	SERVER_WORLD_ENTITY staged{};
	staged.iNetEntityId = netEntityId;
	staged.iOwnerBossNetEntityId = ownerBossNetEntityId;
	staged.PinnedDefinitionRevision = catalog.Get_ActiveRevision();

	if (!staged.PinnedDefinitionRevision.Is_Valid())
	{
		m_strStatus = "Active gameplay revision is unavailable";
		return false;
	}

	staged.strPlacementId = placement.strPlacementId;
	staged.strArchetypeId = placement.strArchetypeId;
	staged.strEncounterId = placement.strEncounterId;
	staged.eKind = placement.eKind;
	staged.fPositionX = placement.fPositionX;
	staged.fPositionY = placement.fPositionY;
	staged.fPositionZ = placement.fPositionZ;
	staged.fYawDegrees = placement.fYawDegrees;

	if (WORLD_BOOTSTRAP_KIND::NPC == staged.eKind)
	{
		/* NPC가 HP 기본값 0 때문에 충돌 재구성에서
		빠지지 않도록 살아 있는 비전투 몸체로 표시한다.
		Shared 패킷의 충돌 반지름은 0을 유지하고, 서버가
		플레이어 크기의 별도 NPC 차단 몸체를 구성한다. */
		staged.iCurrentHp = 1u;
		staged.iMaximumHp = 1u;
		staged.fCollisionRadius = 0.f;
		staged.strActionId = CNpcBehaviorRuntime::IDLE_ACTION_ID;
		staged.iActionStartTick = 0u == m_iServerTick ? 1u : m_iServerTick;

		if (placement.bHasNpcBehavior &&
			!m_NpcBehaviorRuntime
				 .Initialize(placement, m_ServerNavigation, staged.iActionStartTick, staged, m_strStatus))
		{
			return false;
		}
	}

	if (WORLD_BOOTSTRAP_KIND::BOSS == staged.eKind)
	{
		const BOSS_RUNTIME_PROFILE* profile = catalog.Find_Boss(staged.strArchetypeId);
		const auto* patterns = catalog.Find_BossPatterns(staged.strEncounterId);

		if (nullptr == profile || profile->strEncounterId != staged.strEncounterId || nullptr == patterns ||
			patterns->empty())
		{
			m_strStatus = "Boss gameplay profile or damage profile is missing";
			return false;
		}

		bool isDependentArchetype = false;

		for (const auto& pattern : *patterns)
		{
			if (BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP == pattern.Finale.eKind &&
				pattern.Finale.strGhostArchetypeId == staged.strArchetypeId)
			{
				isDependentArchetype = true;
				break;
			}
		}

		const bool isKoukuClone = LostArk::Shared::INVALID_NET_ENTITY_ID != ownerBossNetEntityId &&
								  LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId &&
								  staged.strArchetypeId.starts_with(KOUKUSAYDON_ARENA_BOSS_ARCHETYPE_PREFIX);

		if ((isDependentArchetype || isKoukuClone) != (LostArk::Shared::INVALID_NET_ENTITY_ID != ownerBossNetEntityId))
		{
			m_strStatus = "Boss archetype requires its declared primary/dependent spawn role";
			return false;
		}

		if (isDependentArchetype || isKoukuClone)
		{
			const auto liveOwner = ranges::find(
				m_WorldEntities.begin(),
				m_WorldEntities.end(),
				ownerBossNetEntityId,
				&SERVER_WORLD_ENTITY::iNetEntityId);
			const SERVER_WORLD_ENTITY* owner =
				isKoukuClone && ownerPatternSequence
					? Find_KoukuOccurrenceOwner(ownerBossNetEntityId, ownerPatternSequence)
					: (liveOwner == m_WorldEntities.end() ? nullptr : &*liveOwner);

			if (!owner || liveOwner == m_WorldEntities.end() || !liveOwner->iCurrentHp ||
				liveOwner->eAction == SERVER_ENTITY_ACTION::DEAD || liveOwner->bMechanicLedgerRequiresReset ||
				WORLD_BOOTSTRAP_KIND::BOSS != owner->eKind ||
				LostArk::Shared::INVALID_NET_ENTITY_ID != owner->iOwnerBossNetEntityId || 0u == owner->iCurrentHp ||
				SERVER_ENTITY_ACTION::DEAD == owner->eAction || owner->bMechanicLedgerRequiresReset ||
				owner->strEncounterId != staged.strEncounterId ||
				owner->PinnedDefinitionRevision != catalog.Get_ActiveRevision())
			{
				m_strStatus = "Dependent boss requires a live primary in its pinned encounter";
				return false;
			}

			const auto* ownerPatterns = patterns;

			// 판단 1. 실행을 시작하며 고정한 Product 버전이 기본 전투 카탈로그보다 최신일 수 있다.
			if (isKoukuClone)
			{
				if (const auto* product = Resolve_KoukuProductCatalog())
				{
					ownerPatterns = product->Find_BossPatterns(owner->strEncounterId);
				}
			}

			bool ownerRunsFinale = false;

			// 판단 2. 주인에게 등록된 패턴 중 요청한 종속 개체 생성을 허용한 정의가 있어야 한다. 보스가 실재한다는 이유만으로 아무 자식 개체나 생성하지 않는다.
			if (ownerPatterns)
			{
				for (const auto& pattern : *ownerPatterns)
				{
					if (Allows_DependentSpawn(pattern, *owner, staged, isKoukuClone))
					{
						ownerRunsFinale = true;
						break;
					}
				}
			}

			if (!ownerRunsFinale)
			{
				m_strStatus = "Dependent boss owner is not running its declared finale";
				return false;
			}
		}

		const vector<BOSS_PART_DEFINITION>* bossParts = catalog.Find_BossParts(staged.strArchetypeId);
		const vector<BOSS_PART_DEFINITION> noBossParts;
		string combatStatus;

		if (!CBossCombatRuntime::Initialize(
				staged.BossCombat,
				nullptr == bossParts ? noBossParts : *bossParts,
				combatStatus))
		{
			m_strStatus = std::move(combatStatus);
			return false;
		}

		staged.iCurrentHp = profile->iMaximumHp;
		staged.iMaximumHp = profile->iMaximumHp;
		staged.iDamageReferenceHp = profile->iDamageReferenceHp;
		staged.iMaximumHealthBars = profile->iMaximumHealthBars;
		staged.iLastEvaluatedHealthBar = profile->iMaximumHealthBars;
		staged.iAttackPower = profile->iAttackPower;
		staged.fCollisionRadius = profile->fCollisionRadius;
		staged.fEngageDistance = profile->fEngageDistance;
		staged.fMoveSpeed = profile->fMoveSpeed;
		staged.PhasePolicy = profile->PhasePolicy;
		staged.iPhaseTwoHpPercent = profile->PhasePolicy.iThresholdPercent;
		/* 저작된 장갑판은 전부 온전한 상태로 시작한다. 장갑판이 없는
		보스의 목록은 비어 있어 기존과 같이 피해 경감이 적용되지 않는다. */
		staged.ArmorPlates.clear();
		staged.ArmorPlates.reserve(profile->ArmorPlates.size());

		for (const BOSS_ARMOR_PLATE& plate : profile->ArmorPlates)
		{
			SERVER_BOSS_ARMOR_PLATE_STATE state{};
			state.iPlateIndex = plate.iPlateIndex;
			state.iRemainingDurability = plate.iDurability;
			state.iDefense = plate.iDefense;
			staged.ArmorPlates.push_back(state);
		}

		if (m_ServerNavigation.Is_Loaded())
		{
			/* 걸을 수 있는 칸에 둔 배치는 저작 XZ를
			유지하고 높이만 격자에서 읽는다. 쿠크의 4m 격자
			중앙에 맞추면 관문 보스가 최대 2.8m 이동해
			플레이어 도착점과 겹친다. 격자 밖이나
			막힌 칸만 가까운 이동 가능 위치에 투영한다. */
			/* 2관문의 거대 세이튼은 바닥보다 높은 곳에 선다. XZ는
			내비게이션에서 검사하고 높이는 저장된 배치값을 따른다. */
			const bool preserveAuthoredHeight = LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId &&
												staged.strArchetypeId == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON";
			SERVER_NAV_POINT projected{};

			if (m_ServerNavigation.Is_PointWalkableExact(staged.fPositionX, staged.fPositionZ) &&
				m_ServerNavigation.Sample_Position(staged.fPositionX, staged.fPositionZ, projected))
			{
				if (!preserveAuthoredHeight)
				{
					staged.fPositionY = projected.y;
				}
			}
			else if (m_ServerNavigation.Project_Point(staged.fPositionX, staged.fPositionZ, projected))
			{
				staged.fPositionX = projected.x;

				if (!preserveAuthoredHeight)
				{
					staged.fPositionY = projected.y;
				}

				staged.fPositionZ = projected.z;
			}
			else
			{
				m_strStatus = "Boss placement is outside server navigation";
				return false;
			}
		}
	}

	staged.fSpawnPositionX = staged.fPositionX;
	staged.fSpawnPositionY = staged.fPositionY;
	staged.fSpawnPositionZ = staged.fPositionZ;
	outEntity = std::move(staged);

	return true;
}

// 주요 호출 · CGameRoom::Reset_ReplayableArenaWhenEmpty, CGameRoom::Reset_ValtanArenaWhenEmpty
bool CGameRoom::Initialize_WorldEntities()
{
	m_WorldEntities.clear();
	m_KoukuCardRainSoldiers.clear();

	for (const WORLD_BOOTSTRAP_PLACEMENT& placement : m_WorldBootstrap.Get_Placements())
	{
		if (!placement.isEnabled || placement.eKind == WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN ||
			placement.eKind == WORLD_BOOTSTRAP_KIND::TRIGGER_BOX ||
			placement.eKind == WORLD_BOOTSTRAP_KIND::COLLISION_BOX)
		{
			continue;
		}

		// 판단 1. 배치를 새 개체로 만들 때 사용할 네트워크 ID가 고갈됐으면 방 초기화를 중단한다. 클라이언트가 식별할 수 없는 개체를 등록하지 않는다.
		if (m_iNextNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID)
		{
			m_strStatus = "World entity ID space exhausted";
			return false;
		}

		SERVER_WORLD_ENTITY entity{};

		if (!Build_WorldEntity(placement, m_iNextNetEntityId, entity))
		{
			return false;
		}

		++m_iNextNetEntityId;
		m_WorldEntities.push_back(std::move(entity));
	}

	return true;
}

// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
bool CGameRoom::Reset_ReplayableArenaWhenEmpty()
{
	if (m_eWorldId == WORLD_ID::MAHARAKA && Count_HumanPlayers() == 0u)
	{
		Clear_MaharakaWaterpangAI();
		m_iWaterpangAIRetryTick = 0u;
		m_MaharakaWaterpangIntro.reset();
		m_MaharakaWaterpangDebugEvent.reset();
		m_MaharakaWaterGunShots.clear();
	}

	// 판단 1. 재시작을 지원하는 아레나라도 사람이 남아 있으면 전체 초기화를 건너뛴다. 마지막 사람이 나간 뒤에만 트리거와 스폰 그룹을 초기 상태로 재구성한다.
	if ((WORLD_ID::CHARACTER_SELECT_ARENA != m_eWorldId && WORLD_ID::VALTAN_ARENA != m_eWorldId &&
		 WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId) ||
		Count_HumanPlayers() != 0u)
	{
		return true;
	}

	Clear_KoukuSaydonPatternTest();
	Update_KoukuWorldBodies(m_iServerTick);
	// 마지막 플레이어가 떠난 방을 다시 사용할 때 이전 레이드의 관문 투표·클리어 상태를
	// 비운다. 참가자가 남아 있으면 앞선 검사에서 반환하므로 그 파티의 전투는 유지된다.
	m_GateProgress = {};
	m_ArenaAssembly.Reset();

	if (WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId)
	{
		Stop_KoukuBingoDuration(true);
		Reset_CardMaze();
		m_KoukuRaid.Reset_Run();
		m_KoukuRaid.Clear_Receipts();
		m_PendingKoukuMechanicTriggers.clear();
		m_KoukuMario.Clear_Entries();
		m_KoukuMario.Clear_AllBalls();
	}

	m_KoukuMario.Set_NextEntryStage(1u);
	string resetStatus;

	if (!m_ServerTriggerSystem.Initialize(m_WorldBootstrap.Get_Placements(), resetStatus))
	{
		m_strStatus = std::move(resetStatus);
		Mark_RuntimeFailure("empty-arena-reset.trigger-system");
		return false;
	}

	if (!m_SpawnGroupRuntime.Initialize(m_SpawnGroupBootstrap, resetStatus))
	{
		m_strStatus = std::move(resetStatus);
		Mark_RuntimeFailure("empty-arena-reset.spawn-groups");
		return false;
	}

	if (!Initialize_WorldEntities())
	{
		Mark_RuntimeFailure("empty-arena-reset.world-entities");
		return false;
	}

	m_CombatObjectRuntime.Reset();
	m_CombatObjectRuntime.Discard_PendingLifecycle();
	m_TickDamageEvents.clear();
	m_TickBossCombatEvents.clear();
	m_iNextBossCombatEventSequence = 1u;
	m_ValtanPatternIdTestSequenceBySessionId.clear();
	m_ValtanPatternFlowStartSequenceBySessionId.clear();
	m_ValtanPatternFlowControlSequenceBySessionId.clear();
	m_KoukuSaydonPatternTestReceiptBySessionId.clear();
	m_PendingKoukuSaydonPatternTestLifecycle.clear();
	Cancel_ValtanPatternIdTest("room reset after the last player left");
	m_ValtanNextPattern.Clear_Receipts();
	m_ValtanPatternFlowTest = {};
	m_ValtanFightPageStart = {};
	m_strStatus = "Replayable arena reset after the room became empty";

	return true;
}

// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
bool CGameRoom::Reset_ValtanArenaWhenEmpty()
{
	// 판단 1. 사람이 남아 있는 발탄 전투에는 빈 방 복구를 적용하지 않는다. 발탄 방의 마지막 사람이 빠진 경우에만 소환·소품·지형을 다시 준비한다.
	if (WORLD_ID::VALTAN_ARENA != m_eWorldId || Count_HumanPlayers() != 0u)
	{
		return true;
	}

	string resetStatus;
	const uint32_t resetTick = 0u == m_iServerTick ? 1u : m_iServerTick;

	if (!m_SpawnGroupRuntime.Initialize(m_SpawnGroupBootstrap, resetStatus))
	{
		m_strStatus = std::move(resetStatus);
		Mark_RuntimeFailure("valtan-empty-reset.spawn-groups");
		return false;
	}

	m_iPillarTestBreakTick = 0u;
	m_bPillarTestCycleArmed = false;
	m_ValtanTimelineTest = {};
	m_ValtanFightPageStart = {};

	if (m_EncounterPropRuntime.Is_Initialized() && !m_EncounterPropRuntime.Reset(resetStatus, resetTick))
	{
		m_strStatus = std::move(resetStatus);
		Mark_RuntimeFailure("valtan-empty-reset.encounter-props");
		return false;
	}

	if (!m_WorldDestructionRuntime.Reset(resetStatus, resetTick))
	{
		m_strStatus = std::move(resetStatus);
		Mark_RuntimeFailure("valtan-empty-reset.world-destruction");
		return false;
	}

	Reset_WorldPickups(resetTick);
	m_ServerCollisionSystem.Reset_RuntimeStates();
	m_ServerNavigation.Reset_RuntimeBlockers();
	m_iNextWorldDestructionEventSequence = 1u;
	m_iNextBossCombatEventSequence = 1u;

	if (!Initialize_WorldEntities())
	{
		Mark_RuntimeFailure("valtan-empty-reset.world-entities");
		return false;
	}

	m_TickDamageEvents.clear();
	m_TickBossCombatEvents.clear();
	/* 새 전투에서 이전 참가자가 지정한 체력 줄은 현재 보스를 가리키지
	않으므로 비운다. 이전 참가자의 요청 순번은 퇴장할 때 이미 정리됐다. */
	m_iValtanTestArmedHealthBar = 0u;
	// 다음 파티는 에스더 게이지 0에서 시작한다. 기존
	// 소환체는 위에서 엔티티와 함께 정리했고, 아직
	// 착지하지 않은 소환 예약도 해제한다.
	m_PendingEstherSummons.clear();
	m_EstherZones.clear();
	m_EstherSkillSystem.Reset();
	m_bValtanRaidCleared = false;
	m_strStatus = "Valtan arena reset after the room became empty";

	return true;
}

// 호출 · CGameRoom::Apply_BossPatternScheduledSpawnWave, CGameRoom::Update_ValtanGhostPortalScheduler(GameRoom_ValtanGhost.cpp)
bool CGameRoom::Apply_BossPatternStageActions(
	SERVER_WORLD_ENTITY& boss,
	const string& patternId,
	const string& actionId,
	const BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
	const uint32_t serverTick,
	const uint32_t spawnWaveOrdinal,
	const bool scheduledSpawnWave)
{
	const CGameplayCatalog* occurrenceCatalog = Resolve_ValtanGameplayCatalog(boss);

	// 판단 1. 이 동작이 고정한 카탈로그 세대를 찾지 못하면 단계 동작을 준비할 수 없다. 새 활성 세대의 동작을 대신 실행하지 않고 실패 사유를 남긴다.
	if (nullptr == occurrenceCatalog)
	{
		m_strStatus = "Boss stage action pinned gameplay generation is missing";
		return false;
	}

	SERVER_BOSS_COMBAT_STATE stagedCombat = boss.BossCombat;
	uint8_t stagedGameplayPhase = boss.iPhase;
	SERVER_COMBAT_OBJECT_TRANSACTION transaction = m_CombatObjectRuntime.Begin_Transaction();

	if (!Stage_BossPatternStageActions(
			boss,
			*occurrenceCatalog,
			patternId,
			actionId,
			trigger,
			serverTick,
			stagedCombat,
			stagedGameplayPhase,
			transaction,
			spawnWaveOrdinal,
			scheduledSpawnWave))
	{
		CValtanBrain::Fail_Mechanic(
			boss,
			patternId,
			SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_PREFLIGHT,
			serverTick);
		return false;
	}

	if (!m_CombatObjectRuntime.Commit(std::move(transaction)))
	{
		m_strStatus = "Boss stage combat object transaction changed";
		CValtanBrain::Fail_Mechanic(boss, patternId, SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_COMMIT, serverTick);
		return false;
	}

	boss.BossCombat = std::move(stagedCombat);
	boss.iPhase = stagedGameplayPhase;

	if (!scheduledSpawnWave && !Commit_BossPatternPlayerStageActions(
								   boss,
								   *occurrenceCatalog,
								   patternId,
								   actionId,
								   trigger,
								   serverTick,
								   spawnWaveOrdinal))
	{
		m_strStatus = "Boss player stage action commit failed";
		return false;
	}

	return true;
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Apply_BossPatternScheduledSpawnWave(SERVER_WORLD_ENTITY& boss, const uint32_t serverTick)
{
	if (boss.strPatternId.empty() || boss.strActionId.empty() || 0u == boss.iActionStartTick)
	{
		return true;
	}

	const CGameplayCatalog* catalog = Resolve_ValtanGameplayCatalog(boss);

	// 판단 1. 예정된 연사는 패턴이 시작할 때 고정한 정의에서 시점과 횟수를 읽는다. 그 세대가 사라졌으면 새 카탈로그의 비슷한 연사로 대체하지 않는다.
	if (nullptr == catalog)
	{
		m_strStatus = "Boss scheduled volley pinned gameplay generation is missing";
		return false;
	}

	const auto* patterns = catalog->Find_BossPatterns(boss.strEncounterId);

	if (nullptr == patterns)
	{
		m_strStatus = "Boss scheduled volley encounter is missing";
		return false;
	}

	auto pattern = patterns->begin();

	for (; pattern != patterns->end(); ++pattern)
	{
		const BOSS_PATTERN_DEFINITION& candidate = *pattern;

		if (candidate.strPatternId == boss.strPatternId)
		{
			break;
		}
	}

	if (patterns->end() == pattern)
	{
		m_strStatus = "Boss scheduled volley pattern is missing";
		return false;
	}

	auto stage = pattern->Stages.begin();

	for (; stage != pattern->Stages.end(); ++stage)
	{
		const BOSS_PATTERN_STAGE_DEFINITION& candidate = *stage;

		if (candidate.strActionId == boss.strActionId)
		{
			break;
		}
	}

	if (pattern->Stages.end() == stage)
	{
		m_strStatus = "Boss scheduled volley stage is missing";
		return false;
	}

	const BOSS_PATTERN_STAGE_ACTION* scheduledAction = nullptr;

	for (const BOSS_PATTERN_STAGE_ACTION& action : stage->Actions)
	{
		if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != action.eTrigger ||
			BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY != action.eKind ||
			(0u == action.Volley.iFirstSpawnOffsetMs && action.Volley.iSpawnCount <= 1u))
		{
			continue;
		}

		if (nullptr != scheduledAction &&
			(scheduledAction->Volley.iFirstSpawnOffsetMs != action.Volley.iFirstSpawnOffsetMs ||
			 scheduledAction->Volley.iSpawnCount != action.Volley.iSpawnCount ||
			 scheduledAction->Volley.iSpawnIntervalMs != action.Volley.iSpawnIntervalMs))
		{
			m_strStatus = "Boss scheduled volleys do not share one clock";
			return false;
		}

		scheduledAction = &action;
	}

	if (nullptr == scheduledAction)
	{
		return true;
	}

	if (0u == boss.iAppliedPatternStageSpawnWaveCount && 0u == scheduledAction->Volley.iFirstSpawnOffsetMs)
	{
		m_strStatus = "Boss scheduled volley ENTER wave was not committed";
		return false;
	}

	if (boss.iAppliedPatternStageSpawnWaveCount >= scheduledAction->Volley.iSpawnCount)
	{
		return true;
	}

	const uint32_t waveOrdinal = boss.iAppliedPatternStageSpawnWaveCount;
	const uint64_t dueMilliseconds = static_cast<uint64_t>(scheduledAction->Volley.iFirstSpawnOffsetMs) +
									 static_cast<uint64_t>(waveOrdinal) * scheduledAction->Volley.iSpawnIntervalMs;
	const uint64_t elapsedTicks = Elapsed_ServerTicksSkippingReservedZero(boss.iActionStartTick, serverTick);

	if (elapsedTicks * 1000ull < dueMilliseconds * static_cast<uint64_t>(SERVER_TICK_HZ))
	{
		return true;
	}

	if (!Apply_BossPatternStageActions(
			boss,
			boss.strPatternId,
			boss.strActionId,
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
			serverTick,
			waveOrdinal,
			true))
	{
		return false;
	}

	++boss.iAppliedPatternStageSpawnWaveCount;

	return true;
}

// 호출 · CGameRoom::Commit_ValtanStageTransition(GameRoom_ValtanSimulation.cpp), CGameRoom::Update_ValtanStageMotion(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Apply_BossPatternStageTransition(
	SERVER_WORLD_ENTITY& boss,
	const string& previousPatternId,
	const string& previousActionId,
	const string& nextPatternId,
	const string& nextActionId,
	const LostArk::Shared::GameplayDataRevision& previousDefinitionRevision,
	const LostArk::Shared::GameplayDataRevision& nextDefinitionRevision,
	const uint32_t serverTick)
{
	const string& failurePatternId = nextPatternId.empty() ? previousPatternId : nextPatternId;
	SERVER_BOSS_COMBAT_STATE stagedCombat = boss.BossCombat;
	uint8_t stagedGameplayPhase = boss.iPhase;
	SERVER_COMBAT_OBJECT_TRANSACTION transaction = m_CombatObjectRuntime.Begin_Transaction();
	const CGameplayCatalog* previousCatalog =
		previousPatternId.empty() ? &m_GameplayCatalog.Active() : m_GameplayCatalog.Resolve(previousDefinitionRevision);
	const CGameplayCatalog* nextCatalog =
		nextPatternId.empty() ? &m_GameplayCatalog.Active() : m_GameplayCatalog.Resolve(nextDefinitionRevision);

	// 판단 1. 단계 이탈과 새 단계 진입이 서로 다른 시점의 정의를 참조할 수 있다. 양쪽 카탈로그가 모두 있어야 이전 상태 해제와 새 상태 준비를 한 전환으로 처리한다.
	if (nullptr == previousCatalog || nullptr == nextCatalog)
	{
		m_strStatus = "Boss stage transition pinned gameplay generation is missing";
		return false;
	}

	if (!Stage_BossPatternStageActions(
			boss,
			*previousCatalog,
			previousPatternId,
			previousActionId,
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
			serverTick,
			stagedCombat,
			stagedGameplayPhase,
			transaction) ||
		!Stage_BossPatternStageActions(
			boss,
			*nextCatalog,
			nextPatternId,
			nextActionId,
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
			serverTick,
			stagedCombat,
			stagedGameplayPhase,
			transaction))
	{
		CValtanBrain::Fail_Mechanic(
			boss,
			failurePatternId,
			SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_PREFLIGHT,
			serverTick);
		return false;
	}

	uint32_t nextStageAppliedSpawnWaveCount = nextActionId.empty() ? 0u : 1u;

	// 판단 2. 새 액션이 비어 있지 않으면 다음 발생의 카탈로그에서 진입할 단계를 검증한다. 이전 단계의 EXIT와 다음 ENTER가 항상 같은 revision이라고 가정하지 않는다.
	if (!nextActionId.empty())
	{
		const auto* nextPatterns = nextCatalog->Find_BossPatterns(boss.strEncounterId);

		if (nullptr == nextPatterns)
		{
			m_strStatus = "Boss next-stage scheduled volley encounter is missing";
			return false;
		}

		const auto nextPattern = ranges::find(
			nextPatterns->begin(),
			nextPatterns->end(),
			nextPatternId,
			&BOSS_PATTERN_DEFINITION::strPatternId);

		if (nextPatterns->end() == nextPattern)
		{
			m_strStatus = "Boss next-stage scheduled volley pattern is missing";
			return false;
		}

		const auto nextStage = ranges::find(
			nextPattern->Stages.begin(),
			nextPattern->Stages.end(),
			nextActionId,
			&BOSS_PATTERN_STAGE_DEFINITION::strActionId);

		if (nextPattern->Stages.end() == nextStage)
		{
			m_strStatus = "Boss next-stage scheduled volley owner is missing";
			return false;
		}

		for (const BOSS_PATTERN_STAGE_ACTION& action : nextStage->Actions)
		{
			if (BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER != action.eTrigger ||
				BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY != action.eKind ||
				(0u == action.Volley.iFirstSpawnOffsetMs && action.Volley.iSpawnCount <= 1u))
			{
				continue;
			}

			nextStageAppliedSpawnWaveCount = 0u == action.Volley.iFirstSpawnOffsetMs ? 1u : 0u;
			break;
		}
	}

	WORLD_DESTRUCTION_TRANSACTION worldTransaction{};
	vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE> worldEvents;
	bool hasWorldTransaction = false;

	// 판단 3. 지형 파괴 런타임과 보스의 실행 번호가 모두 유효해야 패턴·단계를 지형 트리거에 연결한다. 아무 단계 변화나 벽 파괴 요청으로 만들지 않는다.
	if (m_WorldDestructionRuntime.Is_Initialized() && 0u != boss.iNetEntityId && 0u != boss.iPatternSequence &&
		!boss.strPatternId.empty() && !boss.strPatternStageId.empty() && !boss.strActionId.empty())
	{
		WORLD_DESTRUCTION_ACTION_TUPLE worldAction{};
		worldAction.strPatternId = boss.strPatternId;
		worldAction.strStageId = boss.strPatternStageId;
		worldAction.strActionId = boss.strActionId;
		worldAction.iStageIndex = boss.iPatternStageIndex;
		string worldStatus;
		const WORLD_DESTRUCTION_PREPARE_RESULT worldResult = m_WorldDestructionRuntime.Prepare_StageTrigger(
			worldAction,
			boss.iNetEntityId,
			boss.iPatternSequence,
			serverTick,
			worldTransaction,
			worldStatus);

		// 판단 3-1. 지형 전이가 준비된 경우 충돌 상자와 이동 조건의 변경도 사본에서 준비한다. 일부만 준비된 전이로 맵을 반쯤 열린 상태에 두지 않는다.
		if (WORLD_DESTRUCTION_PREPARE_RESULT::READY == worldResult)
		{
			vector<SERVER_COLLISION_STATE_CHANGE> collisionChanges;
			vector<SERVER_NAVIGATION_CONDITION_CHANGE> navigationChanges;
			SERVER_COLLISION_STATE_STAGE collisionStage{};
			SERVER_NAVIGATION_CONDITION_STAGE navigationStage{};

			Build_WorldDestructionStateChanges(worldTransaction, collisionChanges, navigationChanges);

			if (!Build_WorldDestructionLiveEvents(worldTransaction, boss, worldEvents, worldStatus) ||
				!m_ServerCollisionSystem.Prepare_StateChanges(collisionChanges, collisionStage, worldStatus) ||
				!m_ServerNavigation.Prepare_ConditionChanges(navigationChanges, navigationStage, worldStatus))
			{
				m_strStatus = std::move(worldStatus);
				CValtanBrain::Fail_Mechanic(
					boss,
					failurePatternId,
					SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_PREFLIGHT,
					serverTick);
				return false;
			}

			hasWorldTransaction = true;
		}
		else if (
			WORLD_DESTRUCTION_PREPARE_RESULT::NO_MATCH != worldResult &&
			WORLD_DESTRUCTION_PREPARE_RESULT::DUPLICATE_REQUEST != worldResult &&
			WORLD_DESTRUCTION_PREPARE_RESULT::NO_CHANGE != worldResult)
		{
			m_strStatus = std::move(worldStatus);
			CValtanBrain::Fail_Mechanic(
				boss,
				failurePatternId,
				SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_PREFLIGHT,
				serverTick);
			return false;
		}
	}

	if (!m_CombatObjectRuntime.Commit(std::move(transaction)))
	{
		m_strStatus = "Boss stage transition combat object transaction changed";
		CValtanBrain::Fail_Mechanic(
			boss,
			failurePatternId,
			SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_COMMIT,
			serverTick);
		return false;
	}

	boss.BossCombat = std::move(stagedCombat);
	boss.iPhase = stagedGameplayPhase;
	/* 첫 웨이브가 지연되면 ENTER 처리에는 넣지 않는다.
	   순번 0은 고정 틱으로 예약한 시각까지 대기한다. */
	boss.iAppliedPatternStageSpawnWaveCount = nextStageAppliedSpawnWaveCount;

	// 판단 4. 확정할 지형 전이가 있는 단계만 실제 지형 변경과 사건을 제출한다. 없는 단계에서는 패턴 전환만 진행한다.
	if (hasWorldTransaction)
	{
		string worldStatus;

		if (!Commit_WorldDestructionTransaction(worldTransaction, worldEvents, serverTick, worldStatus))
		{
			m_strStatus = std::move(worldStatus);
			CValtanBrain::Fail_Mechanic(
				boss,
				failurePatternId,
				SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_COMMIT,
				serverTick);
			return false;
		}

		if (!worldEvents.empty())
		{
			const uint64_t lastSequence = worldEvents.back().iEventSequence;

			m_iNextWorldDestructionEventSequence =
				(numeric_limits<uint64_t>::max)() == lastSequence ? 0u : lastSequence + 1u;
		}
	}

	if (!Commit_BossPatternPlayerStageActions(
			boss,
			*previousCatalog,
			previousPatternId,
			previousActionId,
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
			serverTick) ||
		!Commit_BossPatternPlayerStageActions(
			boss,
			*nextCatalog,
			nextPatternId,
			nextActionId,
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
			serverTick))
	{
		m_strStatus = "Boss player stage action commit failed";
		CValtanBrain::Fail_Mechanic(
			boss,
			failurePatternId,
			SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_COMMIT,
			serverTick);
		return false;
	}

	return true;
}

bool CGameRoom::Is_SpawnPointWalkable(
	const SERVER_NAV_POINT& anchor,
	const BOSS_COMBAT_OBJECT_VOLLEY& volley,
	const float centerX,
	const float centerZ,
	float& outY)
{
	SERVER_NAV_POINT center{};

	if (!m_ServerNavigation.Is_PointWalkableExact(centerX, centerZ) ||
		!m_ServerNavigation.Sample_Position(centerX, centerZ, center) || !std::isfinite(center.y) ||
		std::abs(center.y - anchor.y) > volley.fArenaHeightToleranceM)
	{
		return false;
	}

	outY = center.y;

	return true;
}

// 주요 호출 · CGameRoom::Stage_BossPatternStageActions(GameRoom_BossStageActions.cpp), CGameRoom::Commit_KoukuMechanicTriggers(GameRoom_KoukuMechanics.cpp)
bool CGameRoom::Resolve_ArenaRandomVolleyOrigins(
	const SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_STAGE_ACTION& action,
	const BOSS_COMBAT_OBJECT_DEFINITION& definition,
	const uint32_t spawnWaveOrdinal,
	vector<SERVER_COMBAT_OBJECT_LOCKED_TARGET>& outOrigins,
	const float explicitMinimumSpacingM,
	const SERVER_NAV_POINT* anchorOverride)
{
	outOrigins.clear();

	const BOSS_COMBAT_OBJECT_VOLLEY& volley = action.Volley;
	const SERVER_NAV_POINT anchor =
		anchorOverride ? *anchorOverride
					   : SERVER_NAV_POINT{boss.fSpawnPositionX, boss.fSpawnPositionY, boss.fSpawnPositionZ};

	// 판단 1. 경기장 랜덤 발사점 수가 0이면 추첨할 원점이 없다. 기본 앵커를 사용하는 연사까지 무작위 위치를 계산하지 않는다.
	if (0u == volley.iArenaRandomCount)
	{
		return true;
	}

	if (!m_ServerNavigation.Is_Loaded() ||
		BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::BOSS_SPAWN_POSITION != volley.eArenaAnchorPolicy ||
		0u == boss.iNetEntityId || 0u == boss.iPatternSequence || !std::isfinite(anchor.x) ||
		!std::isfinite(anchor.y) || !std::isfinite(anchor.z) || !std::isfinite(volley.fArenaRandomRadiusM) ||
		volley.fArenaRandomRadiusM <= 0.f || !std::isfinite(volley.fArenaHeightToleranceM) ||
		volley.fArenaHeightToleranceM <= 0.f)
	{
		m_strStatus = "Boss arena-random volley contract is invalid";
		return false;
	}

	// 표현 전용 일제 사격에는 간격의 기준이 될 피해 반경이 없다.
	const float minimumSpacing =
		explicitMinimumSpacingM == 0.f ? Resolve_VolleyMinimumSpacing(definition) : explicitMinimumSpacingM;

	if (!std::isfinite(minimumSpacing) || minimumSpacing <= 0.f)
	{
		m_strStatus = "Boss arena-random volley spacing is invalid";
		return false;
	}

	const float minimumSpacingSquared = minimumSpacing * minimumSpacing;

	/* 무작위 전장 배치는 유효한 중심점을 지정한다.
	   발탄 내비게이션에는 의도적으로 끊긴 부분이 있어
	   반경 3.5m 전체를 검사하지 않는다. 서버 지면에
	   중심을 고정하고 저작 간격 또는 기존 피해
	   지름만큼 중심끼리 띄운다. */

	try
	{
		outOrigins.reserve(volley.iArenaRandomCount);
	}
	catch (const std::bad_alloc&)
	{
		m_strStatus = "Boss arena-random volley allocation failed";
		return false;
	}

	const uint64_t baseSeed = Mix_DeterministicRandom(
		Hash_StableId(action.strTargetId) ^ (static_cast<uint64_t>(boss.iNetEntityId) << 32u) ^
		static_cast<uint64_t>(boss.iPatternSequence) ^ (static_cast<uint64_t>(spawnWaveOrdinal) << 48u));

	for (uint32_t attempt = 0u; attempt < ARENA_RANDOM_MAXIMUM_ATTEMPTS && outOrigins.size() < volley.iArenaRandomCount;
		 ++attempt)
	{
		const uint64_t attemptSeed = baseSeed ^ (static_cast<uint64_t>(attempt + 1u) * 0xd6e8feb86659fd93ull);
		const float radius = std::sqrt(DeterministicUnitFloat(attemptSeed)) * volley.fArenaRandomRadiusM;
		const float angle = DeterministicUnitFloat(attemptSeed ^ 0xa0761d6478bd642full) * TWO_PI;
		const float x = anchor.x + std::cos(angle) * radius;
		const float z = anchor.z + std::sin(angle) * radius;
		float y = 0.f;

		if (!Is_SpawnPointWalkable(anchor, volley, x, z, y))
		{
			continue;
		}

		bool overlaps = false;

		for (const auto& existing : outOrigins)
		{
			const float deltaX = x - existing.fPositionX;
			const float deltaZ = z - existing.fPositionZ;

			if (deltaX * deltaX + deltaZ * deltaZ + VOLLEY_SPACING_EPSILON < minimumSpacingSquared)
			{
				overlaps = true;
				break;
			}
		}

		if (overlaps)
		{
			continue;
		}

		SERVER_COMBAT_OBJECT_LOCKED_TARGET origin{};
		origin.fPositionX = x;
		origin.fPositionY = y;
		origin.fPositionZ = z;
		origin.bTrackUntilFirstPulse = false;
		outOrigins.push_back(origin);
	}

	if (outOrigins.size() != volley.iArenaRandomCount)
	{
		outOrigins.clear();
		m_strStatus = "Boss arena-random volley has no valid point set";
		return false;
	}

	return true;
}

// 호출 · CGameRoom::Update_ValtanStageMotion(GameRoom_ValtanSimulation.cpp), CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Apply_EncounterPropStageEntry(const SERVER_WORLD_ENTITY& boss, const uint32_t serverTick)
{
	if (!m_EncounterPropRuntime.Is_Initialized() || 0u == boss.iPatternSequence || boss.strPatternId.empty() ||
		boss.strPatternStageId.empty())
	{
		return true;
	}

	/* 비석은 생성 패턴이 끝나도 남는다. 이후
	   Stage가 지정한 한 쌍을 파괴하면
	   반대편 한 쌍이 공대가 이동할 엄폐물로
	   남는다. */
	const CGameplayCatalog* occurrenceCatalog = Resolve_ValtanGameplayCatalog(boss);

	// 판단 1. 소품의 단계 진입 행동도 현재 발생 회차가 고정한 카탈로그에서 가져온다. 그 근거가 없으면 다른 버전의 소품을 생성하지 않는다.
	if (nullptr == occurrenceCatalog)
	{
		m_strStatus = "Encounter prop pinned gameplay generation is missing";
		return false;
	}

	if (const vector<BOSS_PATTERN_DEFINITION>* propBreakPatterns =
			occurrenceCatalog->Find_BossPatterns(boss.strEncounterId))
	{
		auto propBreakPattern = propBreakPatterns->begin();

		for (; propBreakPattern != propBreakPatterns->end(); ++propBreakPattern)
		{
			const BOSS_PATTERN_DEFINITION& candidate = *propBreakPattern;

			if (candidate.strPatternId == boss.strPatternId)
			{
				break;
			}
		}

		if (propBreakPatterns->end() != propBreakPattern && boss.iPatternStageIndex < propBreakPattern->Stages.size())
		{
			const BOSS_PATTERN_STAGE_DEFINITION& propBreakStage = propBreakPattern->Stages[boss.iPatternStageIndex];
			const auto& propSlots = m_EncounterPropRuntime.Get_SlotStates();
			bool allowScriptedPropBreak = false;
			allowScriptedPropBreak =
				boss.bScriptedPatternPlayback && VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase &&
				boss.iNetEntityId == m_ValtanTimelineTest.iBossEntityId && m_ValtanTimelineTest.bAllowProductPropBreak;

			/* 세워진 쌍만 부술 수 있다. 일반 순환 파동은
			   비석이 없는 때에도 실행되므로 숨은 슬롯에
			   대한 파괴 요청은 거부한다. */
			bool everyNamedSlotRaised = !propBreakStage.PropBreakSlotIds.empty() &&
										(!boss.bScriptedPatternPlayback || allowScriptedPropBreak) &&
										propBreakStage.strPropBreakSetId == m_EncounterPropRuntime.Get_PropSetId() &&
										propBreakStage.strActionId == boss.strActionId;

			// 판단 2. 파괴 대상으로 명시한 슬롯을 하나씩 현재 소품 목록에서 찾는다. 같은 세트라도 일부 기둥만 올라온 상태를 전부 준비된 것으로 보지 않는다.
			if (everyNamedSlotRaised)
			{
				for (const auto& slotId : propBreakStage.PropBreakSlotIds)
				{
					const auto found = ranges::find(propSlots, slotId, &ENCOUNTER_PROP_SLOT_STATE::strSlotId);

					if (propSlots.end() == found || LostArk::Shared::ENCOUNTER_PROP_STATE::INTACT != found->eState)
					{
						everyNamedSlotRaised = false;
						break;
					}
				}
			}

			// 판단 3. 실제로 모든 대상 기둥이 올라와 있을 때만 파괴 묶음을 만든다. 앞 단계에서 이미 내려간 기둥을 다시 부수는 사건을 만들지 않는다.
			if (everyNamedSlotRaised)
			{
				ENCOUNTER_PROP_TRANSACTION breakTransaction{};
				string breakStatus;
				const ENCOUNTER_PROP_PREPARE_RESULT breakResult = m_EncounterPropRuntime.Prepare_BreakSlots(
					propBreakStage.PropBreakSlotIds,
					m_EncounterPropRuntime.Get_OccurrenceSequence(),
					serverTick,
					breakTransaction,
					breakStatus);

				if (ENCOUNTER_PROP_PREPARE_RESULT::READY == breakResult)
				{
					if (!m_EncounterPropRuntime.Commit(breakTransaction, breakStatus))
					{
						m_strStatus = std::move(breakStatus);
						return false;
					}

					Broadcast_EncounterPropSync();
				}
				else if (ENCOUNTER_PROP_PREPARE_RESULT::NO_CHANGE != breakResult)
				{
					m_strStatus = std::move(breakStatus);
					return false;
				}
			}
		}
	}

	if (PILLAR_PATTERN_ID != boss.strPatternId || PILLAR_SPAWN_STAGE_ID != boss.strPatternStageId)
	{
		return true;
	}

	ENCOUNTER_PROP_TRANSACTION transaction{};
	string status;
	const ENCOUNTER_PROP_PREPARE_RESULT result =
		m_EncounterPropRuntime.Prepare_Spawn(boss.iPatternSequence, serverTick, transaction, status);

	if (ENCOUNTER_PROP_PREPARE_RESULT::NO_CHANGE == result)
	{
		return true;
	}

	if (ENCOUNTER_PROP_PREPARE_RESULT::READY != result || !m_EncounterPropRuntime.Commit(transaction, status))
	{
		/* 이전 발생이 점유한 슬롯을 새 발생에서 가져갈 수
		   없다. Stage 진입에 실패하면 이번 틱에서 완료
		   통지와 Next 승격을 중단한다. */
		m_strStatus = std::move(status);
		return false;
	}

	/* 디버그 시험 재생은 비석의 한 주기를 요청한다. 비석이 올라오면 제품
	   경로에 아직 담당 패턴이 없는 파괴 단계까지 여기서 예약한다. */
	if (m_bPillarTestCycleArmed)
	{
		m_iPillarTestBreakTick = Add_ServerTicksSkippingReservedZero(serverTick, PILLAR_TEST_DWELL_TICKS);
		m_bPillarTestCycleArmed = false;
	}

	Broadcast_EncounterPropSync();

	return true;
}

NS_END
