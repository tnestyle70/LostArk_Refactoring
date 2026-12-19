// 방의 카드 미로 배치 계획과 확정된 참여자·표적을 관리한다.

#include "KoukuSaydonLogicRuntime.h"
#include "Server_Defines.h"
#include "ServerCombatHitRuntime.h"
#include "PlayerSkillSystem.h"
#include "KoukuSaydonBrain.h"
#include "ServerCollisionSystem.h"
#include "ServerNavigation.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/WorldCollisionContract.h"
#include "KoukuLogicRegion.h"

using LostArk::Server::KoukuLogicRegion::Mix;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Begin_CardMaze(GameRoom_KoukuMiniGames.cpp), CGameRoom::Spawn_CardMazeTarget(GameRoom_KoukuMiniGames.cpp)
const char* CKoukuCardMazeRuntime::Archetype_ForSuit(const LostArk::Shared::MECHANIC_CARD_SYMBOL suit) noexcept
{
	switch (suit)
	{
	case MECHANIC_CARD_SYMBOL::HEART:
		return "MONSTER_KOUKU_CARD_HEART";
	case MECHANIC_CARD_SYMBOL::SPADE:
		return "MONSTER_KOUKU_CARD_SPADE";
	case MECHANIC_CARD_SYMBOL::CLUB:
		return "MONSTER_KOUKU_CARD_CLUB";
	case MECHANIC_CARD_SYMBOL::DIAMOND:
		return "MONSTER_KOUKU_CARD_DIAMOND";
	default:
		return "";
	}
}

bool CKoukuCardMazeRuntime::Is_IsHuman(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry)
{
	return entry.second.Is_Human();
}

