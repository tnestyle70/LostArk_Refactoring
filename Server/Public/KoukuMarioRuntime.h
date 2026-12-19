#pragma once

#include "Server_Defines.h"
#include "Network/NetworkIds.h"

NS_BEGIN(LostArk::Server)

struct MARIO_SOURCE_BALL;
struct SERVER_PLAYER;

// 마지막 접촉 tick 뒤에 Room이 같은 패턴 실행과 플레이어를 다시 확인할 때 쓰는 예약이다.
// 마리오 진입이 확정될 때까지 방이 대상과 대기 상태를 보유한다. 실제 입장 처리에서 이 기록을 이어 받는다.
struct KOUKU_PENDING_MARIO_ENTRY final
{
	string strMemberId;
	LostArk::Shared::PLAYER_ID iPlayerId;
	uint32_t iRootStartTick;
	uint8_t iStage;
};

// Room worker가 방마다 하나씩 소유한다. 월드의 공 배치는 읽기 전용으로 빌리고
// 실제 플레이어 이동과 입장 성공 확정은 CGameRoom에서 처리한다.
class CKoukuMarioRuntime final
{
public:
	bool Try_QueueEntry(KOUKU_PENDING_MARIO_ENTRY entry);
	bool Has_EntryFor(string_view memberId) const;
	bool Has_EntryFor(string_view memberId, uint32_t rootStartTick) const;
	void Cancel_EntriesFor(string_view memberId);

	// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp), CGameRoom::Commit_KoukuMarioEntries(GameRoom_KoukuTest.cpp)
	void Clear_Entries();

	// 주요 호출 · CGameRoom::Commit_KoukuMarioEntries(GameRoom_KoukuTest.cpp), CGameRoom::Queue_KoukuCompletionChainSuccess(GameRoom_KoukuTest.cpp)
	span<const KOUKU_PENDING_MARIO_ENTRY> Get_PendingEntries() const
	{
		return m_PendingEntries;
	}

	// 호출 · CGameRoom::Commit_KoukuMarioEntries(GameRoom_KoukuTest.cpp), CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp)
	uint8_t Get_NextEntryStage() const
	{
		return m_iNextEntryStage;
	}

	// 주요 호출 · CGameRoom::Enter_KoukuRaidCombat(GameRoom_GateProgress.cpp), CGameRoom::Evaluate_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp)
	void Set_NextEntryStage(uint8_t stage);

	void Advance_After(uint8_t completedStage);

	uint16_t Get_PoppedMask(uint8_t stage) const;
	void Pop_Balls(uint8_t stage, uint16_t slotMask);
	void Reset_Balls(uint8_t stage);

	// 호출 · CGameRoom::Reset_ReplayableArenaWhenEmpty(GameRoom_WorldEntities.cpp)
	void Clear_AllBalls();

	uint8_t Count_MatchingBalls(span<const MARIO_SOURCE_BALL> sourceBalls, const SERVER_PLAYER& player) const;
	uint8_t Get_ReleasedColorMask(span<const MARIO_SOURCE_BALL> sourceBalls, uint8_t stage, uint8_t layout) const;

	uint8_t Roll_LayoutVariant();
	uint8_t Roll_RequiredColor();
	size_t Select_MarkerIndex(size_t candidateCount);
	size_t Select_BoundIndex(size_t candidateCount);

	// 호출 · CGameRoom::Start_KoukuCompletionChain(GameRoom_KoukuTest.cpp)
	uint32_t Draw_PatternSeed();

	// 검사 호출 · CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp), CServerGameplayContractRunner::Run_GuideAI(ServerGameplayContractTests_Guide.cpp)
	void Seed_Layout(uint32_t seed);

private:
	array<uint8_t, 3> Count_PoppedByColor(
		span<const MARIO_SOURCE_BALL> sourceBalls, uint8_t stage, uint8_t layout) const;

	vector<KOUKU_PENDING_MARIO_ENTRY> m_PendingEntries;
	mt19937 m_LayoutRandom{random_device{}()};
	// 단계 1~4의 bit는 해당 bootstrap layout의 slot 번호와 일치한다.
	array<uint16_t, 5> m_PoppedBalls{};
	uint8_t m_iNextEntryStage = 1u;

private:
	// KoukuMarioRuntime.cpp
	static size_t Remove_MemberId(vector<KOUKU_PENDING_MARIO_ENTRY>& entries, const string_view& memberId);
};

NS_END
