// 룸에서 쿠크 카드 미로·마리오의 생성·접촉·타격·진행을 처리하고, 카드비 병사와 미로 개체의 수명을 관리한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/KoukuMarioBombContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

namespace ranges = std::ranges;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Update_MarioControlState(GameRoom_KoukuPlayerCommands.cpp)
void CGameRoom::Begin_MarioBallChallenge(SERVER_PLAYER& player)
{
	player.iMarioRequiredColor = m_KoukuMario.Roll_RequiredColor();
	vector<NET_ENTITY_ID> outside;

	for (const auto& [id, other] : m_Players)
	{
		if (other.Is_Human() && id != player.iPlayerId && other.iCurrentHp && other.isCombatReady && !other.iMarioStage)
		{
			outside.push_back(other.iNetEntityId);
		}
	}

	player.iMarioMarkerNetEntityId =
		outside.empty() ? player.iNetEntityId : outside[m_KoukuMario.Select_MarkerIndex(outside.size())];
}

// 호출 · CGameRoom::Broadcast_WorldSnapshot(GameRoom_Replication.cpp)
uint8_t CGameRoom::Mario_MarkerColor(const LostArk::Shared::NET_ENTITY_ID targetId) const
{
	for (const auto& [id, entrant] : m_Players)
	{
		(void)id;

		if (entrant.iCurrentHp && entrant.iMarioMarkerNetEntityId == targetId &&
			(entrant.iMarioStage || entrant.TriggerMove.isActive))
		{
			return entrant.iMarioRequiredColor;
		}
	}

	return 0u;
}