// 호출 · CGameRoom::Begin_CardMaze(GameRoom_KoukuMiniGames.cpp)
bool CKoukuCardMazeRuntime::Plan(
	const LostArk::Shared::PLAYER_ID claimantId,
	const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CServerNavigation& navigation,
	const uint32_t serverTick,
	vector<SPAWN_REQUEST>& outSpawns,
	string& outStatus)
{
	outSpawns.clear();
	m_PendingParticipants.clear();
	m_iPendingTelescopeOwner = INVALID_PLAYER_ID;

	const auto claimant = players.find(claimantId);

	if (players.end() == claimant || claimant->second.Is_Guide() || 0u == claimant->second.iCurrentHp)
	{
		outStatus = "Card maze claimant is not a living player";
		return false;
	}

	if (PHASE::HUNTING == m_ePhase)
	{
		outStatus = "Card maze is already running";
		return false;
	}

	/* 망원경 소유자를 제외한 생존 플레이어가 사냥꾼이다. PlayerId
	순서로 카드를 배분해 컨테이너 순회 순서가 결과를 바꾸지 않도록 한다. */
	vector<PLAYER_ID> hunters;

	for (const auto& [playerId, player] : players)
	{
		if (player.Is_Human() && playerId != claimantId && 0u != player.iCurrentHp)
		{
			hunters.push_back(playerId);
		}
	}

	if (hunters.size() > 3u)
	{
		hunters.resize(3u);
	}

	// 두 빌드 모두 F1과 일반 입장에서 같은 1인 연습 규칙을 쓴다.
	// 다인 방에서 사망자가 생겨도 1인 역할 규칙으로 전환하지 않는다.

	const bool soloTest = std::count_if(players.begin(), players.end(), Is_IsHuman) == 1;

	if (hunters.empty() && !soloTest)
	{
		outStatus = "Card maze needs at least one other living player to hunt";
		return false;
	}

	CARD_MAZE_RANDOM random{Mix((static_cast<uint64_t>(serverTick) << 32) ^ static_cast<uint64_t>(claimantId)) | 1ull};
	MECHANIC_CARD_SYMBOL deck[4] = {CARD_MAZE_SUITS[0], CARD_MAZE_SUITS[1], CARD_MAZE_SUITS[2], CARD_MAZE_SUITS[3]};

	for (uint32_t index = 3u; index > 0u; --index)
	{
		const uint32_t swapWith = random.Next() % (index + 1u);
		std::swap(deck[index], deck[swapWith]);
	}

	PARTICIPANT owner{};
	owner.eRole = CARD_MAZE_ROLE::TELESCOPE;

	// 판단 1. 다인 방의 망원경 소유자는 카드 문양을 받지 않는다. 1인 연습에서는 사냥꾼이면서 위에서 보는 관측도 쓸 수 있다.
	if (soloTest)
	{
		owner.eRole = CARD_MAZE_ROLE::HUNTER;
		owner.eSuit = deck[0];
	}

	vector<pair<PLAYER_ID, MECHANIC_CARD_SYMBOL>> dealt;

	if (soloTest)
	{
		dealt.emplace_back(claimantId, owner.eSuit);
	}

	for (size_t hunterIndex = 0u; hunterIndex < hunters.size(); ++hunterIndex)
	{
		dealt.emplace_back(hunters[hunterIndex], deck[hunterIndex]);
	}

	m_PendingParticipants[claimantId] = owner;
	vector<pair<float, float>> taken;

	for (const auto& [dealtId, dealtSuit] : dealt)
	{
		if (dealtId != claimantId)
		{
			PARTICIPANT hunter{};
			hunter.eRole = CARD_MAZE_ROLE::HUNTER;
			hunter.eSuit = dealtSuit;
			m_PendingParticipants[dealtId] = hunter;
		}

		for (uint32_t target = 0u; target < TARGETS_PER_SUIT; ++target)
		{
			bool placed = false;

			for (uint32_t attempt = 0u; attempt < SAMPLE_ATTEMPTS && !placed; ++attempt)
			{
				/* 미로 사각형 안에서 점을 무작위로 뽑아 가장 가까운
				보행 가능 셀로 보정한다. CardMiro는 0.5 m
				단위이므로 카드 벽 위가 아닌 통로 셀을 얻는다. */
				const float sampleX = MAZE_MIN_X + (MAZE_MAX_X - MAZE_MIN_X) * random.Unit();
				const float sampleZ = MAZE_MIN_Z + (MAZE_MAX_Z - MAZE_MIN_Z) * random.Unit();
				SERVER_NAV_POINT point{};

				if (!navigation.Project_Point(sampleX, sampleZ, point) || point.x < MAZE_MIN_X ||
					point.x > MAZE_MAX_X || point.z < MAZE_MIN_Z || point.z > MAZE_MAX_Z ||
					std::abs(point.y + .01f) > .5f ||
					DistanceXZ(point.x, point.z, CENTER_X, CENTER_Z) < CENTER_KEEPOUT_M)
				{
					continue;
				}

				bool clear = true;

				for (const auto& [playerId, player] : players)
				{
					(void)playerId;

					if (0u != player.iCurrentHp &&
						DistanceXZ(point.x, point.z, player.fPositionX, player.fPositionZ) < PLAYER_KEEPOUT_M)
					{
						clear = false;
						break;
					}
				}

				for (size_t takenIndex = 0u; clear && takenIndex < taken.size(); ++takenIndex)
				{
					if (DistanceXZ(point.x, point.z, taken[takenIndex].first, taken[takenIndex].second) <
						SPAWN_SPACING_M)
					{
						clear = false;
					}
				}

				if (!clear)
				{
					continue;
				}

				vector<SERVER_NAV_POINT> route;

				if (!navigation.Find_Path(CENTER_X, CENTER_Z, point.x, point.z, route) || route.empty() ||
					DistanceXZ(route.back().x, route.back().z, point.x, point.z) > .75f)
				{
					continue;
				}

				SPAWN_REQUEST request{};
				request.eSuit = dealtSuit;
				request.fPositionX = point.x;
				request.fPositionY = point.y;
				request.fPositionZ = point.z;
				request.fYawDegrees = 360.f * random.Unit();
				outSpawns.push_back(request);
				taken.emplace_back(point.x, point.z);
				placed = true;
			}

			if (!placed)
			{
				outStatus = "Card maze found no free corridor cell for a target";
				m_PendingParticipants.clear();
				outSpawns.clear();
				return false;
			}
		}
	}

	m_iPendingTelescopeOwner = claimantId;
	outStatus = "Card maze planned";

	return true;
}

