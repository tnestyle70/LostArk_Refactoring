#pragma once

#include "EffectV2_Runtime.h"
#include "Effect_Playback.h"

NS_BEGIN(Client)

class CEffectObject;
struct EFFECT_FIXED_STEP_TRANSFORM_SAMPLE;

// 박스마다 직전 표본을 기억한다. 시간은 편집기의 커서로만 결정하고 이 클래스는 별도로 진행하지 않는다.
class CEffect_TimelinePlayback final
{
public:
	// 한 박스가 사용하는 소켓별 월드 행렬 이력이다. 다시 재생할 때는 준비 중인 후보에 사본을 둔다.
	struct ANCHOR_HISTORY final
	{
		bool Record(float seconds, const unordered_map<string, float4x4_t>& worlds, string& status);
		unordered_map<string, EFFECT_V2_PIVOT_HISTORY> slots;
		float recordedAge = -1.f;
	};

	// 저장된 박스의 시작 시각, 원본 속도와 잘라낸 앞부분만 참조해 두 시간축을 왕복한다.
	struct SOURCE_TIMING final
	{
		float Source_Seconds(double clockMs) const;
		uint32_t Timeline_Milliseconds(float seconds, uint32_t maximumMs) const;
		uint32_t startMs;
		float playRate;
		uint32_t offsetMs;
	};

	bool Sample_V1(
		CEffectObject& effect,
		float age,
		const string& assetId,
		const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& history,
		const shared_ptr<ANCHOR_HISTORY>& anchors,
		string& status);
	static EFFECT_V2_GROUP_PLAYBACK_DESC Make_V2Playback(
		const float4x4_t& pivot, float age, const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& history);

	bool Set_LoopDuration(float seconds);
	void Reset_Sample();

private:
	float m_fSampledAge = -1.f;
	float m_fLoopSeconds = 0.f;
	float m_fCycleStart = -1.f;

	// 한 번의 고정 스텝 평가가 끝날 때까지 루트와 본 이력을 함께 유지한다.
	struct TRANSFORM_HISTORY final : public IEffectTransformSource
	{
		bool Sample_Transform(float seconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& sample, string& error) const override;

	private:
		shared_ptr<const EFFECT_V2_PIVOT_HISTORY> History;
		shared_ptr<const ANCHOR_HISTORY> Anchors;
		float cycleStart;

	public:
		TRANSFORM_HISTORY(
			const shared_ptr<const EFFECT_V2_PIVOT_HISTORY>& history,
			const shared_ptr<const ANCHOR_HISTORY>& anchors,
			float start)
			: History{history}, Anchors{anchors}, cycleStart{start}
		{
		}
	};
};

NS_END
