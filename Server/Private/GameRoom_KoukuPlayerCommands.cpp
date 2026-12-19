// 쿠크의 플레이어 기믹 명령·빙고·마리오 진행과 Logic 결과를 처리하고, 공통 디버그 순간이동을 검증·적용한다.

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

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_TELEPORT_TO_PLACEMENT를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugTeleportToPlacement(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_TELEPORT_TO_PLACEMENT& request)
{
#ifndef _DEBUG
	(void)sessionId;
	(void)request;
	return;
#else
	// 판단 1. 쿠크 파티 스폰으로의 디버그 이동은 전용 결과를 요청한 세션에 돌려준다. 일반 배치로 이동하는 요청과 달라 별도 진입 경로를 사용한다.
	if (request.strPlacementId == "player.spawn.kouku.party01")
	{
		const auto session = Find_Session(sessionId);

		if (!session)
		{
			return;
		}

		S2C_DEBUG_TELEPORT_TO_POSITION_RESULT result{};
		result.iRequestSequence = request.iRequestSequence;
		result.eWorldId = m_eWorldId;

		const auto owner = m_PlayerIdBySessionId.find(sessionId);
		const auto player = owner != m_PlayerIdBySessionId.end() ? m_Players.find(owner->second) : m_Players.end();

		if (player != m_Players.end() && player->second.iSessionId == sessionId)
		{
			result = Apply_DebugReturnToKoukuStart(player->second, request.iRequestSequence);
		}

		SERVER_ROOM_RUNTIME_FAILURE failure{};

		if (Try_GetRuntimeFailure(failure))
		{
			session->Request_Close();
			return;
		}

		CPacketWriter writer;

		if (!Write_Message(writer, result) ||
			!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT, writer.Get_Buffer()))
		{
			session->Request_Close();
		}

		return;
	}
	constexpr const char* STAGE_WAYPOINT_PREFIX = "stage.kouku.";
	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || 0u == request.iRequestSequence ||
		0u != request.strPlacementId.rfind(STAGE_WAYPOINT_PREFIX, 0u))
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);
	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}
	const auto playerIter = m_Players.find(sessionIter->second);
	if (playerIter == m_Players.end())
	{
		return;
	}
	SERVER_PLAYER& player = playerIter->second;
	if (0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction ||
		PLAYER_ACTION_STATE::FALLING == player.eAction)
	{
		return;
	}

	const WORLD_BOOTSTRAP_PLACEMENT* waypoint = Find_Placement(request.strPlacementId);
	if (nullptr == waypoint || WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN != waypoint->eKind ||
		!m_ServerCollisionSystem.Is_PlayerSpawnClear(*waypoint) ||
		!m_ServerNavigation.Is_PointWalkableExact(waypoint->fPositionX, waypoint->fPositionZ))
	{
		return;
	}
	SERVER_NAV_POINT ground{};
	if (!m_ServerNavigation.Sample_Position(waypoint->fPositionX, waypoint->fPositionZ, ground))
	{
		return;
	}

	player.fPositionX = ground.x;
	player.fPositionY = ground.y;
	player.fPositionZ = ground.z;
	player.fYawDegrees = waypoint->fYawDegrees;
	// 판단 2. 목적지 검증과 이동이 확정된 뒤 이 플레이어의 시연 빙고만 정리한다.
	if (m_KoukuBingo.iDebugOwnerPlayerId == player.iPlayerId)
	{
		Stop_KoukuBingoDuration(true);
	}
	Reset_PlayerForDebugTeleport(player);
	Update_MarioControlState(player);
#endif
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_BINGO_FILL를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · Run_ServerBingoContractTests(ServerGameplayContractTests_Bingo.cpp)
void CGameRoom::Handle_DebugBingoFill(const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_BINGO_FILL& request)
{
#ifdef _DEBUG
	/* 빙고 보드는 쿠크 아레나에만 있다. 이 방의 플레이어를 소유한
	세션만 칸을 칠할 수 있다. */
	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || request.eWorldId != m_eWorldId ||
		m_PlayerIdBySessionId.end() == m_PlayerIdBySessionId.find(sessionId))
	{
		return;
	}
	const auto playerId = m_PlayerIdBySessionId.at(sessionId);
	const auto player = m_Players.find(playerId);
	if (player == m_Players.end() || (!request.bReset && !player->second.iCurrentHp))
	{
		return;
	}
	// 판단 1. Reset은 mask뿐 아니라 이미 송신한 망치·설치 폭탄의 World 재생도 종료한다.
	if (request.bReset)
	{
		Stop_KoukuBingoDuration(true);
	}
	m_KoukuBingo.Board.Fill(request.iCellMask);
	if (request.iCellMask && !m_KoukuBingo.Duration.iOwnerId && !m_KoukuBingo.iBoardEpoch)
	{
		m_KoukuBingo.iDebugOwnerPlayerId = playerId;
	}
	m_strStatus = "Bingo board filled by Debug request";
#else
	(void)sessionId;
	(void)request;
#endif
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_BINGO_BOMB를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · Run_ServerBingoContractTests(ServerGameplayContractTests_Bingo.cpp)
void CGameRoom::Handle_DebugBingoBomb(const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_BINGO_BOMB& request)
{
#ifdef _DEBUG
	/* 보드 채우기와 같은 입장 조건을 적용한다. 쿠크 아레나의 이 방에서
	살아 있는 플레이어를 소유한 세션만 허용한다. */
	// 판단 1. 현재 방과 요청의 월드가 쿠크 경기장일 때만 디버그 폭탄을 배치한다. 다른 방에서 받은 요청이 현재 보드를 바꾸지 못하게 한다.
	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || request.eWorldId != m_eWorldId)
	{
		return;
	}
	const auto session = m_PlayerIdBySessionId.find(sessionId);
	if (m_PlayerIdBySessionId.end() == session)
	{
		return;
	}
	const auto player = m_Players.find(session->second);
	if (m_Players.end() == player || 0u == player->second.iCurrentHp)
	{
		return;
	}
	/* 표식의 지속 시간을 30Hz 고정 방 틱 수로 환산한다. */
	const uint32_t detonateTick = m_iServerTick + (KOUKU_BINGO_BOMB_MARK_MS * SERVER_TICK_HZ + 999u) / 1000u;
	const bool started = m_KoukuBingo.Board.Start_Bomb(player->second.iNetEntityId, detonateTick);
	if (started && !m_KoukuBingo.Duration.iOwnerId && !m_KoukuBingo.iBoardEpoch)
	{
		m_KoukuBingo.iDebugOwnerPlayerId = player->second.iPlayerId;
	}
	m_strStatus = started ? "Bingo bomb marked by Debug request" : "Bingo bomb refused: already marked or no free slot";
#else
	(void)sessionId;
	(void)request;
#endif
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_BINGO_HAMMER를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · Run_ServerBingoContractTests(ServerGameplayContractTests_Bingo.cpp)
void CGameRoom::Handle_DebugBingoHammer(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_BINGO_HAMMER& request)
{
#ifdef _DEBUG
	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || request.eWorldId != m_eWorldId ||
		m_PlayerIdBySessionId.end() == m_PlayerIdBySessionId.find(sessionId))
	{
		return;
	}
	/* 망치는 행·열 끝점 20곳 중 하나에서 출발한다. 대각선은 빙고 성립 판정에만
	쓰며 망치가 훑지 않는다. */
	const int32_t anchor = static_cast<int32_t>(
		Mix_DeterministicRandom(
			static_cast<uint64_t>(m_iServerTick) * 1099511628211ull + static_cast<uint64_t>(sessionId)) %
		static_cast<uint64_t>(KOUKU_BINGO_HAMMER_ANCHOR_COUNT));
	/* 쓸기 방향마다 저작된 World Sequence
	템플릿을 사용하고 기준점마다 인스턴스를 하나 둔다.
	Client에는 인스턴스 이름을 전달하며 5초 판정 시간은
	아래 서버 단계 시계가 결정한다. */
	// 판단 1. 망치를 실제 보드가 수락한 경우에만 월드 경고 시퀀스를 방송한다. 실패한 배치의 경고가 화면에 홀로 남지 않게 한다.
	if (m_KoukuBingo.Board.Start_Hammer(
			anchor,
			m_iServerTick,
			m_iServerTick + (KOUKU_BINGO_HAMMER_WARNING_MS * SERVER_TICK_HZ + 999u) / 1000u))
	{
		Broadcast_WorldSequencePlay("world.sequence.instance.kouku.bingo.hammer.anchor." + std::to_string(anchor));

		if (!m_KoukuBingo.Duration.iOwnerId && !m_KoukuBingo.iBoardEpoch)
		{
			m_KoukuBingo.iDebugOwnerPlayerId = m_PlayerIdBySessionId.at(sessionId);
		}

		m_strStatus = "Bingo hammer started by Debug request";
	}
	else
	{
		m_strStatus = "Bingo hammer refused: one is already running";
	}
#else
	(void)sessionId;
	(void)request;
#endif
}

// 호출 · CGameRoom::Commit_KoukuMechanicTriggers(GameRoom_KoukuMechanics.cpp), CGameRoom::Update_KoukuRaidCombat(GameRoom_KoukuRaidFlow.cpp)
void CGameRoom::Begin_KoukuBingoDuration(
	const SERVER_WORLD_ENTITY& owner, const BOSS_PATTERN_MECHANIC_TRIGGER& trigger, const uint32_t tick)
{
	const auto settings = trigger.BingoBoardSettings.value_or(BOSS_BINGO_BOARD_SETTINGS{});

	// 판단 1. 빙고 사도 보스와 유효한 지속시간이 있는 트리거만 보드 시간을 소유한다. 다른 보스의 트리거로 현재 반복을 다시 시작하지 않는다.
	if (owner.strArchetypeId != "BOSS_KOUKUSAYDON_BINGO_SAYDON" || !trigger.iDurationMs ||
		trigger.iDurationMs > 600000u || !trigger.BingoHammerHalfExtentsM || !settings.Is_Valid())
	{
		return;
	}

	const auto epoch =
		m_KoukuRaid.Is_Running() ? m_KoukuRaid.Get_Run().State.iRunEpoch : m_KoukuSaydonPatternTest.iRoomTestEpoch;

	if (!epoch)
	{
		return;
	}

	const bool initializeCells = m_KoukuBingo.iBoardEpoch != epoch;

	if (initializeCells)
	{
		Stop_KoukuBingoDuration(true);
		m_KoukuBingo.iBoardEpoch = epoch;
	}
	else if (m_KoukuBingo.Duration.bEncounterOwned && m_KoukuBingo.Duration.iOwnerId == owner.iNetEntityId)
	{
		return;
	}
	else
	{
		Stop_KoukuBingoDuration(false);
	}

	auto& duration = m_KoukuBingo.Duration;

	m_KoukuBingo.iDebugOwnerPlayerId = 0u;
	duration.iOwnerId = owner.iNetEntityId;
	duration.iPatternSequence = owner.iPatternSequence;
	duration.Settings = settings;
	duration.bInitializeCells = initializeCells;
	duration.fHammerHalfForwardM = (*trigger.BingoHammerHalfExtentsM)[0];
	duration.fHammerHalfWidthM = (*trigger.BingoHammerHalfExtentsM)[1];
	duration.bEncounterOwned = m_KoukuRaid.Is_Running() && m_KoukuRaid.Get_Run().State.strGateId == "BINGO";

	// 레이드 제어 구간은 전투 진입 시각을 기준으로 한다. 단독 트리거는
	// Pattern 시계가 저작된 시작 오프셋에 이미 발동시킨다.
	const auto baseTick = duration.bEncounterOwned && m_KoukuRaid.Get_Run().State.iStartTick
							  ? m_KoukuRaid.Get_Run().State.iStartTick
							  : tick;

	duration.iActivationTick =
		duration.bEncounterOwned
			? Add_ServerTicksSkippingReservedZero(baseTick, CKoukuSaydonLogicRuntime::Ticks_FromMs(trigger.iStartMs))
			: tick;
	duration.iEndTick = Add_ServerTicksSkippingReservedZero(
		duration.iActivationTick,
		CKoukuSaydonLogicRuntime::Ticks_FromMs(trigger.iDurationMs));

	if (duration.bEncounterOwned && !settings.bWindowOnly)
	{
		duration.iEndTick = 0u;
	}

	// 판단 2. 창만 사용할 때는 완전한 빙고 보드 실행을 준비하지 않는다. 보드도 함께 구동할 때만 제품 패턴에서 필요한 설정을 찾는다.
	if (!settings.bWindowOnly)
	{
		if (const auto* catalog = Resolve_KoukuProductCatalog())
		{
			string status;
			const auto* pattern = CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, owner.strPatternId, status);

			if (pattern && !pattern->strParentLoopStartOccurrenceId.empty())
			{
				duration.iEndTick = 0u;
			}
		}
	}

	Activate_KoukuBingoBoard(tick);
}

// 주요 호출 · CGameRoom::Apply_DebugReturnToKoukuStart, CGameRoom::Apply_DebugTeleportToPosition
void CGameRoom::Stop_KoukuBingoDuration(const bool clearBoard)
{
	for (const auto& hammer : m_KoukuBingo.Duration.Hammers)
	{
		// 판단 1. 망치에 실제 배치 칸이 지정된 경우만 월드 연출 중지를 보낸다. 비어 있는 슬롯은 중지할 인스턴스가 없다.
		if (hammer.anchor >= 0)
		{
			Broadcast_WorldSequencePlay(
				"world.sequence.instance.kouku.bingo.hammer.anchor." + std::to_string(hammer.anchor),
				1.f,
				0.f,
				0.f,
				0.f,
				0u,
				{},
				WORLD_SEQUENCE_OPERATION::STOP);
		}
	}

	const auto nextBomb = m_KoukuBingo.Duration.iNextBombTick;
	const auto nextHammer = m_KoukuBingo.Duration.iNextHammerTick;
	const auto nextMadness = m_KoukuBingo.Duration.iNextMadnessTick;

	m_KoukuBingo.Duration = {};

	if (!clearBoard)
	{
		// Parent가 반복될 때 폭탄 표식·망치의 다음 마감을 이어받는다.
		// 경계에서 초기화하면 50초에 예정된 동작이 빠져 10초의 공백이 생긴다.
		m_KoukuBingo.Duration.iNextBombTick = nextBomb;
		m_KoukuBingo.Duration.iNextHammerTick = nextHammer;
		m_KoukuBingo.Duration.iNextMadnessTick = nextMadness;
	}

	if (clearBoard)
	{
		// 단독 Debug 망치는 duration.Hammers에 없으므로 별도 runtime anchor도 정리한다.
		const auto anchor = m_KoukuBingo.Board.Get_Hammer().iAnchor;

		if (Is_KoukuBingoHammerAnchor(anchor))
		{
			Broadcast_WorldSequencePlay(
				"world.sequence.instance.kouku.bingo.hammer.anchor." + std::to_string(anchor),
				1.f,
				0.f,
				0.f,
				0.f,
				0u,
				{},
				WORLD_SEQUENCE_OPERATION::STOP);
		}

		m_KoukuBingo.iDebugOwnerPlayerId = 0u;

		for (size_t slot = 0u; slot < m_KoukuBingo.Board.Get_Bombs().size(); ++slot)
		{
			Broadcast_WorldSequencePlay(
				"world.sequence.instance.kouku.bingo.bomb.planted.slot." + std::to_string(slot),
				1.f,
				0.f,
				0.f,
				0.f,
				0u,
				{},
				WORLD_SEQUENCE_OPERATION::STOP);
		}

		m_KoukuBingo.Board.Reset();
		m_KoukuBingo.iBoardEpoch = 0u;

		for (auto& [id, player] : m_Players)
		{
			player.iKoukuBingoLineProtectionEndTick = 0u;
		}
	}
}