// 호출 · CGameRoom::Begin_CardMaze(GameRoom_KoukuMiniGames.cpp), CGameRoom::Spawn_CardMazeTarget(GameRoom_KoukuMiniGames.cpp)
void CKoukuCardMazeRuntime::Register_Target(
	const LostArk::Shared::NET_ENTITY_ID entityId, const LostArk::Shared::MECHANIC_CARD_SYMBOL suit)
{
	m_Targets[entityId] = suit;
}

// 호출 · CGameRoom::Begin_CardMaze(GameRoom_KoukuMiniGames.cpp)
void CKoukuCardMazeRuntime::Commit(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players)
{
	m_Participants = m_PendingParticipants;
	m_iTelescopeOwner = m_iPendingTelescopeOwner;
	m_PendingParticipants.clear();
	m_iPendingTelescopeOwner = LostArk::Shared::INVALID_PLAYER_ID;
	m_CountedKills.clear();
	m_bMarchStarted = false;
	m_ePhase = PHASE::HUNTING;

	for (const auto& [playerId, participant] : m_Participants)
	{
		const auto player = players.find(playerId);

		if (players.end() != player)
		{
			player->second.CardMaze = {};
			player->second.eKoukuAreaHudMode = LostArk::Shared::KOUKU_HUD_MODE::MAZE;
			player->second.CardMaze.flags = playerId == m_iTelescopeOwner ? 1u : 0u;
			Apply_ToPlayer(participant, player->second);
		}
	}
}

// 호출 · CGameRoom::Begin_CardMaze(GameRoom_KoukuMiniGames.cpp)
void CKoukuCardMazeRuntime::Abort()
{
	m_PendingParticipants.clear();
	m_iPendingTelescopeOwner = LostArk::Shared::INVALID_PLAYER_ID;
	m_Targets.clear();
}

// 주요 호출 · CKoukuCardMazeRuntime::Sample_Corridor, CGameRoom::Resolve_CardMazeHammerHit(GameRoom_KoukuMiniGames.cpp)
bool CKoukuCardMazeRuntime::Is_Target(const LostArk::Shared::NET_ENTITY_ID entityId) const noexcept
{
	return m_Targets.end() != m_Targets.find(entityId);
}

