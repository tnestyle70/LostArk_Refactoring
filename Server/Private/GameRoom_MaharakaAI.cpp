#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "Gameplay/MaharakaAITuningDocument.h"
#include "Network/PacketWriter.h"
#include <Windows.h>

using namespace LostArk::Server;
using namespace LostArk::Shared;
static constexpr float PI = 3.14159265359f;

// 0은 즉시 실행이다. 틱 카운터가 순환해도 예정 시각과의 부호 있는 차이로 판단한다.
static bool Has_ReachedTick(uint32_t now, uint32_t end)
{
	return end == 0 || static_cast<int32_t>(now - end) >= 0;
}

static uint32_t Next_Tick(uint32_t now, uint32_t delta)
{
	const auto scheduled = now + delta;

	return scheduled == 0 ? 1u : scheduled;
}

// 같은 슬롯·틱 조합은 같은 선택을 재현하도록 정수 seed를 0~1 범위로 변환한다.
static float Roll_UnitInterval(uint32_t seed)
{
	seed ^= seed >> 16;
	seed *= 0x7feb352du;
	seed ^= seed >> 15;
	seed *= 0x846ca68bu;
	seed ^= seed >> 16;

	return (seed & 0xffffu) / 65535.f;
}

// 시작값은 서버 PC의 명시 Data 경로에서 읽는다. 잘못된 루트는 호출자가 기존 기본값으로 처리한다.
static std::filesystem::path Find_MaharakaAISource()
{
	wchar_t configured[32768]{};

	SetLastError(ERROR_SUCCESS);

	const DWORD configuredLength = GetEnvironmentVariableW(L"LOSTARK_PROJECT_DATA_ROOT", configured, 32768);
	const DWORD configuredError = GetLastError();

	// 판단 1. 명시한 AI 설정 경로가 버퍼를 넘겼으면 완전한 원본을 찾을 수 없다. 잘린 경로로 기본 설정을 잘못 읽지 않게 오류를 돌려준다.
	if (configuredLength >= 32768)
	{
		throw runtime_error("LOSTARK_PROJECT_DATA_ROOT exceeds the supported path length");
	}

	if (configuredLength)
	{
		return std::filesystem::absolute(std::filesystem::path(configured)).lexically_normal() /
			   L"AI/MaharakaWaterpangAI.json";
	}

	if (configuredError != ERROR_ENVVAR_NOT_FOUND)
	{
		throw runtime_error("LOSTARK_PROJECT_DATA_ROOT is empty or unavailable");
	}

	wchar_t executable[32768]{};
	const auto count = GetModuleFileNameW(nullptr, executable, 32768);
	const auto executableDirectory =
		count && count < 32768 ? std::filesystem::path(executable).parent_path() : std::filesystem::path{};

	for (auto base : {std::filesystem::current_path(), executableDirectory})
	{
		for (unsigned depth = 0; !base.empty() && depth < 8; ++depth, base = base.parent_path())
		{
			if (std::filesystem::is_regular_file(base / L"AGENTS.md") && std::filesystem::is_directory(base / L"Data"))
			{
				return base / L"Data/AI/MaharakaWaterpangAI.json";
			}
		}
	}

	return {};
}

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Handle_MaharakaAITuning, CGameRoom::Update_MaharakaWaterpangMatch
void CGameRoom::Load_MaharakaAITuning()
{
	if (m_bMaharakaAITuningLoaded)
	{
		return;
	}

	m_bMaharakaAITuningLoaded = true;

	try
	{
		ifstream input(Find_MaharakaAISource(), std::ios::binary);

		m_MaharakaAITuning = MaharakaAI::Parse_Source(MaharakaAI::Read_SourceBytes(input));
	}
	catch (const exception& error)
	{
		std::cout << "[WaterpangAI] keeping defaults: " << error.what() << '\n';
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_MAHARAKA_AI_TUNING를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_MaharakaAI(ServerGameplayContractTests_MaharakaAI.cpp)
void CGameRoom::Handle_MaharakaAITuning(SESSION_ID sessionId, const C2S_MAHARAKA_AI_TUNING& request)
{
	const auto session = Find_Session(sessionId);

	if (!session || !m_PlayerIdBySessionId.contains(sessionId))
	{
		return;
	}

	S2C_MAHARAKA_AI_TUNING result;
	result.iRequestSequence = request.iRequestSequence;

	// 판단 1. 마하라카 AI 조정은 마하라카 방의 전투에만 적용한다. 다른 방은 잘못된 월드라는 결과를 돌려주고 AI 수치에 손대지 않는다.
	if (m_eWorldId != WORLD_ID::MAHARAKA)
	{
		result.eResult = MAHARAKA_AI_RESULT::WRONG_WORLD;
		result.strStatus = "Enter Maharaka first";
	}
	else if (request.eOperation == MAHARAKA_AI_OPERATION::SAVE)
	{
		// 이전 편집기의 저장 패킷도 응답한다. 서버 파일·룸 revision·AI 타이머를 건드리지 않는다.
		result.eResult = MAHARAKA_AI_RESULT::SAVE_FAILED;
		result.strStatus = "Server file save is unavailable. Use Save local source in ClientEditor.";
	}
	else
	{
		Load_MaharakaAITuning();
		result.strStatus = "Current Server AI tuning";

		// 판단 1-1. AI 튜닝 적용은 사용자가 편집하기 시작한 revision과 서버 revision이 같을 때만 진행한다. 동시 편집으로 선행 변경이 있으면 이전 값으로 덮지 않는다.
		if (request.eOperation == MAHARAKA_AI_OPERATION::APPLY)
		{
			if (request.iExpectedRevision != m_MaharakaAITuning.iRevision)
			{
				result.eResult = MAHARAKA_AI_RESULT::REVISION_CONFLICT;
				result.strStatus = "Revision changed; get current values before applying";
			}
			else if (!Is_Valid_MaharakaAITuning(request.Tuning) || m_MaharakaAITuning.iRevision == UINT32_MAX)
			{
				result.eResult = MAHARAKA_AI_RESULT::INVALID_VALUE;
				result.strStatus = "AI tuning is outside supported bounds";
			}
			else
			{
				auto staged = request.Tuning;
				staged.iRevision = m_MaharakaAITuning.iRevision + 1u;
				m_MaharakaAITuning = staged;

				for (auto& [id, state] : m_MaharakaWaterpangAI)
				{
					state.iNextThinkTick = 0;
					state.iNextMoveTick = 0;
					state.iNextShotTick = 0;
				}

				result.strStatus = "Applied to this room in memory";
			}
		}
	}

	result.Tuning = m_MaharakaAITuning;
	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_MAHARAKA_AI_TUNING, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

bool CGameRoom::Has_NearPlayer(vector<SERVER_PLAYER>& entries, SERVER_NAV_POINT& point)
{
	for (const auto& other : entries)
	{
		if (std::hypot(point.x - other.fPositionX, point.z - other.fPositionZ) < .75f)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Update_MaharakaWaterpangMatch
bool CGameRoom::Spawn_MaharakaWaterpangAI()
{
	const auto firstSlot = static_cast<uint32_t>(m_MaharakaWaterpangAI.size());
	const auto count = m_MaharakaAITuning.iBotCount - firstSlot;

	// 판단 1. AI를 추가한 뒤에도 전체 인원이 스냅숏에 들어가고 보행 격자도 있어야 한다. 표현할 수 없거나 배치할 수 없는 봇을 먼저 생성하지 않는다.
	if (m_Players.size() + count > MAX_WORLD_SNAPSHOT_PLAYERS || !m_ServerNavigation.Is_Loaded())
	{
		return false;
	}

	vector<SERVER_PLAYER> staged;
	const bool collapsed =
		m_MaharakaWaterpangIntro &&
		Has_MaharakaWaterpangCollapsedFloor(static_cast<int32_t>(m_iServerTick - m_MaharakaWaterpangIntro->iStartTick));

	for (uint32_t slot = firstSlot; slot < m_MaharakaAITuning.iBotCount; ++slot)
	{
		SERVER_PLAYER ai;
		ai.eControlKind = PLAYER_CONTROL_KIND::WATERPANG_AI;
		ai.iPlayerId = m_iNextWaterpangAIPlayerId + slot - firstSlot;
		ai.iNetEntityId = m_iNextNetEntityId + slot - firstSlot;

		if (!ai.iPlayerId || !ai.iNetEntityId || m_Players.contains(ai.iPlayerId))
		{
			return false;
		}

		ai.eCharacterClass = slot % 2u ? CHARACTER_CLASS_ID::LANCE_MASTER : CHARACTER_CLASS_ID::GUARDIANKNIGHT;

		const auto* profile = m_GameplayCatalog.Find_Player(ai.eCharacterClass);

		if (!profile)
		{
			return false;
		}

		ai.strNickName = "Waterpang AI " + std::to_string(slot + 1u);
		ai.strSpawnPlacementId = "waterpang.ai." + std::to_string(slot);
		ai.iCurrentHp = ai.iMaximumHp = profile->iMaximumHp;
		ai.iCurrentResource = ai.iMaximumResource = profile->iMaximumResource;
		ai.iMaximumIdentity = profile->iMaximumIdentity;
		ai.eStance = profile->eDefaultStance;
		ai.fMoveSpeed = profile->fMoveSpeed;
		ai.isCombatReady = true;
		CPlayerSkillSystem::Reset_Gauges(ai, m_GameplayCatalog);

		// 판단 2. 앞쪽 12개 AI 슬롯은 순번에 대응하는 직업·외형 조합으로 준비한다. 같은 행사에 입장할 때 슬롯의 캐릭터 외형을 다시 식별할 수 있다.
		if (slot < 12u)
		{
			const string prefix = slot % 2u ? "AVATAR_LANCEMASTER_MOKOKO_036" : "AVATAR_GUARDIANKNIGHT_MOKOKO_036";
			const auto variant = slot / 2u;
			const auto set = prefix + (variant ? "-" + std::to_string(variant) : "");

			for (const auto& [suffix, equip] :
				 {pair{"_HEAD", EQUIPMENT_SLOT::AVATAR_HEAD}, pair{"_OUTFIT", EQUIPMENT_SLOT::AVATAR_OUTFIT}})
			{
				const auto item = set + suffix;

				if (!m_ItemCatalog.Find_Item(item))
				{
					return false;
				}

				ai.Inventory.push_back({item, 1u, equip});
			}
		}
		else
		{
			ai.strWaterpangNpcArchetypeId = MAHARAKA_WATERPANG_AI_NPCS[slot - 12u];
		}

		const float angle = (slot % 10u) * PI / 5.f + (slot / 10u) * PI / 10.f;
		const float radius = collapsed ? (slot < 10u ? 2.8f : 4.4f) : (slot < 10u ? 3.4f : 6.f);
		SERVER_NAV_POINT point;

		if (!Find_GuideLanding(
				ai,
				MAHARAKA_WATERPANG_CANNON_X + std::sin(angle) * radius,
				22.4f,
				MAHARAKA_WATERPANG_CANNON_Z + std::cos(angle) * radius,
				point) ||
			point.y < MAHARAKA_WATERPANG_DECK_MIN_Y_M ||
			std::hypot(point.x - MAHARAKA_WATERPANG_CANNON_X, point.z - MAHARAKA_WATERPANG_CANNON_Z) > 7.f)
		{
			return false;
		}

		if (Has_NearPlayer(staged, point))
		{
			return false;
		}

		ai.fPositionX = point.x;
		ai.fPositionY = point.y;
		ai.fPositionZ = point.z;
		ai.fYawDegrees = angle * 180.f / PI + 180.f;
		staged.push_back(std::move(ai));
	}

	for (auto& ai : staged)
	{
		MAHARAKA_WATERPANG_AI state;
		state.iSlot = static_cast<uint32_t>(m_MaharakaWaterpangAI.size());
		state.iSkillSlot = state.iSlot % 4u;

		const auto id = ai.iPlayerId;

		m_PlayerIdByEntityId.emplace(ai.iNetEntityId, id);
		m_MaharakaWaterpangAI.emplace(id, state);
		m_Players.emplace(id, std::move(ai));
		Broadcast_Spawned(m_Players.at(id), INVALID_SESSION_ID);
	}

	m_iNextNetEntityId += count;
	m_iNextWaterpangAIPlayerId += count;
	std::cout << "[WaterpangAI] spawned " << count << " contestants\n";

	return true;
}

// 호출 · CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_MaharakaWaterpangMatch(const uint32_t updateTick)
{
	if (m_eWorldId != WORLD_ID::MAHARAKA)
	{
		return;
	}

	Load_MaharakaAITuning();

	// 판단 1. 마하라카 입장 진행 상태가 마련돼 있어야 워터팡 경기를 전진시킬 수 있다. 이를 갖추지 않은 방 틱은 경기 갱신을 생략한다.
	if (!m_MaharakaWaterpangIntro)
	{
		return;
	}

	for (auto& [id, player] : m_Players)
	{
		(void)id;

		if (player.Is_Human() &&
			(Is_MaharakaWaterpangArenaFootprint(player.fPositionX, player.fPositionZ) || player.bWaterpangFall ||
			 player.bWaterpangLaunch ||
			 (player.TriggerMove.isActive &&
			  Is_MaharakaWaterpangArenaFootprint(player.TriggerMove.fTargetX, player.TriggerMove.fTargetZ))))
		{
			player.bWaterpangParticipant = true;
		}
	}

	const auto elapsed = static_cast<int32_t>(updateTick - m_MaharakaWaterpangIntro->iStartTick);

	if (elapsed >= static_cast<int32_t>(MAHARAKA_WATERPANG_MATCH_END_TICKS))
	{
		(void)Finish_MaharakaWaterpangMatch();
		return;
	}

	if (m_MaharakaWaterpangAI.size() != m_MaharakaAITuning.iBotCount &&
		Has_ReachedTick(updateTick, m_iWaterpangAIRetryTick))
	{
		// 추가 참가자를 한꺼번에 승인한다. 이동 가능 위치 검사가 실패하면 기존 참가자를 유지한다.
		Clear_MaharakaWaterpangAI(m_MaharakaAITuning.iBotCount);

		if (m_MaharakaWaterpangAI.size() < m_MaharakaAITuning.iBotCount && !Spawn_MaharakaWaterpangAI())
		{
			std::cout << "[WaterpangAI] spawn admission pending: navigation, profile, avatar or room capacity\n";
		}

		m_iWaterpangAIRetryTick = Next_Tick(updateTick, 30u);
	}

	if (elapsed < static_cast<int32_t>(MAHARAKA_WATERPANG_FIRST_EVENT_SECONDS * MAHARAKA_WATERPANG_TICK_HZ))
	{
		return;
	}

	const auto& tuning = m_MaharakaAITuning;
	const bool collapsed = Has_MaharakaWaterpangCollapsedFloor(elapsed);

	for (auto& [id, state] : m_MaharakaWaterpangAI)
	{
		auto& ai = m_Players.at(id);

		if (!Has_ReachedTick(updateTick, state.iNextThinkTick))
		{
			continue;
		}

		state.iNextThinkTick = Next_Tick(updateTick, tuning.iDecisionTicks);

		if (!ai.iCurrentHp || ai.eAction != PLAYER_ACTION_STATE::NONE || ai.TriggerMove.isActive ||
			ai.fKnockbackRemainingSeconds > 0.f || ai.bWaterpangFall)
		{
			continue;
		}

		const float radius =
			std::hypot(ai.fPositionX - MAHARAKA_WATERPANG_CANNON_X, ai.fPositionZ - MAHARAKA_WATERPANG_CANNON_Z);

		// 판단 2. AI가 갑판 반경 밖이거나 갑판 아래로 떨어졌으면 다음 이동 목표를 뽑기 전에 재진입 경로를 구한다. 물에 빠진 위치에서 일반 전투를 계속하지 않는다.
		if (radius > 7.25f || ai.fPositionY < MAHARAKA_WATERPANG_DECK_MIN_Y_M)
		{
			SERVER_NAV_POINT landing;
			const float angle = state.iSlot * PI * .618f;
			const float landingRadius = collapsed ? MAHARAKA_WATERPANG_COLLAPSED_LANDING_RADIUS_M : 5.5f;

			// 판단 2-1. 실제 착지 지점을 찾았을 때만 갑판 재진입용 강제 이동을 만든다. 위치 후보가 없는 상태에서 이전 이동을 새 도약으로 바꾸지 않는다.
			if (Find_GuideLanding(
					ai,
					MAHARAKA_WATERPANG_CANNON_X + std::sin(angle) * landingRadius,
					22.4f,
					MAHARAKA_WATERPANG_CANNON_Z + std::cos(angle) * landingRadius,
					landing) &&
				landing.y >= MAHARAKA_WATERPANG_DECK_MIN_Y_M &&
				(!collapsed ||
				 std::hypot(landing.x - MAHARAKA_WATERPANG_CANNON_X, landing.z - MAHARAKA_WATERPANG_CANNON_Z) <=
					 MAHARAKA_WATERPANG_WATERFALL_HIT_RADIUS_M))
			{
				ai.TriggerMove = {};
				ai.TriggerMove.isActive = true;
				ai.TriggerMove.strSourcePlacementId = "waterpang.ai.rejoin";
				ai.TriggerMove.fStartX = ai.fPositionX;
				ai.TriggerMove.fStartY = ai.fPositionY;
				ai.TriggerMove.fStartZ = ai.fPositionZ;
				ai.TriggerMove.fTargetX = landing.x;
				ai.TriggerMove.fTargetY = landing.y;
				ai.TriggerMove.fTargetZ = landing.z;
				ai.TriggerMove.fDurationSeconds = 1.2f;
				ai.TriggerMove.fArcHeight = 2.5f;
				ai.eAction = PLAYER_ACTION_STATE::TRIGGER_MOVE;
				ai.iActionStartTick = updateTick;
				ai.hasMoveGoal = false;
				ai.MovePath.clear();
			}

			continue;
		}

		const SERVER_PLAYER* target = nullptr;
		float distance = tuning.fTargetRangeM;

		for (const auto& [otherId, other] : m_Players)
		{
			if (id == otherId || !other.iCurrentHp || other.Is_Guide() ||
				other.eAction == PLAYER_ACTION_STATE::FALLING ||
				!Is_MaharakaWaterpangArenaFootprint(other.fPositionX, other.fPositionZ) ||
				std::abs(ai.fPositionY - other.fPositionY) > 1.5f)
			{
				continue;
			}

			const float d = std::hypot(ai.fPositionX - other.fPositionX, ai.fPositionZ - other.fPositionZ);

			if (d < distance)
			{
				distance = d;
				target = &other;
			}
		}

		// 판단 3. 이동 재선택 틱에 도달했을 때 다음 시도를 예약하고 확률을 한 번 뽑는다. 그 사이 매 프레임 다시 뽑아 실제 이동 확률이 커지지 않게 한다.
		if (Has_ReachedTick(updateTick, state.iNextMoveTick))
		{
			state.iNextMoveTick = Next_Tick(updateTick, tuning.iMoveRetargetTicks);

			// 판단 3-1. 이번 이동 추첨이 성공하면 현재 갑판 크기에 맞는 각도와 거리를 구한다. 붕괴 뒤에도 이전 반경의 목표를 선택하지 않는다.
			if (Roll_UnitInterval(updateTick ^ id) < tuning.fMoveProbability)
			{
				const float angle = Roll_UnitInterval(updateTick + id * 37u) * 2.f * PI;
				const float range = collapsed ? 2.2f + Roll_UnitInterval(updateTick ^ (id * 77u)) * 2.1f
											  : 2.8f + Roll_UnitInterval(updateTick ^ (id * 77u)) * 3.6f;
				C2S_MOVE command;
				command.iClientSequence = ++state.iSequence;
				command.fGoalX = MAHARAKA_WATERPANG_CANNON_X + std::sin(angle) * range;
				command.fGoalZ = MAHARAKA_WATERPANG_CANNON_Z + std::cos(angle) * range;
				Execute_PlayerMove(ai, command);
			}
		}

		// 판단 4. 표적이 있고 다음 발사 시각에 도달한 AI만 사격을 판단한다. 슬롯별 지연을 둔 다음 발사 틱을 먼저 설정해 같은 시각의 요청이 반복되지 않게 한다.
		if (target && Has_ReachedTick(updateTick, state.iNextShotTick))
		{
			state.iNextShotTick = Next_Tick(updateTick, tuning.iSkillIntervalTicks + state.iSlot % 7u);

			// 판단 4-1. 공격 확률을 통과한 뒤 사용 가능한 물총 기술을 제한된 횟수로 찾는다. 재사용 중인 기술 하나 때문에 한 틱의 AI 선택이 끝없이 반복되지 않는다.
			if (Roll_UnitInterval(updateTick ^ (id * 313u)) < tuning.fAggression)
			{
				for (unsigned attempt = 0; attempt < 4; ++attempt)
				{
					const auto& skill = MAHARAKA_WATERGUN_SKILLS[state.iSkillSlot++ % MAHARAKA_WATERGUN_SKILLS.size()];
					C2S_USE_SKILL command;
					command.iClientSequence = ++state.iSequence;
					command.iSkillId = skill.iSkillId;
					command.fAimX = target->fPositionX;
					command.fAimZ = target->fPositionZ;

					if (Try_StartMaharakaWaterGunSkill(ai, command))
					{
						break;
					}
				}
			}
		}
	}
}

// 주요 호출 · CGameRoom::Finish_MaharakaWaterpangMatch, CGameRoom::Update_MaharakaWaterpangMatch
void CGameRoom::Clear_MaharakaWaterpangAI(const uint32_t keepCount)
{
	for (auto it = m_MaharakaWaterpangAI.begin(); it != m_MaharakaWaterpangAI.end();)
	{
		// 판단 1. 유지할 봇 수 범위 안의 슬롯은 같은 AI를 계속 사용한다. 감소한 범위 밖의 봇만 정리한다.
		if (it->second.iSlot < keepCount)
		{
			++it;
			continue;
		}

		const auto id = it->first;
		it = m_MaharakaWaterpangAI.erase(it);

		auto actor = m_Players.find(id);

		if (actor == m_Players.end())
		{
			continue;
		}

		m_CombatObjectRuntime.Cancel_Source(actor->second.iNetEntityId);
		m_ServerTriggerSystem.Remove_Player(id);
		Broadcast_Despawned(actor->second.iNetEntityId, PLAYER_DESPAWN_REASON::LEVEL_CHANGED);
		m_PlayerIdByEntityId.erase(actor->second.iNetEntityId);
		m_Players.erase(actor);
	}
}

bool CGameRoom::Has_OverlappingDestination(auto& entries, SERVER_NAV_POINT& point)
{
	for (const auto& other : entries)
	{
		if (std::abs(point.y - other.point.y) < 1.5f &&
			std::hypot(point.x - other.point.x, point.z - other.point.z) < .75f)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Update_MaharakaWaterpangMatch
bool CGameRoom::Finish_MaharakaWaterpangMatch()
{
	if (!m_MaharakaWaterpangIntro)
	{
		return false;
	}

	// 복귀할 플레이어의 ID와 내비게이션 위치·방향을 함께 모은다. 준비한 목적지를 해당 플레이어에게 적용할 때 사용한다.
	struct RETURN_DESTINATION
	{
		PLAYER_ID id;
		SERVER_NAV_POINT point;
		float yaw;
	};

	vector<RETURN_DESTINATION> destinations;

	// 판단 1. 경기 참여자 중 결과 처리가 필요한 인간 플레이어를 찾는다. 물총 AI나 해당 경기에 참여하지 않은 사람에게 인간 참가자 결과를 보내지 않는다.
	for (const auto& [id, player] : m_Players)
	{
		if (!player.Is_Human() || !player.bWaterpangParticipant)
		{
			continue;
		}

		const auto* spawn = Find_Placement(player.strSpawnPlacementId);
		SERVER_NAV_POINT point;

		// STOP을 전송하거나 방 상태를 바꾸기 전에 각 참가자의 입장 스폰을 모두 준비한다.

		if (!spawn || !spawn->isEnabled || !player.iMaximumHp ||
			!Find_GuideLanding(player, spawn->fPositionX, spawn->fPositionY, spawn->fPositionZ, point) ||
			Is_MaharakaWaterpangArenaFootprint(point.x, point.z) || Has_OverlappingDestination(destinations, point))
		{
			m_strStatus =
				"Waterpang return pending: admission spawn landing unavailable for " + player.strSpawnPlacementId;
			return false;
		}

		destinations.push_back({id, point, spawn->fYawDegrees});
	}

	S2C_WORLD_SEQUENCE_PLAY stopped = *m_MaharakaWaterpangIntro;
	stopped.eOperation = WORLD_SEQUENCE_OPERATION::STOP;
	stopped.iServerTick = m_iServerTick;
	CPacketWriter writer;

	if (!Write_Message(writer, stopped))
	{
		return false;
	}

	for (const auto& [id, player] : m_Players)
	{
		(void)id;

		if (auto session = Find_Session(player.iSessionId);
			session && !session->Send_Frame(PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}

	m_MaharakaWaterGunShots.clear();
	Clear_MaharakaWaterpangAI();

	for (const auto& destination : destinations)
	{
		auto& player = m_Players.at(destination.id);

		Reset_PlayerForDebugTeleport(player);
		player.bWaterpangParticipant = player.bWaterpangFall = player.bWaterpangLaunch = false;
		// 마지막 시전을 나타내는 복제값 두 개는 클립이 끝난 뒤에도 함께 0으로 초기화해야 한다.
		player.iWaterGunSkillId = player.iWaterGunCastTick = player.iWaterGunCastEndTick =
			player.iWaterGunSpeedEndTick = 0u;
		player.fWaterGunSpeedScale = 1.f;
		player.iWaterpangCannonHitTick = 0u;

		for (const auto& skill : MAHARAKA_WATERGUN_SKILLS)
		{
			player.CooldownEndTickBySkillId.erase(skill.iSkillId);
		}

		player.bKnockbackBallistic = player.bKnockbackCanLeaveArena = player.bArenaEjectionActive = false;
		player.iEjectionOwnerNetEntityId = INVALID_NET_ENTITY_ID;
		player.bPushOnlyHitReaction = false;
		player.fKnockbackVelocityY = player.fKnockbackLaunchY = player.fKnockbackSupportY = 0.f;
		player.fKnockbackGravityMps2 = SERVER_PLAYER::KNOCKBACK_GRAVITY_MPS2;
		player.iCurrentHp = player.iMaximumHp;
		player.fPositionX = destination.point.x;
		player.fPositionY = destination.point.y;
		player.fPositionZ = destination.point.z;
		player.fYawDegrees = destination.yaw;
	}

	m_MaharakaWaterpangIntro.reset();
	m_MaharakaWaterpangDebugEvent.reset();
	m_iWaterpangAIRetryTick = 0;
	m_ServerTriggerSystem.Reset_SequenceActivation(MAHARAKA_WATERPANG_INTRO_INSTANCE);
	std::cout << "[WaterpangAI] three-minute match finished; returned " << destinations.size() << " humans to island\n";

	return true;
}

NS_END