bool CGameRoom::Has_CardRainSoldier(
	map<LostArk::Shared::NET_ENTITY_ID, KOUKU_CARD_RAIN_SOLDIER_STATE>& entries,
	LostArk::Shared::NET_ENTITY_ID& ownerId,
	const uint32_t sequence)
{
	for (const auto& entry : entries)
	{
		if (entry.second.ownerId == ownerId && entry.second.patternSequence == sequence)
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Exceeds_SoldierLimit(uint32_t n)
{
	return n > 32u;
}

float CGameRoom::Sample_UnitInterval(uint32_t& random)
{
	random = random * 1664525u + 1013904223u;
	return float(random >> 8u) / 16777216.f;
}

// 호출 · CGameRoom::Commit_KoukuMechanicTriggers(GameRoom_KoukuMechanics.cpp)
bool CGameRoom::Spawn_KoukuCardRainSoldiers(
	LostArk::Shared::NET_ENTITY_ID ownerId, uint32_t tick, const BOSS_PATTERN_MECHANIC_TRIGGER* tuning)
{
	const auto owner = std::ranges::find(m_WorldEntities, ownerId, &SERVER_WORLD_ENTITY::iNetEntityId);

	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || owner == m_WorldEntities.end() ||
		owner->eKind != WORLD_BOOTSTRAP_KIND::BOSS || !owner->iCurrentHp || owner->strPatternId.empty() ||
		!m_ServerNavigation.Is_Loaded() || !m_GameplayCatalog.Get_ActiveRevision().Is_Valid())
	{
		m_strStatus = "Card rain soldiers preserved: owner or navigation unavailable";
		return false;
	}

	const auto sequence = owner->iPatternSequence;

	// 판단 1. 같은 소유자와 패턴 회차가 이미 카드비 병사를 만들었으면 생성은 끝난 상태다. 재시도는 성공으로 마치고 병사를 중복 배치하지 않는다.
	if (Has_CardRainSoldier(m_KoukuCardRainSoldiers, ownerId, sequence))
	{
		return true;
	}

	// 이 소환은 미로와 같은 세 종류의 PPCH 모델을 쓴다.
	// 병사는 다음 패턴에서도 서버의 일반 몬스터 행동을 이어간다. 방 단위로 누적
	// 소환 수를 제한하며 미로 참가 대상으로 등록하지 않는다.
	const array<uint32_t, 3u> counts = tuning ? tuning->SoldierCounts : array<uint32_t, 3u>{1u, 1u, 1u};
	const float radiusMin = tuning ? tuning->fSoldierSpawnRadiusMinM : 3.f;
	const float radiusMax = tuning ? tuning->fSoldierSpawnRadiusMaxM : 6.f;
	const size_t count = counts[0] + counts[1] + counts[2];

	if (!count || count > 64u || std::any_of(counts.begin(), counts.end(), Exceeds_SoldierLimit) ||
		!std::isfinite(radiusMin) || !std::isfinite(radiusMax) || radiusMin < 0.f || radiusMax > 100.f ||
		radiusMin > radiusMax)
	{
		m_strStatus = "Card rain soldier tuning is invalid";
		return false;
	}

	constexpr size_t maximumSoldiers = 128u;

	if (m_KoukuCardRainSoldiers.size() + count > maximumSoldiers)
	{
		m_strStatus = "Card rain soldier capacity reached; existing soldiers preserved";
		return false;
	}

	constexpr array archetypes{"MONSTER_KOUKU_CARD_CLUB", "MONSTER_KOUKU_CARD_HEART", "MONSTER_KOUKU_CARD_DIAMOND"};
	vector<const MONSTER_RUNTIME_PROFILE*> profiles(count);
	vector<SPAWN_GROUP_ANCHOR> anchors(count);
	vector<size_t> families;

	for (size_t family = 0u; family < counts.size(); ++family)
	{
		families.insert(families.end(), counts[family], family);
	}

	const float x = owner->fPositionX, y = owner->fPositionY, z = owner->fPositionZ;
	const string group = "kouku.cardrain." + std::to_string(ownerId) + "." + std::to_string(sequence);
	uint32_t random = ownerId ^ (sequence * 747796405u) ^ tick;

	for (size_t index = 0u; index < count; ++index)
	{
		profiles[index] = m_SpawnGroupBootstrap.Find_Profile(archetypes[families[index]]);

		if (!profiles[index])
		{
			m_strStatus = "Card rain soldier profile unavailable";
			return false;
		}

		bool found = false;

		for (uint32_t attempt = 0u; attempt < 48u && !found; ++attempt)
		{
			const float angle = Sample_UnitInterval(random) * 6.28318530718f,
						radius = radiusMin + Sample_UnitInterval(random) * (radiusMax - radiusMin);
			SERVER_NAV_POINT position{};

			if (!m_ServerNavigation
					 .Sample_Position(x + std::cos(angle) * radius, z + std::sin(angle) * radius, position) ||
				!std::isfinite(position.y) || std::abs(position.y - y) > 1.f ||
				!m_ServerNavigation.Is_PointWalkableExact(position.x, position.z))
			{
				continue;
			}

			bool separated = true;

			for (size_t previous = 0u; previous < index; ++previous)
			{
				const float dx = anchors[previous].fPositionX - position.x,
							dz = anchors[previous].fPositionZ - position.z;

				separated = separated && dx * dx + dz * dz >= 2.25f;
			}

			if (!separated)
			{
				continue;
			}

			auto& anchor = anchors[index];
			anchor.strAnchorId = group + ".anchor." + std::to_string(index);
			anchor.fPositionX = position.x;
			anchor.fPositionY = position.y;
			anchor.fPositionZ = position.z;
			anchor.fYawDegrees = std::atan2(x - position.x, z - position.z) * 57.2957795131f;
			found = true;
		}

		if (!found)
		{
			m_strStatus = "Card rain soldiers preserved: not enough separated navigation points";
			return false;
		}
	}

	if (m_iNextNetEntityId == INVALID_NET_ENTITY_ID ||
		m_iNextNetEntityId > (numeric_limits<NET_ENTITY_ID>::max)() - count)
	{
		return false;
	}

	const auto firstId = m_iNextNetEntityId;

	m_WorldEntities.reserve(m_WorldEntities.size() + count);

	for (uint32_t index = 0u; index < count; ++index)
	{
		SPAWN_GROUP_ENTRY entry{};
		entry.strArchetypeId = archetypes[families[index]];
		entry.strAnchorId = anchors[index].strAnchorId;
		entry.iCount = 1u;

		const auto id = m_iNextNetEntityId;
		auto profile = *profiles[index];

		if (tuning && tuning->iSoldierMaxHp)
		{
			profile.iMaxHp = tuning->iSoldierMaxHp;
		}

		// 판단 2. 병사 한 명이라도 소환에 실패하면 이번 소환 그룹으로 이미 생성된 개체만 찾아 정리한다. 일부 병사만 남은 상태로 카드비를 시작하지 않는다.
		if (!Spawn_Monster(group, entry, anchors[index], profile, index))
		{
			for (auto it = m_WorldEntities.begin(); it != m_WorldEntities.end();)
			{
				if (it->strSpawnGroupId != group)
				{
					++it;
					continue;
				}

				Broadcast_WorldEntityDespawned(it->iNetEntityId);
				m_KoukuCardRainSoldiers.erase(it->iNetEntityId);
				it = m_WorldEntities.erase(it);
			}

			m_iNextNetEntityId = firstId;
			m_strStatus = "Card rain soldier batch rolled back";
			return false;
		}

		m_WorldEntities.back().iAttackFixedDamage = tuning ? tuning->iSoldierDamage : 0u;
		m_KoukuCardRainSoldiers.emplace(id, KOUKU_CARD_RAIN_SOLDIER_STATE{ownerId, sequence, 0u});
	}

	m_strStatus = "Card rain spawned " + std::to_string(count) + " authoritative card soldiers";

	return true;
}

// 호출 · CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_KoukuCardRainSoldiers(uint32_t tick)
{
	(void)tick;

	for (auto state = m_KoukuCardRainSoldiers.begin(); state != m_KoukuCardRainSoldiers.end();)
	{
		auto entity = m_WorldEntities.begin();

		// 판단 1. 병사 상태에 저장된 네트워크 번호를 실제 월드 개체에서 찾아 처리한다. 배열의 원래 위치가 다른 개체로 바뀌었을 수 있다.
		for (; entity != m_WorldEntities.end(); ++entity)
		{
			const auto& row = *entity;

			if (row.iNetEntityId == state->first)
			{
				break;
			}
		}

		auto owner = m_WorldEntities.begin();

		for (; owner != m_WorldEntities.end(); ++owner)
		{
			const auto& row = *owner;

			if (row.iNetEntityId == state->second.ownerId)
			{
				break;
			}
		}

		const bool expired = owner == m_WorldEntities.end() || !owner->iCurrentHp ||
							 (entity != m_WorldEntities.end() && !entity->iCurrentHp);

		if (entity == m_WorldEntities.end())
		{
			state = m_KoukuCardRainSoldiers.erase(state);
			continue;
		}

		if (!expired)
		{
			++state;
			continue;
		}

		m_CombatObjectRuntime.Cancel_Source(entity->iNetEntityId);

		if (!Broadcast_CombatObjectLifecycle())
		{
			Mark_RuntimeFailure("card-rain.despawn");
		}

		Broadcast_WorldEntityDespawned(entity->iNetEntityId);
		m_WorldEntities.erase(entity);
		state = m_KoukuCardRainSoldiers.erase(state);
	}
}

// 호출 · CGameRoom::Resolve_CardMazeHammerHit, CGameRoom::Handle_DebugWorldPlayback(GameRoom_PartyWorld.cpp)
bool CGameRoom::Begin_CardMaze(const LostArk::Shared::PLAYER_ID claimantId)
{
	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId)
	{
		return false;
	}

	// 판단 1. 사냥 단계가 이미 시작됐다면 새 미로를 여는 대신 기존 도전자의 자격과 요청을 확인한다.
	if (CKoukuCardMazeRuntime::PHASE::HUNTING == m_KoukuCardMaze.Board.Get_Phase())
	{
		const auto p = m_Players.find(claimantId);

		return p != m_Players.end() && m_KoukuCardMaze.Board.Toggle_Telescope(p->second);
	}
	else if (CKoukuCardMazeRuntime::PHASE::COMPLETE == m_KoukuCardMaze.Board.Get_Phase())
	{
		return false;
	}

	if (m_WorldBootstrap.Get_CardMazeLanes().size() != 36u)
	{
		m_strStatus = "Publish all 36 card maze lanes before starting";
		return false;
	}

	vector<CKoukuCardMazeRuntime::SPAWN_REQUEST> spawns;
	string status;

	if (!m_KoukuCardMaze.Board.Plan(claimantId, m_Players, m_ServerNavigation, m_iServerTick, spawns, status))
	{
		m_strStatus = status;
		return false;
	}

	uint32_t ordinal = 0u;

	for (const CKoukuCardMazeRuntime::SPAWN_REQUEST& request : spawns)
	{
		const MONSTER_RUNTIME_PROFILE* profile =
			m_SpawnGroupBootstrap.Find_Profile(CKoukuCardMazeRuntime::Archetype_ForSuit(request.eSuit));
		SPAWN_GROUP_ANCHOR anchor{};
		anchor.strAnchorId = "cardmaze.random";
		anchor.fPositionX = request.fPositionX;
		anchor.fPositionY = request.fPositionY;
		anchor.fPositionZ = request.fPositionZ;
		anchor.fYawDegrees = request.fYawDegrees;
		SPAWN_GROUP_ENTRY entry{};
		entry.strAnchorId = anchor.strAnchorId;
		entry.iCount = 1u;

		if (nullptr != profile)
		{
			entry.strArchetypeId = profile->strArchetypeId;
		}

		const NET_ENTITY_ID spawnedId = m_iNextNetEntityId;

		if (nullptr == profile ||
			!Spawn_Monster(CKoukuCardMazeRuntime::SPAWN_GROUP_TAG, entry, anchor, *profile, ordinal++))
		{
			/* 준비 도중 실패하면 이번 실행에서 일부만 생성된 상태까지 회수한다. */
			const string reason = nullptr == profile
									  ? "Card maze monster profile is not published: " +
											string(CKoukuCardMazeRuntime::Archetype_ForSuit(request.eSuit))
									  : "Card maze target could not be spawned: " + m_strStatus;

			Despawn_CardMazeTargets();
			m_KoukuCardMaze.Board.Abort();
			m_strStatus = reason;
			return false;
		}

		m_KoukuCardMaze.Board.Register_Target(spawnedId, request.eSuit);
	}

	m_KoukuCardMaze.Board.Commit(m_Players);
	/* 디버그 시작은 상자를 건너뛸 수 있다. 어느 경로로 시작해도 실행이 시작된 뒤에는 상자를 세워 두지 않는다. */
	Clear_CardMazeClownBox();
	m_strStatus = "Card maze started with " + std::to_string(spawns.size()) + " targets";

	return true;
}

// 주요 호출 · CGameRoom::Update_CardMaze, CGameRoom::Leave(GameRoom_Admission.cpp)
void CGameRoom::Reset_CardMaze()
{
	Despawn_CardMazeTargets();
	Clear_CardMazeClownBox();
	m_KoukuCardMaze.Board.Reset(m_Players);
	m_KoukuCardMaze.iMarchStartTick = m_KoukuCardMaze.iCycleMs = 0u;
	m_KoukuCardMaze.PreviousPositions.clear();
	m_KoukuCardMaze.ContactTicks.clear();
}