// 호출 · CGameRoom::Resolve_CardMazeHammerHit(GameRoom_KoukuMiniGames.cpp)
LostArk::Server::CKoukuCardMazeRuntime::HIT_OUTCOME CKoukuCardMazeRuntime::On_TargetHit(
	SERVER_PLAYER& hunter, const SERVER_WORLD_ENTITY& target, const bool killed)
{
	HIT_OUTCOME outcome{};
	const auto registered = m_Targets.find(target.iNetEntityId);
	const auto participant = m_Participants.find(hunter.iPlayerId);

	/* 배정받은 문양에 맞는 표적을 공격해야 진행한다. 다른 문양이나
	문양이 없는 소유자는 방이 이미 적용한 피해만 처리하고 진행도를
	올리지 않는다. */
	if (PHASE::HUNTING != m_ePhase || m_Targets.end() == registered || m_Participants.end() == participant ||
		participant->second.eSuit != registered->second)
	{
		return outcome;
	}

	if (!m_bMarchStarted)
	{
		m_bMarchStarted = true;
		outcome.bStartMarch = true;
	}

	// 판단 1. 처치된 대상의 개체 ID가 최초 등록되고 사냥꾼이 목표 수에 못 미칠 때만 카운트를 올린다. 같은 명중 결과를 다시 처리해도 출구 조건이 빨리 열리지 않는다.
	if (killed && m_CountedKills.insert(target.iNetEntityId).second && participant->second.iKills < KILL_TARGET)
	{
		++participant->second.iKills;
		outcome.bKillCounted = true;

		if (KILL_TARGET == participant->second.iKills)
		{
			outcome.bHunterComplete = true;

			// 문양에 맞는 처치 후 방이 통행 가능한 개별 출구를 준비한다.
			// 통로 선택이 실패해도 획득한 진행도를 다음 틱에 이어 쓴다.
			bool allComplete = true;

			for (const auto& [playerId, other] : m_Participants)
			{
				(void)playerId;

				if (MECHANIC_CARD_SYMBOL::NONE != other.eSuit && other.iKills < KILL_TARGET)
				{
					allComplete = false;
					break;
				}
			}

			// 문양에 맞는 처치로 개인 출구를 열고, 중앙에 도착하면 실행을 마친다.
			(void)allComplete;
		}

		Apply_ToPlayer(participant->second, hunter);
	}

	return outcome;
}

// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
bool CKoukuCardMazeRuntime::Remove_Player(const LostArk::Shared::PLAYER_ID playerId)
{
	if (PHASE::INACTIVE == m_ePhase)
	{
		return false;
	}

	m_Participants.erase(playerId);

	// 판단 1. 떠나는 플레이어가 망원경 소유자였으면 그 권한을 함께 비운다. 방에서 사라진 ID가 카드 미로의 관전 권한을 계속 갖지 않게 한다.
	if (playerId == m_iTelescopeOwner)
	{
		m_iTelescopeOwner = INVALID_PLAYER_ID;
	}

	if (PHASE::HUNTING != m_ePhase)
	{
		return false;
	}

	size_t hunters = 0u;
	size_t hunting = 0u;

	for (const auto& [id, participant] : m_Participants)
	{
		(void)id;

		if (MECHANIC_CARD_SYMBOL::NONE == participant.eSuit)
		{
			continue;
		}

		++hunters;

		if (participant.iKills < KILL_TARGET)
		{
			++hunting;
		}
	}

	if (0u == hunters)
	{
		return true;
	}

	(void)hunting;

	return false;
}

// 호출 · CGameRoom::Reset_CardMaze(GameRoom_KoukuMiniGames.cpp)
void CKoukuCardMazeRuntime::Reset(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players)
{
	for (const auto& [playerId, participant] : m_Participants)
	{
		(void)participant;

		const auto player = players.find(playerId);

		if (players.end() != player)
		{
			player->second.Clear_CardMazeState();
		}
	}

	m_Participants.clear();
	m_PendingParticipants.clear();
	m_iTelescopeOwner = LostArk::Shared::INVALID_PLAYER_ID;
	m_iPendingTelescopeOwner = LostArk::Shared::INVALID_PLAYER_ID;
	m_Targets.clear();
	m_CountedKills.clear();
	m_bMarchStarted = false;
	m_ePhase = PHASE::INACTIVE;
}

// 호출 · CGameRoom::Resolve_CardMazeHammerHit(GameRoom_KoukuMiniGames.cpp)
bool CKoukuCardMazeRuntime::Can_Hit(const SERVER_PLAYER& player, LostArk::Shared::NET_ENTITY_ID targetId) const
{
	const auto p = m_Participants.find(player.iPlayerId);
	const auto t = m_Targets.find(targetId);

	return m_ePhase == PHASE::HUNTING && p != m_Participants.end() && t != m_Targets.end() && !p->second.escaped &&
		   p->second.iKills < KILL_TARGET && p->second.eSuit == t->second;
}

