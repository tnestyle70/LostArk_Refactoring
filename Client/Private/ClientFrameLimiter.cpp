#include "ClientFrameLimiter.h"
#include "Client_StdDefines.h"
#include "ClientWindowDisplay.h"
#include "UserSettingsDocument.h"

NS_BEGIN(Client)
CClientFrameLimiter::~CClientFrameLimiter()
{
	if (m_Timer)
	{
		CloseHandle(m_Timer);
	}
}

// 메인 루프 끝에서 현재 전경/배경 제한을 읽고 다음 시작 시각을 맞춘다.
void CClientFrameLimiter::Wait_ForNextFrame()
{
	// 판단 1. 제한이 없거나 이미 늦은 프레임은 현재 시각을 다음 기준으로 남긴다.
	const bool_t bForeground = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());
	const int32_t iLimit = CUserSettings::Get().Get_FrameLimit(bForeground);

	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();

	if (iLimit <= 0)
	{
		m_LastFrameEnd = now;
		return;
	}

	// 제한 FPS의 역수는 프레임당 초다. steady_clock duration으로 변환해 직전 종료 기준에 더한다.
	const std::chrono::steady_clock::time_point target =
		m_LastFrameEnd + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
							 std::chrono::duration<f64_t>(1.0 / static_cast<f64_t>(iLimit)));

	if (now >= target)
	{
		// 이미 제한 시각을 지난 프레임은 따라잡기 반복 없이 지금부터 다음 주기를 시작한다.
		m_LastFrameEnd = now;
		return;
	}

	// 대부분의 남은 시간은 고해상도 타이머로 기다리고 마지막 짧은 구간은 spin으로 맞춘다.
	if (!m_TimerRequested)
	{
		m_TimerRequested = true;
		m_Timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
	}

	std::chrono::steady_clock::time_point current = now;

	while (current < target)
	{
		const std::chrono::nanoseconds remain = target - current;

		if (nullptr != m_Timer && remain > std::chrono::milliseconds(2))
		{
			LARGE_INTEGER due{};
			// Win32 상대 timer 시각은 음수 100ns 단위다. 마지막 1ms를 남기고 나머지만 기다린다.
			due.QuadPart = -static_cast<LONGLONG>((remain - std::chrono::milliseconds(1)).count() / 100);

			if (SetWaitableTimerEx(m_Timer, &due, 0, nullptr, nullptr, nullptr, 0))
			{
				WaitForSingleObject(m_Timer, 20);
			}
		}
		else
		{
			YieldProcessor();
		}

		current = std::chrono::steady_clock::now();
	}

	m_LastFrameEnd = target;
}

NS_END