// 호출 · CGameRoom::Begin_KoukuBingoDuration, CGameRoom::Update_KoukuBingo
void CGameRoom::Activate_KoukuBingoBoard(const uint32_t tick)
{
	auto& duration = m_KoukuBingo.Duration;

	// 판단 1. 시작 틱에 도달했고 소유자가 있는 차례에서 한 번만 보드를 활성화한다. 재호출로 색 배치나 보드 상태가 초기화되지 않게 한다.
	if (duration.bActivated || !duration.iOwnerId || !Has_ReachedServerTick(tick, duration.iActivationTick))
	{
		return;
	}

	duration.bActivated = true;

	if (duration.bInitializeCells)
	{
		auto random = Mix_DeterministicRandom((uint64_t(m_KoukuBingo.iBoardEpoch) << 32u) | duration.iActivationTick);
		const auto first = uint32_t(random % KOUKU_BINGO_CELL_COUNT);

		// 기존 두 칸은 같은 시드와 배치를 유지하고, 추가 칸만 서로 겹치지 않게 고른다.
		auto next = first;
		uint32_t mask = 0u;

		for (uint32_t count = 0u; count < duration.Settings.iInitialMarkedCells; ++count)
		{
			if (count == 1u)
			{
				next = (first + 1u + uint32_t((random >> 8u) % (KOUKU_BINGO_CELL_COUNT - 1))) % KOUKU_BINGO_CELL_COUNT;
			}
			else if (count > 1u)
			{
				random = Mix_DeterministicRandom(random);
				next = uint32_t(random % KOUKU_BINGO_CELL_COUNT);
			}

			while (mask & (1u << next))
			{
				next = (next + 1u) % KOUKU_BINGO_CELL_COUNT;
			}

			mask |= 1u << next;
		}

		m_KoukuBingo.Board.Fill(mask);
		duration.bInitializeCells = false;
	}

	if (!duration.iNextBombTick)
	{
		duration.iNextBombTick = Add_ServerTicksSkippingReservedZero(
			duration.iActivationTick,
			CKoukuSaydonLogicRuntime::Ticks_FromMs(duration.Settings.iFirstBombDelayMs));
	}

	if (!duration.iNextHammerTick)
	{
		duration.iNextHammerTick = Add_ServerTicksSkippingReservedZero(
			duration.iActivationTick,
			CKoukuSaydonLogicRuntime::Ticks_FromMs(KOUKU_BINGO_HAMMER_INTERVAL_MS));
	}

	if (!duration.iNextMadnessTick)
	{
		duration.iNextMadnessTick = Add_ServerTicksSkippingReservedZero(duration.iActivationTick, SERVER_TICK_HZ);
	}
}

NS_END

// 방 worker가 이 틱의 광기와 망치에 같은 플레이어 목록을 전달한다. 포인터는 틱 이후 보관하지 않는다.
// 주요 사용처 · CGameRoom::Update_ActiveCell_Madness, CGameRoom::Update_Hammer
struct LostArk::Server::CGameRoom::BINGO_BOARD_TARGETS
{
	vector<SERVER_PLAYER*> Players;
	const CGameplayCatalog* pCatalog = nullptr;
	const BOSS_ENCOUNTER_MADNESS_POLICY* pMadness = nullptr;
};

NS_BEGIN(LostArk::Server)

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_TELEPORT_TO_POSITION를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugTeleportToPosition(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_TELEPORT_TO_POSITION& request)
{
	const auto session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	S2C_DEBUG_TELEPORT_TO_POSITION_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;

	const auto binding = m_PlayerIdBySessionId.find(sessionId);
	const auto player = binding == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(binding->second);

	// 판단 1. 요청 세션에 현재 연결된 플레이어를 찾았을 때만 순간이동 목적지를 적용한다. 연결이 사라졌으면 다른 개체의 위치를 바꾸지 않는다.
	if (player != m_Players.end() && player->second.iSessionId == sessionId)
	{
		result = Apply_DebugTeleportToPosition(player->second, request);
	}

	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT CGameRoom::Reject_Teleport(
	SERVER_PLAYER& player,
	LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& result,
	const LostArk::Shared::DEBUG_TELEPORT_RESULT reason)
{
	result.eResult = reason;
	player.LastDebugTeleportResult = result;

	return result;
}

// 호출 · CGameRoom::Apply_DebugReturnToKoukuStart, CGameRoom::Handle_DebugTeleportToPosition
LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT CGameRoom::Apply_DebugTeleportToPosition(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_DEBUG_TELEPORT_TO_POSITION& request)
{
	S2C_DEBUG_TELEPORT_TO_POSITION_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
#ifndef _DEBUG
	if (m_eWorldId != WORLD_ID::VALTAN_ARENA && m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA)
	{
		result.eResult = DEBUG_TELEPORT_RESULT::REJECTED_DISABLED;
		return result;
	}
#endif
	if (request.eWorldId != m_eWorldId)
	{
		result.eResult = DEBUG_TELEPORT_RESULT::REJECTED_WRONG_WORLD;
		return result;
	}

	const auto& previous = player.LastDebugTeleportResult;

	if (0u != request.iRequestSequence && request.iRequestSequence == previous.iRequestSequence)
	{
		return previous;
	}

	if (!Is_NewerSequence(request.iRequestSequence, previous.iRequestSequence))
	{
		result.eResult = DEBUG_TELEPORT_RESULT::REJECTED_STALE_SEQUENCE;
		return result;
	}

	SERVER_NAV_POINT ground{};
	const auto validation = Validate_DebugTeleportDestination(player, request, ground);

	if (validation != DEBUG_TELEPORT_RESULT::ACCEPTED)
	{
		return Reject_Teleport(player, result, validation);
	}

	/* 동작·이동·투사체·트리거를 지우기 전에 모든 검사를
	끝낸다. 승인이 끝나면 요청한 세션의 플레이어만 변경한다. */
	Reset_PlayerForDebugTeleport(player);
	player.fPositionX = ground.x;
	player.fPositionY = ground.y;
	player.fPositionZ = ground.z;
	result.eResult = DEBUG_TELEPORT_RESULT::ACCEPTED;

	// 판단 1. 실패·중복 요청은 위에서 반환하므로 승인된 실제 이동에만 수명을 연결한다.
	if (m_KoukuBingo.iDebugOwnerPlayerId == player.iPlayerId)
	{
		Stop_KoukuBingoDuration(true);
	}

	Update_MarioControlState(player);
	Guide_AnchorArrived(player);
	result.fPositionX = ground.x;
	result.fPositionY = ground.y;
	result.fPositionZ = ground.z;
	player.LastDebugTeleportResult = result;

	return result;
}

// 호출 · CGameRoom::Handle_DebugTeleportToPlacement
LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT CGameRoom::Apply_DebugReturnToKoukuStart(
	SERVER_PLAYER& player, const uint32_t requestSequence)
{
	S2C_DEBUG_TELEPORT_TO_POSITION_RESULT result{};
	result.iRequestSequence = requestSequence;
	result.eWorldId = m_eWorldId;

	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA)
	{
		result.eResult = DEBUG_TELEPORT_RESULT::REJECTED_WRONG_WORLD;
		return result;
	}

	// 판단 1. 같은 번호의 디버그 귀환에는 저장한 결과를 반환한다. 네트워크 재시도로 좌표와 위치 복제를 두 번 변경하지 않는다.
	if (requestSequence != 0u && requestSequence == player.LastDebugTeleportResult.iRequestSequence)
	{
		return player.LastDebugTeleportResult;
	}

	if (!Is_NewerSequence(requestSequence, player.LastDebugTeleportResult.iRequestSequence))
	{
		result.eResult = DEBUG_TELEPORT_RESULT::REJECTED_STALE_SEQUENCE;
		return result;
	}

	const auto* spawn = Find_Placement("player.spawn.kouku.party01");

	if (!spawn || spawn->eKind != WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN || !spawn->isEnabled)
	{
		result.eResult = DEBUG_TELEPORT_RESULT::REJECTED_INVALID_POSITION;
		return result;
	}

	// 현재 방의 월드·지면 샘플러·로그·빌드별 파동 정책을 유지한다.
	// Initialize가 트리거 래치를 교체하므로 복사본에서 플레이어별
	// 진입·중복 방지 상태부터 정리한 뒤 실제 상태를 갱신한다.
	CServerTriggerSystem triggers = m_ServerTriggerSystem;

	for (const auto& [playerId, current] : m_Players)
	{
		(void)current;
		triggers.Remove_Player(playerId);
	}

	triggers.Set_HonourTriggerOnce(false);
	string status;

	if (!triggers.Initialize(m_WorldBootstrap.Get_Placements(), status))
	{
		m_strStatus = status;
		result.eResult = DEBUG_TELEPORT_RESULT::REJECTED_DISABLED;
		return result;
	}

	C2S_DEBUG_TELEPORT_TO_POSITION placement{};
	placement.iRequestSequence = requestSequence;
	placement.eWorldId = WORLD_ID::KOUKUSAYDON_ARENA;
	placement.fPositionX = spawn->fPositionX;
	placement.fPositionY = spawn->fPositionY;
	placement.fPositionZ = spawn->fPositionZ;
	result = Apply_DebugTeleportToPosition(player, placement);

	if (result.eResult != DEBUG_TELEPORT_RESULT::ACCEPTED)
	{
		return result;
	}

	// 내비게이션·높이·충돌·플레이어 상태 검사를 통과한 뒤 공유 아레나의 보스
	// 상태를 초기화한다. 위치가 바뀌는 플레이어는 이동을 요청한 당사자뿐이다.
	player.fYawDegrees = spawn->fYawDegrees;
	Clear_KoukuSaydonPatternTest();

	if (!Despawn_KoukuSaydonArenaDebugEntities(true))
	{
		result.eResult = DEBUG_TELEPORT_RESULT::REJECTED_DISABLED;
		player.LastDebugTeleportResult = result;
		Mark_RuntimeFailure("kouku-start.boss-reset");
		return result;
	}

	m_ServerTriggerSystem = std::move(triggers);
	unordered_set<string> entrySequences;

	for (const auto& trigger : m_WorldBootstrap.Get_Placements())
	{
		for (const auto& action : trigger.TriggerActions)
		{
			if (action.eKind == WORLD_TRIGGER_ACTION_KIND::PLAY_SEQUENCE &&
				entrySequences.insert(action.strTargetId).second)
			{
				Broadcast_WorldSequencePlay(
					action.strTargetId,
					1.f,
					0.f,
					0.f,
					0.f,
					0u,
					{},
					WORLD_SEQUENCE_OPERATION::STOP);
			}
		}
	}

	Reset_CardMaze();
	Stop_KoukuBingoDuration(true);
	m_KoukuMario.Set_NextEntryStage(1u);
	player.Clear_KoukuInteractionState();
	player.Clear_KoukuAssignedCard();
	m_strStatus = "KoukuSaydon arena bosses and entry triggers reset; requesting player returned to authored start.";

	return result;
}

// 주요 호출 · CGameRoom::Apply_DebugTeleportToPosition, CGameRoom::Handle_DebugTeleportToPlacement
void CGameRoom::Reset_PlayerForDebugTeleport(SERVER_PLAYER& player)
{
	const bool resetDebugMario = KOUKU_HUD_MODE::MARIO == player.eDebugKoukuHudModeOverride;
	player.Clear_MarioControl();

	// 판단 1. 승인된 F1 이동은 Mario 시연 소유권을 끝낸다. 다음 Mario 목적지는 기존 typed 명령으로 다시 시작한다.
	if (resetDebugMario)
	{
		player.eMadnessForm = player.ePreMarioForm;
		player.eDebugKoukuHudModeOverride = KOUKU_HUD_MODE::NONE;
	}

	player.eAction = PLAYER_ACTION_STATE::NONE;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.iActionStartTick = 0u;
	player.Clear_Attachment();
	player.Clear_PatternBindStatus();
	player.Clear_SilenceStatus();
	player.fFallVelocityY = 0.f;
	player.iFallDeathTick = 0u;
	player.fActionElapsedSeconds = 0.f;
	player.hasAppliedSkillDamage = false;
	player.iAppliedHitMask = 0u;
	player.HitWindowTargets.clear();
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
	player.isCombatReady = true;
	m_ServerTriggerSystem.Remove_Player(player.iPlayerId);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_MARIO_JUMP를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugMarioJump(const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_MARIO_JUMP& request)
{
	const auto session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	S2C_DEBUG_MARIO_JUMP_RESULT result{};
	result.iClientSequence = request.iClientSequence;
	result.eWorldId = m_eWorldId;
	result.eResult = DEBUG_MARIO_JUMP_RESULT::REJECTED_PLAYER_STATE;

	const auto binding = m_PlayerIdBySessionId.find(sessionId);
	const auto player = binding == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(binding->second);

	// 판단 1. 단계 건너뛰기는 해당 세션이 지금 조작하는 마리오 참가자에 한해서만 평가한다. 같은 플레이어 번호의 오래된 바인딩을 사용하지 않는다.
	if (player != m_Players.end() && player->second.iSessionId == sessionId)
	{
		result = Apply_DebugMarioJump(player->second, request);
	}

	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_MARIO_JUMP_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}

	std::cout << "[DebugMarioJump] session=" << sessionId << " sequence=" << result.iClientSequence
			  << " result=" << static_cast<unsigned>(result.eResult) << '\n';
}

LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT CGameRoom::Reject_MarioJump(
	SERVER_PLAYER& player,
	LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT& result,
	const LostArk::Shared::DEBUG_MARIO_JUMP_RESULT reason)
{
	result.eResult = reason;
	player.LastDebugMarioJumpResult = result;

	return result;
}

bool CGameRoom::Is_SameStageGrid(SERVER_PLAYER& player, const float x, const float z)
{
	return 1u == player.iMarioStage
			   ? m_ServerNavigation.Is_InSameNavigationGrid(player.fPositionX, player.fPositionZ, x, z)
			   : m_ServerNavigation.Is_InSameDetailRegion(player.fPositionX, player.fPositionZ, x, z);
}

