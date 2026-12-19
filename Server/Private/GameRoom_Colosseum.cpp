#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ColosseumCombatPolicy.h"
#include "ServerCombatGeometry.h"
#include "Network/PacketWriter.h"

using namespace LostArk::Server;
using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)
static constexpr float PI = 3.14159265358979323846f;
static constexpr uint32_t MERCENARY_ALT_V_INTERVAL_TICKS = 30u * 30u;
static constexpr array<CHARACTER_CLASS_ID, 5> MERCENARY_CLASSES = {
	CHARACTER_CLASS_ID::DIMENSIONMASTER,
	CHARACTER_CLASS_ID::LANCE_MASTER,
	CHARACTER_CLASS_ID::WARLORD,
	CHARACTER_CLASS_ID::GUARDIANKNIGHT,
	CHARACTER_CLASS_ID::ARTIST};
static constexpr array<const char*, 5> MERCENARY_NAMES = {
	"차원술사 용병", "창술사 용병", "워로드 용병", "가디언나이트 용병", "도화가 용병"};

// 호출 · CGameRoom::Update_Colosseum, SkillResourcesReady
static bool DeadlineReached(uint32_t now, uint32_t deadline)
{
	return deadline == 0u || static_cast<int32_t>(now - deadline) >= 0;
}

// 경기별 난수 흐름을 고정해 봇끼리 같은 결정을 내리도록 묶지 않고도 각 결정을 재현할 수 있다.
// 호출 · CGameRoom::Update_Colosseum
static float RandomUnit(uint64_t& state)
{
	if (!state)
	{
		state = 0x9e3779b97f4a7c15ULL;
	}

	state ^= state >> 12;
	state ^= state << 25;
	state ^= state >> 27;

	return static_cast<float>((state * 2685821657736338717ULL) >> 40) / 16777216.f;
}

// 호출 · CGameRoom::Transfer_ColosseumMatchTo, CGameRoom::Update_Colosseum
static void BuildAvailableMercenarySkills(
	const CGameplayCatalog& catalog, const SERVER_PLAYER& merc, vector<SKILL_ID>& skills)
{
	skills.clear();

	for (const auto& [id, skill] : catalog.Get_Skills())
	{
		if (skill.eCharacterClass == merc.eCharacterClass &&
			(skill.eRequiredStance == PLAYER_STANCE_ID::NONE || skill.eRequiredStance == merc.eStance))
		{
			skills.push_back(id);
		}
	}

	// 카탈로그 순회 순서가 달라져도 같은 시드의 가중치 추첨 결과는 유지해야 한다.
	std::sort(skills.begin(), skills.end());
}

// 호출 · CGameRoom::Update_Colosseum
static bool SkillResourcesReady(const SERVER_PLAYER& merc, const PLAYER_SKILL_DEFINITION& skill, uint32_t tick)
{
	const auto cooldown = merc.CooldownEndTickBySkillId.find(skill.iSkillId);

	return skill.eCharacterClass == merc.eCharacterClass &&
		   (skill.eRequiredStance == PLAYER_STANCE_ID::NONE || skill.eRequiredStance == merc.eStance) &&
		   (cooldown == merc.CooldownEndTickBySkillId.end() || DeadlineReached(tick, cooldown->second)) &&
		   merc.iCurrentResource >= skill.iResourceCost && merc.iCurrentIdentity >= skill.iIdentityCost &&
		   (skill.eSetsStance == PLAYER_STANCE_ID::NONE || DeadlineReached(tick, merc.iStanceSwitchCooldownEndTick));
}

// 호출 · CGameRoom::Update_Colosseum
static float HealthFraction(const SERVER_PLAYER& player)
{
	return player.iMaximumHp ? static_cast<float>(player.iCurrentHp) / player.iMaximumHp : 0.f;
}

// 호출 · CGameRoom::Update_Colosseum
static float SkillReach(const PLAYER_SKILL_DEFINITION& skill)
{
	return (std::max)(2.f, skill.fMaximumRange);
}

// 회피 동작의 시각과 전방·측방 변위를 한 표본에 저장한다. 회피 궤적을 비교할 때 DODGE_MOTION의 표본 배열에서 읽는다.
struct DODGE_MOTION_POINT
{
	float time = 0.f, forward = 0.f, lateral = 0.f;
};

// 사용처 · CGameRoom::Update_Colosseum, Read_DodgeMotion
struct DODGE_MOTION
{
	array<DODGE_MOTION_POINT, 181> points{};
	size_t count = 1u;
	bool releaseHold = false;
};

// PlayerSkillSystem::Update와 같은 누적 곡선을
// 읽어 동작을 예측한다. 실제 이동 반영은 기존 스킬 실행기가 담당한다.
// 호출 · Read_DodgeMotion
static pair<float, float> SampleDodgeMotion(const vector<ROOT_MOTION_SAMPLE>& samples, float seconds)
{
	if (samples.empty())
	{
		return {};
	}

	const float milliseconds = seconds * 1000.f;

	// 판단 1. 경과 시간이 첫 회피 표본 앞이면 앞선 구간을 보간할 수 없다. 첫 전진·측면 이동량을 기준으로 사용한다.
	if (milliseconds <= float(samples.front().iTimeMs))
	{
		return {samples.front().fForward, samples.front().fLateral};
	}

	for (size_t index = 1u; index < samples.size(); ++index)
	{
		const auto& previous = samples[index - 1u];
		const auto& current = samples[index];

		if (milliseconds > float(current.iTimeMs))
		{
			continue;
		}

		const float span = float(current.iTimeMs) - float(previous.iTimeMs);
		const float alpha = span <= 0.f ? 0.f : (milliseconds - float(previous.iTimeMs)) / span;

		return {
			previous.fForward + (current.fForward - previous.fForward) * alpha,
			previous.fLateral + (current.fLateral - previous.fLateral) * alpha};
	}

	return {samples.back().fForward, samples.back().fLateral};
}

// 호출 · CGameRoom::Update_Colosseum
static bool Read_DodgeMotion(const PLAYER_SKILL_DEFINITION& skill, float fixedSeconds, DODGE_MOTION& out)
{
	const auto* samples = &skill.RootMotion;
	uint32_t durationMs = skill.iActionDurationMs;
	out = {};

	// 판단 1. 분기형 홀드를 바로 풀어도 시작 동작의 착지까지는 마쳐야 한다. 나중 단계의 이동 대신 시작 단계에 남은 이동량으로 회피 후보를 계산한다.
	if (skill.eSkillKind == PLAYER_SKILL_KIND::HOLD && !skill.ComboStages.empty() &&
		skill.ComboStages.front().iComboAdvanceMs < skill.ComboStages.front().iActionDurationMs)
	{
		// 분기형 HOLD를 즉시 놓은 경우에는 시작 동작의 착지까지 마친다.
		// 나중의 전술적 해제 입력이 이 동작의 경로나 시간을 바꾸지 않게 한다.
		samples = &skill.ComboStages.front().RootMotion;
		durationMs = skill.ComboStages.front().iActionDurationMs;
		out.releaseHold = true;
	}
	else if (skill.eSkillKind != PLAYER_SKILL_KIND::ACTIVE && skill.eSkillKind != PLAYER_SKILL_KIND::STANDUP)
	{
		return false;
	}

	const float duration = float(durationMs) * .001f;

	if (!(fixedSeconds > 0.f) || !(duration > 0.f) || !std::isfinite(skill.fRootMotionScale))
	{
		return false;
	}

	float elapsed = 0.f, forward = 0.f, lateral = 0.f;

	while (elapsed < duration)
	{
		if (out.count == out.points.size())
		{
			return false;
		}

		elapsed += fixedSeconds;
		float deltaForward = 0.f, deltaLateral = 0.f;

		if (!samples->empty())
		{
			const auto previous = SampleDodgeMotion(*samples, (std::max)(0.f, elapsed - fixedSeconds));
			const auto current = SampleDodgeMotion(*samples, elapsed);
			deltaForward = current.first - previous.first;
			deltaLateral = current.second - previous.second;
		}
		else if (skill.fMovementDistance > 0.f)
		{
			deltaForward = skill.fMovementDistance / duration * fixedSeconds;
		}

		forward += deltaForward * skill.fRootMotionScale;
		lateral += deltaLateral * skill.fRootMotionScale;

		if (!std::isfinite(forward) || !std::isfinite(lateral))
		{
			return false;
		}

		out.points[out.count++] = {elapsed, forward, lateral};
	}

	return true;
}

// 호출 · CGameRoom::Transfer_ColosseumMatchTo
static S2C_PLAYER_SPAWNED Make_Spawn(const SERVER_PLAYER& player)
{
	S2C_PLAYER_SPAWNED message;
	message.iPlayerId = player.iPlayerId;
	message.iNetEntityId = player.iNetEntityId;
	message.eCharacterClass = player.eCharacterClass;
	message.eControlKind = player.eControlKind;
	message.strNickName = player.strNickName;
	message.iVoiceType = player.iVoiceType;
	message.strAppearanceJson = player.strAppearanceJson;
	message.fPositionX = player.fPositionX;
	message.fPositionY = player.fPositionY;
	message.fPositionZ = player.fPositionZ;
	message.fYawDegrees = player.fYawDegrees;

	return message;
}

// 호출 · CRoom_Manager::Transfer_SessionWorld(Room_Manager_Transfers.cpp)
static bool Append_MatchFrame(string& status, vector<PACKET_FRAME>& frames, PACKET_TYPE type, const auto& message)
{
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		status = "Colosseum admission message encoding failed";
		return false;
	}

	frames.push_back({type, writer.Get_Buffer()});

	return true;
}

bool CGameRoom::Reject_ColosseumMatch(string& status, const char* reason)
{
	status = reason;
	return false;
}

bool CGameRoom::Has_EntryVote(vector<RAID_ENTRY_PROPOSAL>& entries, const SERVER_PLAYER& source)
{
	for (const auto& vote : entries)
	{
		if (std::find(vote.Voters.begin(), vote.Voters.end(), source.iPlayerId) != vote.Voters.end())
		{
			return true;
		}
	}

	return false;
}