// 호출 · CGameRoom::Remove_CardMazeTarget(GameRoom_KoukuMiniGames.cpp)
void CKoukuCardMazeRuntime::Retire_Target(LostArk::Shared::NET_ENTITY_ID id)
{
	m_Targets.erase(id);
	m_CountedKills.erase(id);
}

// 호출 · CGameRoom::Update_CardMaze(GameRoom_KoukuMiniGames.cpp)
bool CKoukuCardMazeRuntime::Sample_Corridor(
	LostArk::Shared::MECHANIC_CARD_SYMBOL suit,
	const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const vector<SERVER_WORLD_ENTITY>& entities,
	const CServerNavigation& navigation,
	uint32_t seed,
	SPAWN_REQUEST& out,
	const bool avoidPersonalExits) const
{
	CARD_MAZE_RANDOM random{Mix(static_cast<uint64_t>(seed) ^ (static_cast<uint64_t>(suit) << 32)) | 1ull};

	for (uint32_t attempt = 0u; attempt < SAMPLE_ATTEMPTS; ++attempt)
	{
		const float x = MAZE_MIN_X + (MAZE_MAX_X - MAZE_MIN_X) * random.Unit();
		const float z = MAZE_MIN_Z + (MAZE_MAX_Z - MAZE_MIN_Z) * random.Unit();
		SERVER_NAV_POINT point{};

		// 판단 1. 뽑은 XZ가 실제 보행 셀이며 목표 층의 높이와 맞아야 미로 위치로 쓸 수 있다. 맞지 않는 난수 위치는 횟수 한도 안에서 다시 뽑는다.
		if (!navigation.Is_PointWalkableExact(x, z) || !navigation.Sample_Position(x, z, point) ||
			std::abs(point.y + .01f) > .5f || In_SafeZone(point.x, point.z))
		{
			continue;
		}

		bool clear = true;

		for (const auto& [id, player] : players)
		{
			(void)id;

			if (player.iCurrentHp &&
				DistanceXZ(point.x, point.z, player.fPositionX, player.fPositionZ) < PLAYER_KEEPOUT_M)
			{
				clear = false;
				break;
			}

			if (avoidPersonalExits && player.iCurrentHp && (player.CardMaze.flags & 4u) &&
				DistanceXZ(point.x, point.z, player.CardMaze.exitX, player.CardMaze.exitZ) < SPAWN_SPACING_M)
			{
				clear = false;
				break;
			}
		}

		for (const auto& entity : entities)
		{
			if (entity.iCurrentHp && Is_Target(entity.iNetEntityId) &&
				DistanceXZ(point.x, point.z, entity.fPositionX, entity.fPositionZ) < SPAWN_SPACING_M)
			{
				clear = false;
			}
		}

		if (!clear)
		{
			continue;
		}

		vector<SERVER_NAV_POINT> route;

		if (!navigation.Find_Path(CENTER_X, CENTER_Z, point.x, point.z, route) || route.empty() ||
			DistanceXZ(route.back().x, route.back().z, point.x, point.z) > .75f)
		{
			continue;
		}

		out = {suit, point.x, point.y, point.z, 360.f * random.Unit()};
		return true;
	}

	return false;
}

// 호출 · CGameRoom::Update_CardMaze(GameRoom_KoukuMiniGames.cpp)
void CKoukuCardMazeRuntime::Reset_Progress(SERVER_PLAYER& player)
{
	const auto p = m_Participants.find(player.iPlayerId);

	if (p == m_Participants.end() || p->second.escaped)
	{
		return;
	}

	p->second.iKills = 0u;
	p->second.escaped = false;
	player.CardMaze.flags &= static_cast<uint8_t>(~6u);
	player.CardMaze.exitX = player.CardMaze.exitY = player.CardMaze.exitZ = 0.f;
	Apply_ToPlayer(p->second, player);
}

