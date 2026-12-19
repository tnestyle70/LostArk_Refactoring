#include "Effect_Playback_Internal.h"
#include "GameInstance.h"

// 재생 시작과 시간 이동, 반복 종료를 관리한다. 고정 간격마다 Step이 상태를 갱신하고 Rebuild_Frame이 표시할 결과를 만든다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 호출 위치 · CEffectPlayback::Reset
// 준비 자원에 고정된 이펙트 문서가 있으면 이를 선택하고 없으면 객체에 연결된 기본 문서를 쓴다.
const Client::EFFECT_DOCUMENT_DESC& CEffectPlayback::Get_StagedDocument() const
{
	return nullptr != m_pPreparedResources && nullptr != m_pPreparedResources->pImmutableDocument
			   ? *m_pPreparedResources->pImmutableDocument
			   : m_Document;
}
// m_ParticleParameters, m_WorldParameterValues, m_WorldParameterDistributions를 비우고 m_bFrameInputsDirty 값을 true로 되돌린다.
void CEffectPlayback::Reset()
{
	m_ParticleParameters.clear();
	m_WorldParameterValues.clear();
	m_WorldParameterDistributions.clear();
	m_strWorldParameterContractError.clear();
	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_bSourceVisualProgramActive &&
		!m_ReconstructedRuntimeBoundary.Admit_Execution(GateStatus))
	{
		m_Frame = {};
		m_bFrameInputsDirty = true;
		return;
	}

	m_MissedShowtimeBursts.clear();
	m_PresentedShowtimeBursts.clear();

	const auto& asset = Get_StagedDocument().strEffectAssetId;

	m_bShowtimeBurstPresentation = asset == "effect.kouku.gate3.showtime.gun.signature" ||
								   asset == "effect.kouku.gate3.showtime.gun.signature.world" ||
								   asset == "effect.kouku.gate3.showtime.gun.muzzle" ||
								   asset == "effect.kouku.gate3.showtime.gun.muzzle.world";
	m_fSampleTimeSeconds = 0.f;
	m_fAccumulatorSeconds = 0.0;
	m_iSimulationStep = 0u;
	m_vPreviousRootPosition = {};
	m_vParentVelocity = {};
	m_bPreviousRootPositionInitialized = false;
	m_bSourceEventQueueOverflow = false;
	m_PendingSourceEvents.clear();
	m_Frame = {};
	m_bFrameInputsDirty = true;

	// 판단 1. m_WorldParameterDistributions에 넣을 값은 Get_StagedDocument().Elements의 각 항목에서 가져온다.
	for (const EFFECT_ELEMENT_DESC& Element : Get_StagedDocument().Elements)
	{
		if (!Is_PlaybackElementAdmitted(Element))
		{
			continue;
		}

		ELEMENT_STATE& State = m_States[Element.strElementId];
		State = {};

		if (Element.SourceRecipe.bEnabled)
		{
			// 판단 1-1. m_WorldParameterDistributions에 넣을 값은 Element.SourceRecipe.Modules의 각 항목에서 가져온다.
			for (const auto& Module : Element.SourceRecipe.Modules)
			{
				if (!SourceModule_Enabled(Module))
				{
					continue;
				}

				// 판단 1-1-1. m_WorldParameterDistributions에 넣을 값은 Module.Distributions의 각 항목에서 가져온다.
				for (const auto& Distribution : Module.Distributions)
				{
					if (Distribution.eParameterBinding != EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE)
					{
						continue;
					}

					m_WorldParameterDistributions.push_back(&Distribution);

					const bool_t color = (SourceClass_Matches(Module, "particlemodulecoloroverlife") &&
										  (Distribution.strPropertyPath == "coloroverlife" ||
										   Distribution.strPropertyPath == "alphaoverlife")) ||
										 (SourceClass_Matches(Module, "particlemodulecolorscaleoverlife") &&
										  (Distribution.strPropertyPath == "colorscaleoverlife" ||
										   Distribution.strPropertyPath == "alphascaleoverlife"));
					const bool_t supportedCarrier =
						Is_ParticleSimulationElement(Element, Is_SourceVisualProgramElementAdmitted(Element)) ||
						Element.eKind == EFFECT_ELEMENT_KIND::LIGHT ||
						Element.eKind == EFFECT_ELEMENT_KIND::SCREEN_POST;

					if (!color || !supportedCarrier)
					{
						m_strWorldParameterContractError =
							"WORLD_SAMPLE currently requires a supported particle/light/post color update: " +
							Element.strElementId;
					}

					State.bWorldParameterColor = State.bWorldParameterColor || color;
				}
			}
		}

		State.iRandomState = Hash_RuntimeRandomIdentity(Element) ^ Element.Detail.Particle.iRandomSeed;

		if (0u == State.iRandomState)
		{
			State.iRandomState = 1u;
		}

		Initialize_ModuleRandomStates(Element, State);
	}

	float4x4_t Identity{};

	XMStoreFloat4x4(&Identity, XMMatrixIdentity());

	if (m_WorldParameterDistributions.empty())
	{
		Rebuild_Frame(Identity);
	}
}

