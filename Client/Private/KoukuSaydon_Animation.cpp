#include "KoukuSaydon.h"
#include "KoukuSaydonCompositionDocument.h"
#include "Body_KoukuSaydon.h"
#include "Profiler.h"
#include "KoukuSaydonAnimationBlend.h"
#include "Loading_BossKoukuSaydon.h"
#include "KoukuSaydonPresentationPartsService.h"
#include "AnimationTargetService.h"
#include "CombatHUDViewModel.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include "GameInstance.h"
#include "Model.h"
#include "Transform.h"
#include <random>

NS_BEGIN(Client)

// 직접 호출 · CClientReplication::Apply_WorldSnapshot(ClientReplication.cpp)
// 서버에서 받은 재생 창을 해당 보스 모델의 현재 애니메이션 상태에 연결한다.
bool_t CKoukuSaydon::Set_NetworkAnimationWindow(
	const f32_t ageSeconds,
	const f32_t holdSeconds,
	const f32_t startOffsetSeconds,
	const uint32_t sourceStartMs,
	const uint32_t sourceEndMs)
{
	Resolve_PendingAnimationPose();

	// 판단 1. ageSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pModelCom || !isfinite(ageSeconds) || ageSeconds < 0.f || !isfinite(holdSeconds) || holdSeconds < 0.f ||
		holdSeconds > 600.f || !isfinite(startOffsetSeconds) || startOffsetSeconds < 0.f || startOffsetSeconds > 600.f)
	{
		return false;
	}

	const auto clip = m_pModelCom->Get_CurrentAnimIndex();
	float cursor = 0.f, duration = 0.f;
	const float ticksPerSecond = m_pModelCom->Get_AnimationTickPerSecond(clip);

	if (!m_pModelCom->Get_AnimationProgress(clip, cursor, duration) || !isfinite(ticksPerSecond) ||
		ticksPerSecond <= 0.f)
	{
		return false;
	}

	const float animationAge = (max)(0.f, ageSeconds - startOffsetSeconds);
	const float sampleAge = holdSeconds > 0.f ? (min)(animationAge, holdSeconds) : animationAge;
	double sourceMs = 0.0;

	if (!Client::CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
			sourceStartMs,
			sourceEndMs,
			double(sampleAge) * 1000.0,
			m_fNetworkAnimationPlayRate,
			double(duration) * 1000.0 / ticksPerSecond,
			m_isNetworkAnimationLoop,
			sourceMs))
	{
		return false;
	}

	const float ticks = (min)(duration, float(sourceMs * .001 * ticksPerSecond));

	// The source window owns wrapping. Disable the model's full-clip loop so
	// its endpoint cannot wrap behind the cropped-range sampler.
	if (!m_pModelCom->Start_Animation(clip, false) || !m_pModelCom->Set_AnimTrackPosition(clip, ticks))
	{
		return false;
	}

	m_fNetworkAnimationAgeSeconds = ageSeconds;
	m_fNetworkAnimationHoldSeconds = holdSeconds;
	m_fNetworkAnimationStartOffsetSeconds = startOffsetSeconds;
	m_iNetworkAnimationSourceStartMs = sourceStartMs;
	m_iNetworkAnimationSourceEndMs = sourceEndMs;
	m_bNetworkAnimationWindow = true;
	m_iNetworkSemanticClip = clip;
	m_pModelCom->Skip_Blend();
	m_pModelCom->Set_AnimPaused(true);
	m_pModelCom->Update_Animation(0.f);
	Synchronize_WeaponPose();

	return true;
}