// 주요 호출 · CGameRoom::Begin_CardMaze, CGameRoom::Reset_CardMaze
void CGameRoom::Despawn_CardMazeTargets()
{
	for (const auto& [entityId, suit] : m_KoukuCardMaze.Board.Get_Targets())
	{
		(void)suit;

		const auto entity = std::ranges::find(m_WorldEntities, entityId, &SERVER_WORLD_ENTITY::iNetEntityId);

		// 판단 1. 카드 목표에 대응하던 개체가 이미 월드에서 사라졌으면 제거 통지가 더 필요하지 않다. 남아 있는 다른 목표의 정리는 계속한다.
		if (m_WorldEntities.end() == entity)
		{
			continue;
		}

		m_CombatObjectRuntime.Cancel_Source(entity->iNetEntityId);

		if (!Broadcast_CombatObjectLifecycle())
		{
			Mark_RuntimeFailure("card-maze.combat-object-lifecycle");
		}

		Broadcast_WorldEntityDespawned(entity->iNetEntityId);
		m_WorldEntities.erase(entity);
	}
}

auto CGameRoom::Find_ClownBox(vector<SERVER_WORLD_ENTITY>& entries, LostArk::Shared::NET_ENTITY_ID id)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& entity = *it;

		if (INVALID_NET_ENTITY_ID != id && entity.iNetEntityId == id)
		{
			return it;
		}
	}

	return std::end(entries);
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Resolve_CardMazeHammerHit(SERVER_PLAYER& player, const uint32_t updateTick)
{
	// 미로 Q는 도약 후 내려찍기의 피해량을 사용한다. 왼쪽 마우스 공격과 마리오 공격에는 기존 일반 망치 피해량을 적용한다.
	const uint32_t rawDamage = 0u == player.iCurrentSkillId ? 500u : CKoukuCardMazeRuntime::HAMMER_RAW_DAMAGE;
	const float yawRadians = player.fYawDegrees * DEGREES_TO_RADIANS;
	const float forwardX = std::sin(yawRadians);
	const float forwardZ = std::cos(yawRadians);

	/* 시작 전에는 광대 상자가 망원경 위에 있다. 일반 몬스터와
	같은 방식으로 공격 피해를 받고, 파괴된 뒤에 망원경이 열린다. */
	if (CKoukuCardMazeRuntime::PHASE::INACTIVE == m_KoukuCardMaze.Board.Get_Phase() &&
		!m_KoukuCardMaze.bClownBoxDestroyed)
	{
		const auto box = Find_ClownBox(m_WorldEntities, m_KoukuCardMaze.iClownBoxId);

		if (m_WorldEntities.end() == box || 0u == box->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == box->eAction ||
			std::abs(box->fPositionY - player.fPositionY) > .8f)
		{
			return;
		}

		const float deltaX = box->fPositionX - player.fPositionX;
		const float deltaZ = box->fPositionZ - player.fPositionZ;
		const float distance = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);

		// 판단 1. 공격자가 몸체 안에 있으면 망원경 상자 안에서와 같이 바라보는 방향에 관계없이 맞는다.
		if (distance > box->fCollisionRadius &&
			(distance > CKoukuCardMazeRuntime::HAMMER_RANGE_M + box->fCollisionRadius ||
			 (deltaX * forwardX + deltaZ * forwardZ) / distance < CKoukuCardMazeRuntime::HAMMER_HALF_ANGLE_COS))
		{
			return;
		}

		SERVER_PLAYER_TO_WORLD_HIT hit{};
		hit.iSourcePlayerId = player.iPlayerId;
		hit.iSkillId = CKoukuCardMazeRuntime::HAMMER_SKILL_ID;
		hit.iRawDamage = rawDamage;
		hit.fSourceX = player.fPositionX;
		hit.fSourceZ = player.fPositionZ;
		hit.fFallbackDirectionX = forwardX;
		hit.fFallbackDirectionZ = forwardZ;
		hit.iServerTick = updateTick;

		if (SERVER_COMBAT_HIT_RESULT::KILLED ==
			CServerCombatHitRuntime::Apply_PlayerToWorld(*box, hit, m_TickDamageEvents))
		{
			m_KoukuCardMaze.bClownBoxDestroyed = true;
			m_KoukuCardMaze.iClownBoxId = INVALID_NET_ENTITY_ID;
			m_strStatus = "Card maze clown box destroyed; strike the telescope with Q to begin";
		}

		return;
	}

	// Q는 먼저 저작된 상자를 때린다. 그 뒤에는 망원경 소유자의 적중으로 관측 상태를 전환한다.
	const bool telescopeOpen = !player.CardMaze.transferStartTick;
	const WORLD_BOOTSTRAP_PLACEMENT* telescope =
		telescopeOpen ? Find_Placement(CKoukuCardMazeRuntime::TELESCOPE_PLACEMENT_ID) : nullptr;

	// 판단 2. 망치 범위 안에 망원경이 있는지 보려면 플레이어를 기준으로 한 XZ 방향·거리를 확인한다. 맵 어딘가에 망원경이 있다는 사실만으로 명중시키지 않는다.
	if (nullptr != telescope)
	{
		const float deltaX = telescope->fPositionX - player.fPositionX;
		const float deltaZ = telescope->fPositionZ - player.fPositionZ;
		const float distance = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);
		const float reach =
			CKoukuCardMazeRuntime::HAMMER_RANGE_M + (std::max)(telescope->fHalfExtentX, telescope->fHalfExtentZ);
		const float boxYaw = telescope->fYawDegrees * DEGREES_TO_RADIANS;
		const float localX = deltaX * std::cos(boxYaw) - deltaZ * std::sin(boxYaw);
		const float localZ = deltaX * std::sin(boxYaw) + deltaZ * std::cos(boxYaw);
		const bool insideBox =
			std::abs(localX) <= telescope->fHalfExtentX && std::abs(localZ) <= telescope->fHalfExtentZ;

		if (telescope->isEnabled && std::abs(player.fPositionY - telescope->fPositionY) <= telescope->fHalfExtentY &&
			(insideBox ||
			 (distance <= reach && (distance <= 0.01f || (deltaX * forwardX + deltaZ * forwardZ) / distance >=
															 CKoukuCardMazeRuntime::HAMMER_HALF_ANGLE_COS))) &&
			Begin_CardMaze(player.iPlayerId))
		{
			return;
		}
	}

	if (CKoukuCardMazeRuntime::PHASE::HUNTING != m_KoukuCardMaze.Board.Get_Phase())
	{
		return;
	}

	for (SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		if (!m_KoukuCardMaze.Board.Can_Hit(player, entity.iNetEntityId) ||
			WORLD_BOOTSTRAP_KIND::MONSTER != entity.eKind || 0u == entity.iCurrentHp ||
			SERVER_ENTITY_ACTION::DEAD == entity.eAction)
		{
			continue;
		}

		const float deltaX = entity.fPositionX - player.fPositionX;
		const float deltaZ = entity.fPositionZ - player.fPositionZ;
		const float distance = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);

		if (distance > CKoukuCardMazeRuntime::HAMMER_RANGE_M + entity.fCollisionRadius)
		{
			continue;
		}

		if (distance > 0.01f &&
			(deltaX * forwardX + deltaZ * forwardZ) / distance < CKoukuCardMazeRuntime::HAMMER_HALF_ANGLE_COS)
		{
			continue;
		}

		SERVER_PLAYER_TO_WORLD_HIT hit{};
		hit.iSourcePlayerId = player.iPlayerId;
		hit.iSkillId = CKoukuCardMazeRuntime::HAMMER_SKILL_ID;
		hit.iRawDamage = rawDamage;
		hit.fSourceX = player.fPositionX;
		hit.fSourceZ = player.fPositionZ;
		hit.fFallbackDirectionX = forwardX;
		hit.fFallbackDirectionZ = forwardZ;
		hit.iServerTick = updateTick;

		const SERVER_COMBAT_HIT_RESULT result =
			CServerCombatHitRuntime::Apply_PlayerToWorld(entity, hit, m_TickDamageEvents);

		if (SERVER_COMBAT_HIT_RESULT::LANDED != result && SERVER_COMBAT_HIT_RESULT::KILLED != result)
		{
			continue;
		}

		const CKoukuCardMazeRuntime::HIT_OUTCOME outcome =
			m_KoukuCardMaze.Board.On_TargetHit(player, entity, SERVER_COMBAT_HIT_RESULT::KILLED == result);

		if (outcome.bKillCounted)
		{
			/* 피해 숫자를 숨긴 대신 쓰러진 병사의 위치에서
			파편을 띄우고 사냥꾼의 누적 처치 수를 전달한다. */
			DAMAGE_EVENT shard{};
			shard.iTargetNetEntityId = entity.iNetEntityId;
			shard.iAmount = player.iCardMazeKills;
			shard.fPositionX = entity.fPositionX;
			shard.fPositionY = entity.fPositionY;
			shard.fPositionZ = entity.fPositionZ;
			shard.isOutgoing = true;
			shard.eCardMazeSuit = player.eCardMazeSuit;
			m_TickDamageEvents.push_back(shard);
		}

		if (outcome.bStartMarch)
		{
			m_KoukuCardMaze.iMarchStartTick = updateTick;
			m_KoukuCardMaze.iCycleMs = 0u;

			for (const auto& lane : m_WorldBootstrap.Get_CardMazeLanes())
			{
				m_KoukuCardMaze.iCycleMs = (std::max)(m_KoukuCardMaze.iCycleMs, lane.delayMs + lane.durationMs);
			}

			// 복제되는 스냅샷의 시각 하나로 36개 표현과 접촉 스윕을 진행한다.
			m_strStatus = "Card maze march started by the first hit";
		}

		if (outcome.bAllComplete)
		{
			m_strStatus = "Card maze complete: every hunter defeated their matching suit";
		}
		else if (outcome.bHunterComplete)
		{
			m_strStatus = "Card maze hunter completed their suit";
		}
	}

	// 망치가 엔티티 목록을 순회하는 동안에는 해당 목록을 변경하지 않는다.
	vector<NET_ENTITY_ID> removed;

	for (const auto& entity : m_WorldEntities)
	{
		if (!entity.iCurrentHp && m_KoukuCardMaze.Board.Is_Target(entity.iNetEntityId))
		{
			removed.push_back(entity.iNetEntityId);
		}
	}

	for (const auto id : removed)
	{
		Remove_CardMazeTarget(id);
	}
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Resolve_MarioHammerHit(SERVER_PLAYER& player, const uint32_t updateTick)
{
	if (!player.iMarioStage || !player.iCurrentHp || !player.isCombatReady || player.TriggerMove.isActive)
	{
		return;
	}

	const float yaw = player.fYawDegrees * DEGREES_TO_RADIANS;
	const float forwardX = std::sin(yaw), forwardZ = std::cos(yaw);

	for (auto& entity : m_WorldEntities)
	{
		if (WORLD_BOOTSTRAP_KIND::MONSTER != entity.eKind || entity.iMarioPatrolStage != player.iMarioStage ||
			!entity.iCurrentHp || std::abs(entity.fPositionY - player.fPositionY) > .8f)
		{
			continue;
		}

		const float dx = entity.fPositionX - player.fPositionX;
		const float dz = entity.fPositionZ - player.fPositionZ;
		const float distance = std::hypot(dx, dz);

		// 판단 1. 마리오 Q와 미로 Q는 같은 광대 망치의 저작 사거리와 전방 판정 각도를 사용한다.
		if (distance > CKoukuCardMazeRuntime::HAMMER_RANGE_M + entity.fCollisionRadius ||
			(distance > .01f &&
			 (dx * forwardX + dz * forwardZ) / distance < CKoukuCardMazeRuntime::HAMMER_HALF_ANGLE_COS))
		{
			continue;
		}

		SERVER_PLAYER_TO_WORLD_HIT hit{};
		hit.iSourcePlayerId = player.iPlayerId;
		hit.iSkillId = CKoukuCardMazeRuntime::HAMMER_SKILL_ID;
		hit.iRawDamage = CKoukuCardMazeRuntime::HAMMER_RAW_DAMAGE;
		hit.fSourceX = player.fPositionX;
		hit.fSourceZ = player.fPositionZ;
		hit.fFallbackDirectionX = forwardX;
		hit.fFallbackDirectionZ = forwardZ;
		hit.iServerTick = updateTick;
		(void)CServerCombatHitRuntime::Apply_PlayerToWorld(entity, hit, m_TickDamageEvents);
	}

	/* 원본 공은 별도 엔티티가 없는 Client 배치다. 부트스트랩에 있는
	스테이지 슬롯 중 터진 공의 비트를 복제하면 Client가 그 슬롯을 숨긴다.
	공의 피벗이 바닥에 있으므로 높이 허용 폭은 한 층의 단차보다 작게 잡는다. */
	constexpr float BALL_RADIUS_M = .47f, BALL_HEIGHT_WINDOW_M = 1.2f;

	if (player.iMarioStage > 4u)
	{
		return;
	}

	for (const auto& ball : m_WorldBootstrap.Get_MarioBalls())
	{
		const uint16_t bit = static_cast<uint16_t>(1u << ball.slot);

		if (ball.stage != player.iMarioStage || ball.layout != player.iMarioLayoutVariant ||
			(m_KoukuMario.Get_PoppedMask(player.iMarioStage) & bit) ||
			std::abs(ball.y - player.fPositionY) > BALL_HEIGHT_WINDOW_M)
		{
			continue;
		}

		const float dx = ball.x - player.fPositionX;
		const float dz = ball.z - player.fPositionZ;
		const float distance = std::hypot(dx, dz);

		if (distance > CKoukuCardMazeRuntime::HAMMER_RANGE_M + BALL_RADIUS_M ||
			(distance > .01f &&
			 (dx * forwardX + dz * forwardZ) / distance < CKoukuCardMazeRuntime::HAMMER_HALF_ANGLE_COS))
		{
			continue;
		}

		m_KoukuMario.Pop_Balls(player.iMarioStage, bit);
	}
}