// 직접 호출 · CEffectObject::Set_PresentationSample(Effect_Object.cpp)
// fTimeDelta가 유한하지 않은 경우 또는 fTimeDelta 값이 0.f 이하인 경우 이 단계에서 반환한다. 입력 RootWorld를 Rebuild_Frame에 전달한다.
void CEffectPlayback::Update(const f32_t fTimeDelta, const float4x4_t& RootWorld)
{
	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Playback.Update");
	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_bSourceVisualProgramActive &&
		!m_ReconstructedRuntimeBoundary.Admit_Execution(GateStatus))
	{
		m_Frame = {};
		m_bFrameInputsDirty = true;
		return;
	}

	if (!m_WorldParameterDistributions.empty() &&
		!Validate_ParticleParameters(m_ParticleParameters, m_strSourceVisualProgramStatus))
	{
		return;
	}

	// 판단 1. fTimeDelta가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fTimeDelta) || fTimeDelta <= 0.f)
	{
		Rebuild_Frame(RootWorld);
		return;
	}

	if (m_bShowtimeBurstPresentation)
	{
		m_MissedShowtimeBursts.clear();
		m_bFrameInputsDirty = true;
	}

	m_fAccumulatorSeconds += static_cast<f64_t>(fTimeDelta);
	uint32_t iSteps = 0u;

	while (m_fAccumulatorSeconds + FIXED_STEP_EPSILON >= FIXED_STEP_SECONDS_EXACT && iSteps < MAX_CATCH_UP_STEPS)
	{
		if (!Step(FIXED_STEP_SECONDS, RootWorld))
		{
			return;
		}

		Capture_MissedShowtimeBursts(RootWorld);
		m_fAccumulatorSeconds = (std::max)(0.0, m_fAccumulatorSeconds - FIXED_STEP_SECONDS_EXACT);
		++iSteps;
	}

	Rebuild_Frame(RootWorld);
	Append_MissedShowtimeBursts();
}

// 직접 호출 · CEffectObject::Reset(Effect_Object.cpp)
// m_WorldParameterDistributions가 비어 있지 않은 경우 이 단계에서 반환한다. true 값을 m_bFrameInputsDirty에 기록한다. 입력 RootWorld를 Rebuild_Frame에 전달한다.
void CEffectPlayback::Seek(const f32_t fSampleTimeSeconds, const float4x4_t& RootWorld)
{
	string GateStatus;

	if (!m_bReconstructedSourceRuntimeActive && !m_bSourceVisualProgramActive &&
		!m_ReconstructedRuntimeBoundary.Admit_Execution(GateStatus))
	{
		m_Frame = {};
		m_bFrameInputsDirty = true;
		return;
	}

	// 판단 1. 시간별로 달라지는 외부 매개변수가 있는 이펙트는 하나의 루트 행렬만으로 되감은 궤적을 복원할 수 없다. 필요한 이력이 없는 탐색은 재생 상태를 초기화하기 전에 끝낸다.
	if (!m_WorldParameterDistributions.empty())
	{
		m_strSourceVisualProgramStatus = "WORLD_SAMPLE seek requires typed parameter history.";
		return;
	}

	const f32_t fTarget =
		std::clamp(std::isfinite(fSampleTimeSeconds) ? fSampleTimeSeconds : 0.f, 0.f, Get_DurationSeconds());

	Reset();
	m_bFrameInputsDirty = true;

	/* A zero-time product cue still needs to freeze snapshot attachments at the
	post-Character root supplied by the presentation service. Product staging
	does not call Seek, so this is the first snapshot capture for that instance. */
	for (const EFFECT_ELEMENT_DESC& Element : Get_StagedDocument().Elements)
	{
		if (!Element.bVisible || !Element.ActionCueAttachment.bEnabled || Element.ActionCueAttachment.bFollow ||
			Element.Detail.Timing.fStartDelaySeconds > fTarget)
		{
			continue;
		}

		ELEMENT_STATE& State = m_States[Element.strElementId];
		State.ActionRootWorld = RootWorld;
		State.bActionRootCaptured = true;
	}

	const uint64_t iTargetSteps =
		static_cast<uint64_t>(std::floor(static_cast<f64_t>(fTarget) / FIXED_STEP_SECONDS_EXACT + FIXED_STEP_EPSILON));

	for (uint64_t iStep = 0u; iStep < iTargetSteps; ++iStep)
	{
		if (!Step(FIXED_STEP_SECONDS, RootWorld))
		{
			return;
		}
	}

	m_fAccumulatorSeconds =
		(std::max)(0.0, static_cast<f64_t>(fTarget) - static_cast<f64_t>(iTargetSteps) * FIXED_STEP_SECONDS_EXACT);
	m_fSampleTimeSeconds = fTarget;
	Rebuild_Frame(RootWorld);
	Mark_ShowtimeBurstsPresented();
}
// 소유자가 중지할 때까지 재생하려면 유효한 원본 방출기와 무한 반복 대상이 모두 필요하다.
bool_t CEffectPlayback::Enable_OwnerSustainedSourceLoops(string& strOutError)
{
	const auto& Document = Get_StagedDocument();
	bool_t bValid = m_fSourceLoopEndSeconds <= 0.f && Document.ModelCues.empty() && Document.OwnerControls.empty();
	bool_t bHasInfiniteEmitter = false;

	for (const auto& Element : Document.Elements)
	{
		const auto& Recipe = Element.SourceRecipe;
		const bool_t bSourceParticle = Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE &&
									   (Recipe.strRendererShape == "sprite" || Recipe.strRendererShape == "mesh");

		// 판단 1. Recipe.fEmitterDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!Is_PlaybackElementAdmitted(Element) || (!bSourceParticle && !Is_PortableAuthoredRibbonCarrier(Element)) ||
			!Recipe.bEnabled || !isfinite(Recipe.fEmitterDurationSeconds) || Recipe.fEmitterDurationSeconds <= 0.f)
		{
			bValid = false;
			break;
		}

		if (Recipe.iEmitterLoopCount == 0u)
		{
			bHasInfiniteEmitter = true;
		}
	}

	if (!bValid || !bHasInfiniteEmitter)
	{
		strOutError =
			"Owner-sustained playback requires admitted source sprite/mesh or native Cascade Ribbon emitters and at least one EmitterLoops=0 emitter.";
		return false;
	}

	m_bOwnerSustainedSourceLoops = true;
	m_bFrameInputsDirty = true;
	strOutError.clear();

	return true;
}