// 호출 · CGameRoom::Handle_DebugMarioJump
LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT CGameRoom::Apply_DebugMarioJump(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_DEBUG_MARIO_JUMP& request)
{
	S2C_DEBUG_MARIO_JUMP_RESULT result{};
	result.iClientSequence = request.iClientSequence;
	result.eWorldId = m_eWorldId;
#ifndef _DEBUG
	// 판단 1. Handle의 live session 검사와 이 역매핑을 유지한다. 정식 입장한 Mario는
	// 단독 Play Pattern 종료 뒤에도 유효하므로 Raid 수명 대신 아래 stage/rail/착지 검사를 따른다.
	if (!m_PlayerIdBySessionId.contains(player.iSessionId) ||
		m_PlayerIdBySessionId.at(player.iSessionId) != player.iPlayerId)
	{
		result.eResult = DEBUG_MARIO_JUMP_RESULT::REJECTED_DISABLED;
		return result;
	}
#endif
	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || request.eWorldId != m_eWorldId)
	{
		result.eResult = DEBUG_MARIO_JUMP_RESULT::REJECTED_WRONG_WORLD;
		return result;
	}

	const auto& previous = player.LastDebugMarioJumpResult;

	if (0u != request.iClientSequence && request.iClientSequence == previous.iClientSequence)
	{
		return previous;
	}

	if (!Is_NewerSequence(request.iClientSequence, previous.iClientSequence))
	{
		result.eResult = DEBUG_MARIO_JUMP_RESULT::REJECTED_STALE_SEQUENCE;
		return result;
	}

	if (0u == player.iMarioStage || player.iMarioStage > 4u || !player.bMarioRailReady)
	{
		return Reject_MarioJump(player, result, DEBUG_MARIO_JUMP_RESULT::REJECTED_OUTSIDE_MARIO);
	}

	if (0u == player.iCurrentHp || PLAYER_ACTION_STATE::NONE != player.eAction || player.TriggerMove.isActive ||
		player.bPatternBound || player.bArenaEjectionActive || player.fKnockbackRemainingSeconds > 0.f ||
		player.iKnockdownEndTick > m_iServerTick || INVALID_NET_ENTITY_ID != player.iAttachmentOwnerNetEntityId)
	{
		return Reject_MarioJump(player, result, DEBUG_MARIO_JUMP_RESULT::REJECTED_PLAYER_STATE);
	}

	if (MARIO_DIRECTION::LEFT != request.eDirection && MARIO_DIRECTION::RIGHT != request.eDirection)
	{
		return Reject_MarioJump(player, result, DEBUG_MARIO_JUMP_RESULT::REJECTED_INVALID_TARGET);
	}

	const auto* entrance = Find_Placement("Mario" + std::to_string(player.iMarioStage) + "_go");

	if (nullptr == entrance || entrance->TriggerActions.size() != 1u ||
		WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER != entrance->TriggerActions.front().eKind ||
		!Is_SameStageGrid(player, entrance->TriggerActions.front().fTargetX, entrance->TriggerActions.front().fTargetZ))
	{
		return Reject_MarioJump(player, result, DEBUG_MARIO_JUMP_RESULT::REJECTED_OUTSIDE_MARIO);
	}

	SERVER_NAV_POINT startGround{};

	if (!m_ServerNavigation.Is_PointWalkableExact(player.fPositionX, player.fPositionZ) ||
		!m_ServerNavigation.Sample_Position(player.fPositionX, player.fPositionZ, startGround) ||
		!std::isfinite(player.fPositionY) || !std::isfinite(startGround.y) ||
		std::abs(player.fPositionY - startGround.y) > 0.25f)
	{
		return Reject_MarioJump(player, result, DEBUG_MARIO_JUMP_RESULT::REJECTED_PLAYER_STATE);
	}

	const float sign = MARIO_DIRECTION::RIGHT == request.eDirection ? 1.f : -1.f;
	const float directionX = player.fMarioRailRightX * sign;
	const float directionZ = player.fMarioRailRightZ * sign;

	Refresh_PlayerBlockingBodies();

	for (int quarterMetres = 16; quarterMetres >= 3; --quarterMetres)
	{
		const float leapDistance = static_cast<float>(quarterMetres) * 0.25f;
		float x = player.fPositionX + directionX * leapDistance;
		float z = player.fPositionZ + directionZ * leapDistance;

		Project_MarioRailPoint(player, x, z);
		SERVER_NAV_POINT landing{};

		if (!Is_SameStageGrid(player, x, z) || !m_ServerNavigation.Is_PointWalkableExact(x, z) ||
			!m_ServerNavigation.Sample_Position(x, z, landing) || !std::isfinite(landing.y) ||
			std::abs(landing.y - startGround.y) > 1.f ||
			!m_ServerCollisionSystem.Is_PlayerPositionClear(x, landing.y, z, player.iNetEntityId))
		{
			continue;
		}

		WORLD_TRIGGER_ACTION jump{};
		jump.eKind = WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER;
		jump.fTargetX = landing.x;
		jump.fTargetY = landing.y;
		jump.fTargetZ = landing.z;
		jump.fDurationSeconds = 0.6f;
		jump.fArcHeight = 1.5f;

		if (!CServerTriggerSystem::Begin_MovePlayer(player, jump, 0u == m_iServerTick ? 1u : m_iServerTick))
		{
			return Reject_MarioJump(player, result, DEBUG_MARIO_JUMP_RESULT::REJECTED_PLAYER_STATE);
		}

		player.iMarioMoveExpiryTick = 0u;
		player.fMarioDirectionX = player.fMarioDirectionZ = 0.f;
		/* Begin_MovePlayer는 스크립트 이동량과 동작만
		바꾼다. HP와 월드 시퀀스 진행, 트리거 소속은 유지한다. */
		result.eResult = DEBUG_MARIO_JUMP_RESULT::ACCEPTED;
		player.LastDebugMarioJumpResult = result;
		return result;
	}

	return Reject_MarioJump(player, result, DEBUG_MARIO_JUMP_RESULT::REJECTED_NO_LANDING);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_MARIO_MOVE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp)
