#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// 재생 커서는 호출자가 소유한다. 샘플러는 같은 시각을 읽어도 시간을 전진시키지 않는다.
class CTimeline_Playback final
{
public:
	// 맞닿은 두 박스가 한 프레임에 동시에 열리지 않도록 끝 시각은 제외한다.
	// 덧셈 전에 double로 넓혀 큰 밀리초 값의 정수 오버플로와 소수 시각 손실을 피한다.
	static constexpr bool Is_Active(double clockMs, uint32_t startMs, uint32_t durationMs)
	{
		return clockMs >= startMs && clockMs < static_cast<double>(startMs) + durationMs;
	}

	// 시작 전에는 첫 표본을 사용한다. 마지막 포즈 유지와 반복은 각 트랙의 정책이다.
	static constexpr double Local_Milliseconds(double clockMs, uint32_t startMs)
	{
		return clockMs > startMs ? clockMs - startMs : 0.0;
	}
};

NS_END
