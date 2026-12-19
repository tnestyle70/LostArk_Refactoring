#pragma once

#include "Server_Defines.h"

NS_BEGIN(LostArk::Server)

// ServerApp이 직전에 마친 바깥 룸 loop의 스케줄 표본이다. 다음 Tick에서 모든 룸에 같은 값이 전달된다.
// Sample은 Unix ms, lateness는 μs다. 늦어진 loop와 일정 재설정 횟수를 룸 자체 처리 시간과 구분한다.
// 주요 사용처 · CGameRoom::Record_TickDuration(GameRoom.cpp), CGameRoom::Tick(GameRoom.cpp)
struct SERVER_ROOM_SCHEDULER_METRICS final
{
	uint64_t iSampleUnixMilliseconds = 0u;
	uint64_t iPreviousLoopLatenessMicroseconds = 0u;
	uint64_t iMaximumLoopLatenessMicroseconds = 0u;
	uint64_t iScheduleResetCount = 0u;
};

// Room_Loop의 worker 스택에서 한 번 만든다. 모든 룸이 같은 고정 delta와 직전 일정 표본을 본다.
class CRoomTickSchedule final
{
public:
	void Begin_Tick();
	void Wait_ForNextTick();

	// Room_Loop가 다음 Update_FixedTick에 건네는 직전 루프 표본이다. worker 스택의 schedule이 소유하므로 다음 대기에서 내용이 바뀐다.
	// 호출 · CServerApp::Room_Loop(ServerApp.cpp)
	const SERVER_ROOM_SCHEDULER_METRICS& Get_Metrics() const
	{
		return m_Metrics;
	}
	static constexpr std::chrono::duration<double> STEP{1.0 / 30.0};
	static constexpr float FIXED_DELTA_SECONDS = static_cast<float>(STEP.count());

private:
	using Clock = std::chrono::steady_clock;
	Clock::time_point m_NextTick = Clock::now();
	SERVER_ROOM_SCHEDULER_METRICS m_Metrics;
};

NS_END