double CGameRoom::Calculate_MarkerDistance(const WORLD_BOOTSTRAP_PLACEMENT*& marker, float x, float z)
{
	return std::hypot(double(x) - marker->fPositionX, double(z) - marker->fPositionZ);
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Update_MarioBombContacts(SERVER_PLAYER& player, const uint32_t updateTick)
{
	namespace Bomb = KoukuMarioBomb;
	const auto stage =
		player.iCurrentHp && player.iMarioStage >= 2u && player.iMarioStage <= 4u ? player.iMarioStage : 0u;

	// 판단 1. 마리오 단계가 바뀌면 직전 단계의 폭탄 출현 기록은 더 이상 같은 접촉이 아니다. 명중 장부를 비워 현재 단계에서만 중복을 막는다.
	if (stage != player.iMarioBombContactStage)
	{
		player.MarioBombHitBirths.clear();
		player.iMarioBombContactStage = static_cast<uint8_t>(stage);
	}

	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || !stage || !updateTick || !player.isCombatReady ||
		player.TriggerMove.isActive || player.eAction == PLAYER_ACTION_STATE::DEAD ||
		player.eAction == PLAYER_ACTION_STATE::FALLING || player.eAction == PLAYER_ACTION_STATE::GRABBED)
	{
		return;
	}

	const double clockMs = double(updateTick) * (1000. / SERVER_TICK_HZ);

	for (uint32_t index = 0u; index < Bomb::BINDINGS.size(); ++index)
	{
		const auto& binding = Bomb::BINDINGS[index];

		if (binding.stage != stage)
		{
			continue;
		}

		const auto* marker = Find_Placement(binding.marker);
		const auto* arrival = Find_Placement(binding.arrival);
		const auto* exit = Find_Placement(binding.exit);

		if (!marker || !arrival || !exit || arrival->TriggerActions.size() != 1u ||
			arrival->TriggerActions.front().eKind != WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER)
		{
			continue;
		}

		const auto& lane = arrival->TriggerActions.front();

		const bool towardArrival = Calculate_MarkerDistance(marker, lane.fTargetX, lane.fTargetZ) >
								   Calculate_MarkerDistance(marker, exit->fPositionX, exit->fPositionZ);
		const float endX = towardArrival ? lane.fTargetX : exit->fPositionX;
		const float endZ = towardArrival ? lane.fTargetZ : exit->fPositionZ;
		const double length = Calculate_MarkerDistance(marker, endX, endZ);

		if (!std::isfinite(length) || length < .1 || length > 200.)
		{
			continue;
		}

		const auto duration = static_cast<uint32_t>(std::ceil(length / Bomb::SPEED_MPS * 1000.));
		const auto count = (duration + Bomb::INTERVAL_MS - 1u) / Bomb::INTERVAL_MS;

		if (!count || count > 32u)
		{
			continue;
		}

		const auto seed = Bomb::Seed(binding.marker), phase = seed % Bomb::INTERVAL_MS;

		for (uint32_t slot = 0u; slot < count; ++slot)
		{
			const auto birth = Bomb::Birth(clockMs, phase, slot, count);
			const double age = clockMs - (double(birth) * Bomb::INTERVAL_MS + phase);

			if (birth < 0 || age < 0. || age >= duration)
			{
				continue;
			}

			const auto identity = std::make_pair(index, slot);
			const auto previous = player.MarioBombHitBirths.find(identity);

			if (previous != player.MarioBombHitBirths.end() && previous->second == birth)
			{
				continue;
			}

			const float height = marker->fPositionY + Bomb::Bottom(seed, birth) + Bomb::RADIUS_M;
			const float bodyY = player.fPositionY + WorldCollision::PLAYER_CENTER_OFFSET_Y;

			if (std::abs(bodyY - height) > WorldCollision::PLAYER_HALF_EXTENT_Y + Bomb::RADIUS_M)
			{
				continue;
			}

			const float fraction = static_cast<float>(age / duration);
			const float before = static_cast<float>((std::max)(0., age - 1000. / SERVER_TICK_HZ) / duration);
			const float dx = endX - marker->fPositionX, dz = endZ - marker->fPositionZ;
			const float x = marker->fPositionX + dx * fraction, z = marker->fPositionZ + dz * fraction;

			if (!CombatCollision::Segment_IntersectsCircle(
					marker->fPositionX + dx * before,
					marker->fPositionZ + dz * before,
					x,
					z,
					{player.fPositionX, player.fPositionZ, WorldCollision::PLAYER_HALF_EXTENT_X + Bomb::RADIUS_M}))
			{
				continue;
			}

			SERVER_WORLD_TO_PLAYER_HIT hit{};
			hit.iRawDamage = 1320u;
			hit.eMarioHitSource = LostArk::Shared::MARIO_HIT_SOURCE::FLYING_BALL;
			hit.bIgnoreDefense = hit.bIgnoreCounter = true;
			hit.fSourceX = x;
			hit.fSourceZ = z;
			hit.bUsePushDirection = true;
			hit.fPushDirectionX = dx / static_cast<float>(length);
			hit.fPushDirectionZ = dz / static_cast<float>(length);
			hit.fPushRangeM = 4.f;
			hit.iPushMs = 1000u;
			hit.iServerTick = updateTick;
			Configure_MarioHazardLaunch(hit);

			const auto result =
				CServerCombatHitRuntime::Apply_WorldToPlayer(player, hit, m_GameplayCatalog, m_TickDamageEvents);

			if (result == SERVER_COMBAT_HIT_RESULT::NOT_ADMITTED)
			{
				continue;
			}

			player.MarioBombHitBirths[identity] = birth;

			// 접촉 기록은 마리오에 들어간 플레이어별로 보관한다.
			// 피해가 흡수되거나 일시적인 피해 표본이 합쳐져도 신뢰성
			// STOP에는 해당 접촉에서 결정한 정확한 세대를 싣는다.
			S2C_WORLD_SEQUENCE_PLAY stopped;
			stopped.eOperation = WORLD_SEQUENCE_OPERATION::STOP;
			stopped.strSequenceInstanceId = Bomb::InstanceId(binding, slot);
			stopped.iStartTick = Bomb::BirthTick(phase, birth, SERVER_TICK_HZ);
			stopped.iServerTick = updateTick;
			CPacketWriter writer;

			if (!stopped.iStartTick || !Write_Message(writer, stopped))
			{
				Mark_RuntimeFailure("mario.bomb.contact-stop");
			}
			else if (
				const auto session = Find_Session(player.iSessionId);
				session && !session->Send_Frame(PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY, writer.Get_Buffer()))
			{
				session->Request_Close();
			}

			if (!player.iCurrentHp)
			{
				return;
			}
		}
	}
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Update_MarioBouncingBallContacts(SERVER_PLAYER& player, const uint32_t updateTick)
{
	const auto stage =
		player.iCurrentHp && player.iMarioStage >= 1u && player.iMarioStage <= 4u ? player.iMarioStage : 0u;

	// 판단 1. 단계가 바뀔 때 튕기는 공의 접촉 이력을 비운다. 전 단계의 공과 새 단계의 공을 같은 연속 접촉으로 처리하지 않는다.
	if (stage != player.iMarioBouncingBallContactStage)
	{
		player.MarioBouncingBallContacts.clear();
		player.iMarioBouncingBallContactStage = static_cast<uint8_t>(stage);
	}

	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || !stage || !updateTick || !player.isCombatReady ||
		player.TriggerMove.isActive || player.eAction == PLAYER_ACTION_STATE::DEAD ||
		player.eAction == PLAYER_ACTION_STATE::FALLING || player.eAction == PLAYER_ACTION_STATE::GRABBED)
	{
		return;
	}

	const double clockMs = double(updateTick) * (1000. / SERVER_TICK_HZ);

	for (const auto& ball : m_WorldBootstrap.Get_MarioBouncingBalls())
	{
		const float dx = (std::max)(0.f, std::abs(player.fPositionX - ball.x) - WorldCollision::PLAYER_HALF_EXTENT_X);
		const float dz = (std::max)(0.f, std::abs(player.fPositionZ - ball.z) - WorldCollision::PLAYER_HALF_EXTENT_Z);
		const float horizontalSquared = dx * dx + dz * dz;
		float low = 0.f, high = 0.f;
		bool contact = horizontalSquared <= ball.radius * ball.radius;

		if (contact)
		{
			ball.Sample_SweptOffsetY(clockMs - 1000. / SERVER_TICK_HZ, clockMs, low, high);

			const float verticalRadius = std::sqrt((std::max)(0.f, ball.radius * ball.radius - horizontalSquared));
			const float bodyY = player.fPositionY + WorldCollision::PLAYER_CENTER_OFFSET_Y;
			contact = bodyY + WorldCollision::PLAYER_HALF_EXTENT_Y >= ball.y + ball.radius + low - verticalRadius &&
					  bodyY - WorldCollision::PLAYER_HALF_EXTENT_Y <= ball.y + ball.radius + high + verticalRadius;
		}

		if (!contact)
		{
			player.MarioBouncingBallContacts.erase(ball.placementId);
			continue;
		}

		if (player.MarioBouncingBallContacts.contains(ball.placementId))
		{
			continue;
		}

		SERVER_WORLD_TO_PLAYER_HIT hit{};
		hit.iRawDamage = 1320u;
		hit.bIgnoreDefense = hit.bIgnoreCounter = true;
		hit.fSourceX = ball.x;
		hit.fSourceZ = ball.z;
		hit.bUsePushDirection = true;

		// 구체에는 수평 속도가 없다. 피격자가 스크롤 경로
		// 밖에 남지 않도록 현재 레일 방향으로 밀어낸다.
		float directionX = player.fPositionX - ball.x, directionZ = player.fPositionZ - ball.z;

		if (player.bMarioRailReady)
		{
			float side = directionX * player.fMarioRailRightX + directionZ * player.fMarioRailRightZ;

			if (std::abs(side) < .001f)
			{
				side = -1.f;
			}

			directionX = player.fMarioRailRightX * (side < 0.f ? -1.f : 1.f);
			directionZ = player.fMarioRailRightZ * (side < 0.f ? -1.f : 1.f);
		}

		const float length = std::hypot(directionX, directionZ);
		hit.fPushDirectionX = length > .001f ? directionX / length : 1.f;
		hit.fPushDirectionZ = length > .001f ? directionZ / length : 0.f;
		hit.fPushRangeM = 4.f;
		hit.iPushMs = 1000u;
		hit.iServerTick = updateTick;
		Configure_MarioHazardLaunch(hit);

		if (CServerCombatHitRuntime::Apply_WorldToPlayer(player, hit, m_GameplayCatalog, m_TickDamageEvents) ==
			SERVER_COMBAT_HIT_RESULT::NOT_ADMITTED)
		{
			continue;
		}

		player.MarioBouncingBallContacts.emplace(ball.placementId, true);

		if (!player.iCurrentHp)
		{
			return;
		}
	}
}

