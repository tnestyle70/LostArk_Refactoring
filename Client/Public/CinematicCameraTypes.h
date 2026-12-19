#pragma once

#include "Client_StdDefines.h"

// 카메라 저작·복구·재생에서 교환하는 키, cue와 샘플 자세의 값 계약이다.
#include "Engine_Typedef.h"

NS_BEGIN(Client)

// CameraTool.cpp의 CCameraTool::Insert_Keyframe에서 지역 선언에 쓰고, CCameraTool::Capture_CurrentPose에서 매개변수로 받는다.
struct VALTAN_CINEMATIC_CAMERA_KEYFRAME final
{
	string strSceneId;
	uint32_t iTimeMs = 0u;
	Engine::float3_t vEye = {};
	Engine::float3_t vLookAt = {};
	Engine::f32_t fFovYDegrees = 60.f;
	// 선택 사항인 위쪽 벡터로 촬영한 롤을 보존한다. 기존 look-at 키는 원래 보간을 따른다.
	Engine::float3_t vUp = {0.f, 1.f, 0.f};
	Engine::bool_t hasUp = false;
	// 원본 Director의 컷 경계에서는 앞선 키에서 보간하지 않는다.
	Engine::bool_t cutBefore = false;
};

// 같은 키에서 선형 경로 또는 끝점을 고정하는 Catmull-Rom 경로를 샘플한다.
enum class VALTAN_CINEMATIC_CAMERA_INTERPOLATION
{
	LINEAR,
	CATMULL_ROM,
	END
};

// 구간을 일정한 속도로 진행하거나 끝을 완만하게 하거나 한 구도로 유지한다.
enum class VALTAN_CINEMATIC_CAMERA_EASING
{
	LINEAR,
	SMOOTHSTEP,
	HOLD,
	END
};

// WORLD는 절대 좌표다. BOSS_XZ는 보스 수평 변위를, BOSS_FACING은 보스 회전까지 반영한다. PLAYER_BOSS_FRAME은 플레이어와 보스 사이의 표현 기준을 쓴다.
enum class VALTAN_CINEMATIC_TRACKING_MODE
{
	WORLD,
	BOSS_XZ,
	BOSS_FACING,
	PLAYER_BOSS_FRAME,
	END
};

// CameraTool.cpp의 CCameraTool::Update에서 지역 선언에 쓰고, CCameraTool::Insert_Keyframe에서 매개변수로 받는다.
struct VALTAN_CINEMATIC_CAMERA_CUE final
{
	static constexpr uint32_t MAX_TRANSITION_IN_MS = 1000u;

	string strCueId;
	string strPatternId;
	string strStageId;
	string strStageActionId;
	uint32_t iStageIndex = 0u;
	uint32_t iDurationMs = 0u;
	// 같은 패턴의 직전 cue가 있을 때 이어지는 진입 블렌드 시간(ms)이다.
	uint32_t iTransitionInMs = 0u;
	// 일반 추적 카메라로 복귀하는 시간(ms) 동안 연출 소유자가 마지막 자세를 제출한다.
	uint32_t iTransitionOutMs = 0u;
	VALTAN_CINEMATIC_CAMERA_INTERPOLATION eInterpolation = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR;
	VALTAN_CINEMATIC_CAMERA_EASING eEasing = VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
	VALTAN_CINEMATIC_TRACKING_MODE eTrackingMode = VALTAN_CINEMATIC_TRACKING_MODE::WORLD;
	Engine::float3_t vTrackingOrigin = {};
	// 흔들림 진폭은 월드 단위다. 자기 구간에서 감쇠해 cue가 끝난 뒤 남지 않는다.
	Engine::f32_t fShakeAmplitude = 0.f;
	uint32_t iShakeDurationMs = 0u;
	vector<VALTAN_CINEMATIC_CAMERA_KEYFRAME> Keyframes;
};

// 한 시각을 샘플한 결과다. 카메라 적용 전까지 호출자가 값으로 보관한다.
struct VALTAN_CINEMATIC_CAMERA_POSE final
{
	Engine::float3_t vEye = {};
	Engine::float3_t vLookAt = {};
	Engine::f32_t fFovYDegrees = 60.f;
	Engine::float3_t vUp = {0.f, 1.f, 0.f};
	Engine::bool_t hasUp = false;
};
NS_END
