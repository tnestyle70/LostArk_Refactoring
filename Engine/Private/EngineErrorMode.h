#pragma once
#include "Engine_StdDefines.h"

NS_BEGIN(Engine::ErrorDisplay)
// Set_NonInteractiveErrorMode와 Is_NonInteractiveErrorMode가 같은 프로세스 상태를 사용한다.
// 실제 atomic은 구현의 함수 지역 정적 객체이며 Engine 초기화 전부터 하네스가 호출할 수 있다.
std::atomic_bool& NonInteractiveMode() noexcept;
NS_END