// 호출 · CGameRoom::Update_CardMaze
bool CGameRoom::Spawn_CardMazeTarget(const CKoukuCardMazeRuntime::SPAWN_REQUEST& request)
{
	const auto* profile = m_SpawnGroupBootstrap.Find_Profile(CKoukuCardMazeRuntime::Archetype_ForSuit(request.eSuit));

	if (!profile)
	{
		m_strStatus = "Card maze target profile missing";
		return false;
	}

	SPAWN_GROUP_ANCHOR anchor{};
	anchor.strAnchorId = "cardmaze.random";
	anchor.fPositionX = request.fPositionX;
	anchor.fPositionY = request.fPositionY;
	anchor.fPositionZ = request.fPositionZ;
	anchor.fYawDegrees = request.fYawDegrees;
	SPAWN_GROUP_ENTRY entry{};
	entry.strArchetypeId = profile->strArchetypeId;
	entry.strAnchorId = anchor.strAnchorId;
	entry.iCount = 1u;

	const auto id = m_iNextNetEntityId;

	if (!Spawn_Monster(CKoukuCardMazeRuntime::SPAWN_GROUP_TAG, entry, anchor, *profile, 0u))
	{
		return false;
	}

	m_KoukuCardMaze.Board.Register_Target(id, request.eSuit);

	return true;
}

