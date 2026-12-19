#include "ArenaAssemblyCountdown.h"
#include "Server_Defines.h"

using LostArk::Server::CArenaAssemblyCountdown;

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Update_ArenaAssembly(GameRoom_GateProgress.cpp)
bool CArenaAssemblyCountdown::Observe(
	const bool occupied,
	vector<LostArk::Shared::PLAYER_ID>&& participants,
	const uint32_t raidEpoch,
	const uint32_t serverTick)
{
	// 판단 1. 집결 구역이 비었거나 참가자 명단·레이드 회차가 바뀌면 앞서 기다린 시간을 승계할 수 없다. 새 명단과 회차만 보관하고 입장 시도를 초기화한다.
	if (!occupied || !Matches(participants, raidEpoch))
	{
		m_iStartTick = 0u;
		m_Participants = std::move(participants);
		m_iRaidEpoch = raidEpoch;
		m_bAttempted = false;
		return false;
	}

	// 판단 2. 같은 명단이 구역에 있는 첫 틱을 기록한다. 다음 틱부터는 이 시작점을 유지해야 300틱의 연속 대기를 판정할 수 있다.
	if (!m_iStartTick)
	{
		m_iStartTick = serverTick;
	}

	return true;
}

// 호출 · CGameRoom::Handle_GateProgressPropose(GameRoom_GateProgress.cpp)
bool CArenaAssemblyCountdown::Is_Leader(const LostArk::Shared::PLAYER_ID player) const
{
	return !m_Participants.empty() && m_Participants.front() == player;
}

// 호출 · CArenaAssemblyCountdown::Observe, CGameRoom::Complete_ArenaAssembly(GameRoom_GateProgress.cpp)
bool CArenaAssemblyCountdown::Matches(
	const vector<LostArk::Shared::PLAYER_ID>& participants, const uint32_t raidEpoch) const
{
	return participants == m_Participants && raidEpoch == m_iRaidEpoch;
}

// 호출 · CGameRoom::Start_ValtanEntry(GameRoom_GateProgress.cpp)
bool CArenaAssemblyCountdown::Has_ElapsedFor(
	const vector<LostArk::Shared::PLAYER_ID>& participants, const uint32_t serverTick) const
{
	return participants == m_Participants && Has_Elapsed(serverTick);
}

// 호출 · CGameRoom::Complete_ArenaAssembly(GameRoom_GateProgress.cpp)
bool CArenaAssemblyCountdown::Can_Attempt(const uint32_t serverTick) const
{
	return !m_bAttempted && Has_Elapsed(serverTick);
}

void CArenaAssemblyCountdown::Mark_Attempted()
{
	m_bAttempted = true;
}

// 호출 · CArenaAssemblyCountdown::Reset, CGameRoom::Start_ValtanEntry(GameRoom_GateProgress.cpp)
void CArenaAssemblyCountdown::Finish_Entry()
{
	m_iStartTick = 0u;
	m_Participants.clear();
}

// 호출 · CGameRoom::Reset_ReplayableArenaWhenEmpty(GameRoom_WorldEntities.cpp)
void CArenaAssemblyCountdown::Reset()
{
	Finish_Entry();
	m_iRaidEpoch = 0u;
	m_bAttempted = false;
}

// 호출 · CArenaAssemblyCountdown::Can_Attempt, CArenaAssemblyCountdown::Has_ElapsedFor
bool CArenaAssemblyCountdown::Has_Elapsed(const uint32_t serverTick) const
{
	// 0은 대기 전 상태이며 두 서버 tick의 unsigned 차이로 기존 300틱 문턱을 평가한다.
	constexpr uint32_t ASSEMBLY_TICKS = 300u;

	return Is_Counting() && serverTick - m_iStartTick >= ASSEMBLY_TICKS;
}

NS_END
