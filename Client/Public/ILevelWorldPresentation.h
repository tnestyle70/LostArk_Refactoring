#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// 현재 Level이 월드 렌더 직전에 제출할 광원·마커를 결정한다.
// App은 이미 합성한 시퀀스의 프로필을 이번 호출 동안만 빌려준다.
class ILevelWorldPresentation
{
public:
	// ILevelWorldPresentation의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	virtual ~ILevelWorldPresentation() = default;
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Submit_World
	virtual void Submit_WorldPresentation(const string& profileId) = 0;
};
NS_END
