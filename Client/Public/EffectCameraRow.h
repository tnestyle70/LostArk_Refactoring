#pragma once

#include "Client_StdDefines.h"

// Movie와 Effect가 시각·원본·카메라 키를 함께 복사하는 배치 한 개다.
#include "CinematicCameraTypes.h"

NS_BEGIN(Client)

// 카메라 큐의 발생 ID와 시작 시각을 원본 이펙트 시계·배속에 연결한다. 같은 자산을 여러 번 배치해도 각 행의 재생 시각을 구별한다.
struct EFFECT_CAMERA_ROW final
{
	string id, label, source = "PROJECT_TUNED";
	uint32_t startMs = 0u;
	bool muted = false, modelRelative = true, horizontalFov = false;
	VALTAN_CINEMATIC_CAMERA_CUE cue;
	vector<Engine::float3_t> upVectors;
	// 투영된 행을 열 때 원본 카메라를 찾는 저작 정보다. 재샘플한 미리보기 키를 원본에 덮어쓰지 않는다.
	string sourceEffectId, sourceCameraId;
	uint32_t sourceClockAtStartMs = 0u;
	float sourcePlayRate = 1.f;
};
NS_END
