#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// 패턴 또는 시퀀스 세션의 열린 Camera shot, 선택 키와 조회 cache다. shot 원본의 저장은 Area 도구가 담당한다.
struct KOUKU_CAMERA_PANEL_STATE final
{
	// camera 문서·검증은 Area의 기존 소유자에게 있다. 여기에는 열린 shot과 미적용 UI 선택만 둔다.
	bool windowOpen = false;
	string windowShotId;
	// 창을 연 CAMERA occurrence를 기억해 shot 시각과 Sequence 시각 사이의 변환에 사용한다.
	string windowPatternId;
	string windowOccurrenceId;
	// 여러 owner가 공유하는 shot은 이 ID로 명시 편집을 선택하기 전까지 읽기 전용이다.
	string sharedEditShotId;
	// UI thread 소유 표시 사본이다. source 포인터를 저장하지 않고 문서 세대·shot 참조 설정으로 무효화한다.
	struct CAMERA_CONSUMER_VIEW_CACHE final
	{
		bool valid = false;
		uint64_t draftGeneration = 0u;
		string shotId;
		bool patternOnly = true;
		string sequenceInstanceId;
		vector<string> rows;
	};
	CAMERA_CONSUMER_VIEW_CACHE consumerView;
	string keyId;
	int32_t captureMs = 1000;
	char newActionName[129]{};
};
NS_END
