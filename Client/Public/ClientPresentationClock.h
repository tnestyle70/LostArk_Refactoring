#pragma once

#include "Engine_Defines.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)

// 제품 표시 타이머가 사용하는 최초 호출 이후의 단조 증가 초다.
// ImGui frame 시계에 의존하지 않으며 실제 날짜/시각을 나타내는 벽시계는 아니다.
// 대표 호출 위치 · ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update
inline f64_t Product_Now_Seconds()
{
	static const std::chrono::steady_clock::time_point s_Epoch = std::chrono::steady_clock::now();
	return std::chrono::duration<f64_t>(std::chrono::steady_clock::now() - s_Epoch).count();
}

NS_END
