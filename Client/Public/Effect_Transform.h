#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

struct EFFECT_SOURCE_TRANSFORM_TRACK;
struct EFFECT_SOURCE_TRANSFORM_NODE;
struct EFFECT_DISTRIBUTION_DESC;
struct EFFECT_DISTRIBUTION_KEY_DESC;

// 도구의 시간 이동과 실제 재생이 같은 시각에 같은 원본 트랙 자세를 얻도록 상태 없이 평가한다.
class CEffect_Transform final
{
private:
	CEffect_Transform() = delete;

public:
	static matrix_t Evaluate_Track(const EFFECT_SOURCE_TRANSFORM_TRACK& Track, f32_t fSampleTimeSeconds);

private:
	static matrix_t Evaluate_Node(const EFFECT_SOURCE_TRANSFORM_NODE& Node, f32_t fTimeSeconds);
	static matrix_t Evaluate_Quaternion(const EFFECT_DISTRIBUTION_DESC& Euler, f32_t fTimeSeconds);
	static vector_t Get_Quaternion(const EFFECT_DISTRIBUTION_KEY_DESC& Key);

};

NS_END
