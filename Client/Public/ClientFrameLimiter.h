#pragma once

#include "Client_Defines.h"

NS_BEGIN(Client)
// 메인 루프가 소유한다. 제한 없는 프레임은 기준 시각만 갱신하고 대기 타이머는 필요할 때 한 번 연다.
class CClientFrameLimiter final
{
public:
	CClientFrameLimiter& operator=(const CClientFrameLimiter&) = delete;
	// Client.cpp의 wWinMain이 메시지 루프에 들어가기 전에 생성한다. 대기용 Windows 핸들은 실제로 대기가 필요할 때 요청한다.
	CClientFrameLimiter() = default;
	CClientFrameLimiter(const CClientFrameLimiter&) = delete;
	// wWinMain이 프레임 루프를 빠져나가면 생성에 성공한 타이머 핸들을 닫는다.
	~CClientFrameLimiter();

	// wWinMain에서 프로파일러 측정을 마친 뒤 호출한다. 전경·배경 FPS 설정과 직전 종료 시각으로 다음 프레임 기한을 정한다.
	void Wait_ForNextFrame();

private:
	std::chrono::steady_clock::time_point m_LastFrameEnd{};
	HANDLE m_Timer = nullptr;
	bool m_TimerRequested = false;

};
NS_END