auto CGameRoom::Find_StagedTeamPlayer(vector<STAGED_PLAYER_ENTRY>& entries, uint8_t team)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& entry = *it;

		if (entry.Player.iColosseumTeam == team)
		{
			return it;
		}
	}

	return std::end(entries);
}

bool CGameRoom::Has_OverlappingSpawn(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, SERVER_NAV_POINT& point)
{
	for (const auto& value : entries)
	{
		if (std::abs(value.second.fPositionY - point.y) < 1.5f &&
			std::hypot(value.second.fPositionX - point.x, value.second.fPositionZ - point.z) < .75f)
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Transfer_ColosseumMatchTo(
	CGameRoom& target, const vector<SESSION_ID>& orderedSeats, uint64_t matchId, string& status)
{

	if (m_eWorldId != WORLD_ID::BERN || target.m_eWorldId != WORLD_ID::COLOSSEUM || !m_isReady || !target.m_isReady ||
		matchId == 0u || (orderedSeats.empty() || orderedSeats.size() > MAX_COLOSSEUM_MATCH_PLAYERS) ||
		!target.m_Players.empty() || target.m_iColosseumMatchId != 0u ||
		set<SESSION_ID>(orderedSeats.begin(), orderedSeats.end()).size() != orderedSeats.size())
	{
		return Reject_ColosseumMatch(status, "invalid Colosseum match batch");
	}

	const auto* hpProfile = target.m_GameplayCatalog.Find_Boss("BOSS_VALTAN");

	if (!hpProfile || hpProfile->iMaximumHp == 0u || hpProfile->iMaximumHealthBars != 160u)
	{
		return Reject_ColosseumMatch(status, "Colosseum requires the active Valtan 160-bar health profile");
	}

	const auto bossReferenceHp = hpProfile->Get_DamageReferenceHp();

	// 판단 1. 콜로세움은 플레이어U32 HP계약을 유지한다. 확장된 보스 수치가 명시적 범위를 넘으면 입장 전 거부한다.
	if (bossReferenceHp > (numeric_limits<uint32_t>::max)())
	{
		return Reject_ColosseumMatch(status, "Colosseum damage reference exceeds the player HP contract");
	}

	const uint32_t referenceHp = static_cast<uint32_t>(bossReferenceHp);
	const auto matchHp = referenceHp / 8u + (referenceHp % 8u != 0u ? 1u : 0u);

	vector<STAGED_PLAYER_ENTRY> entries;
	vector<PLAYER_ID> departingIds;
	vector<NET_ENTITY_ID> departingEntities;
	array<uint32_t, 2> partyIds{target.m_iNextPartyId, target.m_iNextPartyId + 1u};

	if (partyIds[0] == 0u || partyIds[1] == 0u || target.m_PartyMembersByPartyId.contains(partyIds[0]) ||
		target.m_PartyMembersByPartyId.contains(partyIds[1]))
	{
		return Reject_ColosseumMatch(status, "Colosseum party identity exhausted");
	}

	entries.reserve(4);

	for (size_t index = 0; index < orderedSeats.size(); ++index)
	{
		const SESSION_ID sessionId = orderedSeats[index];
		const auto identity = m_PlayerIdBySessionId.find(sessionId);

		if (identity == m_PlayerIdBySessionId.end())
		{
			return Reject_ColosseumMatch(status, "queued player left Bern");
		}

		const auto& source = m_Players.at(identity->second);
		const auto session = Find_Session(sessionId);

		if (!source.Is_Human() || source.iCurrentHp == 0u || source.eAction != PLAYER_ACTION_STATE::NONE || !session ||
			session->Is_Closing() ||
			(std::ranges::find(m_ColosseumQueue, sessionId, &CGameRoom::COLOSSEUM_QUEUE_ENTRY::iSessionId) ==
			 m_ColosseumQueue.end()))
		{
			return Reject_ColosseumMatch(status, "queued player is no longer available");
		}

		if (const auto party = m_PartyIdByPlayerId.find(source.iPlayerId); party != m_PartyIdByPlayerId.end())
		{
			const auto members = m_PartyMembersByPartyId.find(party->second);

			if (members == m_PartyMembersByPartyId.end() || members->second.size() != 1u)
			{
				return Reject_ColosseumMatch(status, "queued player joined another party");
			}
		}

		if (Has_EntryVote(m_RaidEntryProposals, source))
		{
			return Reject_ColosseumMatch(status, "queued player owns an open world-entry vote");
		}

		C2S_ENTER_WORLD enter;
		enter.iProtocolVersion = NETWORK_PROTOCOL_VERSION;
		enter.eWorldId = WORLD_ID::COLOSSEUM;
		enter.eCharacterClass = source.eCharacterClass;
		enter.strNickName = source.strNickName;
		enter.iVoiceType = source.iVoiceType;
		enter.strAppearanceJson = source.strAppearanceJson;
		STAGED_PLAYER_ENTRY entry;
		SESSION_DIAGNOSTIC_REASON reason;

		if (!target.Stage_PlayerEntry(
				session,
				enter,
				entries,
				entry,
				reason,
				status,
				{},
				source.Inventory,
				source.iHonorTitleId,
				{},
				source.Purse,
				true))
		{
			return false;
		}

		// 팀 출현 위치에는 저작된 플레이어 기립 지점을 사용한다. NPC 접근점 보정은 적용하지 않는다.
		const string spawnId =
			string("player.spawn.colosseum.team") + (index % 2u ? "b.0" : "a.0") + std::to_string(index / 2u + 1u);
		const auto* spawn = target.Find_Placement(spawnId);
		SERVER_NAV_POINT position;

		if (!spawn ||
			!target.m_ServerNavigation
				 .Sample_Position(spawn->fPositionX, spawn->fPositionZ, position, spawn->fPositionY) ||
			!target.m_ServerCollisionSystem
				 .Is_PlayerPositionClear(position.x, position.y, position.z, entry.Player.iNetEntityId))
		{
			return Reject_ColosseumMatch(status, "Colosseum team spawn failed navigation/collision admission");
		}

		for (const auto& preceding : entries)
		{
			if (std::abs(preceding.Player.fPositionY - position.y) < 1.5f &&
				std::hypot(preceding.Player.fPositionX - position.x, preceding.Player.fPositionZ - position.z) < .75f)
			{
				return Reject_ColosseumMatch(status, "Colosseum team spawn overlaps an admitted human");
			}
		}

		auto& player = entry.Player;
		player.Inventory = source.Inventory;
		player.Purse = source.Purse;
		player.bRestoreAvailable = false;
		player.strSpawnPlacementId = spawnId;
		player.fPositionX = position.x;
		player.fPositionY = position.y;
		player.fPositionZ = position.z;
		player.fYawDegrees = spawn->fYawDegrees;
		player.iColosseumMatchId = matchId;
		player.iColosseumTeam = static_cast<uint8_t>(index % 2u);
		player.iColosseumArrivalIndex = static_cast<uint8_t>(index);
		player.fColosseumSpawnX = position.x;
		player.fColosseumSpawnY = position.y;
		player.fColosseumSpawnZ = position.z;
		player.fColosseumSpawnYaw = player.fYawDegrees;
		player.bColosseumParticipant = true;
		player.isCombatReady = false;
		player.iColosseumDamageReferenceHp = referenceHp;
		player.iCurrentHp = player.iMaximumHp = matchHp;
		departingIds.push_back(source.iPlayerId);
		departingEntities.push_back(source.iNetEntityId);
		entries.push_back(std::move(entry));
	}

	auto players = target.m_Players;
	auto sessionPlayers = target.m_PlayerIdBySessionId;
	auto entityPlayers = target.m_PlayerIdByEntityId;
	auto sessions = target.m_Sessions;
	auto playerParties = target.m_PartyIdByPlayerId;
	auto parties = target.m_PartyMembersByPartyId;
	auto mercenaries = target.m_ColosseumMercenaries;
	vector<SERVER_PLAYER> candidates;
	candidates.reserve(10);

	for (const auto& entry : entries)
	{
		const auto& player = entry.Player;
		players.emplace(player.iPlayerId, player);
		sessionPlayers.emplace(player.iSessionId, player.iPlayerId);
		entityPlayers.emplace(player.iNetEntityId, player.iPlayerId);
		sessions.emplace(player.iSessionId, entry.pSession);
		playerParties.emplace(player.iPlayerId, partyIds[player.iColosseumTeam]);
		parties[partyIds[player.iColosseumTeam]].push_back(player.iPlayerId);
	}

	for (uint8_t team = 0u; team < 2u; ++team)
	{
		SERVER_PLAYER anchor;

		const auto human = Find_StagedTeamPlayer(entries, team);

		if (human != entries.end())
		{
			anchor = human->Player;
		}
		else
		{
			const auto* spawn =
				target.Find_Placement(team ? "player.spawn.colosseum.teamb.01" : "player.spawn.colosseum.teama.01");

			if (!spawn)
			{
				return Reject_ColosseumMatch(status, "Colosseum empty-team spawn missing");
			}

			anchor.fPositionX = spawn->fPositionX;
			anchor.fPositionY = spawn->fPositionY;
			anchor.fPositionZ = spawn->fPositionZ;
			anchor.fYawDegrees = spawn->fYawDegrees;
		}

		// 1인 참가자는 자기 팀만 모집한다. 같은 입장 처리에서
		// 상대 팀에 실제 세션 없는 용병 네 명을 배정한다.
		const bool automaticSoloOpponent = orderedSeats.size() == 1u && human == entries.end();
		auto& teamMembers = parties[partyIds[team]];
		const float yaw = anchor.fYawDegrees * PI / 180.f;

		for (size_t slot = 0u; slot < MERCENARY_CLASSES.size(); ++slot)
		{
			const auto* profile = target.m_GameplayCatalog.Find_Player(MERCENARY_CLASSES[slot]);

			if (!profile)
			{
				return Reject_ColosseumMatch(status, "Colosseum mercenary class profile missing");
			}

			SERVER_PLAYER merc;
			merc.eControlKind = PLAYER_CONTROL_KIND::COLOSSEUM_MERCENARY_AI;
			merc.iPlayerId = target.m_iNextPlayerId + static_cast<PLAYER_ID>(orderedSeats.size() + candidates.size());
			merc.iNetEntityId =
				target.m_iNextNetEntityId + static_cast<NET_ENTITY_ID>(orderedSeats.size() + candidates.size());
			merc.eCharacterClass = MERCENARY_CLASSES[slot];
			merc.strNickName = MERCENARY_NAMES[slot];
			merc.eStance = profile->eDefaultStance;
			merc.iColosseumDamageReferenceHp = referenceHp;
			merc.iCurrentHp = merc.iMaximumHp = matchHp;
			merc.iCurrentResource = merc.iMaximumResource = profile->iMaximumResource;
			merc.iMaximumIdentity = profile->iMaximumIdentity;
			merc.fMoveSpeed = profile->fMoveSpeed;
			CPlayerSkillSystem::Reset_Gauges(merc, target.m_GameplayCatalog);
			merc.iColosseumMatchId = matchId;
			merc.iColosseumTeam = team;
			// 1인 참가자의 팀을 포함해 사람이 맡은 팀은 기존처럼 직접 용병을 모집한다.
			merc.bColosseumParticipant = automaticSoloOpponent && slot < 4u;
			merc.isCombatReady = false;
			merc.bColosseumReady = true;

			if (merc.bColosseumParticipant)
			{
				merc.iColosseumArrivalIndex = static_cast<uint8_t>(team + teamMembers.size() * 2u);
				teamMembers.push_back(merc.iPlayerId);
				playerParties.emplace(merc.iPlayerId, partyIds[team]);
			}

			merc.fYawDegrees = anchor.fYawDegrees;

			const float lateral = (static_cast<float>(slot) - 2.f) * 1.5f;
			const float x = anchor.fPositionX + std::sin(yaw) * 4.f + std::cos(yaw) * lateral;
			const float z = anchor.fPositionZ + std::cos(yaw) * 4.f - std::sin(yaw) * lateral;
			SERVER_NAV_POINT landing;
			bool admitted = false;
			unsigned navRejected = 0u, heightRejected = 0u, collisionRejected = 0u, overlapRejected = 0u,
					 pathRejected = 0u;

			// Find_GuideLanding과 같은 제한된 동심원 후보를 돌며 내비게이션과
			// 충돌을 검사한다. 아직 확정하지 않은 같은 묶음의 배치 후보도 모두 검사에 포함한다.
			for (unsigned sample = 0u; sample < 49u && !admitted; ++sample)
			{
				const float radius = sample ? .75f + static_cast<float>((sample - 1u) / 12u) * .75f : 0.f;
				const float angle = static_cast<float>(sample % 12u) * PI / 6.f;
				const float candidateX = x + std::sin(angle) * radius;
				const float candidateZ = z + std::cos(angle) * radius;
				const float forward =
					(candidateX - anchor.fPositionX) * std::sin(yaw) + (candidateZ - anchor.fPositionZ) * std::cos(yaw);

				if (forward < 1.f || std::hypot(candidateX - anchor.fPositionX, candidateZ - anchor.fPositionZ) > 7.5f)
				{
					continue;
				}

				SERVER_NAV_POINT point;

				if (!target.m_ServerNavigation.Sample_Position(candidateX, candidateZ, point, anchor.fPositionY))
				{
					++navRejected;
					continue;
				}

				if (std::abs(point.y - anchor.fPositionY) > 1.f)
				{
					++heightRejected;
					continue;
				}

				if (!target.m_ServerCollisionSystem
						 .Is_PlayerPositionClear(point.x, point.y, point.z, merc.iNetEntityId))
				{
					++collisionRejected;
					continue;
				}

				const bool overlap = Has_OverlappingSpawn(players, point);

				if (overlap)
				{
					++overlapRejected;
					continue;
				}

				if (!target.m_ServerNavigation
						 .Has_LineOfSight(anchor.fPositionX, anchor.fPositionZ, point.x, point.z, anchor.fPositionY))
				{
					++pathRejected;
					continue;
				}

				landing = point;
				admitted = true;
			}

			if (!admitted)
			{
				status = "Colosseum mercenary admission team=" + std::to_string(team) +
						 " slot=" + std::to_string(slot) + " desired=" + std::to_string(x) + "," + std::to_string(z) +
						 " nav=" + std::to_string(navRejected) + " height=" + std::to_string(heightRejected) +
						 " collision=" + std::to_string(collisionRejected) +
						 " overlap=" + std::to_string(overlapRejected) + " path=" + std::to_string(pathRejected);
				return false;
			}

			merc.fPositionX = landing.x;
			merc.fPositionY = landing.y;
			merc.fPositionZ = landing.z;
			merc.fColosseumSpawnX = landing.x;
			merc.fColosseumSpawnY = landing.y;
			merc.fColosseumSpawnZ = landing.z;
			merc.fColosseumSpawnYaw = merc.fYawDegrees;
			players.emplace(merc.iPlayerId, merc);
			entityPlayers.emplace(merc.iNetEntityId, merc.iPlayerId);
			COLOSSEUM_MERCENARY_RUNTIME ai;

			BuildAvailableMercenarySkills(target.m_GameplayCatalog.Active(), merc, ai.AvailableSkills);

			if (ai.AvailableSkills.empty())
			{
				status = "Colosseum mercenary has no published class skills";
				return false;
			}

			ai.iRandomState = matchId ^ (static_cast<uint64_t>(merc.iNetEntityId) * 0x9e3779b97f4a7c15ULL);
			ai.iObservedHp = merc.iCurrentHp;
			mercenaries.emplace(merc.iPlayerId, std::move(ai));
			candidates.push_back(std::move(merc));
		}
	}

	S2C_COLOSSEUM_MATCH_STATE state;
	state.iMatchId = matchId;
	state.iRevision = 1u;
	state.ePhase = COLOSSEUM_MATCH_PHASE::LOADING;
	state.iServerTick = target.m_iServerTick;
	state.iPhaseStartTick = target.m_iServerTick;
	state.iPhaseEndTick = target.m_iServerTick + 3600u;

	for (const auto& [id, player] : players)
	{
		COLOSSEUM_MATCH_PLAYER_STATE row;
		row.iPlayerId = id;
		row.iNetEntityId = player.iNetEntityId;
		row.iTeam = player.iColosseumTeam;
		row.bParticipant = player.bColosseumParticipant;
		row.iArrivalIndex = player.iColosseumArrivalIndex;
		row.bReady = player.bColosseumReady;
		row.iKills = player.iColosseumKills;
		state.Players.push_back(row);

		if (row.bParticipant)
		{
			state.Participants.push_back(row);
		}
	}

	state.iExpectedPlayers = static_cast<uint8_t>(state.Participants.size());
	S2C_COLOSSEUM_MATCH_FOUND found;
	found.iMatchId = matchId;

	for (const auto& entry : entries)
	{
		found.Participants.push_back(
			{entry.Player.strNickName, entry.Player.eCharacterClass, entry.Player.iColosseumTeam});
	}

	vector<CLIENT_SESSION_RELIABLE_BATCH> outboundBatches;

	for (size_t index = 0; index < entries.size(); ++index)
	{
		auto& entry = entries[index];

		if (!target.Build_PlayerEntryFrames(entry, entries, status))
		{
			return false;
		}

		vector<PACKET_FRAME> frames;
		found.iLocalIndex = static_cast<uint8_t>(index);

		if (!Append_MatchFrame(status, frames, PACKET_TYPE::S2C_COLOSSEUM_MATCH_FOUND, found))
		{
			return false;
		}

		frames.insert(frames.end(), entry.Frames.begin(), entry.Frames.end());

		for (const auto& candidate : candidates)
		{
			if (!Append_MatchFrame(status, frames, PACKET_TYPE::S2C_PLAYER_SPAWNED, Make_Spawn(candidate)))
			{
				return false;
			}
		}

		S2C_PARTY_ROSTER roster;

		for (const auto id : parties.at(partyIds[entry.Player.iColosseumTeam]))
		{
			const auto& member = players.at(id);
			roster.Members.push_back(
				{member.iNetEntityId, member.strNickName, member.eCharacterClass, member.eControlKind});
		}

		if (!Append_MatchFrame(status, frames, PACKET_TYPE::S2C_PARTY_ROSTER, roster) ||
			!Append_MatchFrame(status, frames, PACKET_TYPE::S2C_COLOSSEUM_MATCH_STATE, state))
		{
			return false;
		}

		outboundBatches.push_back({entry.pSession, std::move(frames)});
	}

	for (const auto& [id, player] : m_Players)
	{
		if (!player.Is_Human() ||
			std::find(orderedSeats.begin(), orderedSeats.end(), player.iSessionId) != orderedSeats.end())
		{
			continue;
		}

		CLIENT_SESSION_RELIABLE_BATCH observer{Find_Session(player.iSessionId), {}};

		for (const auto entityId : departingEntities)
		{
			S2C_PLAYER_DESPAWNED despawn;
			despawn.iNetEntityId = entityId;
			despawn.eReason = PLAYER_DESPAWN_REASON::LEVEL_CHANGED;

			if (!Append_MatchFrame(status, observer.Frames, PACKET_TYPE::S2C_PLAYER_DESPAWNED, despawn))
			{
				return false;
			}
		}

		outboundBatches.push_back(std::move(observer));
	}

	auto expectedSessions = orderedSeats;
	CClientSession::RELIABLE_BATCH_TRANSACTION outbound;

	if (!outbound.Prepare(outboundBatches, status))
	{
		return false;
	}

	// 출발지 상태를 처음 변경하기 전에 메모리 할당과 FIFO 여유 용량 검사를 끝낸다.
	for (const auto playerId : departingIds)
	{
		const auto party = m_PartyIdByPlayerId.find(playerId);

		if (party != m_PartyIdByPlayerId.end())
		{
			m_PartyMembersByPartyId.erase(party->second);
			m_PartyIdByPlayerId.erase(party);
		}
	}

	for (const auto sessionId : orderedSeats)
	{
		Leave(sessionId, PLAYER_DESPAWN_REASON::LEVEL_CHANGED, false);
	}

	target.m_Players.swap(players);
	target.m_PlayerIdBySessionId.swap(sessionPlayers);
	target.m_PlayerIdByEntityId.swap(entityPlayers);
	target.m_Sessions.swap(sessions);
	target.m_PartyIdByPlayerId.swap(playerParties);
	target.m_PartyMembersByPartyId.swap(parties);
	target.m_ColosseumMercenaries.swap(mercenaries);
	target.m_iColosseumMatchId = matchId;
	target.m_ColosseumTeamPartyIds = partyIds;
	target.m_ColosseumSessions.swap(expectedSessions);
	target.m_eColosseumPhase = COLOSSEUM_MATCH_PHASE::LOADING;
	target.m_iColosseumPhaseStart = target.m_iServerTick;
	target.m_iColosseumPhaseEnd = target.m_iServerTick + 3600u;

	for (const auto& entry : entries)
	{
		++target.m_ColosseumInitialHumans[entry.Player.iColosseumTeam];
	}

	target.m_iNextPlayerId += static_cast<PLAYER_ID>(target.m_Players.size());
	target.m_iNextNetEntityId += static_cast<NET_ENTITY_ID>(target.m_Players.size());
	target.m_iNextPartyId += 2u;

	for (const auto& entry : entries)
	{
		entry.pSession->Bind_PlayerId(entry.Player.iPlayerId);
	}

	outbound.Commit();
	status = "Colosseum match committed for " + std::to_string(orderedSeats.size()) + " human players";

	return true;
}

// 호출 · CRoom_Manager::Advance_ColosseumPreparation(Room_Manager_Transfers.cpp), CRoom_Manager::Handle_WorldTransfers(Room_Manager_Transfers.cpp)
void CGameRoom::Notify_ColosseumTransferResult(bool committed)
{
	m_bColosseumTransferPending = false;
	m_iColosseumRetryTick = committed ? 0u : m_iServerTick + 30u;

	if (committed)
	{
		m_iColosseumQueueDeadline = m_ColosseumQueue.empty() ? 0u : m_iServerTick + 300u;
	}

	for (const auto& entry : m_ColosseumQueue)
	{
		Send_ColosseumQueueState(entry.iSessionId, COLOSSEUM_QUEUE_STATE::WAITING);
	}
}

// 호출 · CRoom_Manager::Retire_QuiescentColosseumMatches(Room_Manager_Transfers.cpp)
bool CGameRoom::Try_SealColosseumForRetirement()
{
	// 판단 1. 실제 매치 번호를 가진 콜로세움 방만 경기 종료 후 회수할 수 있다. 일반 공유 방을 같은 빈 방으로 간주하지 않는다.
	if (m_iColosseumMatchId == 0u || m_eWorldId != WORLD_ID::COLOSSEUM)
	{
		return false;
	}

	scoped_lock lock{m_CommandMutex};

	if (!m_acceptsCommands)
	{
		return true;
	}

	if (!m_InboundCommands.empty() || !m_CleanupCommands.empty() || !m_QueuedCleanupSessionIds.empty() ||
		!m_PendingWorldTransfers.empty() || !m_Sessions.empty() || !m_PlayerIdBySessionId.empty() ||
		Count_HumanPlayers() != 0u)
	{
		return false;
	}

	m_acceptsCommands = false;

	return true;
}

// 이전 명령이 경기 단계를 바꿀 수 있어, 큐에서 꺼낸 각 명령의 dispatch 직전에 현재 phase를 확인한다.
// 호출 · CGameRoom::Drain_TickCommands(GameRoom.cpp)
bool CGameRoom::Is_ColosseumCommandAllowed(const ROOM_COMMAND_TYPE type) const
{
	if (!m_iColosseumMatchId || m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::PLAYING)
	{
		return true;
	}

	switch (type)
	{
	case ROOM_COMMAND_TYPE::REGISTER_SESSION:
	case ROOM_COMMAND_TYPE::ENTER_WORLD:
	case ROOM_COMMAND_TYPE::COLOSSEUM_LOAD_READY:
	case ROOM_COMMAND_TYPE::COLOSSEUM_RETURN:
	case ROOM_COMMAND_TYPE::ROOM_PING:
	case ROOM_COMMAND_TYPE::CHAT:
	case ROOM_COMMAND_TYPE::CAPTURE_CHARACTER:
		return true;
	case ROOM_COMMAND_TYPE::MOVE:
	case ROOM_COMMAND_TYPE::COLOSSEUM_RECRUIT:
		return m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::RECRUITING;
	case ROOM_COMMAND_TYPE::INTERACT_TRIGGER:
	case ROOM_COMMAND_TYPE::USE_SQUAREHOLE:
		return m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::FINISHED;
	default:
		return false;
	}
}

pair<float, float> CGameRoom::Score_ColosseumPosition(
	const uint32_t playerId,
	COLOSSEUM_MERCENARY_RUNTIME& runtime,
	SERVER_PLAYER& merc,
	const SERVER_PLAYER*& enemy,
	float& preferredRange,
	bool& escape,
	bool& retreat,
	float& speed,
	const SERVER_NAV_POINT& point)
{
	const float distance = std::hypot(point.x - merc.fPositionX, point.z - merc.fPositionZ);
	const float travel = distance / (std::max)(speed, 1.f);
	const float endRisk = runtime.Threats.At(point.x, point.y, point.z, runtime.fSenseElapsed + travel).risk;
	const float pathRisk = runtime.Threats.Along(
		merc.fPositionX,
		merc.fPositionY,
		merc.fPositionZ,
		point.x,
		point.y,
		point.z,
		travel,
		runtime.fSenseElapsed);
	float score = endRisk * 10.f + pathRisk * 4.f;
	float closestEnemy = 100.f, closestAlly = 100.f;

	for (const auto& [id, other] : m_Players)
	{
		// 판단 1. 내 위치 점수에는 이번 경기에서 실제로 위협이 될 다른 참가자만 넣는다. 본인·비참가자·다른 경기의 플레이어는 제외한다.
		if (id == playerId || !other.bColosseumParticipant || other.iColosseumMatchId != m_iColosseumMatchId ||
			!other.iCurrentHp)
		{
			continue;
		}

		const float gap = std::hypot(point.x - other.fPositionX, point.z - other.fPositionZ);

		if (other.iColosseumTeam == merc.iColosseumTeam)
		{
			closestAlly = (std::min)(closestAlly, gap);
		}
		else
		{
			closestEnemy = (std::min)(closestEnemy, gap);
		}

		if (gap < 1.4f)
		{
			score += (1.4f - gap) * 2.f;
		}
	}

	if (retreat)
	{
		score -= (std::min)(closestEnemy, 8.f) * .8f;
	}
	else if (enemy)
	{
		score += std::abs(std::hypot(point.x - enemy->fPositionX, point.z - enemy->fPositionZ) - preferredRange) *
				 (escape ? .08f : .4f);
	}

	if (retreat && closestAlly < 100.f)
	{
		score += (std::max)(0.f, closestAlly - 4.f) * .12f;
	}

	if (merc.hasMoveGoal && std::hypot(point.x - merc.fMoveGoalX, point.z - merc.fMoveGoalZ) < .6f)
	{
		score -= .35f;
	}

	return pair{score, endRisk};
}

bool CGameRoom::Is_EligibleEnemy(SERVER_PLAYER& merc, const SERVER_PLAYER& other)
{
	return other.bColosseumParticipant && other.iColosseumMatchId == m_iColosseumMatchId && other.iColosseumTeam < 2u &&
		   other.iColosseumTeam != merc.iColosseumTeam && other.iCurrentHp && other.isCombatReady &&
		   std::abs(other.fPositionY - merc.fPositionY) < 3.f;
}

bool CGameRoom::Is_AltVReady(COLOSSEUM_MERCENARY_RUNTIME& runtime, const PLAYER_SKILL_DEFINITION& skill)
{
	return skill.strInputSlot != "ALT_V" || !runtime.iLastAltVAdmissionTick ||
		   m_iServerTick - *runtime.iLastAltVAdmissionTick >= MERCENARY_ALT_V_INTERVAL_TICKS;
}

bool CGameRoom::Try_ColosseumSkill(
	COLOSSEUM_MERCENARY_RUNTIME& runtime, SERVER_PLAYER& merc, const PLAYER_SKILL_DEFINITION& skill, float x, float z)
{
	// 판단 1. 용병도 ALT_V의 전용 간격과 다음 틱의 기술 자원을 모두 만족해야 시도할 수 있다. 여기서 거절하면 명령 번호도 아직 소비하지 않는다.
	if (!Is_AltVReady(runtime, skill) || !SkillResourcesReady(merc, skill, m_iServerTick + 1u))
	{
		return false;
	}

	C2S_USE_SKILL command;
	command.iClientSequence = ++runtime.iSequence;
	command.iSkillId = skill.iSkillId;
	command.eTargetIntent = skill.eTargetIntent;
	command.fAimX = x;
	command.fAimZ = z;

	// 판단 2. 실행을 호출한 뒤에는 증가한 명령 번호를 되돌리지 않는다. 같은 기술이 실제 SKILL 상태가 되었고 대기 명령이 없어야 최근 선택 이력을 갱신한다.
	if (!Execute_PlayerSkill(merc, command) || merc.eAction != PLAYER_ACTION_STATE::SKILL ||
		merc.iCurrentSkillId != skill.iSkillId || merc.PendingCommand.eKind != PLAYER_PENDING_COMMAND_KIND::NONE)
	{
		return false;
	}

	// 실제로 동작이 승인된 뒤에만 판단 이력을 갱신한다. 대기 중인 COMBO 명령은 반영하지 않는다.
	if (skill.strInputSlot == "ALT_V")
	{
		runtime.iLastAltVAdmissionTick = m_iServerTick;
	}
	else if (!Is_DodgeSkill(skill) && skill.eSkillKind != PLAYER_SKILL_KIND::STANDUP)
	{
		runtime.iLastSkillId = skill.iSkillId;
		runtime.RecentSkills[runtime.iRecentSkillCursor++ % runtime.RecentSkills.size()] = skill.iSkillId;
	}

	return true;
}

bool CGameRoom::Move_ColosseumMercenary(
	COLOSSEUM_MERCENARY_RUNTIME& runtime, SERVER_PLAYER& merc, const SERVER_NAV_POINT& point)
{
	if (merc.eAction != PLAYER_ACTION_STATE::NONE && !Is_MoveCancellableAction(merc))
	{
		return false;
	}

	if (merc.hasMoveGoal && std::hypot(merc.fMoveGoalX - point.x, merc.fMoveGoalZ - point.z) < .05f)
	{
		return true;
	}

	C2S_MOVE move;
	move.iClientSequence = ++runtime.iSequence;
	move.fGoalX = point.x;
	move.fGoalZ = point.z;
	Execute_PlayerMove(merc, move);

	return merc.hasMoveGoal && merc.PendingCommand.eKind == PLAYER_PENDING_COMMAND_KIND::NONE &&
		   std::hypot(merc.fMoveGoalX - point.x, merc.fMoveGoalZ - point.z) < .05f;
}

bool CGameRoom::Choose_ColosseumPosition(
	const uint32_t playerId,
	COLOSSEUM_MERCENARY_RUNTIME& runtime,
	SERVER_PLAYER& merc,
	const float risk,
	const SERVER_PLAYER*& enemy,
	float& preferredRange,
	bool escape,
	bool retreat,
	float radius,
	float speed,
	SERVER_NAV_POINT& out)
{
	bool found = false;
	float bestScore = (numeric_limits<float>::max)();

	const float stay = Score_ColosseumPosition(
						   playerId,
						   runtime,
						   merc,
						   enemy,
						   preferredRange,
						   escape,
						   retreat,
						   speed,
						   {merc.fPositionX, merc.fPositionY, merc.fPositionZ})
						   .first;

	for (unsigned i = 0u; i < 25u; ++i)
	{
		if (i == 24u && !merc.hasMoveGoal)
		{
			continue;
		}

		const float angle = float(i % 12u) * PI / 6.f;
		const float length = i < 12u ? radius : radius * .5f;
		const float x = i == 24u ? merc.fMoveGoalX : merc.fPositionX + std::sin(angle) * length;
		const float z = i == 24u ? merc.fMoveGoalZ : merc.fPositionZ + std::cos(angle) * length;
		SERVER_NAV_POINT point;

		if (!Find_GuideLanding(merc, x, merc.fPositionY, z, point) ||
			!m_ServerNavigation.Has_LineOfSight(merc.fPositionX, merc.fPositionZ, point.x, point.z, merc.fPositionY))
		{
			continue;
		}

		const auto [score, endRisk] =
			Score_ColosseumPosition(playerId, runtime, merc, enemy, preferredRange, escape, retreat, speed, point);

		if (escape && endRisk >= risk)
		{
			continue;
		}

		if (score >= bestScore || (!escape && score >= stay - .15f))
		{
			continue;
		}

		// 판단 1. 현재 피격 범위를 벗어나며 경계를 통과할 수 있다. 도착점이 안전하더라도
		// 중간에 다른 위험 구역을 지나는 경로에는 우선권을 주지 않는다.
		if (escape && score > stay + 1.f)
		{
			continue;
		}

		out = point;
		bestScore = score;
		found = true;
	}

	return found;
}

bool CGameRoom::Choose_ColosseumDodge(
	float& seconds,
	const uint32_t playerId,
	COLOSSEUM_MERCENARY_RUNTIME& runtime,
	SERVER_PLAYER& merc,
	const float risk,
	const SERVER_PLAYER*& enemy,
	float& preferredRange,
	const PLAYER_SKILL_DEFINITION& skill,
	SERVER_NAV_POINT& aim,
	bool& releaseHold)
{
	DODGE_MOTION motion;

	if (!Read_DodgeMotion(skill, seconds, motion))
	{
		return false;
	}

	bool found = false;
	float bestScore = (numeric_limits<float>::max)();
	const float stayRisk = runtime.Threats.Along(
		merc.fPositionX,
		merc.fPositionY,
		merc.fPositionZ,
		merc.fPositionX,
		merc.fPositionY,
		merc.fPositionZ,
		.65f,
		runtime.fSenseElapsed);

	for (unsigned direction = 0u; direction < 12u; ++direction)
	{
		const float angle = float(direction) * PI / 6.f;
		const float forwardX = std::sin(angle), forwardZ = std::cos(angle);
		SERVER_PLAYER pose;
		pose.iMarioStage = merc.iMarioStage;
		pose.fPositionX = merc.fPositionX;
		pose.fPositionY = merc.fPositionY;
		pose.fPositionZ = merc.fPositionZ;
		bool valid = true;
		float pathRisk = 0.f;

		for (size_t step = 1u; step < motion.count; ++step)
		{
			const auto& previous = motion.points[step - 1u];
			const auto& current = motion.points[step];
			const float deltaForward = current.forward - previous.forward;
			const float deltaLateral = current.lateral - previous.lateral;
			SERVER_NAV_POINT next{
				pose.fPositionX + forwardX * deltaForward + forwardZ * deltaLateral,
				pose.fPositionY,
				pose.fPositionZ + forwardZ * deltaForward - forwardX * deltaLateral};

			if (deltaForward != 0.f || deltaLateral != 0.f)
			{
				bool clamped = false;

				if (m_ServerNavigation.Is_Loaded())
				{
					CPlayerSkillSystem::Clamp_StepToWalkable(
						m_ServerNavigation,
						pose.fPositionX,
						pose.fPositionZ,
						next.x,
						next.z,
						next,
						clamped,
						pose.fPositionY);
				}

				// 판단 1. 벽에 막히거나 몸체를 스치면서 달라질 착지점을 임의로
				// 추정하지 않도록 변경된 경로를 후보에서 제외한다.
				if (clamped)
				{
					valid = false;
					break;
				}

				float x = next.x, y = next.y, z = next.z;
				bool blocked = false;

				if (!m_ServerCollisionSystem.Resolve_PlayerMove(pose, next.x, next.y, next.z, x, y, z, blocked) ||
					blocked || std::abs(x - next.x) > .001f || std::abs(y - next.y) > .001f ||
					std::abs(z - next.z) > .001f)
				{
					valid = false;
					break;
				}
			}

			pathRisk = (std::max)(pathRisk,
								  runtime.Threats.Along(
									  pose.fPositionX,
									  pose.fPositionY,
									  pose.fPositionZ,
									  next.x,
									  next.y,
									  next.z,
									  current.time - previous.time,
									  runtime.fSenseElapsed + previous.time,
									  0.f));
			pose.fPositionX = next.x;
			pose.fPositionY = next.y;
			pose.fPositionZ = next.z;
		}

		if (!valid || std::hypot(pose.fPositionX - merc.fPositionX, pose.fPositionZ - merc.fPositionZ) < .25f)
		{
			continue;
		}

		const float endRisk = runtime.Threats
								  .At(pose.fPositionX,
									  pose.fPositionY,
									  pose.fPositionZ,
									  runtime.fSenseElapsed + motion.points[motion.count - 1u].time)
								  .risk;

		if (risk > 0.f && (endRisk >= risk || pathRisk > stayRisk))
		{
			continue;
		}

		float score = endRisk * 10.f + pathRisk * 4.f;

		if (enemy)
		{
			score += std::abs(
						 std::hypot(pose.fPositionX - enemy->fPositionX, pose.fPositionZ - enemy->fPositionZ) -
						 preferredRange) *
					 .08f;
		}

		for (const auto& [id, other] : m_Players)
		{
			if (id == playerId || !other.bColosseumParticipant || other.iColosseumMatchId != m_iColosseumMatchId ||
				!other.iCurrentHp)
			{
				continue;
			}

			const float gap = std::hypot(pose.fPositionX - other.fPositionX, pose.fPositionZ - other.fPositionZ);

			if (gap < 1.4f)
			{
				score += (1.4f - gap) * 2.f;
			}
		}

		if (score >= bestScore)
		{
			continue;
		}

		// 조준점은 방향만 결정한다. 실제 이동은 조준 거리에
		// 제한되지 않으므로 예상 착지점은 별도로 계산한다.
		aim = {merc.fPositionX + forwardX, merc.fPositionY, merc.fPositionZ + forwardZ};
		releaseHold = motion.releaseHold;
		bestScore = score;
		found = true;
	}

	return found;
}

// 호출 · CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_Colosseum(float seconds)
{
	if (m_eWorldId == WORLD_ID::BERN)
	{
		if (!m_bColosseumTransferPending &&
			(m_iColosseumRetryTick == 0u || static_cast<int32_t>(m_iServerTick - m_iColosseumRetryTick) >= 0))
		{
			Try_FormColosseumMatch();
		}

		return;
	}

	if (m_eWorldId != WORLD_ID::COLOSSEUM || m_iColosseumMatchId == 0u)
	{
		return;
	}

	if (m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::RECRUITING || m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::LOADING)
	{
		// 입장 준비 중에는 처음 승인된 인간 참가자가 남아 있어야 한다. 처음부터 용병만 있던 팀도 허용한다.
		array<unsigned, 2> humans{};

		for (const auto& [id, player] : m_Players)
		{
			if (player.Is_Human() && player.iColosseumTeam < humans.size())
			{
				++humans[player.iColosseumTeam];
			}
		}

		if (humans[0] >= m_ColosseumInitialHumans[0] && humans[1] >= m_ColosseumInitialHumans[1])
		{
			return;
		}

		m_eColosseumPhase = COLOSSEUM_MATCH_PHASE::FINISHED;
		m_iColosseumPhaseStart = m_iServerTick;
		m_iColosseumPhaseEnd = 0u;
		m_iColosseumWinnerTeam = COLOSSEUM_NO_TEAM;

		for (auto& [id, player] : m_Players)
		{
			player.isCombatReady = player.bColosseumCombatActive = false;
			player.hasMoveGoal = false;
			player.MovePath.clear();
			player.PendingCommand.Clear();
		}

		++m_iColosseumRevision;
		Broadcast_ColosseumState();
		return;
	}

	if (m_eColosseumPhase != COLOSSEUM_MATCH_PHASE::ACTIVE)
	{
		return;
	}

	for (auto& [playerId, runtime] : m_ColosseumMercenaries)
	{
		auto actor = m_Players.find(playerId);

		if (actor == m_Players.end())
		{
			continue;
		}

		auto& merc = actor->second;

		if (!merc.bColosseumParticipant || merc.iColosseumMatchId != m_iColosseumMatchId)
		{
			continue;
		}

		// 판단 1. 죽은 용병은 이전 표적과 전술을 버리고 대기로 돌아간다. 부활 뒤에 사망 전의 위험도나 상대 ID를 이어 쓰지 않는다.
		if (!merc.iCurrentHp)
		{
			runtime.iTargetEntityId = INVALID_NET_ENTITY_ID;
			runtime.eTactic = COLOSSEUM_TACTIC::WAIT;
			runtime.iObservedHp = 0u;
			runtime.iNextAttackTick = runtime.iNextEvadeTick = 0u;
			runtime.fSenseElapsed = 1.f;
			runtime.fThreatAgeSeconds = 0.f;
			runtime.pReason = "Waiting for the server respawn";
			continue;
		}

		if (!runtime.iRandomState)
		{
			runtime.iRandomState = m_iColosseumMatchId ^ (uint64_t(merc.iNetEntityId) * 0x9e3779b97f4a7c15ULL);
		}

		if (runtime.iObservedHp && merc.iCurrentHp < runtime.iObservedHp)
		{
			runtime.iLastDamageTick = m_iServerTick;
		}

		runtime.iObservedHp = merc.iCurrentHp;
		runtime.fThinkElapsed += seconds;
		runtime.fSenseElapsed += seconds;

		const bool thinking = runtime.fThinkElapsed >= runtime.fDecisionInterval || runtime.AvailableSkills.empty();

		if (thinking)
		{
			runtime.fThinkElapsed = 0.f;
			runtime.fDecisionInterval = .16f + RandomUnit(runtime.iRandomState) * .12f;
			BuildAvailableMercenarySkills(m_GameplayCatalog.Active(), merc, runtime.AvailableSkills);
		}

		// 주변 관측은 10Hz로 갱신한다. 이동하는 판정 도형은 캐시에서
		// 매 고정 틱 샘플링하되 전술 난수 추첨은 전술 시계에서만 실행한다.
		if (runtime.fSenseElapsed >= .1f || thinking)
		{
			runtime.Threats.Observe(
				merc,
				m_Players,
				m_CombatObjectRuntime.Get_LiveObjects(),
				m_GameplayCatalog.Active(),
				m_iServerTick);
			runtime.fSenseElapsed = 0.f;
		}

		const auto immediate =
			runtime.Threats.At(merc.fPositionX, merc.fPositionY, merc.fPositionZ, runtime.fSenseElapsed);
		const auto approaching =
			runtime.Threats.At(merc.fPositionX, merc.fPositionY, merc.fPositionZ, runtime.fSenseElapsed + .3f);
		const float risk = (std::max)((std::max)(immediate.risk, approaching.risk),
									  runtime.Threats.Along(
										  merc.fPositionX,
										  merc.fPositionY,
										  merc.fPositionZ,
										  merc.fPositionX,
										  merc.fPositionY,
										  merc.fPositionZ,
										  .65f,
										  runtime.fSenseElapsed));

		runtime.fThreatAgeSeconds = risk > 0.f ? runtime.fThreatAgeSeconds + seconds : 0.f;

		const SERVER_PLAYER* enemy = nullptr;

		for (const auto& [id, other] : m_Players)
		{
			if (other.iNetEntityId == runtime.iTargetEntityId && Is_EligibleEnemy(merc, other))
			{
				enemy = &other;
			}
		}

		if (thinking || !enemy)
		{
			const SERVER_PLAYER* best = enemy;
			float bestScore = -1.f, retainedScore = -1.f;

			for (const auto& [id, other] : m_Players)
			{
				if (!Is_EligibleEnemy(merc, other))
				{
					continue;
				}

				const float distance =
					std::hypot(other.fPositionX - merc.fPositionX, other.fPositionZ - merc.fPositionZ);
				float score = 6.f / (2.f + distance) + (1.f - HealthFraction(other)) * 1.5f;

				if (other.Has_TimeStop(m_iServerTick) || !DeadlineReached(m_iServerTick, other.iInvulnerableEndTick))
				{
					score *= .15f;
				}

				if (other.eAction == PLAYER_ACTION_STATE::KNOCKDOWN)
				{
					score += .7f;
				}

				for (const auto& [allyId, ally] : m_Players)
				{
					if (!ally.bColosseumParticipant || ally.iColosseumMatchId != m_iColosseumMatchId ||
						ally.iColosseumTeam != merc.iColosseumTeam || !ally.iCurrentHp || allyId == playerId)
					{
						continue;
					}

					// 공격이 집중된 아군을 돕고 팀이 현재 노리는 대상에 소폭 가중치를 더한다.
					if (HealthFraction(ally) < .45f &&
						std::hypot(other.fPositionX - ally.fPositionX, other.fPositionZ - ally.fPositionZ) < 4.f)
					{
						score += .6f;
					}

					const auto allyBrain = m_ColosseumMercenaries.find(allyId);

					if (allyBrain != m_ColosseumMercenaries.end() &&
						allyBrain->second.iTargetEntityId == other.iNetEntityId)
					{
						score += .15f;
					}
				}

				if (m_ServerNavigation.Is_Loaded() && !m_ServerNavigation.Has_LineOfSight(
														  merc.fPositionX,
														  merc.fPositionZ,
														  other.fPositionX,
														  other.fPositionZ,
														  merc.fPositionY))
				{
					score *= .5f;
				}

				if (&other == enemy)
				{
					retainedScore = score;
				}

				if (score > bestScore)
				{
					best = &other;
					bestScore = score;
				}
			}

			if (enemy && best != enemy &&
				(bestScore < retainedScore * 1.25f ||
				 (m_iServerTick - runtime.iTargetSelectedTick < 30u && bestScore < retainedScore * 1.7f)))
			{
				best = enemy;
			}

			if (best != enemy || !enemy)
			{
				runtime.iTargetEntityId = best ? best->iNetEntityId : INVALID_NET_ENTITY_ID;
				runtime.iTargetSelectedTick = m_iServerTick;
			}

			enemy = best;
		}

		if (merc.bPatternBound || merc.fKnockbackRemainingSeconds > 0.f || merc.TriggerMove.isActive ||
			merc.Has_TimeStop(m_iServerTick) || merc.eAction == PLAYER_ACTION_STATE::DEAD ||
			merc.eAction == PLAYER_ACTION_STATE::FALLING)
		{
			runtime.pReason = "Waiting for crowd control to end";
			continue;
		}

		const float hp = HealthFraction(merc);
		unsigned nearbyEnemies = 0u, nearbyAllies = 0u;

		for (const auto& [id, other] : m_Players)
		{
			if (id == playerId || !other.bColosseumParticipant || other.iColosseumMatchId != m_iColosseumMatchId ||
				!other.iCurrentHp)
			{
				continue;
			}

			if (std::hypot(other.fPositionX - merc.fPositionX, other.fPositionZ - merc.fPositionZ) > 6.f)
			{
				continue;
			}

			if (other.iColosseumTeam == merc.iColosseumTeam)
			{
				++nearbyAllies;
			}
			else
			{
				++nearbyEnemies;
			}
		}

		const float nearest =
			enemy ? std::hypot(enemy->fPositionX - merc.fPositionX, enemy->fPositionZ - merc.fPositionZ) : 0.f;

		// 선호 교전 거리는 지금 사용할 수 있는 공격의 사거리에서 구한다.
		float preferredRange = 2.f, reachSum = 0.f;
		unsigned reachCount = 0u;

		for (const auto id : runtime.AvailableSkills)
		{
			if (const auto* skill = m_GameplayCatalog.Find_Skill(id);
				skill && skill->strInputSlot != "ALT_V" && !Is_DodgeSkill(*skill) &&
				skill->eSkillKind != PLAYER_SKILL_KIND::STANDUP &&
				SkillResourcesReady(merc, *skill, m_iServerTick + 1u))
			{
				reachSum += std::clamp(SkillReach(*skill) * .65f, 1.5f, 7.f);
				++reachCount;
			}
		}

		if (reachCount)
		{
			preferredRange = reachSum / reachCount;
		}

		// 판단 2. 쓰러진 용병은 일반 전투 행동 대신 사용 가능한 기상 기술을 찾는다. 일어설 수 있는 상태에서만 다음 전술로 넘어간다.
		if (merc.eAction == PLAYER_ACTION_STATE::KNOCKDOWN)
		{
			// 판단 2-1. 기상 선택도 매 프레임 새로 내리지 않는다. 용병의 판단 틱이 왔을 때 사용할 수 있는 기상 기술과 목표 방향을 고른다.
			if (thinking)
			{
				for (const auto id : runtime.AvailableSkills)
				{
					// 판단 2-1-1. 기상으로 분류된 기술이면 현재 위치에서 벗어날 방향을 고른 뒤 시도한다. 단순 공격 기술을 기상 동작으로 승인하지 않는다.
					if (const auto* skill = m_GameplayCatalog.Find_Skill(id);
						skill && skill->eSkillKind == PLAYER_SKILL_KIND::STANDUP)
					{
						SERVER_NAV_POINT goal{merc.fPositionX, merc.fPositionY, merc.fPositionZ};
						bool releaseHold = false;
						(void)Choose_ColosseumDodge(
							seconds,
							playerId,
							runtime,
							merc,
							risk,
							enemy,
							preferredRange,
							*skill,
							goal,
							releaseHold);

						if (Try_ColosseumSkill(runtime, merc, *skill, goal.x, goal.z))
						{
							runtime.eTactic = COLOSSEUM_TACTIC::RECOVER;
							runtime.pReason = "Stand-up toward a safer position";
							break;
						}
					}
				}
			}

			continue;
		}

		const auto* running =
			merc.eAction == PLAYER_ACTION_STATE::SKILL ? m_GameplayCatalog.Find_Skill(merc.iCurrentSkillId) : nullptr;

		if (risk > 0.f && runtime.fThreatAgeSeconds >= .065f && DeadlineReached(m_iServerTick, runtime.iNextEvadeTick))
		{
			bool escaped = false;

			// COMBO 실행기는 취소 허용 여부를 확인하기 전에 다른 스킬을 버퍼에
			// 넣는다. 대기열에 들어간 SPACE는 아직 회피가 발동한 상태가 아니다.
			if (!running || running->eSkillKind != PLAYER_SKILL_KIND::COMBO)
			{
				for (const auto id : runtime.AvailableSkills)
				{
					// 판단 3. 회피 후보는 회피 기술인 동시에 다음 틱의 자원 조건을 만족해야 한다. 그 뒤에만 위험을 벗어날 위치와 홀드 해제 여부를 계산한다.
					if (const auto* skill = m_GameplayCatalog.Find_Skill(id);
						skill && Is_DodgeSkill(*skill) && SkillResourcesReady(merc, *skill, m_iServerTick + 1u))
					{
						SERVER_NAV_POINT aim;
						bool releaseHold = false;

						// 판단 3-1. 회피 위치 선택과 기술 사용이 모두 성공한 뒤에만 추가 해제 명령을 보낸다. 기술이 시작되지 않았을 때 불필요한 해제 번호를 소비하지 않는다.
						if (Choose_ColosseumDodge(
								seconds,
								playerId,
								runtime,
								merc,
								risk,
								enemy,
								preferredRange,
								*skill,
								aim,
								releaseHold) &&
							Try_ColosseumSkill(runtime, merc, *skill, aim.x, aim.z))
						{
							if (releaseHold)
							{
								C2S_RELEASE_SKILL release;
								release.iClientSequence = ++runtime.iSequence;
								release.iSkillId = skill->iSkillId;
								m_PlayerSkillSystem.Release(merc, release, m_GameplayCatalog);
							}

							escaped = true;
							runtime.pReason = "Dodge admitted along its authored motion route";
							break;
						}
					}
				}
			}

			// 판단 4. 회피 기술로 벗어나지 못한 경우에는 이동으로 도달 가능한 안전 위치를 찾는다. 이미 회피한 틱에 별도 도주 명령을 겹치지 않는다.
			if (!escaped)
			{
				SERVER_NAV_POINT safe;

				if (Choose_ColosseumPosition(
						playerId,
						runtime,
						merc,
						risk,
						enemy,
						preferredRange,
						true,
						false,
						3.f,
						merc.fMoveSpeed,
						safe) &&
					Move_ColosseumMercenary(runtime, merc, safe))
				{
					escaped = true;
					runtime.pReason = "Walking out of a predicted attack";
				}
			}

			runtime.iNextEvadeTick = m_iServerTick + (escaped ? 6u : 3u);

			if (escaped)
			{
				runtime.eTactic = COLOSSEUM_TACTIC::EVADE;
				runtime.iTacticUntilTick = m_iServerTick + 9u;
				continue;
			}
		}

		// 판단 5. 전술을 새로 결정하지 않는 동안에도 단계별 입력은 원래 고정 틱 시각에 제출한다.
		if (running && running->eSkillKind == PLAYER_SKILL_KIND::COMBO && enemy && !merc.hasBufferedComboInput &&
			merc.iComboStage > 0u && merc.iComboStage < running->ComboStages.size())
		{
			const auto& stage = running->ComboStages[merc.iComboStage - 1u];
			const float nowMs = merc.fActionElapsedSeconds * 1000.f;

			// 판단 5-1. 실행 중인 콤보가 정한 입력 창 안에서만 후속 사용 명령을 만든다. 아직 안 열린 창이나 닫힌 단계에서 연계 번호를 소비하지 않는다.
			if (stage.iInputCloseMs && nowMs >= stage.iInputOpenMs && nowMs <= stage.iInputCloseMs)
			{
				C2S_USE_SKILL continuation;
				continuation.iClientSequence = ++runtime.iSequence;
				continuation.iSkillId = running->iSkillId;
				continuation.eTargetIntent = running->eTargetIntent;
				continuation.fAimX = enemy->fPositionX;
				continuation.fAimZ = enemy->fPositionZ;
				(void)Execute_PlayerSkill(merc, continuation);

				if (merc.hasBufferedComboInput)
				{
					runtime.pReason = "Buffered the current skill continuation";
				}
			}
		}

		if (running && running->eSkillKind == PLAYER_SKILL_KIND::HOLD && !merc.hasReleasedHold &&
			merc.fActionElapsedSeconds >= (risk > 0.f ? .25f : 1.f))
		{
			C2S_RELEASE_SKILL release;
			release.iClientSequence = ++runtime.iSequence;
			release.iSkillId = running->iSkillId;
			m_PlayerSkillSystem.Release(merc, release, m_GameplayCatalog);
		}

		if (!thinking)
		{
			continue;
		}

		if (!enemy)
		{
			runtime.eTactic = COLOSSEUM_TACTIC::WAIT;
			runtime.pReason = "No living opponent in this match";
			continue;
		}

		if (runtime.eTactic == COLOSSEUM_TACTIC::EVADE && !DeadlineReached(m_iServerTick, runtime.iTacticUntilTick))
		{
			continue;
		}

		const bool hurtRecently = runtime.iLastDamageTick && m_iServerTick - runtime.iLastDamageTick < 45u;

		if (runtime.eTactic == COLOSSEUM_TACTIC::RETREAT && DeadlineReached(m_iServerTick, runtime.iTacticUntilTick))
		{
			// PvP에서는 물러나도 체력이 저절로 전부 회복되지 않는다. 거리를 확보한 뒤 다시 교전한다.
			runtime.eTactic = COLOSSEUM_TACTIC::ENGAGE;
			runtime.iRetreatAllowedTick = m_iServerTick + 60u;
		}
		else if (
			runtime.eTactic != COLOSSEUM_TACTIC::RETREAT &&
			DeadlineReached(m_iServerTick, runtime.iRetreatAllowedTick) &&
			((hp < .3f && (nearbyEnemies || hurtRecently)) || (hp < .55f && nearbyEnemies > nearbyAllies + 1u)))
		{
			runtime.eTactic = COLOSSEUM_TACTIC::RETREAT;
			runtime.iTacticUntilTick = m_iServerTick + 45u;
		}

		// 판단 6. 후퇴 전술은 상대를 향한 공격 지점 대신 안전한 목표 위치를 찾는다. 목표를 구하지 못한 경우에도 임의의 월드 좌표로 걷지 않는다.
		if (runtime.eTactic == COLOSSEUM_TACTIC::RETREAT)
		{
			SERVER_NAV_POINT safe;

			if (Choose_ColosseumPosition(
					playerId,
					runtime,
					merc,
					risk,
					enemy,
					preferredRange,
					false,
					true,
					4.f,
					merc.fMoveSpeed,
					safe) &&
				Move_ColosseumMercenary(runtime, merc, safe))
			{
				runtime.pReason = "Regrouping away from pressure before re-engaging";
				continue;
			}
		}

		if (merc.eAction != PLAYER_ACTION_STATE::NONE)
		{
			runtime.pReason = "Preserving the admitted skill and its native input windows";
			continue;
		}

		if (risk > 0.f)
		{
			runtime.pReason = "Threat remains; withholding a new attack commitment";
			continue;
		}

		if (!DeadlineReached(m_iServerTick, runtime.iNextAttackTick))
		{
			continue;
		}

		// 가이드가 선택을 비교하는 동안 스킬 정의의 차용 포인터와 가중치·조준 위치를 한 후보로 묶는다.
		struct CHOICE
		{
			const PLAYER_SKILL_DEFINITION* skill;
			float weight, x, z;
		};

		vector<CHOICE> choices;
		const PLAYER_SKILL_DEFINITION* awakening = nullptr;

		for (const auto id : runtime.AvailableSkills)
		{
			const auto* skill = m_GameplayCatalog.Find_Skill(id);

			if (!skill || Is_DodgeSkill(*skill) || skill->eSkillKind == PLAYER_SKILL_KIND::STANDUP ||
				!SkillResourcesReady(merc, *skill, m_iServerTick + 1u) || nearest > SkillReach(*skill))
			{
				continue;
			}

			if (skill->strInputSlot == "ALT_V")
			{
				if (Is_AltVReady(runtime, *skill))
				{
					awakening = skill;
				}

				continue;
			}

			float weight = skill->strInputSlot == "LMB" ? .45f : 1.f;
			const float castSeconds = (std::max)(.15f, skill->iActionDurationMs * .001f);
			weight *= 1.f / (1.f + castSeconds * static_cast<float>(nearbyEnemies) * .25f);

			if (enemy->eAction == PLAYER_ACTION_STATE::KNOCKDOWN)
			{
				weight *= 1.f + (std::min)(castSeconds, 2.f);
			}

			if (HealthFraction(*enemy) < .3f)
			{
				weight *= 1.f + 1.f / castSeconds;
			}

			if (skill->eSetsStance != PLAYER_STANCE_ID::NONE)
			{
				weight *= reachCount <= 2u ? 2.f : .35f;
			}

			// 판단 7. 기술에 버프 정의가 있으면 대상 정책을 보며 자신·아군에게 줄 효과를 전투 선택에 반영한다. 적에게 주는 효과를 자기 강화로 계산하지 않는다.
			if (const auto* buffs = m_GameplayCatalog.Active().Find_SkillBuffs(id))
			{
				for (const auto& buff : *buffs)
				{
					if (buff.eTarget != CGameplayCatalog::SKILL_BUFF_TARGET::ENEMY)
					{
						const bool active =
							(std::ranges::find(
								 merc.ActiveBuffs,
								 buff.iBuffId,
								 &LostArk::Shared::ACTIVE_BUFF::iBuffId) != merc.ActiveBuffs.end());

						weight *= active ? .25f : (buff.iShieldPercentOfMaxHp && hp < .6f ? 2.5f : 1.2f);
					}
				}
			}

			if (!DeadlineReached(m_iServerTick, enemy->iInvulnerableEndTick) || enemy->Has_TimeStop(m_iServerTick))
			{
				weight *= .05f;
			}

			if (id == runtime.iLastSkillId)
			{
				weight *= .12f;
			}
			else if (
				std::find(runtime.RecentSkills.begin(), runtime.RecentSkills.end(), id) != runtime.RecentSkills.end())
			{
				weight *= .5f;
			}

			float x = enemy->fPositionX, z = enemy->fPositionZ;

			// 판단 8. 적이 실제 이동 목표를 가진 경우에만 현재 위치와 목적지 차이에서 예상 진행 방향을 만든다. 멈춰 있는 적을 임의 방향으로 앞질러 조준하지 않는다.
			if (enemy->hasMoveGoal)
			{
				const float dx = enemy->fMoveGoalX - x, dz = enemy->fMoveGoalZ - z;
				const float length = std::hypot(dx, dz);
				const float lead =
					(std::min)(length, enemy->fMoveSpeed * std::clamp(skill->iHitTimeMs * .001f, .1f, .35f));

				if (length > .01f)
				{
					x += dx * lead / length;
					z += dz * lead / length;
				}
			}

			choices.push_back({skill, (std::max)(.01f, weight), x, z});
		}

		bool started = false;

		// 판단 9. 각성기는 별도 전술 사용 기회와 30초 승인 간격을 사용한다.
		if (awakening && (choices.empty() || nearbyEnemies >= 2u || HealthFraction(*enemy) < .4f) &&
			Try_ColosseumSkill(runtime, merc, *awakening, enemy->fPositionX, enemy->fPositionZ))
		{
			runtime.pReason = "Awakening admitted at a tactical opportunity";
			started = true;
		}

		while (!started && !choices.empty())
		{
			float total = 0.f;

			for (const auto& choice : choices)
			{
				total += choice.weight;
			}

			float draw = RandomUnit(runtime.iRandomState) * total;
			size_t index = choices.size() - 1u;

			for (size_t i = 0u; i < choices.size(); ++i)
			{
				if ((draw -= choices[i].weight) <= 0.f)
				{
					index = i;
					break;
				}
			}

			const auto selected = choices[index];
			started = Try_ColosseumSkill(runtime, merc, *selected.skill, selected.x, selected.z);
			choices.erase(choices.begin() + index);

			if (started)
			{
				runtime.pReason = "Weighted skill choice matched range, resources and pressure";
			}
		}

		if (started)
		{
			runtime.eTactic = COLOSSEUM_TACTIC::ENGAGE;
			// 행동 지속 시간은 실제로 수락된 실행이 결정한다. HOLD 조기 해제나
			// 중단으로 끝났으면 명목상 지속 시간이 끝날 때까지 추가로 기다리지 않는다.
			runtime.iNextAttackTick =
				m_iServerTick + 3u + static_cast<uint32_t>(RandomUnit(runtime.iRandomState) * 6.f);
			continue;
		}

		SERVER_NAV_POINT position;

		if (Choose_ColosseumPosition(
				playerId,
				runtime,
				merc,
				risk,
				enemy,
				preferredRange,
				false,
				false,
				3.f,
				merc.fMoveSpeed,
				position) &&
			Move_ColosseumMercenary(runtime, merc, position))
		{
			runtime.eTactic = COLOSSEUM_TACTIC::REPOSITION;
			runtime.pReason = "Repositioning for a useful attack range";
		}
		else
		{
			runtime.eTactic = COLOSSEUM_TACTIC::WAIT;
			runtime.pReason = "Holding position while useful skills recover";
		}
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_COLOSSEUM_RECRUIT를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_ColosseumMatchContracts(ServerGameplayContractTests_ColosseumMatch.cpp)
void CGameRoom::Handle_ColosseumRecruit(SESSION_ID sessionId, const C2S_COLOSSEUM_RECRUIT& request)
{
	// 판단 1. 모집 요청은 진행 중인 콜로세움의 같은 경기 번호여야 한다. 과거 매치에서 받은 초대로 새 경기의 팀 구성을 수정하지 않는다.
	if (m_eWorldId != WORLD_ID::COLOSSEUM || m_iColosseumMatchId == 0u || request.iMatchId != m_iColosseumMatchId)
	{
		return;
	}

	const auto actorId = m_PlayerIdBySessionId.find(sessionId);
	const auto candidateId = m_PlayerIdByEntityId.find(request.iMercenaryNetEntityId);

	if (actorId == m_PlayerIdBySessionId.end() || candidateId == m_PlayerIdByEntityId.end())
	{
		return;
	}

	auto& actor = m_Players.at(actorId->second);
	auto& candidate = m_Players.at(candidateId->second);
	auto& sequence = m_ColosseumRecruitSequences[sessionId];

	if (request.iRequestSequence == 0u ||
		(sequence != 0u && static_cast<int32_t>(request.iRequestSequence - sequence) <= 0))
	{
		Broadcast_ColosseumState();
		return;
	}

	sequence = request.iRequestSequence;

	if (m_eColosseumPhase != COLOSSEUM_MATCH_PHASE::RECRUITING || !actor.Is_Human() || actor.iCurrentHp == 0u ||
		!candidate.Is_ColosseumMercenary() || candidate.iColosseumMatchId != m_iColosseumMatchId ||
		actor.iColosseumTeam >= 2u || candidate.iColosseumTeam != actor.iColosseumTeam ||
		candidate.bColosseumParticipant || std::abs(actor.fPositionY - candidate.fPositionY) > 2.f ||
		std::hypot(actor.fPositionX - candidate.fPositionX, actor.fPositionZ - candidate.fPositionZ) > 8.f)
	{
		Broadcast_ColosseumState();
		return;
	}

	auto& members = m_PartyMembersByPartyId.at(m_ColosseumTeamPartyIds[actor.iColosseumTeam]);

	if (members.size() >= 4u)
	{
		Broadcast_ColosseumState();
		return;
	}

	candidate.iColosseumArrivalIndex = static_cast<uint8_t>(actor.iColosseumTeam + members.size() * 2u);
	members.push_back(candidate.iPlayerId);
	m_PartyIdByPlayerId.emplace(candidate.iPlayerId, m_ColosseumTeamPartyIds[actor.iColosseumTeam]);
	candidate.bColosseumParticipant = true;
	++m_iColosseumRevision;
	Try_StartColosseumEntry();
	Broadcast_PartyRoster(m_ColosseumTeamPartyIds[actor.iColosseumTeam]);
	Broadcast_ColosseumState();
}

// 호출 · CGameRoom::Broadcast_ColosseumState
S2C_COLOSSEUM_MATCH_STATE CGameRoom::Build_ColosseumState() const
{
	S2C_COLOSSEUM_MATCH_STATE state;
	state.iMatchId = m_iColosseumMatchId;
	state.ePhase = m_eColosseumPhase;
	state.iWinnerTeam = state.iWinningTeam = m_iColosseumWinnerTeam;
	state.iRevision = m_iColosseumRevision;
	state.iServerTick = m_iServerTick;
	state.iPhaseStartTick = m_iColosseumPhaseStart;
	state.iPhaseEndTick = m_iColosseumPhaseEnd;
	state.iLeftScore = m_iColosseumScores[0];
	state.iRightScore = m_iColosseumScores[1];
	state.RecentKills = m_ColosseumRecentKills;

	for (const auto& [id, player] : m_Players)
	{
		// 판단 1. 현재 경기의 두 팀 중 하나에 소속된 플레이어만 경기 명단에 넣는다. 방에 남은 다른 플레이어 상태는 경기 참가자로 전송하지 않는다.
		if (player.iColosseumMatchId == m_iColosseumMatchId && player.iColosseumTeam < 2u)
		{
			COLOSSEUM_MATCH_PLAYER_STATE row;
			row.iPlayerId = id;
			row.iNetEntityId = player.iNetEntityId;
			row.iTeam = player.iColosseumTeam;
			row.bParticipant = player.bColosseumParticipant;
			row.iArrivalIndex = player.iColosseumArrivalIndex;
			row.bReady = player.bColosseumReady;
			row.iKills = player.iColosseumKills;
			state.Players.push_back(row);

			if (row.bParticipant)
			{
				state.Participants.push_back(row);
			}
		}
	}

	state.iExpectedPlayers = static_cast<uint8_t>(state.Participants.size());

	return state;
}

// 주요 호출 · CGameRoom::Handle_ColosseumRecruit, CGameRoom::Update_Colosseum
void CGameRoom::Broadcast_ColosseumState()
{
	if (m_iColosseumMatchId == 0u)
	{
		return;
	}

	CPacketWriter writer;

	// 판단 1. 완성한 경기 상태를 규격대로 인코딩할 수 있어야 여러 참가자에게 같은 본문을 보낼 수 있다. 직렬화 실패는 방송 시작 전에 중단한다.
	if (!Write_Message(writer, Build_ColosseumState()))
	{
		return;
	}

	for (const auto& [id, player] : m_Players)
	{
		if (player.Is_Human())
		{
			if (const auto session = Find_Session(player.iSessionId);
				session && !session->Send_Frame(PACKET_TYPE::S2C_COLOSSEUM_MATCH_STATE, writer.Get_Buffer()))
			{
				session->Request_Close();
			}
		}
	}
}

// 호출 · CGameRoom::Handle_ColosseumRecruit, CGameRoom::Update_ColosseumMatch(GameRoom_Inventory.cpp)
void CGameRoom::Try_StartColosseumEntry()
{
	// 판단 1. 양 팀 모집이 진행 중일 때만 팀 명단을 모아 입장을 시도한다. 경기 진행 중에는 모집 이벤트로 입장 절차를 다시 열지 않는다.
	if (m_eColosseumPhase != COLOSSEUM_MATCH_PHASE::RECRUITING)
	{
		return;
	}

	for (const auto partyId : m_ColosseumTeamPartyIds)
	{
		const auto found = m_PartyMembersByPartyId.find(partyId);

		if (found == m_PartyMembersByPartyId.end() || found->second.size() != 4u)
		{
			return;
		}
	}

	m_eColosseumPhase = COLOSSEUM_MATCH_PHASE::ENTRY_COUNTDOWN;
	m_iColosseumPhaseStart = m_iServerTick;
	m_iColosseumPhaseEnd = m_iServerTick + 300u;
	++m_iColosseumRevision;

	for (auto& [id, player] : m_Players)
	{
		player.hasMoveGoal = false;
		player.MovePath.clear();
		player.PendingCommand.Clear();
		player.isCombatReady = player.bColosseumCombatActive = false;
	}
}

NS_END
