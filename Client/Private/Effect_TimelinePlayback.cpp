#include "Effect_TimelinePlayback.h"
#include "Effect_Object.h"
#include "Timeline_Playback.h"

NS_BEGIN(Client)

bool CEffect_TimelinePlayback::ANCHOR_HISTORY::Record(
	float seconds, const unordered_map<string, float4x4_t>& worlds, string& status)
{
	// 판단 1. 기존 슬롯을 모두 확인한 다음 새 시각을 기록한다. 변경된 슬롯을 다른 본의 이력에 이어 붙이지 않는다.
	if (recordedAge >= 0.f)
	{
		bool sameSlots = worlds.size() == slots.size();

		for (const auto& entry : worlds)
		{
			if (!slots.contains(entry.first))
			{
				sameSlots = false;
				break;
			}
		}

		if (!sameSlots)
		{
			status = "V1 source anchor slots changed during playback; refresh the Effect snapshot.";
			return false;
		}
	}

	for (const auto& [slot, world] : worlds)
	{
		if (slot.empty())
		{
			status = "V1 source anchor has an empty runtime slot.";
			return false;
		}

		if (!slots[slot].Record(seconds, world, false, status))
		{
			return false;
		}
	}

	recordedAge = seconds;

	return true;
}

float CEffect_TimelinePlayback::SOURCE_TIMING::Source_Seconds(double clockMs) const
{
	const double localMs = CTimeline_Playback::Local_Milliseconds(clockMs, startMs);

	return static_cast<float>((localMs * playRate + offsetMs) * .001);
}

// 과거 입자 생성 시각에 해당하는 모델 포즈를 다시 찾을 때만 편집기의 정수 밀리초로 되돌린다.
uint32_t CEffect_TimelinePlayback::SOURCE_TIMING::Timeline_Milliseconds(float seconds, uint32_t maximumMs) const
{
	const double elapsed = (std::max)(0.0, static_cast<double>(seconds) * 1000.0 - offsetMs) / playRate;

	return static_cast<uint32_t>((std::clamp)(std::llround(startMs + elapsed), 0ll, static_cast<long long>(maximumMs)));
}

bool CEffect_TimelinePlayback::Sample_V1(
	CEffectObject& effect,
	float age,
	const string& assetId,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& history,
	const shared_ptr<ANCHOR_HISTORY>& anchors,
	string& status)
{
	effect.Set_Playing(false);

	const float cycleStart =
		m_fLoopSeconds > 0.f
			? static_cast<float>(std::floor(static_cast<double>(age) / m_fLoopSeconds) * m_fLoopSeconds)
			: 0.f;
	const TRANSFORM_HISTORY provider{history, anchors, cycleStart};

	// 첫 표본, 되감기, 다음 반복은 해당 회차의 처음부터 다시 계산한다.
	// 같은 회차의 순방향 이동은 직전 성공 시각과의 차이만 적용한다.
	const bool seek = m_fSampledAge < 0.f || age < m_fSampledAge || cycleStart != m_fCycleStart;
	const bool sampled =
		seek ? effect.Set_SampleTimeWithTransformHistory((std::max)(0.f, age - cycleStart), provider, status)
			 : effect.Advance_PreviewWithTransformHistory(age - m_fSampledAge, provider, status);

	// 판단 1. 순방향 진행과 seek 중 선택한 평가에서 실패하면 원래 진단을 우선한다. 렌더 실패가 격리된 효과인지 따로 확인해 전체 미리보기에 전파할지를 정한다.
	if (!sampled)
	{
		if (status.empty())
		{
			status = "Effect sampling failed: " + assetId;
		}

		return false;
	}

	m_fSampledAge = age;
	m_fCycleStart = cycleStart;
	effect.Set_Visible(true);

	if (effect.Is_RenderFailureIsolated())
	{
		status = effect.Get_Status();
		return false;
	}

	return true;
}

EFFECT_V2_GROUP_PLAYBACK_DESC CEffect_TimelinePlayback::Make_V2Playback(
	const float4x4_t& pivot, float age, const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& history)
{
	EFFECT_V2_GROUP_PLAYBACK_DESC playback;
	playback.PivotWorld = pivot;
	playback.bExternalClock = true;
	playback.fInitialAgeSeconds = age;
	playback.PivotHistory = history;

	return playback;
}

bool CEffect_TimelinePlayback::Set_LoopDuration(float seconds)
{
	m_fLoopSeconds = seconds;
	return std::isfinite(seconds) && seconds > 0.f;
}

void CEffect_TimelinePlayback::Reset_Sample()
{
	m_fSampledAge = -1.f;
}

bool CEffect_TimelinePlayback::TRANSFORM_HISTORY::Sample_Transform(
	float seconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& sample, string& error) const
{
	seconds += cycleStart;

	// 판단 1. 시뮬레이션은 반복 구간의 0초부터 요청한다. 본과 루트는 원본의 연속된 시각으로 함께 조회한다.
	if (!History->Sample(seconds, sample.RootWorld, error))
	{
		return false;
	}

	sample.SourceAnchorWorlds.clear();

	if (Anchors)
	{
		for (const auto& [slot, values] : Anchors->slots)
		{
			float4x4_t world;

			if (!values.Sample(seconds, world, error))
			{
				error = "Source anchor '" + slot + "': " + error;
				return false;
			}

			sample.SourceAnchorWorlds.emplace(slot, world);
		}
	}

	return true;
}

NS_END
