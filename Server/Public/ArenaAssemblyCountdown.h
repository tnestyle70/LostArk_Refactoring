#pragma once

#include "Server_Defines.h"
#include "Network/NetworkIds.h"

NS_BEGIN(LostArk::Server)

// 각 CGameRoom이 소유하는 입장 집결 타이머다. 값의 순서는 리더와 입장 위치 슬롯을 함께 고정한다.
class CArenaAssemblyCountdown final
{
public:
	// 룸 worker가 현재 점유 판정을 넘긴다. 명단·epoch가 바뀐 프레임은 기록만 하고 다음 관측부터 시간을 잰다.
	// 그대로면 true이고 호출자가 같은 틱에 입장 시도를 검사한다. 집결하지 않은 참가자의 목록도 원래 판정대로 기록한다.
	bool Observe(
		bool occupied, vector<LostArk::Shared::PLAYER_ID>&& participants, uint32_t raidEpoch, uint32_t serverTick);
	bool Is_Leader(LostArk::Shared::PLAYER_ID player) const;
	bool Matches(const vector<LostArk::Shared::PLAYER_ID>& participants, uint32_t raidEpoch) const;
	bool Has_ElapsedFor(const vector<LostArk::Shared::PLAYER_ID>& participants, uint32_t serverTick) const;
	bool Can_Attempt(uint32_t serverTick) const;

	// 호출 · CArenaAssemblyCountdown::Has_Elapsed(ArenaAssemblyCountdown.cpp)
	bool Is_Counting() const
	{
		return m_iStartTick != 0u;
	}

	// 검사 호출 · CServerGameplayContractRunner::Run_KoukuGate3Entry(ServerGameplayContractTests_KoukuRaid.cpp)
	bool Has_Attempted() const
	{
		return m_bAttempted;
	}

	// 룸이 점유·명단·투표 상태를 재검사하고 전환 요청을 구성한 뒤 한 번만 시도한다. 실패해도 latch는 유지한다.
	// 호출 · CGameRoom::Complete_ArenaAssembly(GameRoom_GateProgress.cpp)
	void Mark_Attempted();

	// 성공한 발탄 입장이 집결을 끝내면 재시도 latch와 epoch는 다음 관측까지 유지한다. 빈 룸은 모두 초기화한다.
	void Finish_Entry();
	void Reset();

private:
	bool Has_Elapsed(uint32_t serverTick) const;
	uint32_t m_iStartTick = 0u;
	uint32_t m_iRaidEpoch = 0u;
	bool m_bAttempted = false;
	// 맨 앞 ID가 대표 참가자이며 명단 전체를 순서까지 비교한다. 인원이 같은데 재집결로 판정됐으면 ID의 배열 순서와 raid epoch를 함께 확인한다.
	vector<LostArk::Shared::PLAYER_ID> m_Participants;
};

NS_END
