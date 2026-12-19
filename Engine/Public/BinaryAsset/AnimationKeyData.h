#pragma once

// WAnimation reader와 재생 채널이 값으로 보관하는 키다. 시각은 clip의 tick, 위치·회전은 본 로컬 공간이다.
#include "Engine_Typedef.h"
#include "Engine_StdDefines.h"

NS_BEGIN(Engine)
// position/scale과 rotation은 독립 tick 배열을 가진다. reader는 비감소 시각을 허용하고 rotation을 정규화한다.
// 주요 사용 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Compile
struct MODEL_VECTOR_KEY_DATA
{
	f32_t timeTicks = {};
	float3_t value = {};
};

// 회전 키 한 개의 native tick과 quaternion 값이다. position/scale 키와 시간 배열을 공유하지 않는다.
// 주요 사용 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Compile
struct MODEL_QUAT_KEY_DATA
{
	f32_t timeTicks = {};
	float4_t value = {0.f, 0.f, 0.f, 1.f};
};
NS_END
