#include "RoomTickSchedule.h"
#include "Server_Defines.h"

NS_BEGIN(LostArk::Server)

// 이전 목표 시각에 1/30초를 더해 이번 틱의 마감을 정한다. 계산과 대기가 같은 steady_clock 기준을 사용한다.
// 호출 · CServerApp::Room_Loop(ServerApp.cpp)
void CRoomTickSchedule::Begin_Tick()
{
	m_NextTick += std::chrono::duration_cast<Clock::duration>(STEP);
}

// 정상 경로에서는 다음 절대 시각을 유지한다. 한 tick 넘게 지연되면 다음 시작 기준만 재설정한다.
// 이번 틱 마감까지 기다린 뒤 실제 지연을 μs로 보관한다. 다음 룸 갱신이 직전 루프의 표본으로 읽는다.
// 호출 · CServerApp::Room_Loop(ServerApp.cpp)
void CRoomTickSchedule::Wait_ForNextTick()
{
	const auto FixedStep = std::chrono::duration_cast<Clock::duration>(STEP);
	std::this_thread::sleep_until(m_NextTick);

	const auto CompletedAt = std::chrono::steady_clock::now();
	const auto Elapsed = std::chrono::system_clock::now().time_since_epoch();

	m_Metrics.iSampleUnixMilliseconds =
		static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Elapsed).count());

	const auto Lateness = CompletedAt > m_NextTick ? CompletedAt - m_NextTick : Clock::duration::zero();

	m_Metrics.iPreviousLoopLatenessMicroseconds =
		static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(Lateness).count());
	m_Metrics.iMaximumLoopLatenessMicroseconds =
		(std::max)(m_Metrics.iMaximumLoopLatenessMicroseconds, m_Metrics.iPreviousLoopLatenessMicroseconds);

	// 판단 1. 마감보다 한 틱 넘게 늦었으면 지난 마감을 따라잡느라 방 갱신을 연달아 실행하지 않도록 기준 시각을 다시 잡고 재설정 횟수를 올린다.
	if (CompletedAt > m_NextTick + FixedStep)
	{
		m_NextTick = std::chrono::steady_clock::now();
		++m_Metrics.iScheduleResetCount;
	}
}

NS_END
