#pragma once

#include "Client_StdDefines.h"
#include "Loading_CharacterEffectCue.h"

NS_BEGIN(Client)

enum class EFFECT_CUE_PIVOT_KIND : uint8_t
{
	PLAYER_ROOT,
	WEAPON_SOCKET,
	MODEL_BONE,
	END
};

// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow에서 LocalTransform·eFollowPolicy 필드에 값을 기록한다.
// Animation_Tool.cpp의 CAnimation_Tool::Consume_EffectTransfer에서 LocalTransform·eFollowPolicy 값을 읽는다.
struct EFFECT_AUTHORING_CUE_TRANSFER final
{
	uint64_t iTargetGeneration = 0u;
	string strAnimationAssetId;
	string strClipName;
	uint32_t iTimeMs = 0u;
	uint32_t iDurationMs = 0u;
	string strEffectAssetId;
	EFFECT_CUE_PIVOT_KIND ePivotKind = EFFECT_CUE_PIVOT_KIND::END;
	string strAnchorSlotId = "root";
	EFFECT_TRANSFORM_DESC LocalTransform{};
	EFFECT_FOLLOW_POLICY eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	EFFECT_ORIENTATION_POLICY eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
	EFFECT_STOP_POLICY eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
};

class CEffectAuthoringTransfer final
{
public:
	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	// Transfer의 내용을 s_Pending로 이동해 보관한다.
	static void Publish(EFFECT_AUTHORING_CUE_TRANSFER&& Transfer)
	{
		s_Pending = std::move(Transfer);
	}

	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Consume_EffectTransfer
	// s_Pending가 설정되지 않은 경우 false를 반환한다. s_Pending에 보관한 참조를 해제한다.
	static bool_t Consume(EFFECT_AUTHORING_CUE_TRANSFER& OutTransfer)
	{
		// 판단 1. s_Pending가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
		if (!s_Pending.has_value())
		{
			return false;
		}
		OutTransfer = std::move(*s_Pending);
		s_Pending.reset();
		return true;
	}

private:
	inline static optional<EFFECT_AUTHORING_CUE_TRANSFER> s_Pending;
};

NS_END