void CGameRoom::Handle_MarioMove(const SESSION_ID sessionId, const LostArk::Shared::C2S_MARIO_MOVE& request)
{
	const auto binding = m_PlayerIdBySessionId.find(sessionId);

	if (binding == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto found = m_Players.find(binding->second);

	// 판단 1. 마리오 조작의 플레이어를 세션 연결 정보에서 다시 확인한다. 이미 이전 방을 떠난 세션의 입력은 남아 있는 플레이어에게 전달하지 않는다.
	if (found == m_Players.end() || found->second.iSessionId != sessionId)
	{
		return;
	}

	SERVER_PLAYER& player = found->second;
	const bool stop = MARIO_DIRECTION::STOP == request.eDirection;

	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || request.eWorldId != m_eWorldId ||
		!Is_NewerSequence(request.iClientSequence, player.iLastMarioMoveSequence) ||
		(!stop && MARIO_DIRECTION::LEFT != request.eDirection && MARIO_DIRECTION::RIGHT != request.eDirection))
	{
		return;
	}

	player.iLastMarioMoveSequence = request.iClientSequence;

	if (0u == player.iMarioStage || player.iMarioStage > 4u || 0u == player.iCurrentHp)
	{
		return;
	}

	/* 점프 중 방향키를 놓으면 해당 방향 입력의 유지 상태만
		푼다. 별도로 시작한 점프 이동과 행동은 계속 진행한다. */
	if (stop)
	{
		player.iMarioMoveExpiryTick = 0u;
		player.fMarioDirectionX = player.fMarioDirectionZ = 0.f;
		player.hasMoveGoal = false;
		player.MovePath.clear();
		player.iMovePathIndex = 0u;
		return;
	}

	if (!player.bMarioRailReady || PLAYER_ACTION_STATE::NONE != player.eAction || player.bPatternBound ||
		player.TriggerMove.isActive || player.fKnockbackRemainingSeconds > 0.f ||
		INVALID_NET_ENTITY_ID != player.iAttachmentOwnerNetEntityId)
	{
		return;
	}

	const float sign = MARIO_DIRECTION::RIGHT == request.eDirection ? 1.f : -1.f;
	player.fMarioDirectionX = player.fMarioRailRightX * sign;
	player.fMarioDirectionZ = player.fMarioRailRightZ * sign;
	player.iMarioMoveExpiryTick = m_iServerTick + 9u;

	if (0u == player.iMarioMoveExpiryTick)
	{
		player.iMarioMoveExpiryTick = 1u;
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_MARIO_RETURN를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_MarioReturn(const SESSION_ID sessionId, const LostArk::Shared::C2S_MARIO_RETURN& request)
{
	const auto session = Find_Session(sessionId);

	if (!session)
	{
		return;
	}

	S2C_MARIO_RETURN_RESULT result{};
	result.iClientSequence = request.iClientSequence;
	result.eWorldId = m_eWorldId;
	result.eResult = MARIO_RETURN_RESULT::REJECTED_PLAYER_STATE;

	const auto binding = m_PlayerIdBySessionId.find(sessionId);
	const auto player = binding == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(binding->second);

	// 판단 1. 복귀 요청자의 현재 플레이어·세션 쌍이 맞아야 미니게임 위치와 본체 상태를 바꿀 수 있다.
	if (player != m_Players.end() && player->second.iSessionId == sessionId)
	{
		result = Apply_MarioReturn(player->second, request);
	}

	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_MARIO_RETURN_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

LostArk::Shared::S2C_MARIO_RETURN_RESULT CGameRoom::Reject_MarioReturn(
	SERVER_PLAYER& player,
	LostArk::Shared::S2C_MARIO_RETURN_RESULT& result,
	const LostArk::Shared::MARIO_RETURN_RESULT reason)
{
	result.eResult = reason;
	player.LastMarioReturnResult = result;

	return result;
}

bool CGameRoom::Has_ConnectedLane(auto& entries, auto& candidate)
{
	for (const auto& next : entries)
	{
		if (next.stage == candidate.stage && string_view(next.arrival) == candidate.exit)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Handle_MarioReturn
LostArk::Shared::S2C_MARIO_RETURN_RESULT CGameRoom::Apply_MarioReturn(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_MARIO_RETURN& request)
{
	S2C_MARIO_RETURN_RESULT result{};
	result.iClientSequence = request.iClientSequence;
	result.eWorldId = m_eWorldId;

	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || request.eWorldId != m_eWorldId)
	{
		result.eResult = MARIO_RETURN_RESULT::REJECTED_WRONG_WORLD;
		return result;
	}

	const auto& previous = player.LastMarioReturnResult;

	// 판단 1. 동일한 마리오 복귀 순번은 이전 결과를 다시 돌려준다. 같은 요청이 두 번 와도 본체 위치나 미니게임 참가 상태가 두 번 바뀌지 않는다.
	if (request.iClientSequence && request.iClientSequence == previous.iClientSequence)
	{
		return previous;
	}

	if (!Is_NewerSequence(request.iClientSequence, previous.iClientSequence))
	{
		result.eResult = MARIO_RETURN_RESULT::REJECTED_STALE_SEQUENCE;
		return result;
	}

	if (!player.iMarioStage || player.iMarioStage > 4u)
	{
		return Reject_MarioReturn(player, result, MARIO_RETURN_RESULT::REJECTED_OUTSIDE_MARIO);
	}

	if (!player.isCombatReady || !player.iCurrentHp || player.eAction != PLAYER_ACTION_STATE::NONE ||
		player.TriggerMove.isActive || player.bPatternBound || player.fKnockbackRemainingSeconds > 0.f ||
		player.iAttachmentOwnerNetEntityId != INVALID_NET_ENTITY_ID)
	{
		return Reject_MarioReturn(player, result, MARIO_RETURN_RESULT::REJECTED_PLAYER_STATE);
	}

	if (m_KoukuMario.Count_MatchingBalls(m_WorldBootstrap.Get_MarioBalls(), player) < 3u)
	{
		m_strStatus = "Break three balls of the marked colour before leaving Mario";
		return Reject_MarioReturn(player, result, MARIO_RETURN_RESULT::REJECTED_PLAYER_STATE);
	}

	// Client는 목적지를 보내지 않는다. 서버가 현재 Stage의 저작 그래프에서 마지막 출구를 찾는다.
	auto lane = MARIO_LANES.begin();

	for (; lane != MARIO_LANES.end(); ++lane)
	{
		const auto& candidate = *lane;

		if (candidate.stage == player.iMarioStage && !Has_ConnectedLane(MARIO_LANES, candidate))
		{
			break;
		}
	}

	const auto* exit = lane == MARIO_LANES.end() ? nullptr : Find_Placement(lane->exit);

	if (!exit || !exit->isEnabled || exit->eKind != WORLD_BOOTSTRAP_KIND::TRIGGER_BOX ||
		exit->TriggerActions.size() != 1u)
	{
		return Reject_MarioReturn(player, result, MARIO_RETURN_RESULT::REJECTED_DESTINATION);
	}

	const auto& action = exit->TriggerActions.front();
	SERVER_NAV_POINT ground{};

	if (action.eKind != WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER || !std::isfinite(action.fDurationSeconds) ||
		action.fDurationSeconds <= 0.f || !std::isfinite(action.fArcHeight) || !std::isfinite(action.fTargetX) ||
		!std::isfinite(action.fTargetY) || !std::isfinite(action.fTargetZ) ||
		!Resolve_MarioReturnDestination(player, ground) ||
		(!player.MarioReturnPosition &&
		 (std::abs(action.fTargetX - ground.x) > .05f || std::abs(action.fTargetZ - ground.z) > .05f ||
		  std::abs(action.fTargetY - ground.y) > .25f)))
	{
		return Reject_MarioReturn(player, result, MARIO_RETURN_RESULT::REJECTED_DESTINATION);
	}

	Refresh_PlayerBlockingBodies();

	if (!m_ServerCollisionSystem.Is_PlayerPositionClear(ground.x, ground.y, ground.z, player.iNetEntityId))
	{
		return Reject_MarioReturn(player, result, MARIO_RETURN_RESULT::REJECTED_DESTINATION);
	}

	SERVER_PLAYER candidate = player;
	WORLD_TRIGGER_ACTION move = action;
	move.fTargetX = ground.x;
	move.fTargetY = ground.y;
	move.fTargetZ = ground.z;

	if (!CServerTriggerSystem::Begin_MovePlayer(candidate, move, m_iServerTick ? m_iServerTick : 1u))
	{
		return Reject_MarioReturn(player, result, MARIO_RETURN_RESULT::REJECTED_PLAYER_STATE);
	}

	candidate.TriggerMove.strSourcePlacementId = exit->strPlacementId;
	Update_MarioControlState(candidate);
	result.eResult = MARIO_RETURN_RESULT::ACCEPTED;
	candidate.LastMarioReturnResult = result;
	player = std::move(candidate);
	m_strStatus = "Mario return started; phase progression waits for the authoritative landing";

	return result;
}

bool CGameRoom::Is_FinitePosition(const float value)
{
	return std::isfinite(value);
}

// 주요 호출 · CGameRoom::Apply_MarioReturn, CGameRoom::Update_MarioControlState
bool CGameRoom::Resolve_MarioReturnDestination(const SERVER_PLAYER& player, SERVER_NAV_POINT& outPoint) const
{
	array<float, 3u> position{};

	if (player.MarioReturnPosition)
	{
		position = *player.MarioReturnPosition;
	}
	else
	{
		const auto* gate3 = Find_Placement("stage.kouku.sl05");

		if (!gate3 || gate3->eKind != WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN)
		{
			return false;
		}

		position = {gate3->fPositionX, gate3->fPositionY, gate3->fPositionZ};
	}

	return std::all_of(position.begin(), position.end(), Is_FinitePosition) &&
		   m_ServerNavigation.Is_PointWalkableExact(position[0], position[2], position[1]) &&
		   m_ServerNavigation.Sample_Position(position[0], position[2], outPoint, position[1]) &&
		   std::abs(position[1] - outPoint.y) <= .25f;
}

// 호출 · CGameRoom::Enter_MarioFromPattern, CGameRoom::Begin_MarioTriggerMove(GameRoom.cpp)
void CGameRoom::Reset_MarioContactAction(SERVER_PLAYER& player)
{
	const bool combatReady = player.isCombatReady;

	Cancel_PlayerActionForPatternStatus(player);
	player.isCombatReady = combatReady;
	player.iFearEndTick = 0u;
	player.strFearPresentationId.clear();
}

bool CGameRoom::Has_NextStageLane(auto& entries, auto& lane)
{
	for (const auto& next : entries)
	{
		if (next.stage == lane.stage && string_view(next.arrival) == lane.exit)
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Is_MarioLaneExit(auto& entries, SERVER_PLAYER& player)
{
	for (const auto& lane : entries)
	{
		if (lane.stage == player.iMarioStage && player.TriggerMove.strSourcePlacementId == lane.exit)
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Is_MarioLaneArrival(auto& entries, SERVER_PLAYER& player)
{
	for (const auto& lane : entries)
	{
		if (lane.stage == player.iMarioStage && player.TriggerMove.strSourcePlacementId == lane.arrival)
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Has_MarioExitLink(auto& entries, SERVER_PLAYER& player)
{
	for (const auto& lane : entries)
	{
		if (player.TriggerMove.strSourcePlacementId == lane.exit && !Has_NextStageLane(MARIO_LANES, lane))
		{
			return true;
		}
	}

	return false;
}

// 주요 호출 · CGameRoom::Apply_DebugTeleportToPosition, CGameRoom::Apply_MarioReturn
void CGameRoom::Update_MarioControlState(SERVER_PLAYER& player)
{
	// 추락 중에는 마리오 단계와 복귀 지점을 보관하고, 실제로 사망했을 때
	// 마리오를 해제한다. 사망 후 복귀는 미니게임 성공으로 처리하지 않는다.
	if (WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId && player.iMarioStage <= 4u &&
		(player.iMarioStage > 0u || player.MarioReturnPosition.has_value()))
	{
		if (PLAYER_ACTION_STATE::FALLING == player.eAction && player.iCurrentHp)
		{
			return;
		}

		// 판단 1. 마리오 중 사망한 참가자는 실제 복귀지를 확보한 뒤에만 위치와 제어 상태를 정리한다. 유효하지 않은 좌표에 놓고 사망 세션을 풀지 않는다.
		if (!player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction)
		{
			SERVER_NAV_POINT destination{};

			if (!Resolve_MarioReturnDestination(player, destination))
			{
				return;
			}

			player.fPositionX = destination.x;
			player.fPositionY = destination.y;
			player.fPositionZ = destination.z;
			player.Clear_MarioControl();
			player.KoukuFallRevivePosition.reset();
			player.bKoukuFallDeath = false;
			player.Clear_KoukuInteractionState();
			player.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
			player.TriggerMove = {};
			player.PendingCommand.Clear();
			player.Clear_Attachment();
			player.Clear_PatternBindStatus();
			player.fKnockbackRemainingSeconds = player.fKnockbackSpeed = 0.f;
			player.bArenaEjectionActive = player.bKnockbackBallistic = false;
			player.iCurrentHp = 0u;
			player.eAction = PLAYER_ACTION_STATE::DEAD;
			player.isCombatReady = false;
			m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
			m_ServerTriggerSystem.Remove_Player(player.iPlayerId);
			return;
		}
	}

	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || player.iMarioStage > 4u || 0u == player.iCurrentHp ||
		PLAYER_ACTION_STATE::DEAD == player.eAction || PLAYER_ACTION_STATE::FALLING == player.eAction)
	{
		player.Clear_MarioControl();
		return;
	}

	if (0u != player.iMarioStage)
	{
		/* 종료점은 이 Stage의 저작 레인 그래프에서 마지막 출구다.
		편집한 목적지가 기존 이동 상자 대신 아레나를 가리킬 수도 있다. */

		const bool terminalExit = player.TriggerMove.isActive && Is_MarioLaneExit(MARIO_LANES, player) &&
								  !Is_MarioLaneArrival(MARIO_LANES, player);
		const auto* entrance = Find_Placement("Mario" + std::to_string(player.iMarioStage) + "_go");

		if (terminalExit || (player.TriggerMove.isActive && nullptr != entrance &&
							 std::abs(player.TriggerMove.fTargetX - entrance->fPositionX) < 0.05f &&
							 std::abs(player.TriggerMove.fTargetY - entrance->fPositionY) < 0.05f &&
							 std::abs(player.TriggerMove.fTargetZ - entrance->fPositionZ) < 0.05f))
		{
			player.Clear_MarioControl(true);
			return;
		}

		player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
		player.eKoukuAreaHudMode = KOUKU_HUD_MODE::MARIO;

		if (!player.bMarioRailReady && !player.TriggerMove.isActive && PLAYER_ACTION_STATE::NONE == player.eAction)
		{
			(void)Configure_MarioRail(player, player.strMarioRailArrivalId);
		}

		return;
	}

	if (player.eMadnessForm != PLAYER_MADNESS_FORM::CLOWN || player.bPatternBound ||
		INVALID_NET_ENTITY_ID != player.iAttachmentOwnerNetEntityId ||
		(PLAYER_ACTION_STATE::NONE != player.eAction && PLAYER_ACTION_STATE::TRIGGER_MOVE != player.eAction &&
		 PLAYER_ACTION_STATE::WALL_CLIMB != player.eAction))
	{
		return;
	}

	// Intro 상자에서 곧바로 돌아왔을 때 같은 Stage에 즉시 재입장하는 것을 막는다.

	if (player.TriggerMove.isActive && Has_MarioExitLink(MARIO_LANES, player))
	{
		return;
	}

	for (uint8_t stage = 1u; stage <= 4u; ++stage)
	{
		const auto* intro = Find_Placement("Mario" + std::to_string(stage) + "_Intro");

		if (nullptr == intro || !intro->isEnabled || WORLD_BOOTSTRAP_KIND::TRIGGER_BOX != intro->eKind ||
			!CServerTriggerSystem::Contains_Placement(*intro, player))
		{
			continue;
		}

		const uint8_t layout = Begin_MarioStageObjects(stage);

		if (!layout)
		{
			if ((m_iServerTick % 30u) == 0u)
			{
				std::cerr << "[MarioLayout] " << m_strStatus << '\n';
			}

			return;
		}

		player.iMarioLayoutVariant = layout;

		// 판단 2. Debug Mario는 HUD 명령이 변신 전 값을 소유한다. 정식 입장은 현재 form을 복귀값으로 저장한다.
		if (KOUKU_HUD_MODE::MARIO != player.eDebugKoukuHudModeOverride)
		{
			player.ePreMarioForm = player.eMadnessForm;
		}

		player.iMarioStage = stage;
		Begin_MarioBallChallenge(player);
		player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
		/* Client는 MARIO 모드에서만 두 상호작용 슬롯을 열고
		Q/W를 보낸다. 모드를 지정한 저작 동작은 Mario1_go의
		movePlayer 하나뿐이며 MarioN_go들은 실행하지 않는 설정
		행이므로, 실제로 진입한 단계가 여기서 모드를 지정한다. */
		player.eKoukuAreaHudMode = KOUKU_HUD_MODE::MARIO;
		player.strMarioRailArrivalId = "Mario" + std::to_string(stage) + "_go";
		player.bMarioRailReady = false;
		player.iMarioMoveExpiryTick = 0u;
		player.fMarioDirectionX = player.fMarioDirectionZ = 0.f;
		player.hasMoveGoal = false;
		player.MovePath.clear();
		player.iMovePathIndex = 0u;
		player.PendingCommand.Clear();

		if (!player.TriggerMove.isActive)
		{
			(void)Configure_MarioRail(player, player.strMarioRailArrivalId);
		}

		std::cout << "[MarioControl] player=" << player.iPlayerId << " stage=" << static_cast<unsigned>(stage)
				  << " layout=" << static_cast<unsigned>(layout) << '\n';
		return;
	}
}

// 호출 · CGameRoom::Update_MarioControlState
uint8_t CGameRoom::Begin_MarioStageObjects(const uint8_t stage)
{
	if (stage < 1u || stage > 4u)
	{
		return 0u;
	}

	for (const auto& [id, participant] : m_Players)
	{
		(void)id;

		if (participant.Is_Human() && participant.iMarioStage == stage && participant.iCurrentHp &&
			participant.iMarioLayoutVariant)
		{
			return participant.iMarioLayoutVariant;
		}
	}

	const string groupId = "spawn.mario" + std::to_string(stage) + ".source";
	const auto& groups = m_SpawnGroupBootstrap.Get_Groups();
	auto definition = groups.begin();

	for (; definition != groups.end(); ++definition)
	{
		const auto& group = *definition;

		if (group.strSpawnGroupId == groupId)
		{
			break;
		}
	}

	if (definition == groups.end())
	{
		m_strStatus = "Mario source spawn group missing: " + groupId;
		return 0u;
	}

	// 판단 1. 기존 그룹을 변경하거나 새 실행을 승인하기 전에 모든 기준점을 검사한다.
	for (const auto& wave : definition->Waves)
	{
		for (const auto& entry : wave.Entries)
		{
			const auto* anchor = m_SpawnGroupBootstrap.Find_Anchor(entry.strAnchorId);
			SERVER_NAV_POINT ground{};

			if (!anchor || !m_SpawnGroupBootstrap.Find_Profile(entry.strArchetypeId) ||
				!m_ServerNavigation.Sample_Position(anchor->fPositionX, anchor->fPositionZ, ground) ||
				std::abs(ground.y - anchor->fPositionY) > .25f)
			{
				m_strStatus = "Mario source anchor/profile rejected: " + entry.strAnchorId;
				return 0u;
			}
		}
	}

	Reset_MarioStageObjects(stage);

	if (!m_SpawnGroupRuntime.Activate(groupId))
	{
		m_strStatus = "Mario source spawn activation failed: " + groupId;
		return 0u;
	}

	return m_KoukuMario.Roll_LayoutVariant();
}

// 호출 · CGameRoom::Begin_MarioStageObjects, CGameRoom::Cleanup_EmptyMarioStages
void CGameRoom::Reset_MarioStageObjects(const uint8_t stage)
{
	m_KoukuMario.Reset_Balls(stage);

	const string groupId = "spawn.mario" + std::to_string(stage) + ".source";

	for (auto entity = m_WorldEntities.begin(); entity != m_WorldEntities.end();)
	{
		// 판단 1. 초기화하려는 마리오 단계의 스폰 그룹에 속한 개체만 제거한다. 다른 단계가 동시에 사용 중인 개체를 남긴다.
		if (entity->strSpawnGroupId != groupId)
		{
			++entity;
			continue;
		}

		m_CombatObjectRuntime.Cancel_Source(entity->iNetEntityId);
		Broadcast_WorldEntityDespawned(entity->iNetEntityId);
		entity = m_WorldEntities.erase(entity);
	}

	if (!Broadcast_CombatObjectLifecycle())
	{
		Mark_RuntimeFailure("mario.reset.combat-object-lifecycle");
	}

	(void)m_SpawnGroupRuntime.Reset_Group(groupId);
}

bool CGameRoom::Has_HumanAtStage(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, uint8_t stage)
{
	for (const auto& pair : entries)
	{
		if (pair.second.Is_Human() && pair.second.iMarioStage == stage && pair.second.iCurrentHp)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Update_TriggersAndTransfers(GameRoom_FixedTick.cpp)
void CGameRoom::Cleanup_EmptyMarioStages()
{
	if (m_eWorldId != LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA)
	{
		return;
	}

	// 판단 1. 마리오 1~4단계별로 참가자가 남았는지 따로 확인한다. 바깥에 사람이 없다는 이유로 다른 단계의 진행 상태를 정리하지 않는다.
	for (uint8_t stage = 1u; stage <= 4u; ++stage)
	{
		const bool occupied = Has_HumanAtStage(m_Players, stage);

		if (!occupied && m_SpawnGroupRuntime.Is_ActiveOrCompleted("spawn.mario" + std::to_string(stage) + ".source"))
		{
			Reset_MarioStageObjects(stage);
		}
	}
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Update_MarioMoveGoal(SERVER_PLAYER& player, const uint32_t updateTick)
{
	if (0u == player.iMarioStage)
	{
		return;
	}

	// 판단 1. 레일이 준비되지 않았거나 입력 유효 틱이 지났으면 목표 이동을 중지한다. 마지막 방향 입력 하나로 계속 이동하지 않게 한다.
	if (!player.bMarioRailReady || 0u == player.iMarioMoveExpiryTick ||
		Has_ReachedServerTick(updateTick, player.iMarioMoveExpiryTick))
	{
		player.iMarioMoveExpiryTick = 0u;
		player.fMarioDirectionX = player.fMarioDirectionZ = 0.f;
		player.hasMoveGoal = false;
		player.MovePath.clear();
		player.iMovePathIndex = 0u;
		return;
	}

	/* 좌우 이동은 일반 한 걸음 이동과 충돌 검사를 사용한다. 틈 앞에서
		멈춰야 하므로 Find_Path로 A* 우회 경로를 만들지 않는다. */
	if (!player.MovePath.empty())
	{
		player.MovePath.clear();
	}

	player.iMovePathIndex = 0u;
	player.fMoveGoalX = player.fPositionX + player.fMarioDirectionX * 0.75f;
	player.fMoveGoalZ = player.fPositionZ + player.fMarioDirectionZ * 0.75f;
	Project_MarioRailPoint(player, player.fMoveGoalX, player.fMoveGoalZ);
	player.hasMoveGoal = true;
}

// 호출 · CGameRoom::Update_MarioControlState, CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
bool CGameRoom::Configure_MarioRail(SERVER_PLAYER& player, const string& arrivalPlacementId)
{
	if (0u == player.iMarioStage || player.iMarioStage > 4u || player.TriggerMove.isActive ||
		!std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionZ))
	{
		return false;
	}

	auto lane = MARIO_LANES.begin();

	for (; lane != MARIO_LANES.end(); ++lane)
	{
		const MARIO_LANE_BINDING& candidate = *lane;

		if (candidate.stage == player.iMarioStage && arrivalPlacementId == candidate.arrival)
		{
			break;
		}
	}

	const auto* arrival = lane == MARIO_LANES.end() ? nullptr : Find_Placement(lane->arrival);
	const auto* exit = lane == MARIO_LANES.end() ? nullptr : Find_Placement(lane->exit);

	// 판단 1. 승인한 Stage의 도착점은 레일 정보로 사용한다. F1 진입을 포함해 비활성
	// 이동 상자는 ServerTriggerSystem의 진입 검사에서 계속 제외한다.
	if (nullptr == arrival || nullptr == exit || !exit->isEnabled ||
		WORLD_BOOTSTRAP_KIND::TRIGGER_BOX != arrival->eKind || WORLD_BOOTSTRAP_KIND::TRIGGER_BOX != exit->eKind ||
		arrival->TriggerActions.size() != 1u ||
		WORLD_TRIGGER_ACTION_KIND::MOVE_PLAYER != arrival->TriggerActions.front().eKind)
	{
		player.bMarioRailReady = false;
		std::cout << "[MarioRail] invalid authored binding: " << arrivalPlacementId << '\n';
		return false;
	}

	const double dx = static_cast<double>(exit->fPositionX) - player.fPositionX;
	const double dz = static_cast<double>(exit->fPositionZ) - player.fPositionZ;
	const double length = std::hypot(dx, dz);

	if (!std::isfinite(length) || length < 0.1)
	{
		player.bMarioRailReady = false;
		std::cout << "[MarioRail] unusable arrival-to-exit axis: " << arrivalPlacementId << '\n';
		return false;
	}

	player.fMarioRailOriginX = player.fPositionX;
	player.fMarioRailOriginZ = player.fPositionZ;
	player.fMarioRailRightX = static_cast<float>(dx / length) * lane->rightSign;
	player.fMarioRailRightZ = static_cast<float>(dz / length) * lane->rightSign;
	player.strMarioRailArrivalId = arrivalPlacementId;
	player.bMarioRailReady = true;
	player.iMarioMoveExpiryTick = 0u;
	player.fMarioDirectionX = player.fMarioDirectionZ = 0.f;

	return true;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_SET_MADNESS_FORM를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugSetMadnessForm(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_SET_MADNESS_FORM& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	S2C_DEBUG_SET_MADNESS_FORM_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
	result.eResult = DEBUG_MADNESS_FORM_RESULT::REJECTED_SESSION;

	const auto binding = m_PlayerIdBySessionId.find(sessionId);
	const auto player = binding == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(binding->second);

	// 판단 1. 디버그 광기 변경은 현재 세션이 소유한 플레이어에 한해 적용한다. 바인딩 실패는 명시적 결과로 돌려주고 다른 대상의 변신을 건드리지 않는다.
	if (player != m_Players.end() && player->second.iSessionId == sessionId)
	{
		result = Apply_DebugMadnessForm(player->second, request);
	}

	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_SET_MADNESS_FORM_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT CGameRoom::Reject_MadnessForm(
	SERVER_PLAYER& player,
	LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT& result,
	const LostArk::Shared::DEBUG_MADNESS_FORM_RESULT reason)
{
	result.eResult = reason;
	player.LastDebugMadnessFormResult = result;

	return result;
}

// 호출 · CGameRoom::Handle_DebugSetMadnessForm
LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT CGameRoom::Apply_DebugMadnessForm(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_DEBUG_SET_MADNESS_FORM& request)
{
	S2C_DEBUG_SET_MADNESS_FORM_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
	result.eActiveForm = player.eMadnessForm;
#ifndef _DEBUG
	result.eResult = DEBUG_MADNESS_FORM_RESULT::REJECTED_DISABLED;
	return result;
#else
	if (request.eWorldId != m_eWorldId)
	{
		result.eResult = DEBUG_MADNESS_FORM_RESULT::REJECTED_WRONG_WORLD;
		return result;
	}
	const auto& previous = player.LastDebugMadnessFormResult;
	// 판단 1. 같은 요청 번호면 지난 광기 형태 변경 결과를 돌려준다. 재전송으로 변신 시간이나 이후 만료 시각을 연장하지 않는다.
	if (0u != request.iRequestSequence && request.iRequestSequence == previous.iRequestSequence)
	{
		return previous;
	}
	if (!Is_NewerSequence(request.iRequestSequence, previous.iRequestSequence))
	{
		result.eResult = DEBUG_MADNESS_FORM_RESULT::REJECTED_STALE_SEQUENCE;
		return result;
	}

	/* 변신은 보이는 몸체만 바꾼다. 사망·낙하·붙잡힘·패턴
	구속 중에는 현재 동작을 위해 저작한 몸체를 유지한다. */
	if (0u != player.iMarioStage || 0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction ||
		PLAYER_ACTION_STATE::FALLING == player.eAction || PLAYER_ACTION_STATE::GRABBED == player.eAction ||
		player.bPatternBound || INVALID_NET_ENTITY_ID != player.iAttachmentOwnerNetEntityId)
	{
		return Reject_MadnessForm(player, result, DEBUG_MADNESS_FORM_RESULT::REJECTED_PLAYER_STATE);
	}
	if (request.eForm == player.eMadnessForm)
	{
		return Reject_MadnessForm(player, result, DEBUG_MADNESS_FORM_RESULT::REJECTED_SAME_FORM);
	}
	player.Clear_KoukuInteractionState();
	player.eMadnessForm = request.eForm;
	if (PLAYER_MADNESS_FORM::NORMAL == request.eForm && nullptr != Active_KoukuPlayerLedger())
	{
		player.iKoukuSuppressedPatternSequence = Active_KoukuPlayerLedger()->iPatternSequence;
	}
	player.eAction = PLAYER_ACTION_STATE::NONE;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.TriggerMove = {};
	player.iActionStartTick = 0u;
	player.fActionElapsedSeconds = 0.f;
	player.PendingCommand.Clear();
	result.eResult = DEBUG_MADNESS_FORM_RESULT::ACCEPTED;
	result.eActiveForm = player.eMadnessForm;
	player.LastDebugMadnessFormResult = result;
	return result;
#endif
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_INTERACTION_SLOT를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · Run_ServerCardMazeContractTests(ServerGameplayContractTests_CardMaze.cpp), CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp)
void CGameRoom::Handle_InteractionSlot(const SESSION_ID sessionId, const LostArk::Shared::C2S_INTERACTION_SLOT& request)
{
	const auto binding = m_PlayerIdBySessionId.find(sessionId);
	const auto player = binding == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(binding->second);

	// 판단 1. 슬롯 상호작용은 현재 세션이 소유한 플레이어와 같은 월드에서만 허용한다. 다른 방의 슬롯 번호를 지금 경기의 상호작용으로 해석하지 않는다.
	if (player == m_Players.end() || player->second.iSessionId != sessionId || request.eWorldId != m_eWorldId ||
		!Is_Valid_InteractionSlot(request.eSlot) || KOUKU_HUD_MODE::NONE == player->second.eKoukuHudMode)
	{
		return;
	}

	SERVER_PLAYER& state = player->second;

	if (KOUKU_HUD_MODE::MARIO == state.eKoukuHudMode &&
		(0u == state.iMarioStage || !state.isCombatReady || state.TriggerMove.isActive ||
		 (state.iSilenceEndTick && !Has_ReachedServerTick(m_iServerTick, state.iSilenceEndTick))))
	{
		return;
	}

	const int8_t skillIndex = state.ModeSkillIndexBySlot[static_cast<size_t>(request.eSlot)];

	if (skillIndex < 0)
	{
		m_strStatus = "KoukuSaydon interaction slot is empty in the current HUD mode";
		return;
	}

	/* 상호작용 스킬은 고정 길이 동작 하나다. 직업 스킬과 같이 다른 동작
	중 누름은 거부하고, KOUKU_INTERACTION_ACTION_MS가
	지나면 Update_Players가 NONE으로 되돌린다. */
	/* 사냥꾼의 다음 휘두르기 입력은 이미 타격을 마친 앞 동작의 회복 구간을 끊을
	수 있다. 아래의 짧은 MAZE 재사용 시간이 연속 타격 속도를 제한한다. */
	(void)Cancel_MazeHammerRecovery(state, m_iServerTick);

	if (state.bPatternBound || state.fKnockbackRemainingSeconds > 0.f || 0u == state.iCurrentHp ||
		PLAYER_ACTION_STATE::NONE != state.eAction)
	{
		m_strStatus = "KoukuSaydon interaction slot refused while another action runs";
		return;
	}

	if (!Is_NewerSequence(request.iRequestSequence, state.iLastKoukuInteractionSequence))
	{
		return;
	}

	state.iLastKoukuInteractionSequence = request.iRequestSequence;

	const SKILL_ID cooldownId =
		Kouku_InteractionCooldownSkillId(state.eKoukuHudMode, static_cast<uint32_t>(skillIndex));
	const auto cooldown = state.CooldownEndTickBySkillId.find(cooldownId);

	if (state.CooldownEndTickBySkillId.end() != cooldown &&
		!CKoukuSaydonLogicRuntime::Has_ReachedTick(m_iServerTick, cooldown->second))
	{
		return;
	}

	state.eAction = PLAYER_ACTION_STATE::INTERACTION;
	state.iCurrentSkillId = static_cast<SKILL_ID>(skillIndex);
	state.iActionStartTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;
	/* 미로에서만 휘두르는 속도에 맞춰 다음 망치를 허용한다. 나머지 모드에서는 저작된
	자세의 재사용 시간을 유지한다. */
	state.CooldownEndTickBySkillId[cooldownId] = CKoukuSaydonLogicRuntime::Add_Ticks(
		state.iActionStartTick,
		CKoukuSaydonLogicRuntime::Ticks_FromMs(
			KOUKU_HUD_MODE::MAZE == state.eKoukuHudMode ? KOUKU_MAZE_HAMMER_COOLDOWN_MS
														: KOUKU_INTERACTION_COOLDOWN_MS));
	state.fActionElapsedSeconds = 0.f;
	state.iComboStage = 0u;
	state.hasBufferedComboInput = false;
	state.hasMoveGoal = false;
	state.MovePath.clear();
	state.iMovePathIndex = 0;
	state.Clear_SkillTarget();
	state.PendingCommand.Clear();
	m_strStatus = "KoukuSaydon interaction slot started mode skill " + std::to_string(skillIndex);

	/* 댄스 정답은 재생 중인 패턴의 저작 POSE_INPUT 창이 열렸을
	때만 판정한다. Debug에서 댄스를 강제한 경우에는 자세만 재생한다. */
	if (KOUKU_HUD_MODE::DANCE == state.eKoukuHudMode && nullptr != Active_KoukuPlayerLedger())
	{
		const CGameplayCatalog* pinnedCatalog = Resolve_KoukuProductCatalog();
		string status;
		const BOSS_PATTERN_DEFINITION* pattern = nullptr == pinnedCatalog
													 ? nullptr
													 : CKoukuSaydonBrain::Find_AnimationOnlyPattern(
														   *pinnedCatalog,
														   Active_KoukuPlayerLedger()->strPatternId,
														   status);

		if (nullptr != pattern)
		{
			(void)CKoukuSaydonLogicRuntime::Record_InteractionSlot(
				*Active_KoukuPlayerLedger(),
				*pattern,
				state,
				request.eSlot,
				status);
			m_strStatus = "KoukuSaydon dance input: " + status;
		}
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_SET_KOUKU_HUD_MODE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugSetKoukuHudMode(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_SET_KOUKU_HUD_MODE& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
	result.eResult = DEBUG_KOUKU_HUD_MODE_RESULT::REJECTED_SESSION;

	const auto binding = m_PlayerIdBySessionId.find(sessionId);
	const auto player = binding == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(binding->second);

	// 판단 1. HUD 모드 변경 명령이 현재 세션의 플레이어에 대응할 때만 적용 결과를 계산한다. 다른 참가자에게 같은 HUD 명령을 보내지 않는다.
	if (player != m_Players.end() && player->second.iSessionId == sessionId)
	{
		result = Apply_DebugKoukuHudMode(player->second, request);
	}

	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

// 호출 · CGameRoom::Handle_DebugSetKoukuHudMode
LostArk::Shared::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT CGameRoom::Apply_DebugKoukuHudMode(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_DEBUG_SET_KOUKU_HUD_MODE& request)
{
	S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
	result.eActiveOverride = player.eDebugKoukuHudModeOverride;

	if (request.eWorldId != m_eWorldId)
	{
		result.eResult = DEBUG_KOUKU_HUD_MODE_RESULT::REJECTED_WRONG_WORLD;
		return result;
	}
#ifndef _DEBUG
	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA ||
		(KOUKU_HUD_MODE::NONE != request.eMode && KOUKU_HUD_MODE::MARIO != request.eMode &&
		 KOUKU_HUD_MODE::MAZE != request.eMode))
	{
		result.eResult = DEBUG_KOUKU_HUD_MODE_RESULT::REJECTED_UNSUPPORTED_MODE;
		return result;
	}
#endif
	const auto& previous = player.LastDebugKoukuHudModeResult;

	if (0u != request.iRequestSequence && request.iRequestSequence == previous.iRequestSequence)
	{
		return previous;
	}

	if (!Is_NewerSequence(request.iRequestSequence, previous.iRequestSequence))
	{
		result.eResult = DEBUG_KOUKU_HUD_MODE_RESULT::REJECTED_STALE_SEQUENCE;
		return result;
	}

	/* 광대 HUD는 광기 변신 상태가 결정한다. 마리오·미로·댄스
	HUD는 기믹 전에도 슬롯 클립을 점검할 수 있도록
	강제로 띄울 수 있다. 실제 댄스 패턴이 진행 중이면
	그 패턴의 배치를 우선한다. */
	if (KOUKU_HUD_MODE::NONE != request.eMode && KOUKU_HUD_MODE::POLYMORPH != request.eMode &&
		KOUKU_HUD_MODE::MARIO != request.eMode && KOUKU_HUD_MODE::MAZE != request.eMode &&
		KOUKU_HUD_MODE::DANCE != request.eMode)
	{
		result.eResult = DEBUG_KOUKU_HUD_MODE_RESULT::REJECTED_UNSUPPORTED_MODE;
		player.LastDebugKoukuHudModeResult = result;
		return result;
	}

	if (0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction ||
		PLAYER_ACTION_STATE::FALLING == player.eAction || PLAYER_ACTION_STATE::GRABBED == player.eAction ||
		player.bPatternBound)
	{
		result.eResult = DEBUG_KOUKU_HUD_MODE_RESULT::REJECTED_UNSUPPORTED_MODE;
		player.LastDebugKoukuHudModeResult = result;
		return result;
	}

	// 판단 1. F1 Mario가 임시로 바꾸기 전 form을 보관한다. 반복 적용과 진행 중 stage는 최초 복귀값을 유지한다.
	if (KOUKU_HUD_MODE::MARIO == request.eMode && !player.iMarioStage &&
		KOUKU_HUD_MODE::MARIO != player.eDebugKoukuHudModeOverride)
	{
		player.ePreMarioForm = player.eMadnessForm;
	}

	player.Clear_KoukuInteractionState();

	if (nullptr != Active_KoukuPlayerLedger())
	{
		player.iKoukuSuppressedPatternSequence = Active_KoukuPlayerLedger()->iPatternSequence;
	}

	player.eMadnessForm = (KOUKU_HUD_MODE::NONE == request.eMode || KOUKU_HUD_MODE::MAZE == request.eMode)
							  ? PLAYER_MADNESS_FORM::NORMAL
							  : PLAYER_MADNESS_FORM::CLOWN;
	player.iMadnessFormEndTick = 0u;
	player.eAction = PLAYER_ACTION_STATE::NONE;
	player.iCurrentSkillId = INVALID_SKILL_ID;
	player.Clear_SkillTarget();
	player.iComboStage = 0u;
	player.hasBufferedComboInput = false;
	player.TriggerMove = {};
	player.iActionStartTick = 0u;
	player.fActionElapsedSeconds = 0.f;
	player.PendingCommand.Clear();
	player.eDebugKoukuHudModeOverride = request.eMode;
	result.eResult = DEBUG_KOUKU_HUD_MODE_RESULT::ACCEPTED;
	result.eActiveOverride = player.eDebugKoukuHudModeOverride;
	player.LastDebugKoukuHudModeResult = result;

	return result;
}

// 호출 · CGameRoom::Update_BossesAndSupport(GameRoom_FixedTick.cpp)
void CGameRoom::Update_KoukuPlayerModes(const uint32_t serverTick)
{
	const BOSS_ENCOUNTER_MADNESS_POLICY* policy =
		WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId
			? m_GameplayCatalog.Active().Find_KoukuMadnessPolicy(string(KOUKUSAYDON_G1_ENCOUNTER_ID))
			: nullptr;
	const KOUKUSAYDON_LOGIC_LEDGER* ledger = nullptr;

	// 판단 1. 실행 중인 기믹이 플레이어 모드를 소유하면 그 실행의 장부를 사용한다. 현재 카탈로그 기본 정책만으로 기믹 상태를 덮지 않게 한다.
	if (nullptr != Active_KoukuPlayerLedger())
	{
		ledger = Active_KoukuPlayerLedger();

		if (const auto* product = Resolve_KoukuProductCatalog())
		{
			policy = product->Find_KoukuMadnessPolicy(string(KOUKUSAYDON_G1_ENCOUNTER_ID));
		}
	}

	CKoukuSaydonLogicRuntime::Update_PlayerModes(m_Players, ledger, policy, serverTick);

	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId)
	{
		return;
	}

	bool mazeExpired = false;

	for (auto& [id, player] : m_Players)
	{
		const bool mario = player.iMarioStage != 0u;
		const bool maze = player.eKoukuAreaHudMode == KOUKU_HUD_MODE::MAZE &&
						  m_KoukuCardMaze.Board.Get_Phase() != CKoukuCardMazeRuntime::PHASE::COMPLETE;

		if (!player.Is_Human() || !player.iCurrentHp || (!mario && !maze))
		{
			player.iKoukuMinigameEndTick = 0u;
			continue;
		}

		if (!player.iKoukuMinigameEndTick)
		{
			player.iKoukuMinigameEndTick = Add_ServerTicksSkippingReservedZero(serverTick, 90u * SERVER_TICK_HZ);
		}

		if (!Has_ReachedServerTick(serverTick, player.iKoukuMinigameEndTick))
		{
			continue;
		}

		if (maze)
		{
			mazeExpired = true;
			continue;
		}

		SERVER_WORLD_TO_PLAYER_HIT death{};
		death.iRawDamage = player.iCurrentHp;
		death.iServerTick = serverTick;
		death.bEncounterWipe = death.bIgnoreDefense = death.bIgnoreCounter = true;
		(void)
			CServerCombatHitRuntime::Apply_WorldToPlayer(player, death, m_GameplayCatalog.Active(), m_TickDamageEvents);
		player.iKoukuMinigameEndTick = 0u;
		Update_MarioControlState(player);
	}

	// 판단 2. 미로 제한 시간이 끝나면 살아 있는 사람만 골라 복귀 처리를 진행한다. 가이드나 이미 죽은 참가자에게 같은 강제 전이를 걸지 않는다.
	if (mazeExpired)
	{
		for (auto& [id, player] : m_Players)
		{
			if (!player.Is_Human() || !player.iCurrentHp)
			{
				continue;
			}

			SERVER_WORLD_TO_PLAYER_HIT death{};
			death.iRawDamage = player.iCurrentHp;
			death.iServerTick = serverTick;
			death.bEncounterWipe = death.bIgnoreDefense = death.bIgnoreCounter = true;
			(void)CServerCombatHitRuntime::Apply_WorldToPlayer(
				player,
				death,
				m_GameplayCatalog.Active(),
				m_TickDamageEvents);
			player.iKoukuMinigameEndTick = 0u;
		}

		Reset_CardMaze();
		m_strStatus = "Card maze exceeded its ninety-second escape deadline; party defeated";
	}
}

// 주요 호출 · CGameRoom::Spawn_GatePlacement(GameRoom_GateProgress.cpp), CGameRoom::Start_KoukuRaidCombat(GameRoom_KoukuRaidFlow.cpp)
void CGameRoom::Apply_KoukuGateEntryCard(SERVER_PLAYER& player, const SERVER_WORLD_ENTITY& boss)
{
	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId)
	{
		return;
	}

	// 판단 1. 첫 관문 카드 배정은 지정된 쿠크·세이튼 보스에만 속한다. 다른 보스에서는 이전 카드 배정을 비워 다음 관문에 남지 않게 한다.
	if ("BOSS_KOUKUSAYDON_G1_KOUKU" != boss.strArchetypeId && "BOSS_KOUKUSAYDON_G1_SAYDON" != boss.strArchetypeId)
	{
		player.Clear_KoukuAssignedCard();
		return;
	}

	uint8_t used = 0u;

	for (const auto& [id, other] : m_Players)
	{
		if (other.Is_Guide() || id == player.iPlayerId)
		{
			continue;
		}

		const auto symbol = static_cast<uint8_t>(other.eMechanicCardSymbol);

		if (symbol >= 1u && symbol <= 4u)
		{
			used |= static_cast<uint8_t>(1u << (symbol - 1u));
		}
	}

	const auto symbol = static_cast<uint8_t>(player.eMechanicCardSymbol);

	if (symbol >= 1u && symbol <= 4u && (used & (1u << (symbol - 1u))))
	{
		player.Clear_KoukuAssignedCard();
	}

	CKoukuSaydonLogicRuntime::Assign_EncounterCard(player, boss.iNetEntityId, m_iServerTick, used);
}

bool CGameRoom::Has_ActiveWorldCue(
	vector<KOUKU_DAMAGEABLE_WORLD_CUE>& entries, LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& message, auto& target)
{
	for (const auto& cue : entries)
	{
		if (cue.Play.iRunEpoch == message.iRunEpoch && cue.Play.strMemberId == message.strMemberId &&
			cue.Play.strCueId == target->second)
		{
			return true;
		}
	}

	return false;
}

size_t CGameRoom::Remove_BossTriggers(vector<KOUKU_PENDING_MECHANIC_TRIGGER>& entries, SERVER_WORLD_ENTITY& boss)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& trigger = *it;

		// 판단 1. 같은 보스라도 다른 패턴 회차의 기믹 트리거는 계속 필요할 수 있다. 정리할 때 보스 번호와 패턴 회차를 같이 맞춘다.
		if (trigger.iBossEntityId == boss.iNetEntityId && trigger.iPatternSequence == boss.iPatternSequence)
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

// 호출 · CGameRoom::Update_KoukuPatternTails(GameRoom_KoukuTest.cpp), CGameRoom::Update_KoukuSaydonBoss(GameRoom_KoukuSimulation.cpp)
bool CGameRoom::Apply_KoukuLogicOutput(
	const KOUKUSAYDON_LOGIC_OUTPUT& output, SERVER_WORLD_ENTITY& boss, const uint32_t serverTick)
{
	auto* member = Find_KoukuTestMember(boss.iNetEntityId, boss.iPatternSequence);

	if (!member)
	{
		return false;
	}

	// 판단 1. 쿠크 로직이 요청한 포획 대상을 네트워크 엔티티 번호로 방의 플레이어에 대응시킨 뒤 실제 붙잡힘 상태를 반영한다.
	for (const auto& request : output.CaptureRequests)
	{
		const auto player = m_PlayerIdByEntityId.find(request.iPlayerNetEntityId);

		if (player == m_PlayerIdByEntityId.end() || request.iWindowIndex >= member->LogicLedger.Windows.size() ||
			member->LogicLedger.iPatternSequence != boss.iPatternSequence ||
			member->LogicLedger.Windows[request.iWindowIndex].iHoldEndTick != request.iHoldEndTick)
		{
			m_strStatus = "Kouku capture candidate lost its owning Hold window";
			continue;
		}

		if (Capture_PlayerAttachment(
				request.iPlayerNetEntityId,
				boss.iNetEntityId,
				request.eAttachmentSlot,
				serverTick,
				request.iHoldEndTick,
				boss.iPatternSequence))
		{
			member->LogicLedger.Windows[request.iWindowIndex].Answers[player->second] =
				KOUKUSAYDON_LOGIC_ANSWER::SUCCESS;
			member->LogicLedger.Windows[request.iWindowIndex].InsidePlayers.insert(player->second);
		}
		else
		{
			m_strStatus = "Kouku capture candidate was no longer eligible at room commit";
		}
	}

	for (const auto& trigger : output.MechanicTriggers)
	{
		m_PendingKoukuMechanicTriggers.push_back({boss.iNetEntityId, boss.iPatternSequence, trigger});
	}

	if (output.BingoLineCompletion.has_value() && m_KoukuBingo.Duration.iLastLineJudgementTick)
	{
		m_KoukuBingo.Duration.bLastLineCompletionSucceeded = *output.BingoLineCompletion;
	}

	for (const KOUKUSAYDON_LOGIC_WORLD_PLAY& play : output.WorldSequencePlays)
	{
		S2C_WORLD_SEQUENCE_PLAY message;
		message.strSequenceInstanceId = play.strInstanceId;
		message.strTargetSequenceInstanceId = play.strTargetSequenceInstanceId;
		message.fPlaybackSpeed = play.fPlaybackSpeed;
		message.fPositionOffsetX = play.fPositionOffsetX;
		message.fPositionOffsetY = play.fPositionOffsetY;
		message.fPositionOffsetZ = play.fPositionOffsetZ;
		message.iDurationMs = play.iDurationMs;
		message.iRunEpoch = m_KoukuSaydonPatternTest.iRoomTestEpoch;
		message.strMemberId = member->strMemberId;
		message.strCueId =
			"world." + std::to_string(boss.iPatternSequence) + "." + std::to_string(member->iNextWorldCue++);
		message.strOccurrenceId = play.strOccurrenceId;
		message.iStartTick = play.iStartTick ? play.iStartTick : serverTick;
		message.iServerTick = serverTick;
		message.iBossNetEntityId = boss.iNetEntityId;
		message.iPatternSequence = boss.iPatternSequence;

		if (play.CombatBody && !play.bAuthoredMadness)
		{
			message.bUntilDestroyed = true;
			message.iDurationMs = 0u;
		}

		// 판단 2. 월드 동작이 실제 배치 변환을 소유하면 메시지의 존재 표시와 좌표를 채운다. 표시만 있고 변환이 비어 있는 패킷을 만들지 않는다.
		if (play.Placement)
		{
			const auto& placement = *play.Placement;
			message.bHasPlacement = true;
			message.fWorldPositionX = placement.fPositionX;
			message.fWorldPositionY = placement.fPositionY;
			message.fWorldPositionZ = placement.fPositionZ;
			message.fWorldRotationXDegrees = placement.fRotationXDegrees;
			message.fWorldRotationYDegrees = placement.fRotationYDegrees;
			message.fWorldRotationZDegrees = placement.fRotationZDegrees;
			message.fWorldScaleX = placement.fScaleX;
			message.fWorldScaleY = placement.fScaleY;
			message.fWorldScaleZ = placement.fScaleZ;
		}

		if (play.CombatBody && !Stage_KoukuWorldBody(*play.CombatBody, message, play.bAuthoredMadness))
		{
			continue;
		}

		// 판단 3. 기존 시퀀스에 붙여 재생할 동작은 대상 occurrence가 있으면 그것으로, 없으면 인스턴스 ID로 현재 큐를 찾는다. 같은 자산을 재사용한 배치를 구별한다.
		if (!play.strTargetSequenceInstanceId.empty())
		{
			const auto& cues =
				play.strTargetWorldOccurrenceId.empty() ? member->WorldCueByInstance : member->WorldCueByOccurrence;
			const auto target = cues.find(
				play.strTargetWorldOccurrenceId.empty() ? play.strTargetSequenceInstanceId
														: play.strTargetWorldOccurrenceId);

			if (target == cues.end())
			{
				m_strStatus = "World motion target has no owned occurrence";
				continue;
			}

			if (Has_ActiveWorldCue(m_KoukuDamageableWorldCues, message, target))
			{
				m_strStatus = "Damageable World Object cannot be retargeted to an unbaked motion";
				continue;
			}

			message.strTargetCueId = target->second;
		}
		else
		{
			member->WorldCueByInstance[play.strInstanceId] = message.strCueId;

			if (!play.strOccurrenceId.empty())
			{
				member->WorldCueByOccurrence[play.strOccurrenceId] = message.strCueId;
			}
		}

		m_KoukuSaydonPatternTest.WorldPlays.push_back(message);
		Broadcast_OwnedWorldSequence(message);
	}

	/* 후속 패턴을 실행 중인 슬롯 바로 뒤에 끼우고 한 틱 뒤
	전환한다. 전체 재생과 선택 재생 모두 같은 후속 패턴으로 이어진다. */
	auto* scheduleMember = Find_KoukuTestMember(boss.iNetEntityId);

	if (!scheduleMember)
	{
		scheduleMember = member;
	}

	const bool resumeCompleted = scheduleMember->bCompleted && !output.FollowupPatternIds.empty();
	size_t insertAt = scheduleMember->iPatternIndex + 1u;

	for (const string& followup : output.FollowupPatternIds)
	{
		if (insertAt > scheduleMember->PatternIds.size())
		{
			break;
		}

		scheduleMember->PatternIds.insert(scheduleMember->PatternIds.begin() + insertAt, followup);
		scheduleMember->TransitionTicks.insert(scheduleMember->TransitionTicks.begin() + (insertAt - 1u), 1u);

		if (scheduleMember->bParentSequenceStarted && !scheduleMember->bParentSequenceLoops &&
			scheduleMember->iPatternIndex <= scheduleMember->iParentLastIndex)
		{
			// 카운터 뒤에 저작된 그로기 패턴도 끝까지 처리해야 할 자식 하나로 센다.
			// 마리오 Parent에 남은 패턴은 계속 진행한다.
			++scheduleMember->iParentLastIndex;
			++scheduleMember->iCompletionChainCount;
		}

		++insertAt;
	}

	if (resumeCompleted)
	{
		++scheduleMember->iPatternIndex;
		scheduleMember->bCompleted = false;
		scheduleMember->ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
		scheduleMember->iNextStartTick = CKoukuSaydonLogicRuntime::Add_Ticks(serverTick, 1u);
		m_KoukuSaydonPatternTest.ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
	}

	if (!output.strStatus.empty())
	{
		m_strStatus = "KoukuSaydon logic: " + output.strStatus;
	}

	if (!output.bEndPatternEarly)
	{
		return false;
	}

	if (output.bCounterSuccessLanded || output.bStaggerSuccess)
	{
		// 카운터나 무력화가 성공하면 해당 멤버의 위험 판정을 즉시 끊는다. 자연
		// 종료 때 남길 수 있는 잔여 동작도 중단 시에는 제거한다.
		Stop_KoukuWorldOwner(member->strMemberId);
		m_CombatObjectRuntime.Cancel_Source(boss.iNetEntityId);

		Remove_BossTriggers(m_PendingKoukuMechanicTriggers, boss);
	}

	m_KoukuSaydonBrain.Complete_Pattern(boss, serverTick);

	return true;
}

// 호출 · CGameRoom::Commit_KoukuMarioEntries(GameRoom_KoukuTest.cpp)
bool CGameRoom::Enter_MarioFromPattern(SERVER_PLAYER& player, const uint8_t stage)
{
	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || stage < 1u || stage > 4u ||
		!CKoukuSaydonLogicRuntime::Can_EnterMarioEntry(player))
	{
		return false;
	}

	const auto* intro = Find_Placement("Mario" + std::to_string(stage) + "_Intro");
	SERVER_NAV_POINT ground;

	// 판단 1. 마리오 입장 위치는 켜진 트리거이면서 실제 보행 좌표여야 한다. 유효한 목적지를 얻기 전에 플레이어를 단계 안으로 옮기지 않는다.
	if (!intro || !intro->isEnabled || intro->eKind != WORLD_BOOTSTRAP_KIND::TRIGGER_BOX ||
		!m_ServerNavigation.Is_PointWalkableExact(intro->fPositionX, intro->fPositionZ) ||
		!m_ServerNavigation.Sample_Position(intro->fPositionX, intro->fPositionZ, ground))
	{
		m_strStatus = "Mario entry destination is unavailable in published navigation";
		return false;
	}

	SERVER_PLAYER candidate = player;
	candidate.fPositionX = ground.x;
	candidate.fPositionY = ground.y;
	candidate.fPositionZ = ground.z;

	if (!CServerTriggerSystem::Contains_Placement(*intro, candidate) || !m_ServerCollisionSystem.Is_PlayerPositionClear(
																			candidate.fPositionX,
																			candidate.fPositionY,
																			candidate.fPositionZ,
																			player.iNetEntityId))
	{
		m_strStatus = "Mario entry destination is outside the Intro box or blocked";
		return false;
	}

	// 분리한 플레이어 사본에서 동작 중단 결과를 먼저 계산한다. 디버그
	// 순간이동은 실제 객체와 트리거 점유까지 취소하므로 사전 검사에서 호출하지 않는다.
	candidate.Clear_MarioControl();
	Reset_MarioContactAction(candidate);
	Update_MarioControlState(candidate);

	if (candidate.iMarioStage != stage)
	{
		return false;
	}

	m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
	m_ServerTriggerSystem.Remove_Player(player.iPlayerId);
	player = std::move(candidate);

	return true;
}

// 주요 호출 · CGameRoom::Apply_DebugTeleportToPosition, CGameRoom::Enter_KoukuRaidCombat(GameRoom_GateProgress.cpp)
LostArk::Shared::DEBUG_TELEPORT_RESULT CGameRoom::Validate_DebugTeleportDestination(
	const SERVER_PLAYER& player,
	const LostArk::Shared::C2S_DEBUG_TELEPORT_TO_POSITION& request,
	SERVER_NAV_POINT& ground,
	const LostArk::Shared::NET_ENTITY_ID ignoredBodyId)
{
	// 판단 1. 이미 죽었거나 낙하 중인 플레이어 등 스스로 옮길 수 없는 상태는 디버그 위치 지정보다 우선한다. 기존 전투 상태를 위치 명령으로 우회하지 않게 한다.
	if (0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction ||
		PLAYER_ACTION_STATE::FALLING == player.eAction || PLAYER_ACTION_STATE::GRABBED == player.eAction ||
		player.bPatternBound || INVALID_NET_ENTITY_ID != player.iAttachmentOwnerNetEntityId)
	{
		return (DEBUG_TELEPORT_RESULT::REJECTED_PLAYER_STATE);
	}

	if (!std::isfinite(request.fPositionX) || !std::isfinite(request.fPositionY) ||
		!std::isfinite(request.fPositionZ) || std::abs(request.fPositionX) > 100000.f ||
		std::abs(request.fPositionY) > 100000.f || std::abs(request.fPositionZ) > 100000.f)
	{
		return (DEBUG_TELEPORT_RESULT::REJECTED_INVALID_POSITION);
	}

	if (!m_ServerNavigation.Is_PointWalkableExact(request.fPositionX, request.fPositionZ) ||
		!m_ServerNavigation.Sample_Position(request.fPositionX, request.fPositionZ, ground))
	{
		return (DEBUG_TELEPORT_RESULT::REJECTED_NAVIGATION);
	}

	/* 높이는 단층 서버 격자가 결정한다. 같은 XZ의
	지붕이나 다른 층이 엉뚱한 바닥으로 연결되지 않도록,
	메시와 격자 샘플의 높이 차는 1m까지만 허용한다. */
	constexpr float MAX_PICKED_GROUND_HEIGHT_ERROR = 1.f;

	if (!std::isfinite(ground.y) || std::abs(request.fPositionY - ground.y) > MAX_PICKED_GROUND_HEIGHT_ERROR)
	{
		return (DEBUG_TELEPORT_RESULT::REJECTED_HEIGHT);
	}

	Refresh_PlayerBlockingBodies();

	if (!m_ServerCollisionSystem.Is_PlayerPositionClear(
			ground.x,
			ground.y,
			ground.z,
			ignoredBodyId == INVALID_NET_ENTITY_ID ? player.iNetEntityId : ignoredBodyId))
	{
		return (DEBUG_TELEPORT_RESULT::REJECTED_COLLISION);
	}

	return DEBUG_TELEPORT_RESULT::ACCEPTED;
}

// 방 틱이 호출한다. 소유자 활동이 끝나도 독립 Debug 망치와 기존 폭탄 슬롯의 시계는 계속 처리한다.
// 호출 · CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_KoukuBingo(const uint32_t tick)
{
	if (WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId)
	{
		return;
	}

	const SERVER_WORLD_ENTITY* owner = Update_BingoOwner(tick);
	auto& duration = m_KoukuBingo.Duration;

	// 판단 1. 빙고 소유자가 있을 때 보드 활성화를 확인하되 나머지 갱신은 계속한다. 이미 낸 폭탄과 독립 디버그 망치가 소유자 종료와 함께 멈추지 않게 한다.
	if (owner)
	{
		Activate_KoukuBingoBoard(tick);
	}

	const bool activeWindow =
		owner && duration.bActivated && (!duration.iEndTick || !Has_ReachedServerTick(tick, duration.iEndTick));

	// 판단 2. 이번 빙고의 소유 보스를 확인한 뒤에만 판 위의 생존 참가자를 모은다. 소유 실행이 없는 판에서 폭탄이나 망치의 표적을 정하지 않는다.
	if (owner)
	{
		BINGO_BOARD_TARGETS targets;

		for (auto& [id, player] : m_Players)
		{
			if (player.iCurrentHp && player.eAction != PLAYER_ACTION_STATE::DEAD &&
				Is_KoukuBingoCell(Kouku_BingoCellAt(player.fPositionX, player.fPositionZ)))
			{
				targets.Players.push_back(&player);
			}
		}

		if (activeWindow && Has_ReachedServerTick(tick, duration.iNextHammerTick))
		{
			Start_BingoHammers(tick);
		}

		targets.pCatalog = Resolve_KoukuProductCatalog();
		targets.pMadness =
			targets.pCatalog ? targets.pCatalog->Find_KoukuMadnessPolicy("ENCOUNTER_KOUKUSAYDON_G1") : nullptr;

		if (activeWindow && Has_ReachedServerTick(tick, duration.iNextMadnessTick))
		{
			Update_ActiveCell_Madness(tick, *owner, targets);
		}

		Update_Hammer(tick, *owner, targets);
	}

	(void)m_KoukuBingo.Board.Advance_Hammer(tick);

	// 설치가 슬롯 상태를 즉시 바꾼다. 한 슬롯의 폭발·줄 판정을 마친 뒤에 다음 슬롯을 읽는다.
	const auto& bombs = m_KoukuBingo.Board.Get_Bombs();

	for (size_t slot = 0u; slot < bombs.size(); ++slot)
	{
		if (bombs[slot].iPlantTick && Has_ReachedServerTick(tick, bombs[slot].iPlantTick))
		{
			Plant_BingoBomb(slot);
		}

		if (BINGO_BOMB_PHASE::PLANTED == bombs[slot].ePhase)
		{
			if (Has_ReachedServerTick(tick, bombs[slot].iDetonateTick))
			{
				Update_BombExplode(slot, tick, owner);
			}
		}
		else if (BINGO_BOMB_PHASE::MARKED == bombs[slot].ePhase)
		{
			Update_BombCarry(slot, tick);
		}
	}

	if (activeWindow && Has_ReachedServerTick(tick, duration.iNextBombTick))
	{
		Update_BombMaker(tick);
	}
}

// 시연 요청자의 이탈과 실제 보스의 사망·패턴 만료를 각각 기존 종료 경로로 정리한다.
// 호출 · CGameRoom::Update_KoukuBingo
const LostArk::Server::SERVER_WORLD_ENTITY* CGameRoom::Update_BingoOwner(const uint32_t tick)
{
	// 판단 1. 방 전체의 정식 빙고 전투와 분리된 Debug 시연만 요청자 수명으로 종료한다.
	if (m_KoukuBingo.iDebugOwnerPlayerId)
	{
		const auto player = m_Players.find(m_KoukuBingo.iDebugOwnerPlayerId);

		if (player == m_Players.end() || !player->second.iCurrentHp ||
			player->second.eAction == PLAYER_ACTION_STATE::DEAD || player->second.iMarioStage ||
			player->second.eCardMazeRole != CARD_MAZE_ROLE::NONE)
		{
			Stop_KoukuBingoDuration(true);
		}
	}

	auto& duration = m_KoukuBingo.Duration;
	const SERVER_WORLD_ENTITY* owner = nullptr;

	// 판단 2. 인카운터가 소유한 빙고는 현재 월드 개체 목록에서 해당 보스를 다시 찾는다. 이미 제거된 보스 포인터를 다음 틱의 판정에 재사용하지 않는다.
	if (duration.bEncounterOwned)
	{
		auto found = m_WorldEntities.begin();

		for (; found != m_WorldEntities.end(); ++found)
		{
			const auto& entity = *found;

			if (entity.iNetEntityId == duration.iOwnerId)
			{
				break;
			}
		}

		if (found != m_WorldEntities.end())
		{
			owner = &*found;
		}
	}
	else if (duration.iOwnerId)
	{
		owner = Find_KoukuOccurrenceOwner(duration.iOwnerId, duration.iPatternSequence);
	}

	if (duration.iOwnerId && (!owner || !owner->iCurrentHp ||
							  (!duration.bEncounterOwned && !duration.Settings.bWindowOnly && duration.iEndTick &&
							   Has_ReachedServerTick(tick, duration.iEndTick))))
	{
		Stop_KoukuBingoDuration(false);
		owner = nullptr;
	}

	return owner;
}

// 보드 일정이 만료되면 기존 시드로 두 망치의 줄과 시작점을 정하고 월드 연출을 보낸다.
// 호출 · CGameRoom::Update_KoukuBingo
void CGameRoom::Start_BingoHammers(const uint32_t tick)
{
	auto& duration = m_KoukuBingo.Duration;
	const auto random = Mix_DeterministicRandom((uint64_t(duration.iPatternSequence) << 32u) | tick);
	const int axis = int(random % 2u) * KOUKU_BINGO_SIDE;

	// 저작된 망치 두 개의 배치와 그 사이의 행 또는 열을 유지한다.
	static constexpr array<array<int, 2u>, 6u> pairs{{{0, 2}, {0, 3}, {0, 4}, {1, 3}, {1, 4}, {2, 4}}};
	const auto pair = pairs[(random >> 4u) % pairs.size()];
	const array<int, 2u> lines{axis + pair[0], axis + pair[1]};

	for (size_t slot = 0; slot < lines.size(); ++slot)
	{
		auto& hammer = duration.Hammers[slot];
		hammer.anchor = lines[slot] * 2 + int((random >> (12u + slot)) & 1u);
		hammer.startTick = tick;
		Broadcast_WorldSequencePlay(
			"world.sequence.instance.kouku.bingo.hammer.anchor." + std::to_string(hammer.anchor));
	}

	duration.iNextHammerTick = Add_ServerTicksSkippingReservedZero(
		tick,
		CKoukuSaydonLogicRuntime::Ticks_FromMs(KOUKU_BINGO_HAMMER_INTERVAL_MS));
}

// 이번 틱에 미리 모은 대상 중 흰 칸 위의 플레이어에게 광기를 적용하고 다음 판정 시간을 기록한다.
// 호출 · CGameRoom::Update_KoukuBingo
void CGameRoom::Update_ActiveCell_Madness(
	const uint32_t tick, const SERVER_WORLD_ENTITY& owner, const BINGO_BOARD_TARGETS& targets)
{
	for (auto* player : targets.Players)
	{
		const auto cell = Kouku_BingoCellAt(player->fPositionX, player->fPositionZ);

		// 판단 1. 현재 칸이 빙고의 흰색 마스크에 들어 있는 경우만 광기 판정 대상으로 삼는다. 같은 틱에 다른 색 칸에 선 플레이어는 건너뛴다.
		if (!(m_KoukuBingo.Board.Get_WhiteMask() & (1u << cell)))
		{
			continue;
		}

		if (!targets.pCatalog)
		{
			continue;
		}

		BOSS_PATTERN_LOGIC_RESULT gain;
		gain.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT;
		gain.iPercent = 5u;
		CKoukuSaydonLogicRuntime::Apply_Result(
			*player,
			gain,
			owner,
			*targets.pCatalog,
			targets.pMadness,
			tick,
			m_TickDamageEvents);
	}

	m_KoukuBingo.Duration.iNextMadnessTick = Add_ServerTicksSkippingReservedZero(tick, SERVER_TICK_HZ);
}

// 이미 시작한 망치는 보드 창이 닫힌 뒤에도 휩쓸기를 마친다. 광기 판정 뒤에 같은 대상의 현재 HP를 확인한다.
// 호출 · CGameRoom::Update_KoukuBingo
void CGameRoom::Update_Hammer(const uint32_t tick, const SERVER_WORLD_ENTITY& owner, const BINGO_BOARD_TARGETS& targets)
{
	auto& duration = m_KoukuBingo.Duration;

	for (auto& hammer : duration.Hammers)
	{
		if (hammer.anchor < 0)
		{
			continue;
		}

		const float ageMs = float(tick - hammer.startTick) * 1000.f / SERVER_TICK_HZ;
		constexpr float sweepStart = float(KOUKU_BINGO_HAMMER_WARNING_MS + KOUKU_BINGO_HAMMER_DESCEND_MS);

		if (ageMs < sweepStart)
		{
			continue;
		}

		if (ageMs >= sweepStart + KOUKU_BINGO_HAMMER_SWEEP_MS)
		{
			hammer = {};
			continue;
		}

		const auto path = Kouku_BingoHammerPath(hammer.anchor);
		const float dx = path.fEndX - path.fStartX, dz = path.fEndZ - path.fStartZ;
		const float length = std::hypot(dx, dz), fx = dx / length, fz = dz / length;
		const float previous =
			(std::clamp)((ageMs - 1000.f / SERVER_TICK_HZ - sweepStart) / KOUKU_BINGO_HAMMER_SWEEP_MS, 0.f, 1.f);
		const float current = (std::clamp)((ageMs - sweepStart) / KOUKU_BINGO_HAMMER_SWEEP_MS, 0.f, 1.f);

		// 판단 1. 게시된 WORLD 망치 머리 치수에는 저장된 Object 배율이
		// 반영돼 있다. 틱 사이의 충돌은 바닥에 닿는 머리가 이동한 범위만 검사한다.
		for (auto* player : targets.Players)
		{
			if (!targets.pCatalog || !player->iCurrentHp ||
				!CombatCollision::Circle_IntersectsForwardBox(
					{player->fPositionX,
					 player->fPositionZ,
					 WorldCollision::PLAYER_HALF_EXTENT_X + WorldCollision::CONTACT_MARGIN},
					path.fStartX + dx * previous - fx * duration.fHammerHalfForwardM,
					path.fStartZ + dz * previous - fz * duration.fHammerHalfForwardM,
					fx,
					fz,
					2.f * duration.fHammerHalfForwardM + length * (current - previous),
					duration.fHammerHalfWidthM))
			{
				continue;
			}

			BOSS_PATTERN_LOGIC_RESULT death;
			death.eKind = BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH;
			CKoukuSaydonLogicRuntime::Apply_Result(
				*player,
				death,
				owner,
				*targets.pCatalog,
				targets.pMadness,
				tick,
				m_TickDamageEvents);
		}
	}
}

// 낙하가 끝난 좌표에서 도화선을 시작하고 그 슬롯의 설치 연출을 방송한다.
// 호출 · CGameRoom::Update_KoukuBingo
void CGameRoom::Plant_BingoBomb(const size_t slot)
{
	const auto& bombs = m_KoukuBingo.Board.Get_Bombs();
	const auto x = bombs[slot].fPositionX, z = bombs[slot].fPositionZ;
	const auto fuseTick = Add_ServerTicksSkippingReservedZero(
		bombs[slot].iPlantTick,
		CKoukuSaydonLogicRuntime::Ticks_FromMs(bombs[slot].iFuseMs));

	m_KoukuBingo.Board.Plant_Bomb(slot, x, z, fuseTick);
	Broadcast_WorldSequencePlay(
		"world.sequence.instance.kouku.bingo.bomb.planted.slot." + std::to_string(slot),
		float(KOUKU_BINGO_BOMB_FUSE_MS) / float(bombs[slot].iFuseMs),
		x,
		0.f,
		z);
}

bool CGameRoom::Is_BombResult(const BOSS_PATTERN_LOGIC_RESULT& result)
{
	return result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAYER_INVULNERABILITY && result.iDurationMs;
}

bool CGameRoom::Is_EligibleBombTarget(const LostArk::Shared::PLAYER_ID id, const SERVER_PLAYER& player)
{
	return player.Is_Human() && player.iCurrentHp && player.eAction != PLAYER_ACTION_STATE::DEAD &&
		   (!m_KoukuRaid.Is_Running() ||
			std::find(m_KoukuRaid.Get_Run().PlayerIds.begin(), m_KoukuRaid.Get_Run().PlayerIds.end(), id) !=
				m_KoukuRaid.Get_Run().PlayerIds.end());
}

bool CGameRoom::Has_EligibleBombTarget(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries)
{
	for (const auto& row : entries)
	{
		if (Is_EligibleBombTarget(row.first, row.second))
		{
			return true;
		}
	}

	return false;
}

void CGameRoom::Publish_BingoDuration(
	const uint32_t tick,
	KOUKU_BINGO_ROOM_STATE::DURATION& duration,
	const BOSS_PATTERN_LOGIC_WINDOW*& reward,
	KOUKUSAYDON_PATTERN_TEST_MEMBER& member)
{
	member.LogicLedger.iBingoLineJudgementTick = tick;
	member.LogicLedger.iBingoCompletedLines =
		duration.bLineRewardSinceLastJudgement && reward ? reward->iThreshold : 0u;
	// 대형을 만든 틱에 저작된 보호 판정을 이미 반영했다.
	member.LogicLedger.bBingoLineRewardApplied = duration.bLineRewardSinceLastJudgement;
}

// 폭발한 슬롯의 십자를 반영하고 완료한 줄의 보상을 지급한다. 세 번째 표식은 지급 후 장부를 확정한다.
// 호출 · CGameRoom::Update_KoukuBingo
void CGameRoom::Update_BombExplode(const size_t slot, const uint32_t tick, const SERVER_WORLD_ENTITY* owner)
{
	auto& duration = m_KoukuBingo.Duration;
	const auto& bombs = m_KoukuBingo.Board.Get_Bombs();

	m_KoukuBingo.Board.Detonate(
		Kouku_BingoCrossMask(Kouku_BingoCellAt(bombs[slot].fPositionX, bombs[slot].fPositionZ)));

	const auto* product = Resolve_KoukuProductCatalog();
	const auto* gate = product ? product->Find_KoukuRaidGate("BINGO") : nullptr;
	const auto* patterns = gate ? product->Find_BossPatterns(gate->strEncounterId) : nullptr;
	const BOSS_PATTERN_LOGIC_WINDOW* reward = nullptr;

	// 판단 1. 관문이 지정한 특수 패턴에서만 완성 줄의 보상 창을 찾는다. 같은 인카운터의 일반 패턴이 우연히 가진 빙고 창과 구분한다.
	if (patterns)
	{
		for (const auto& pattern : *patterns)
		{
			// 판단 1-1. 빙고 특수 패턴의 창 목록 중 줄 완성 판정을 받는 창을 확인한다. 다른 결과용 창을 폭탄의 줄 완성 보상에 연결하지 않는다.
			if (pattern.strPatternId == gate->strBingoSpecialPatternId)
			{
				for (const auto& window : pattern.LogicWindows)
				{
					if (window.eKind == BOSS_PATTERN_LOGIC_KIND::BINGO_COMPLETED_LINES && window.iThreshold &&
						std::any_of(window.OnSuccess.begin(), window.OnSuccess.end(), Is_BombResult))
					{
						reward = &window;
					}
				}
			}
		}
	}

	bool claimed = false;

	if (owner && reward && Has_EligibleBombTarget(m_Players))
	{
		// 판단 2. 완성 줄 수가 보상 문턱에 닿은 경우에만 보드에서 해당 줄을 소비한다. 같은 줄이 이후 폭발에도 보상을 되풀이하지 않게 한다.
		while (m_KoukuBingo.Board.Consume_CompletedRowsAndColumns(reward->iThreshold))
		{
			claimed = true;
		}
	}

	// 판단 3. 줄 완성 보상을 실제로 확보한 경우에만 이번 관문의 광기 정책과 참가자별 효과를 평가한다. 같은 보드 변화에서 보상을 또 지급하지 않는다.
	if (claimed)
	{
		const auto* policy = product->Find_KoukuMadnessPolicy(gate->strEncounterId);

		for (auto& [id, player] : m_Players)
		{
			// 판단 3-1. 폭탄 효과 대상이 될 수 있는 참가자만 성공 결과를 받는다. 관전 중이거나 판정 대상이 아닌 플레이어에게 무적 효과를 전달하지 않는다.
			if (Is_EligibleBombTarget(id, player))
			{
				for (const auto& result : reward->OnSuccess)
				{
					// 판단 3-1-1. 성공 결과가 무적이면 서버 플레이어에 기한을 적용한 뒤 이 보드 보상으로 얻은 보호 상태를 추적한다. 단순 화면 표시만 추가하지 않는다.
					if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAYER_INVULNERABILITY)
					{
						CKoukuSaydonLogicRuntime::Apply_Result(
							player,
							result,
							*owner,
							*product,
							policy,
							tick,
							m_TickDamageEvents);

						const auto until = CKoukuSaydonLogicRuntime::Add_Ticks(
							tick,
							CKoukuSaydonLogicRuntime::Ticks_FromMs(result.iDurationMs));

						if (!player.iKoukuBingoLineProtectionEndTick ||
							CKoukuSaydonLogicRuntime::Has_ReachedTick(until, player.iKoukuBingoLineProtectionEndTick))
						{
							player.iKoukuBingoLineProtectionEndTick = until;
						}
					}
				}
			}
		}

		duration.bLineRewardSinceLastJudgement = true;
	}

	// 판단 4. 세 번째마다 오는 폭탄 표식에서 줄 완성 결과를 판정하고 그 틱을 보관한다. 모든 폭발을 별도 줄 판정으로 취급하지 않는다.
	if (bombs[slot].iMarkOrdinal && bombs[slot].iMarkOrdinal % 3u == 0u)
	{
		duration.iLastLineJudgementTick = tick;
		duration.bLastLineCompletionSucceeded = duration.bLineRewardSinceLastJudgement;

		for (auto& member : m_KoukuSaydonPatternTest.Members)
		{
			Publish_BingoDuration(tick, duration, reward, member);
		}

		for (auto& tail : m_KoukuSaydonPatternTest.Tails)
		{
			Publish_BingoDuration(tick, duration, reward, tail.Member);
		}

		duration.bLineRewardSinceLastJudgement = false;
	}

	m_KoukuBingo.Board.Clear_Bomb(slot);
}

// 살아 있는 보유자의 표시가 끝난 위치에서 낙하를 예약한다. 사망·퇴장 또는 보드 밖이면 슬롯을 비운다.
// 호출 · CGameRoom::Update_KoukuBingo
void CGameRoom::Update_BombCarry(const size_t slot, const uint32_t tick)
{
	const auto& bombs = m_KoukuBingo.Board.Get_Bombs();
	const SERVER_PLAYER* carrier = nullptr;

	for (const auto& entry : m_Players)
	{
		// 판단 1. 폭탄이 기억한 엔티티 번호로 아직 살아 있는 인간 보유자를 찾는다. 죽거나 떠난 뒤 다른 플레이어의 위치에 폭탄이 떨어지지 않게 한다.
		if (entry.second.Is_Human() && entry.second.iNetEntityId == bombs[slot].iCarrierNetEntityId &&
			0u != entry.second.iCurrentHp)
		{
			carrier = &entry.second;
			break;
		}
	}

	if (nullptr == carrier)
	{
		m_KoukuBingo.Board.Clear_Bomb(slot);
		return;
	}

	// 판단 2. 운반 폭탄의 폭발 틱이 되면 운반자의 현재 XZ에 대응하는 실제 판 셀을 확인한다. 이전 틱의 셀에 폭탄을 놓지 않는다.
	if (tick >= bombs[slot].iDetonateTick)
	{
		const auto cell = Kouku_BingoCellAt(carrier->fPositionX, carrier->fPositionZ);

		if (!Is_KoukuBingoCell(cell))
		{
			m_KoukuBingo.Board.Clear_Bomb(slot);
			return;
		}

		const auto x = Kouku_BingoCellCenterX(cell), z = Kouku_BingoCellCenterZ(cell);

		m_KoukuBingo.Board.Queue_BombPlant(
			slot,
			x,
			z,
			Add_ServerTicksSkippingReservedZero(
				bombs[slot].iDetonateTick,
				CKoukuSaydonLogicRuntime::Ticks_FromMs(bombs[slot].iDropDelayMs)));
	}
}

// 기존 슬롯과 사망 처리가 끝난 시점의 생존자에서 새 보유자를 고른다. 세 번째 표식을 레이드에 예약한다.
// 호출 · CGameRoom::Update_KoukuBingo
void CGameRoom::Update_BombMaker(const uint32_t tick)
{
	auto& duration = m_KoukuBingo.Duration;
	vector<NET_ENTITY_ID> alive;

	for (const auto& [id, player] : m_Players)
	{
		// 판단 1. 빙고 구역에서 실제로 살아 있는 인간 참가자만 다음 폭탄 보유자로 추첨한다. AI나 이미 죽은 사람에게 타이머를 붙이지 않는다.
		if (player.Is_Human() && player.iCurrentHp && player.eAction != PLAYER_ACTION_STATE::DEAD &&
			Is_KoukuBingoCell(Kouku_BingoCellAt(player.fPositionX, player.fPositionZ)))
		{
			alive.push_back(player.iNetEntityId);
		}
	}

	// 판단 2. 살아 있는 후보가 있어야 집합 크기로 선택값을 줄여 운반자를 고를 수 있다. 빈 목록에서는 폭탄 표식을 부여하지 않는다.
	if (!alive.empty())
	{
		const auto pick =
			Mix_DeterministicRandom(uint64_t(tick) ^ (uint64_t(duration.iPatternSequence) << 32u)) % alive.size();

		if (m_KoukuBingo.Board.Start_Bomb(
				alive[pick],
				Add_ServerTicksSkippingReservedZero(
					tick,
					CKoukuSaydonLogicRuntime::Ticks_FromMs(duration.Settings.iBombMarkMs)),
				duration.iMarkedBombCount + 1u,
				duration.Settings.iBombDropDelayMs,
				duration.Settings.iBombFuseMs))
		{
			++duration.iMarkedBombCount;

			if (duration.bEncounterOwned && duration.iMarkedBombCount % 3u == 0u)
			{
				duration.bSpecialPatternPending = true;
				duration.bLastLineCompletionSucceeded = false;
				duration.iLastLineJudgementTick = 0u;
			}
		}
	}

	duration.iNextBombTick = Add_ServerTicksSkippingReservedZero(
		tick,
		CKoukuSaydonLogicRuntime::Ticks_FromMs(duration.Settings.iBombIntervalMs));
}

NS_END