// 호출 · CGameRoom::Resolve_CardMazeHammerHit, CGameRoom::Update_CardMaze
void CGameRoom::Remove_CardMazeTarget(LostArk::Shared::NET_ENTITY_ID id)
{
	const auto e = ranges::find(m_WorldEntities.begin(), m_WorldEntities.end(), id, &SERVER_WORLD_ENTITY::iNetEntityId);

	if (e != m_WorldEntities.end())
	{
		m_CombatObjectRuntime.Cancel_Source(id);

		if (!Broadcast_CombatObjectLifecycle())
		{
			Mark_RuntimeFailure("card-maze.despawn");
		}

		Broadcast_WorldEntityDespawned(id);
		m_WorldEntities.erase(e);
	}

	m_KoukuCardMaze.Board.Retire_Target(id);
}

bool CGameRoom::Has_CardMazeRole(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry)
{
	return entry.second.eCardMazeRole != CARD_MAZE_ROLE::NONE && entry.second.iCurrentHp > 0u;
}

float CGameRoom::Calculate_DistanceSquared(float x, float z)
{
	return x * x + z * z;
}

bool CGameRoom::Has_TargetSuit(
	const map<LostArk::Shared::NET_ENTITY_ID, LostArk::Shared::MECHANIC_CARD_SYMBOL>& entries, SERVER_PLAYER& player)
{
	for (const auto& target : entries)
	{
		if (target.second == player.eCardMazeSuit)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_CardMaze(uint32_t tick)
{
	using Maze = CKoukuCardMazeRuntime;

	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA)
	{
		return;
	}

	if (m_KoukuCardMaze.Board.Get_Phase() == Maze::PHASE::INACTIVE)
	{
		Update_CardMazeClownBox(tick);
		return;
	}

	const bool anyLiving = std::any_of(m_Players.begin(), m_Players.end(), Has_CardMazeRole);

	if (!anyLiving)
	{
		Reset_CardMaze();
		return;
	}

	bool pendingTransfer = false;

	for (auto& [id, player] : m_Players)
	{
		if (player.eCardMazeRole == CARD_MAZE_ROLE::NONE)
		{
			continue;
		}

		player.CardMaze.marchStartTick = m_KoukuCardMaze.iMarchStartTick;
		player.CardMaze.marchCycleMs = m_KoukuCardMaze.iCycleMs;

		if (!player.iCurrentHp)
		{
			player.CardMaze.flags = 0u;
			player.CardMaze.transferStartTick = 0u;
			continue;
		}

		// 판단 1. 전이 시작 틱이 남아 있으면 경과 틱으로 위치 교체와 전이 종료 시점을 따로 판정한다. 전이 중인 사람이 있으면 미로 전체를 성급히 정리하지 않는다.
		if (player.CardMaze.transferStartTick)
		{
			const auto elapsed = tick - player.CardMaze.transferStartTick;
			pendingTransfer = true;

			// 판단 1-1. 시작 후 18틱을 지난 첫 프레임에만 저장한 도착 위치를 적용한다. 이후 틱에 같은 좌표를 계속 덮어 플레이어의 움직임을 되돌리지 않는다.
			if (elapsed >= 18u && !player.bCardMazeTransferCommitted)
			{
				player.fPositionX = player.fCardMazeTransferX;
				player.fPositionY = player.fCardMazeTransferY;
				player.fPositionZ = player.fCardMazeTransferZ;
				player.bCardMazeTransferCommitted = true;

				if (!(player.CardMaze.flags & 8u))
				{
					m_KoukuCardMaze.Board.Mark_Escaped(player);
				}
			}

			if (elapsed >= 36u)
			{
				player.CardMaze.transferStartTick = 0u;
				player.eAction = PLAYER_ACTION_STATE::NONE;
				player.fActionElapsedSeconds = 0.f;
			}

			continue;
		}

		if (m_KoukuCardMaze.Board.Get_Phase() != Maze::PHASE::HUNTING)
		{
			continue;
		}

		if (Maze::In_SafeZone(player.fPositionX, player.fPositionZ))
		{
			// 중앙 통로는 망원경을 지나갈 수 있으므로 여기서는 실제 위치가 겹쳐도 허용한다.
		}
		else
		{
			if (!m_KoukuCardMaze.Board.Is_SoloHunter(id))
			{
				player.CardMaze.flags &= static_cast<uint8_t>(~1u);
			}

			bool contact = false;
			const auto previous = m_KoukuCardMaze.PreviousPositions.find(id);
			const auto cooldown = m_KoukuCardMaze.ContactTicks.find(id);

			if (m_KoukuCardMaze.iMarchStartTick && m_KoukuCardMaze.iCycleMs &&
				(cooldown == m_KoukuCardMaze.ContactTicks.end() || tick - cooldown->second >= 30u))
			{
				const double absoluteMs = double(tick - m_KoukuCardMaze.iMarchStartTick) * 1000.0 / 30.0;
				const double beforeMs = (std::max)(0.0, absoluteMs - 1000.0 / 30.0);
				const auto firstCycle = static_cast<uint64_t>(beforeMs / m_KoukuCardMaze.iCycleMs);
				const auto lastCycle = static_cast<uint64_t>(absoluteMs / m_KoukuCardMaze.iCycleMs);

				for (uint64_t cycle = firstCycle; cycle <= lastCycle && !contact; ++cycle)
				{
					for (const auto& lane : m_WorldBootstrap.Get_CardMazeLanes())
					{
						const double startMs = double(cycle * m_KoukuCardMaze.iCycleMs) + lane.delayMs;
						const double endMs = startMs + lane.durationMs;

						if (absoluteMs < startMs || beforeMs >= endMs)
						{
							continue;
						}

						const float a =
							static_cast<float>(std::clamp((beforeMs - startMs) / lane.durationMs, 0.0, 1.0));
						const float b =
							static_cast<float>(std::clamp((absoluteMs - startMs) / lane.durationMs, 0.0, 1.0));
						const float px = previous == m_KoukuCardMaze.PreviousPositions.end() ? player.fPositionX
																							 : previous->second.first;
						const float pz = previous == m_KoukuCardMaze.PreviousPositions.end() ? player.fPositionZ
																							 : previous->second.second;
						const float ax = px - (lane.startX + (lane.endX - lane.startX) * a);
						const float az = pz - (lane.startZ + (lane.endZ - lane.startZ) * a);
						const float bx = player.fPositionX - (lane.startX + (lane.endX - lane.startX) * b);
						const float bz = player.fPositionZ - (lane.startZ + (lane.endZ - lane.startZ) * b);
						const float vx = bx - ax, vz = bz - az;
						const float len = Calculate_DistanceSquared(vx, vz);
						const float t = len > .000001f ? std::clamp(-(ax * vx + az * vz) / len, 0.f, 1.f) : 0.f;

						// 판단 2. 최초 접촉 반경은 세토와 플레이어의 반경을 합친 조정값이다. 모델 표시 배율과 별도로 판정한다.
						if (std::abs(player.fPositionY - lane.startY) < 2.f &&
							Calculate_DistanceSquared(ax + vx * t, az + vz * t) <= 1.44f)
						{
							contact = true;
							break;
						}
					}
				}
			}

			// 판단 3. 문양을 가진 참가자가 접촉하면 이 플레이어의 미로 진행을 초기화하고 접촉 틱을 남긴다. 전체 참가자의 사냥 진행을 함께 지우지 않는다.
			if (contact && player.eCardMazeSuit != MECHANIC_CARD_SYMBOL::NONE)
			{
				m_KoukuCardMaze.ContactTicks[id] = tick;
				m_KoukuCardMaze.Board.Reset_Progress(player);
				vector<NET_ENTITY_ID> replaced;

				for (const auto& [entity, suit] : m_KoukuCardMaze.Board.Get_Targets())
				{
					if (suit == player.eCardMazeSuit)
					{
						replaced.push_back(entity);
					}
				}

				for (auto entity : replaced)
				{
					Remove_CardMazeTarget(entity);
				}
			}
		}

		if (player.eCardMazeSuit == MECHANIC_CARD_SYMBOL::NONE || (player.CardMaze.flags & 2u))
		{
			continue;
		}

		// 판단 4. 개인 목표 처치 수에 도달하면 추가 사냥 대상과 별개로 그 문양의 출구를 준비한다. 이미 출구를 확보한 참가자에게 같은 출구를 계속 만들지 않는다.
		if (player.iCardMazeKills >= Maze::KILL_TARGET)
		{
			// 판단 4-1. 출구 생성 표시가 없는 동안에만 해당 통로에서 실제 가능한 스폰 위치를 구한다. 같은 성공이 다음 틱에 중복 출구를 만들지 않게 한다.
			if (!(player.CardMaze.flags & 4u))
			{
				Maze::SPAWN_REQUEST exit{};

				if (m_KoukuCardMaze.Board.Sample_Corridor(
						player.eCardMazeSuit,
						m_Players,
						m_WorldEntities,
						m_ServerNavigation,
						tick ^ id,
						exit,
						true))
				{
					player.CardMaze.exitX = exit.fPositionX;
					player.CardMaze.exitY = exit.fPositionY;
					player.CardMaze.exitZ = exit.fPositionZ;
					player.CardMaze.flags |= 4u;
				}
				else
				{
					m_strStatus = "Card maze exit waiting for a free corridor";
				}
			}

			if ((player.CardMaze.flags & 4u) && std::abs(player.fPositionY - player.CardMaze.exitY) < 1.f &&
				Calculate_DistanceSquared(
					player.fPositionX - player.CardMaze.exitX,
					player.fPositionZ - player.CardMaze.exitZ) <= 1.f)
			{
				(void)Begin_CardMazeTransfer(player, Maze::CENTER_X, -.01f, Maze::CENTER_Z, tick, false);
			}
		}
		else
		{
			const bool exists = Has_TargetSuit(m_KoukuCardMaze.Board.Get_Targets(), player);

			// 판단 4-2. 사냥할 대상이 실제로 남지 않았을 때만 해당 문양의 통로를 다시 샘플링한다. 아직 살아 있는 대상을 둔 채 같은 대상을 한 번 더 소환하지 않는다.
			if (!exists)
			{
				Maze::SPAWN_REQUEST target{};

				if (m_KoukuCardMaze.Board.Sample_Corridor(
						player.eCardMazeSuit,
						m_Players,
						m_WorldEntities,
						m_ServerNavigation,
						tick ^ id,
						target))
				{
					(void)Spawn_CardMazeTarget(target);
				}
				else
				{
					m_strStatus = "Card maze target waiting for a free corridor";
				}
			}
		}
	}

	// 판단 5. 미로 보드가 완료돼도 참가자 이동이 끝날 때까지 보드 상태와 이동 중인 역할을 구분해 처리한다.
	if (m_KoukuCardMaze.Board.Get_Phase() == Maze::PHASE::COMPLETE)
	{
		// 판단 5-1. 대기 중인 전이가 없을 때만 남은 참가자 역할을 순회해 최종 정리한다. 이동 연출 중에는 도착 처리에 필요한 역할을 유지한다.
		if (!pendingTransfer)
		{
			for (auto& [id, player] : m_Players)
			{
				if (player.eCardMazeRole != CARD_MAZE_ROLE::NONE)
				{
					(void)id;
					player.Clear_KoukuInteractionState();
				}
			}

			Reset_CardMaze();
		}

		return;
	}

	// 판단 6. 살아 있는 참가자가 모두 중앙에 모였을 때 복귀 배치와 그 이동 동작을 찾는다. 한 사람이 먼저 도착했다고 파티 전체를 되돌리지 않는다.
	if (m_KoukuCardMaze.Board.All_LivingCentral(m_Players))
	{
		const auto* destination = Find_Placement("cardmaze.return");

		if (!destination || destination->TriggerActions.size() != 1u)
		{
			m_strStatus = "Set the cardmaze.return movePlayer destination in MapTool";
			return;
		}

		const auto& move = destination->TriggerActions.front();
		SERVER_NAV_POINT ground{};

		if (move.eKind != WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER ||
			!m_ServerNavigation.Sample_Position(move.fTargetX, move.fTargetZ, ground) ||
			std::abs(ground.y - move.fTargetY) > 1.f)
		{
			m_strStatus = "Card maze return destination is not walkable";
			return;
		}

		m_KoukuCardMaze.Board.Complete();
		m_KoukuCardMaze.iMarchStartTick = m_KoukuCardMaze.iCycleMs = 0u;
		Despawn_CardMazeTargets();

		for (auto& [id, player] : m_Players)
		{
			if (player.eCardMazeRole != CARD_MAZE_ROLE::NONE && player.iCurrentHp)
			{
				(void)id;
				(void)Begin_CardMazeTransfer(player, move.fTargetX, move.fTargetY, move.fTargetZ, tick, true);
			}
		}
	}
}

bool CGameRoom::Is_ClownBoxTarget(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry)
{
	const SERVER_PLAYER& player = entry.second;

	return player.Is_Human() && KOUKU_HUD_MODE::MAZE == player.eKoukuHudMode && player.iCurrentHp > 0u &&
		   player.fPositionX >= CKoukuCardMazeRuntime::MAZE_MIN_X &&
		   player.fPositionX <= CKoukuCardMazeRuntime::MAZE_MAX_X &&
		   player.fPositionZ >= CKoukuCardMazeRuntime::MAZE_MIN_Z &&
		   player.fPositionZ <= CKoukuCardMazeRuntime::MAZE_MAX_Z;
}

// 호출 · CGameRoom::Update_CardMaze
void CGameRoom::Update_CardMazeClownBox(const uint32_t tick)
{
	using Maze = CKoukuCardMazeRuntime;

	const bool anyEntered = std::any_of(m_Players.begin(), m_Players.end(), Is_ClownBoxTarget);

	// 판단 1. 참여자가 아무도 남지 않으면 광대 상자를 유지할 미로가 없다. 상자를 정리한 뒤 이번 틱의 접촉 갱신을 끝낸다.
	if (!anyEntered)
	{
		Clear_CardMazeClownBox();
		return;
	}

	if (m_KoukuCardMaze.bClownBoxDestroyed)
	{
		return;
	}

	if (INVALID_NET_ENTITY_ID != m_KoukuCardMaze.iClownBoxId)
	{
		const auto box =
			std::ranges::find(m_WorldEntities, m_KoukuCardMaze.iClownBoxId, &SERVER_WORLD_ENTITY::iNetEntityId);

		if (m_WorldEntities.end() == box)
		{
			/* 사망 전에 디버그로 제거된 상자는 다시 생성한다. */
			m_KoukuCardMaze.iClownBoxId = INVALID_NET_ENTITY_ID;
			m_KoukuCardMaze.iClownBoxDueTick = 0u;
		}
		else if (0u == box->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == box->eAction)
		{
			/* 누가 마지막 타격을 주든 상자가 죽으면 망원경이 열린다. 월드 갱신은
			사망 클립이 끝날 때까지 몸체를 보존한 뒤 제거한다. */
			m_KoukuCardMaze.bClownBoxDestroyed = true;
			m_KoukuCardMaze.iClownBoxId = INVALID_NET_ENTITY_ID;
			m_strStatus = "Card maze clown box destroyed; strike the telescope with Q to begin";
		}

		return;
	}

	if (0u == m_KoukuCardMaze.iClownBoxDueTick)
	{
		m_KoukuCardMaze.iClownBoxDueTick = (std::max)(1u, tick + Maze::CLOWN_BOX_SPAWN_DELAY_TICKS);
		return;
	}

	if (static_cast<int32_t>(tick - m_KoukuCardMaze.iClownBoxDueTick) < 0)
	{
		return;
	}

	const WORLD_BOOTSTRAP_PLACEMENT* telescope = Find_Placement(Maze::TELESCOPE_PLACEMENT_ID);
	const MONSTER_RUNTIME_PROFILE* profile = m_SpawnGroupBootstrap.Find_Profile(Maze::CLOWN_BOX_ARCHETYPE_ID);

	// 상자 생성이 실패하면 망원경을 닫은 상태로 유지하고 1초에 한 번 다시 시도한다.
	m_KoukuCardMaze.iClownBoxDueTick = (std::max)(1u, tick + Maze::CLOWN_BOX_SPAWN_DELAY_TICKS);

	if (nullptr == telescope || nullptr == profile)
	{
		m_strStatus = nullptr == profile
						  ? "Card maze clown box profile is not published: " + string(Maze::CLOWN_BOX_ARCHETYPE_ID)
						  : "Card maze clown box needs the cardmaze.telescope placement";
		return;
	}

	SPAWN_GROUP_ANCHOR anchor{};
	anchor.strAnchorId = Maze::CLOWN_BOX_SPAWN_GROUP_TAG;
	anchor.fPositionX = telescope->fPositionX;
	anchor.fPositionY = telescope->fPositionY;
	anchor.fPositionZ = telescope->fPositionZ;
	anchor.fYawDegrees = telescope->fYawDegrees;
	SPAWN_GROUP_ENTRY entry{};
	entry.strArchetypeId = profile->strArchetypeId;
	entry.strAnchorId = anchor.strAnchorId;
	entry.iCount = 1u;

	const NET_ENTITY_ID spawnedId = m_iNextNetEntityId;

	if (!Spawn_Monster(Maze::CLOWN_BOX_SPAWN_GROUP_TAG, entry, anchor, *profile, 0u))
	{
		m_strStatus = "Card maze clown box could not be spawned at the telescope placement";
		return;
	}

	m_KoukuCardMaze.iClownBoxId = spawnedId;
	m_KoukuCardMaze.iClownBoxDueTick = 0u;
	m_strStatus = "Card maze clown box raised; break it with Q to open the telescope";
}

// 주요 호출 · CGameRoom::Begin_CardMaze, CGameRoom::Reset_CardMaze
void CGameRoom::Clear_CardMazeClownBox()
{
	const LostArk::Shared::NET_ENTITY_ID id = m_KoukuCardMaze.iClownBoxId;

	m_KoukuCardMaze.iClownBoxId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	m_KoukuCardMaze.iClownBoxDueTick = 0u;
	m_KoukuCardMaze.bClownBoxDestroyed = false;

	if (LostArk::Shared::INVALID_NET_ENTITY_ID == id)
	{
		return;
	}

	const auto box =
		ranges::find(m_WorldEntities.begin(), m_WorldEntities.end(), id, &SERVER_WORLD_ENTITY::iNetEntityId);

	/* 살아 있는 상자는 실행 종료 시 함께 제거한다. 이미 죽은 상자는 일반 월드
	갱신에서 사망 클립을 끝내게 한다. */
	// 판단 1. 광대 상자가 이미 죽었거나 월드에서 사라졌으면 다시 쓰러뜨릴 대상이 없다. 같은 소멸로 피해나 상태 전환을 반복하지 않는다.
	if (m_WorldEntities.end() == box || 0u == box->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == box->eAction)
	{
		return;
	}

	m_CombatObjectRuntime.Cancel_Source(id);

	if (!Broadcast_CombatObjectLifecycle())
	{
		Mark_RuntimeFailure("card-maze.clown-box-despawn");
	}

	Broadcast_WorldEntityDespawned(id);
	m_WorldEntities.erase(box);
}

// 호출 · CGameRoom::Update_CardMaze
bool CGameRoom::Begin_CardMazeTransfer(SERVER_PLAYER& player, float x, float y, float z, uint32_t tick, bool leaving)
{
	SERVER_NAV_POINT ground{};

	if (!m_ServerNavigation.Sample_Position(x, z, ground) || std::abs(ground.y - y) > 1.f)
	{
		m_strStatus = "Card maze transfer destination has no matching navigation";
		return false;
	}

	player.fCardMazeTransferX = x;
	player.fCardMazeTransferY = ground.y;
	player.fCardMazeTransferZ = z;
	player.bCardMazeTransferCommitted = false;
	player.CardMaze.transferStartTick = tick;
	player.CardMaze.flags = static_cast<uint8_t>((player.CardMaze.flags & ~1u) | (leaving ? 8u : 0u));
	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0u;
	player.PendingCommand.Clear();
	player.Clear_SkillTarget();
	player.Projectiles.clear();
	player.iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
	player.eAction = LostArk::Shared::PLAYER_ACTION_STATE::INTERACTION;
	player.iActionStartTick = tick;

	return true;
}

NS_END