// 호출 · CGameRoom::Begin_CardMaze(GameRoom_KoukuMiniGames.cpp)
bool CKoukuCardMazeRuntime::Toggle_Telescope(SERVER_PLAYER& player)
{
	const auto p = m_Participants.find(player.iPlayerId);

	if (p == m_Participants.end() || player.iPlayerId != m_iTelescopeOwner ||
		!In_SafeZone(player.fPositionX, player.fPositionZ))
	{
		return false;
	}

	player.CardMaze.flags ^= 1u;
	player.hasMoveGoal = false;
	player.MovePath.clear();

	return true;
}

// 주요 호출 · CGameRoom::Update_CardMaze(GameRoom_KoukuMiniGames.cpp), CGameRoom::Execute_PlayerMove(GameRoom_PlayerCommands.cpp)
bool CKoukuCardMazeRuntime::Is_SoloHunter(LostArk::Shared::PLAYER_ID playerId) const noexcept
{
	const auto p = m_Participants.find(playerId);

	return playerId == m_iTelescopeOwner && m_Participants.size() == 1u && p != m_Participants.end() &&
		   p->second.eRole == LostArk::Shared::CARD_MAZE_ROLE::HUNTER;
}

// 호출 · CGameRoom::Update_CardMaze(GameRoom_KoukuMiniGames.cpp)
void CKoukuCardMazeRuntime::Mark_Escaped(SERVER_PLAYER& player)
{
	const auto p = m_Participants.find(player.iPlayerId);

	if (p == m_Participants.end())
	{
		return;
	}

	p->second.escaped = true;
	player.CardMaze.flags = static_cast<uint8_t>((player.CardMaze.flags | 2u) & ~5u);
}

// 호출 · CGameRoom::Update_CardMaze(GameRoom_KoukuMiniGames.cpp)
bool CKoukuCardMazeRuntime::All_LivingCentral(const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players) const
{
	bool anyLiving = false;

	for (const auto& [id, participant] : m_Participants)
	{
		const auto p = players.find(id);

		// 판단 1. 명단에는 있으나 사라졌거나 죽은 플레이어는 중앙 집결 조건에서 제외한다. 남은 생존자는 안전 구역에 있고 이동 전환도 끝났는지 각각 본다.
		if (p == players.end() || !p->second.iCurrentHp)
		{
			continue;
		}

		anyLiving = true;

		if (!In_SafeZone(p->second.fPositionX, p->second.fPositionZ) || p->second.CardMaze.transferStartTick ||
			(participant.eSuit != LostArk::Shared::MECHANIC_CARD_SYMBOL::NONE && !participant.escaped))
		{
			return false;
		}
	}

	return anyLiving;
}

// 주요 호출 · CKoukuCardMazeRuntime::All_LivingCentral, CKoukuCardMazeRuntime::Sample_Corridor
bool CKoukuCardMazeRuntime::In_SafeZone(float x, float z) noexcept
{
	return DistanceXZ(x, z, CENTER_X, CENTER_Z) <= CENTER_KEEPOUT_M;
}

// 주요 호출 · CKoukuCardMazeRuntime::In_SafeZone, CKoukuCardMazeRuntime::Plan
float CKoukuCardMazeRuntime::DistanceXZ(const float ax, const float az, const float bx, const float bz) noexcept
{
	const float dx = ax - bx;
	const float dz = az - bz;

	return std::sqrt(dx * dx + dz * dz);
}

// 주요 호출 · CKoukuCardMazeRuntime::Commit, CKoukuCardMazeRuntime::On_TargetHit
void CKoukuCardMazeRuntime::Apply_ToPlayer(const PARTICIPANT& participant, SERVER_PLAYER& player) noexcept
{
	player.eCardMazeRole = participant.eRole;
	player.eCardMazeSuit = participant.eSuit;
	player.iCardMazeKills = participant.iKills;
	player.iCardMazeKillTarget = MECHANIC_CARD_SYMBOL::NONE != participant.eSuit ? KILL_TARGET : 0u;
}

NS_END
