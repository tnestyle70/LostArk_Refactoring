#pragma once

#include "Client_StdDefines.h"
#include "DataJsonFwd.h"

// 쿠크 애니메이션 전환 구간을 읽고 검증하여 CModel 포즈를 계산하는 공용 함수 계약을 선언한다.

#include "KoukuAnimationData.h"
#include "Model.h"
NS_BEGIN(Client)

// Shared interpretation of a Logic's authored transition interval. The caller
// retains its semantic clip/clock; this only prepares the existing CModel pose.
class CKoukuSaydonAnimationBlend final
{
public:
	// 대표 호출 위치 · Loading_BossKoukuSaydon.cpp의 Load_PresentationBindings (output에 row.AnimationBlendWindows 전달)
	static bool Read_ProductWindows(
		const DATA_JSON_VALUE& value, vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW>& output, string& status);
	// 대표 호출 위치 · Loading_BossKoukuSaydon.cpp의 Load_PresentationBindings (windows에 row.AnimationBlendWindows 전달)
	static bool Validate_ModelWindows(
		const Engine::CModel& model, span<const KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> windows, string& status);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreview (windows에 member.pattern.AnimationBlendWindows 전달)
	static bool Sample_Pose(
		const Engine::CModel& model,
		span<const KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> windows,
		double patternMs,
		Engine::CModel::ANIMATION_TRANSITION_POSE& output,
		bool& active,
		string& status);
};
NS_END