// 직접 호출 · CClientReplication::Apply_WorldSnapshot(ClientReplication.cpp)
// 서버가 결정한 애니메이션 전환 구간들을 보관해 시간에 맞는 두 포즈를 샘플링하도록 한다.
bool_t CKoukuSaydon::Set_NetworkAnimationBlendWindows(
	const vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW>& windows,
	const string_view semanticOccurrenceId,
	const f32_t patternAgeSeconds)
{
	Resolve_PendingAnimationPose();

	// 판단 1. patternAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pModelCom || !m_bNetworkAnimationWindow || !isfinite(patternAgeSeconds) || patternAgeSeconds < 0.f)
	{
		return false;
	}

	string status;

	if (!CKoukuSaydonAnimationBlend::Validate_ModelWindows(*m_pModelCom, windows, status))
	{
		return false;
	}

	const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE* semantic = nullptr;

	for (const auto& window : windows)
	{
		for (const auto* row : {&window.Source, &window.Target})
		{
			if (row->strOccurrenceId == semanticOccurrenceId)
			{
				if (semantic && *semantic != *row)
				{
					return false;
				}

				semantic = row;
			}
		}
	}

	const char* clipName = m_pModelCom->Get_AnimationName(m_iNetworkSemanticClip);

	// 판단 2. semantic의 멤버 iStartOffsetMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!semantic || !clipName || semantic->strRuntimeClip != clipName)
	{
		return false;
	}

	CModel::ANIMATION_TRANSITION_POSE pose;
	bool active = false;

	if (!CKoukuSaydonAnimationBlend::Sample_Pose(
			*m_pModelCom,
			windows,
			double(patternAgeSeconds) * 1000.0,
			pose,
			active,
			status) ||
		(active && !m_pModelCom->Set_AnimationTransitionPose(pose)))
	{
		return false;
	}

	const float semanticAge = (max)(0.f, patternAgeSeconds - semantic->iStartOffsetMs * .001f);

	if (!active)
	{
		float ticks = 0.f;

		// 판단 3. m_pModelCom->Set_AnimTrackPosition도 ticks를 사용하므로 먼저 Try_SampleNetworkAnimationTicks의 결과를
		// 확인한다. 이 경우에는 false를 반환한다.
		if (!Try_SampleNetworkAnimationTicks(semanticAge, m_iNetworkSemanticClip, m_fNetworkAnimationPlayRate, ticks))
		{
			return false;
		}

		if (m_bNetworkAnimationTransition)
		{
			pose.sourceIndex = m_iTransitionSourceIndex;
			pose.sourceTicks = m_fTransitionSourceTicks;
			pose.targetIndex = m_iNetworkSemanticClip;
			pose.targetTicks = ticks;
			pose.durationSeconds = m_fTransitionDurationSeconds;
			pose.elapsedSeconds = semanticAge;
			pose.playRate = m_fTransitionPlayRate;

			if (!m_pModelCom->Set_AnimationTransitionPose(pose))
			{
				return false;
			}
		}
		else
		{
			m_pModelCom->Clear_AnimationTransitionPose();
			m_pModelCom->Set_Animation(m_iNetworkSemanticClip, false, 0.f);

			if (!m_pModelCom->Set_AnimTrackPosition(m_iNetworkSemanticClip, ticks))
			{
				return false;
			}

			m_pModelCom->Skip_Blend();
			m_pModelCom->Update_Animation(0.f);
		}
	}

	m_NetworkAnimationBlendWindows = windows;
	m_iNetworkSemanticAbsoluteStartMs = semantic->iStartOffsetMs;
	m_fNetworkPatternAgeSeconds = patternAgeSeconds;
	m_pModelCom->Set_AnimPaused(true);
	Synchronize_WeaponPose();

	return true;
}

