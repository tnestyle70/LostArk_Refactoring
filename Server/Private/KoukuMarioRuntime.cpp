#include "KoukuMarioRuntime.h"
#include "Server_Defines.h"
#include "ServerPlayer.h"
#include "WorldBootstrap.h"

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Update_KoukuMarioEntry(GameRoom_KoukuTest.cpp)
bool CKoukuMarioRuntime::Try_QueueEntry(KOUKU_PENDING_MARIO_ENTRY entry)
{
	// 판단 1. 같은 멤버 포털에 여러 명이 닿아도 해당 tick에 처음 선택된 플레이어만 예약한다.
	if (Has_EntryFor(entry.strMemberId))
	{
		return false;
	}

	m_PendingEntries.push_back(std::move(entry));

	return true;
}

// GameRoom_KoukuTest.cpp에서 지정 멤버의 마리오 진입 기록이 있는지 확인한다. 이 오버로드는 멤버 ID를 기준으로 비교한다.
bool CKoukuMarioRuntime::Has_EntryFor(const string_view memberId) const
{
	for (const auto& entry : m_PendingEntries)
	{
		if (entry.strMemberId == memberId)
		{
			return true;
		}
	}

	return false;
}

// GameRoom_KoukuTest.cpp에서 이전 실행의 진입을 구분하도록 멤버 ID와 시작 tick 모두가 일치하는지 확인한다.
bool CKoukuMarioRuntime::Has_EntryFor(const string_view memberId, const uint32_t rootStartTick) const
{
	for (const auto& entry : m_PendingEntries)
	{
		if (entry.strMemberId == memberId && entry.iRootStartTick == rootStartTick)
		{
			return true;
		}
	}

	return false;
}

size_t CKoukuMarioRuntime::Remove_MemberId(vector<KOUKU_PENDING_MARIO_ENTRY>& entries, const string_view& memberId)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& entry = *it;

		// 판단 1. 제거할 멤버 ID는 건너뛰고 나머지를 앞쪽에 순서대로 모은다. 호출자는 돌려받은 경계 뒤를 지워 보류 목록을 갱신한다.
		if (entry.strMemberId == memberId)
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

// 호출 · CGameRoom::Update_KoukuSaydonBoss(GameRoom_KoukuSimulation.cpp)
void CKoukuMarioRuntime::Cancel_EntriesFor(const string_view memberId)
{

	Remove_MemberId(m_PendingEntries, memberId);
}

void CKoukuMarioRuntime::Clear_Entries()
{
	m_PendingEntries.clear();
}

void CKoukuMarioRuntime::Set_NextEntryStage(uint8_t stage)
{
	m_iNextEntryStage = stage;
}

// 호출 · CGameRoom::Commit_KoukuMarioEntries(GameRoom_KoukuTest.cpp)
void CKoukuMarioRuntime::Advance_After(const uint8_t completedStage)
{
	// 4단계를 완료하면 다음 값 5를 유지해 동일 관문에서 4단계가 재예약되지 않게 한다.
	m_iNextEntryStage = static_cast<uint8_t>(completedStage + 1u);
}

// 호출 · CGameRoom::Resolve_MarioHammerHit(GameRoom_KoukuMiniGames.cpp), CGameRoom::Broadcast_WorldSnapshot(GameRoom_Replication.cpp)
uint16_t CKoukuMarioRuntime::Get_PoppedMask(const uint8_t stage) const
{
	return stage < m_PoppedBalls.size() ? m_PoppedBalls[stage] : 0u;
}

// 호출 · CGameRoom::Resolve_MarioHammerHit(GameRoom_KoukuMiniGames.cpp)
void CKoukuMarioRuntime::Pop_Balls(const uint8_t stage, const uint16_t slotMask)
{
	if (stage < m_PoppedBalls.size())
	{
		m_PoppedBalls[stage] |= slotMask;
	}
}

// 호출 · CGameRoom::Reset_MarioStageObjects(GameRoom_KoukuPlayerCommands.cpp)
void CKoukuMarioRuntime::Reset_Balls(const uint8_t stage)
{
	if (stage < m_PoppedBalls.size())
	{
		m_PoppedBalls[stage] = 0u;
	}
}