// 원본 반복 종료 시간은 유한한 0 이상의 초 단위 값이어야 한다. 허용된 시각만 재생 설정에 반영한다.
// 직접 호출 위치 · CEffectObject::Set_SourceLoopEndSeconds(Effect_Object.h).
bool_t CEffectPlayback::Set_SourceLoopEndSeconds(const f32_t fEndSeconds, string& strOutError)
{
	// 판단 1. fEndSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fEndSeconds) || fEndSeconds < 0.f || (fEndSeconds > 0.f && m_bOwnerSustainedSourceLoops))
	{
		strOutError = "Bounded source loops need a finite end and cannot share an owner-sustained clock.";
		return false;
	}

	if (fEndSeconds > 0.f)
	{
		const auto& Document = Get_StagedDocument();
		bool_t bValid = !Document.Elements.empty() && Document.ModelCues.empty() && Document.OwnerControls.empty();

		for (const auto& Element : Document.Elements)
		{
			const auto& Recipe = Element.SourceRecipe;
			const bool_t bNativeParticle =
				Is_ParticleSimulationElement(Element, Is_SourceVisualProgramElementAdmitted(Element)) &&
				(Recipe.strRendererShape == "sprite" || Recipe.strRendererShape == "mesh" ||
				 Is_PortableAuthoredRibbonCarrier(Element));

			// 동반 조명은 입자를 생성하지 않지만 같은 재생 종료 시각을 따른다.
			const bool_t bSourceLight =
				Element.eKind == EFFECT_ELEMENT_KIND::LIGHT && Recipe.strRendererShape == "light";

			if (!Is_PlaybackElementAdmitted(Element) || (!bNativeParticle && !bSourceLight) || !Recipe.bEnabled ||
				!isfinite(Recipe.fEmitterDurationSeconds) || Recipe.fEmitterDurationSeconds <= 0.f)
			{
				bValid = false;
				break;
			}
		}

		if (!bValid)
		{
			strOutError =
				"Bounded source playback requires admitted source sprite/mesh or native Cascade Ribbon emitters.";
			return false;
		}
	}

	// A finite emitter can own Lifetime=0 particles (for example a frozen burst).
	// Its original loop count still ends births; this explicit presentation window
	// keeps those particles alive until the external owner stops or ends the scene.
	// Reset/rewind preserves this instance policy. Staging another document clears it.
	m_fSourceLoopEndSeconds = fEndSeconds;
	m_bFrameInputsDirty = true;
	strOutError.clear();

	return true;
}

// m_bOwnerSustainedSourceLoops 조건이 켜진 경우 또는 m_fSampleTimeSeconds 값이 Get_DurationSeconds() 미만인 경우 false를 반환한다.
bool_t CEffectPlayback::Is_Finished() const
{
	if (m_bOwnerSustainedSourceLoops || m_fSampleTimeSeconds < Get_DurationSeconds())
	{
		return false;
	}

	// 판단 1. m_States의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& Pair : m_States)
	{
		if (!Pair.second.Particles.empty() || !Pair.second.TrailPoints.empty() || !Pair.second.AfterImages.empty())
		{
			return false;
		}
	}

	return true;
}

// 완료한 고정 스텝 수에 스텝 시간을 곱하고 남은 누적 시간을 더해 현재 재생 시각(초)을 구한다.
f64_t CEffectPlayback::Get_FixedStepClockSeconds() const
{
	return static_cast<f64_t>(m_iSimulationStep) * FIXED_STEP_SECONDS_EXACT + m_fAccumulatorSeconds;
}

NS_END