// 직접 호출 · CClientReplication::Apply_WorldSnapshot(ClientReplication.cpp)
// 현재 네트워크 애니메이션 시각에 해당하는 전환 포즈를 몸체 모델에 적용한다.
bool_t CKoukuSaydon::Apply_NetworkAnimationTransition(
	const char_t* sourceClip,
	const f32_t sourceMs,
	const f32_t durationMs,
	const f32_t ageSeconds,
	const f32_t playRate)
{
	Resolve_PendingAnimationPose();

	// 판단 1. sourceMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pModelCom || !m_bNetworkAnimationWindow || !sourceClip || !isfinite(sourceMs) || sourceMs < 0.f ||
		!isfinite(durationMs) || durationMs <= 0.f || durationMs > 1000.f || !isfinite(ageSeconds) ||
		ageSeconds < 0.f || !isfinite(playRate) || playRate <= 0.f)
	{
		return false;
	}

	uint32_t sourceIndex = UINT32_MAX;

	for (uint32_t i = 0; i < m_pModelCom->Get_NumAnimations(); ++i)
	{
		const char_t* name = m_pModelCom->Get_AnimationName(i);

		if (name && string_view(sourceClip) == name)
		{
			sourceIndex = i;
			break;
		}
	}

	if (sourceIndex == UINT32_MAX)
	{
		return false;
	}

	const uint32_t targetIndex = m_pModelCom->Get_CurrentAnimIndex();
	float cursor = 0.f, sourceEnd = 0.f;
	const float sourceTicksPerSecond = m_pModelCom->Get_AnimationTickPerSecond(sourceIndex);

	if (!m_pModelCom->Get_AnimationProgress(sourceIndex, cursor, sourceEnd) || !isfinite(sourceTicksPerSecond) ||
		sourceTicksPerSecond <= 0.f || !isfinite(sourceEnd) || sourceEnd <= 0.f)
	{
		return false;
	}

	CModel::ANIMATION_TRANSITION_POSE pose;
	pose.sourceIndex = sourceIndex;
	pose.targetIndex = targetIndex;
	pose.sourceTicks = (min)(sourceEnd, sourceMs * .001f * sourceTicksPerSecond);

	if (!Try_SampleNetworkAnimationTicks(ageSeconds, targetIndex, playRate, pose.targetTicks))
	{
		return false;
	}

	pose.durationSeconds = durationMs * .001f;
	pose.elapsedSeconds = ageSeconds;
	pose.playRate = playRate;

	const bool waitingForAnimation = m_fNetworkAnimationAgeSeconds < m_fNetworkAnimationStartOffsetSeconds;

	if (!waitingForAnimation && !m_pModelCom->Set_AnimationTransitionPose(pose))
	{
		return false;
	}

	m_iTransitionSourceIndex = sourceIndex;
	m_fTransitionSourceTicks = pose.sourceTicks;
	m_fTransitionDurationSeconds = pose.durationSeconds;
	m_fTransitionAgeSeconds = ageSeconds;
	m_fTransitionPlayRate = playRate;
	m_bNetworkAnimationTransition = true;
	m_pModelCom->Set_AnimPaused(true);
	Synchronize_WeaponPose();

	return true;
}

// 지정 구간의 현재 pose를 직접 샘플한다. 실패하면 마지막 유효 pose를 유지한다.
void CKoukuSaydon::Sample_NetworkAnimationWindow()
{
	const float animationAge =
		m_iNetworkSemanticAbsoluteStartMs != UINT32_MAX
			? float((max)(0.0, m_fNetworkPatternAgeSeconds - double(m_iNetworkSemanticAbsoluteStartMs) * .001))
			: (max)(0.f, m_fNetworkAnimationAgeSeconds - m_fNetworkAnimationStartOffsetSeconds);

	Resolve_PendingAnimationPose();

	const auto clip = m_iNetworkSemanticClip;
	float ticks = 0.f;
	bool sampled = Try_SampleNetworkAnimationTicks(animationAge, clip, m_fNetworkAnimationPlayRate, ticks);
	CModel::ANIMATION_TRANSITION_POSE logicPose;
	bool logicActive = false;
	string blendStatus;

	if (sampled)
	{
		sampled = CKoukuSaydonAnimationBlend::Sample_Pose(
			*m_pModelCom,
			m_NetworkAnimationBlendWindows,
			m_fNetworkPatternAgeSeconds * 1000.0,
			logicPose,
			logicActive,
			blendStatus);
	}

	if (sampled && logicActive)
	{
		sampled = m_pModelCom->Set_AnimationTransitionPose(logicPose);
	}
	else if (
		sampled && m_bNetworkAnimationTransition &&
		m_fNetworkAnimationAgeSeconds >= m_fNetworkAnimationStartOffsetSeconds)
	{
		CModel::ANIMATION_TRANSITION_POSE pose;
		pose.sourceIndex = m_iTransitionSourceIndex;
		pose.sourceTicks = m_fTransitionSourceTicks;
		pose.targetIndex = clip;
		pose.targetTicks = ticks;
		pose.durationSeconds = m_fTransitionDurationSeconds;
		pose.elapsedSeconds = animationAge;
		pose.playRate = m_fTransitionPlayRate;
		sampled = m_pModelCom->Set_AnimationTransitionPose(pose);
		m_fTransitionAgeSeconds = animationAge;
	}
	else if (sampled)
	{
		m_pModelCom->Clear_AnimationTransitionPose();
		m_pModelCom->Set_Animation(clip, false, 0.f);
		sampled = m_pModelCom->Set_AnimTrackPosition(clip, ticks);

		if (sampled)
		{
			m_pModelCom->Skip_Blend();
			m_pModelCom->Update_Animation(0.f);
		}
	}

	if (!sampled)
	{
		// 판단 1. 구간 샘플 실패 시 잘리지 않은 원본 clip으로 넘어가지 않도록 마지막 포즈를 고정한다.
		m_pModelCom->Set_AnimPaused(true);
		m_bNetworkAnimationWindow = false;
		m_bNetworkAnimationTransition = false;
		OutputDebugStringA("[KoukuSaydon] Network animation source window could not be sampled.\n");
	}
}