void CKoukuMarioRuntime::Clear_AllBalls()
{
	m_PoppedBalls.fill(0u);
}

// 주요 호출 · CGameRoom::Begin_MarioTriggerMove(GameRoom.cpp), CGameRoom::Apply_MarioReturn(GameRoom_KoukuPlayerCommands.cpp)
uint8_t CKoukuMarioRuntime::Count_MatchingBalls(
	const span<const MARIO_SOURCE_BALL> sourceBalls, const SERVER_PLAYER& player) const
{
	if (player.iMarioRequiredColor < 1u || player.iMarioRequiredColor > 3u)
	{
		return 0u;
	}

	const auto counts = Count_PoppedByColor(sourceBalls, player.iMarioStage, player.iMarioLayoutVariant);

	return counts[player.iMarioRequiredColor - 1u];
}

// 호출 · CGameRoom::Broadcast_WorldSnapshot(GameRoom_Replication.cpp)
uint8_t CKoukuMarioRuntime::Get_ReleasedColorMask(
	const span<const MARIO_SOURCE_BALL> sourceBalls, const uint8_t stage, const uint8_t layout) const
{
	const auto counts = Count_PoppedByColor(sourceBalls, stage, layout);
	uint8_t released = 0u;

	for (size_t color = 0u; color < counts.size(); ++color)
	{
		if (counts[color] >= 3u)
		{
			released |= static_cast<uint8_t>(1u << color);
		}
	}

	return released;
}

// 호출 · CGameRoom::Begin_MarioStageObjects(GameRoom_KoukuPlayerCommands.cpp)
uint8_t CKoukuMarioRuntime::Roll_LayoutVariant()
{
	const auto roll = std::uniform_int_distribution<unsigned>{0u, 99u}(m_LayoutRandom);

	return roll < 34u ? 1u : (roll < 67u ? 2u : 3u);
}

// 호출 · CGameRoom::Begin_MarioBallChallenge(GameRoom_KoukuMiniGames.cpp)
uint8_t CKoukuMarioRuntime::Roll_RequiredColor()
{
	return static_cast<uint8_t>(std::uniform_int_distribution<unsigned>{1u, 3u}(m_LayoutRandom));
}

// 호출 · CGameRoom::Begin_MarioBallChallenge(GameRoom_KoukuMiniGames.cpp)
size_t CKoukuMarioRuntime::Select_MarkerIndex(const size_t candidateCount)
{
	return candidateCount ? std::uniform_int_distribution<size_t>{0u, candidateCount - 1u}(m_LayoutRandom) : 0u;
}

// 호출 · CGameRoom::Commit_KoukuMarioPhasePlayers(GameRoom_KoukuTest.cpp)
size_t CKoukuMarioRuntime::Select_BoundIndex(const size_t candidateCount)
{
	// 결박은 원래 한 번 뽑은 값을 후보 수로 나눈다. 다른 선택과 방의 난수 소비 순서를 공유한다.
	return candidateCount ? m_LayoutRandom() % candidateCount : 0u;
}

uint32_t CKoukuMarioRuntime::Draw_PatternSeed()
{
	return m_LayoutRandom();
}

void CKoukuMarioRuntime::Seed_Layout(uint32_t seed)
{
	m_LayoutRandom.seed(seed);
}

// 호출 · CKoukuMarioRuntime::Count_MatchingBalls, CKoukuMarioRuntime::Get_ReleasedColorMask
array<uint8_t, 3> CKoukuMarioRuntime::Count_PoppedByColor(
	const span<const MARIO_SOURCE_BALL> sourceBalls, const uint8_t stage, const uint8_t layout) const
{
	array<uint8_t, 3> popped{};

	if (stage < 1u || stage >= m_PoppedBalls.size())
	{
		return popped;
	}

	// 판단 1. 다른 layout에서도 같은 slot 번호를 쓰므로 현재 단계와 layout을 먼저 맞춘다.
	for (const auto& ball : sourceBalls)
	{
		if (ball.stage == stage && ball.layout == layout && ball.color < popped.size() && ball.slot < 16u &&
			(m_PoppedBalls[stage] & (1u << ball.slot)))
		{
			++popped[ball.color];
		}
	}

	return popped;
}

NS_END
