#include "Animation_Playback.h"
#include "ActionPresentationTimeline.h"
#include "Model.h"
#include "Timeline_Playback.h"

NS_BEGIN(Client)

// 편집 검증과 실제 표본 계산이 같은 원본을 사용하도록 중복된 클립 이름은 거부한다.
bool CAnimation_Playback::Read_ClipMetadata(
	const shared_ptr<Engine::CModel>& model, const string& name, uint32_t& index, float& duration, float& tickRate)
{
	// 판단 1. model의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!model)
	{
		return false;
	}

	index = UINT32_MAX;

	for (uint32_t i = 0; i < model->Get_NumAnimations(); ++i)
	{
		const auto* value = model->Get_AnimationName(i);

		if (!value || value != name)
		{
			continue;
		}

		if (index != UINT32_MAX)
		{
			return false;
		}

		index = i;
	}

	float position = 0.f;

	if (index == UINT32_MAX || !model->Get_AnimationProgress(index, position, duration))
	{
		return false;
	}

	tickRate = model->Get_AnimationTickPerSecond(index);

	return std::isfinite(duration) && duration > 0.f && std::isfinite(tickRate) && tickRate > 0.f;
}

// 제품에 내보낼 큐는 실제 재생 구간 안의 클립에만 붙인다. 멈춘 마지막 포즈에는 붙이지 않는다.
const CAnimation_Playback::CLIP* CAnimation_Playback::Find_ActiveClip(span<const CLIP> clips, uint32_t clockMs)
{
	// 판단 1. clips의 항목이 조건을 만족하면 &clip을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& clip : clips)
	{
		if (!clip.muted && CTimeline_Playback::Is_Active(clockMs, clip.startMs, clip.durationMs))
		{
			return &clip;
		}
	}

	return nullptr;
}

// 직접 배치한 애니메이션만 첫 박스에 도달하기 전에도 첫 포즈를 미리 보여 준다.
const CAnimation_Playback::CLIP* CAnimation_Playback::Find_PoseClip(
	span<const CLIP> clips, uint32_t clockMs, bool holdFirstPose)
{
	// 판단 1. 클립 사이의 빈 구간에서는 직전 클립의 끝 포즈를 유지한다.
	const CLIP* selected = nullptr;
	const CLIP* first = nullptr;

	for (const auto& clip : clips)
	{
		if (clip.muted)
		{
			continue;
		}

		if (holdFirstPose && (!first || clip.startMs < first->startMs))
		{
			first = &clip;
		}

		if (!clip.clipName.empty() && clip.startMs <= clockMs && (!selected || clip.startMs > selected->startMs))
		{
			selected = &clip;
		}
	}

	return selected ? selected : first;
}

// 시퀀서의 밀리초를 제품 애니메이션의 원본 초로 환산한 뒤 모델의 tick 위치에 적용한다.
// Play_Animation(0)은 재생 시간을 더하지 않고 방금 선택한 포즈의 본 행렬을 갱신한다.
bool CAnimation_Playback::Sample_Clip(
	const shared_ptr<Engine::CModel>& model, const CLIP& clip, uint32_t clockMs, string& status)
{
	uint32_t index = 0u;
	float nativeTicks = 0.f, tickRate = 0.f;

	if (!Read_ClipMetadata(model, clip.clipName, index, nativeTicks, tickRate))
	{
		status = "Selected model clip is unavailable.";
		return false;
	}

	const ACTION_PRESENTATION_CLIP_TIMING
		timing{nativeTicks / tickRate, clip.sourcePlayMs, clip.playRate, clip.loop, clip.sourceStartMs * .001f};
	const float budget = clip.durationMs * .001f;
	const double localMs = CTimeline_Playback::Local_Milliseconds(clockMs, clip.startMs);
	const float elapsed = static_cast<float>((std::min)(localMs, static_cast<double>(clip.durationMs))) * .001f;
	ACTION_PRESENTATION_SAMPLE sample;

	// 판단 1. Set_Animation 호출은 Resolve_PreviewSequenceSample 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!CActionPresentationTimeline::Resolve_PreviewSequenceSample(
			span(&timing, 1u),
			span(&budget, 1u),
			elapsed,
			sample))
	{
		status = "Could not sample the Product animation source clock.";
		return false;
	}

	model->Set_Animation(index, false);
	model->Skip_Blend();
	model->Set_AnimPaused(true);

	// 판단 2. Play_Animation 호출에 필요한 model의 조건을 먼저 확인한다. !model->Set_AnimTrackPosition(index,
	// sample.fClipSourceTimeSeconds * tickRate)인 경우에는 false를 반환한다.
	if (!model->Set_AnimTrackPosition(index, sample.fClipSourceTimeSeconds * tickRate))
	{
		status = "The selected animation rejected its sampled time: " + clip.clipName;
		return false;
	}

	model->Play_Animation(0.f);

	return true;
}

NS_END