// m_NetworkAnimationBlendWindows를 비우고 m_iNetworkAnimationSourceEndMs 값을 0u로 되돌린다.
void CKoukuSaydon::Reset_AnimationPlayback(bool_t)
{
	m_iPendingHitReactionSoundClip = UINT32_MAX;
	m_bNetworkAnimationWindow = false;
	m_bNetworkAnimationTransition = false;
	m_NetworkAnimationBlendWindows.clear();
	m_iNetworkSemanticClip = UINT32_MAX;
	m_iNetworkSemanticAbsoluteStartMs = UINT32_MAX;
	m_fNetworkPatternAgeSeconds = 0.0;
	m_iNetworkAnimationSourceStartMs = m_iNetworkAnimationSourceEndMs = 0u;
	m_fNetworkAnimationHoldSeconds = 0.f;
	m_fNetworkAnimationAgeSeconds = 0.f;
	m_fNetworkAnimationStartOffsetSeconds = 0.f;
}

// 새 클립이 시작되면 해당 애니메이션의 피격 소리 재생 후보를 준비한다.
void CKoukuSaydon::On_AnimationStarted(const char_t* clip, bool_t networkAction)
{
	if (networkAction)
	{
		Arm_HitReactionSound(clip);
	}
}

// 액터의 기본 모델에 이어 쿠크 몸체에 연결된 부착 모델까지 방문자에 전달한다.
void CKoukuSaydon::Visit_PresentationModels(const MODEL_VISITOR& visit) const
{
	CActorObject::Visit_PresentationModels(visit);
	m_pBody->Visit_AttachmentModels(visit);
}

// 호출 위치 · CKoukuSaydon::Sample_NetworkAnimationWindow
// 경과 초가 유한한 음이 아닌 값이고 모델에 현재 클립이 있으면 재생 배율과 초당 틱 수로 클립 시각을 구한다.
bool_t CKoukuSaydon::Try_SampleNetworkAnimationTicks(
	const f32_t animationAgeSeconds, const uint32_t clip, const f32_t playRate, f32_t& outTicks) const
{
	// 판단 1. animationAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pModelCom || !isfinite(animationAgeSeconds) || animationAgeSeconds < 0.f)
	{
		return false;
	}

	float cursor = 0.f, duration = 0.f;
	const float ticksPerSecond = m_pModelCom->Get_AnimationTickPerSecond(clip);

	if (!m_pModelCom->Get_AnimationProgress(clip, cursor, duration) || !isfinite(ticksPerSecond) ||
		ticksPerSecond <= 0.f)
	{
		return false;
	}

	const float sampleAge = m_fNetworkAnimationHoldSeconds > 0.f
								? (min)(animationAgeSeconds, m_fNetworkAnimationHoldSeconds)
								: animationAgeSeconds;
	double sourceMs = 0.0;

	if (!Client::CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
			m_iNetworkAnimationSourceStartMs,
			m_iNetworkAnimationSourceEndMs,
			double(sampleAge) * 1000.0,
			playRate,
			double(duration) * 1000.0 / ticksPerSecond,
			m_isNetworkAnimationLoop,
			sourceMs))
	{
		return false;
	}

	outTicks = (min)(duration, float(sourceMs * .001 * ticksPerSecond));

	return true;
}

NS_END
