#include "Effect_Playback_Internal.h"
#include "GameInstance.h"
#include "Effect_Object.h"

// 본과 루트가 움직이는 동안 각 시뮬레이션 시각에 대응하는 과거 위치를 복원한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

static f32_t Get_BasisLength(const f32_t X, const f32_t Y, const f32_t Z)
{
	return std::sqrt(X * X + Y * Y + Z * Z);
}

static f32_t Get_BasisDot(
	const f32_t AX, const f32_t AY, const f32_t AZ, const f32_t BX, const f32_t BY, const f32_t BZ)
{
	return AX * BX + AY * BY + AZ * BZ;
}

static f32_t Get_BasisDeterminant(const float4x4_t& Value)
{
	return Value._11 * (Value._22 * Value._33 - Value._23 * Value._32) -
		   Value._12 * (Value._21 * Value._33 - Value._23 * Value._31) +
		   Value._13 * (Value._21 * Value._32 - Value._22 * Value._31);
}

// 축 길이가 0에 가깝거나 세 축이 한 평면에 놓이면 방향을 복원할 수 없다.
static bool_t Is_ValidAnchorTransform(const float4x4_t& Value)
{
	constexpr f32_t MINIMUM_BASIS_LENGTH = 0.00000001f;
	constexpr f32_t MINIMUM_NORMALIZED_DETERMINANT = 0.0001f;

	const f32_t* const Values = &Value._11;

	for (size_t iValue = 0u; iValue < 16u; ++iValue)
	{
		if (!std::isfinite(Values[iValue]))
		{
			return false;
		}
	}

	// 판단 1. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
	if (std::abs(Value._14) > 0.00001f || std::abs(Value._24) > 0.00001f || std::abs(Value._34) > 0.00001f ||
		std::abs(Value._44 - 1.f) > 0.00001f)
	{
		return false;
	}

	const f32_t ScaleX = Get_BasisLength(Value._11, Value._12, Value._13);
	const f32_t ScaleY = Get_BasisLength(Value._21, Value._22, Value._23);
	const f32_t ScaleZ = Get_BasisLength(Value._31, Value._32, Value._33);

	// 판단 2. ScaleX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(ScaleX) || !std::isfinite(ScaleY) || !std::isfinite(ScaleZ) || ScaleX <= MINIMUM_BASIS_LENGTH ||
		ScaleY <= MINIMUM_BASIS_LENGTH || ScaleZ <= MINIMUM_BASIS_LENGTH)
	{
		return false;
	}

	const f32_t NormalizedDeterminant = std::abs(Get_BasisDeterminant(Value)) / (ScaleX * ScaleY * ScaleZ);

	return std::isfinite(NormalizedDeterminant) && NormalizedDeterminant >= MINIMUM_NORMALIZED_DETERMINANT;
}

bool_t CEffectPlayback::Build_OwnerYawBoneAnchorWorld(
	const float4x4_t& RawBone, const float4x4_t& PresentationRoot, const float4x4_t& OwnerWorld, float4x4_t& OutWorld)
{
	constexpr f32_t ORTHOGONAL_TOLERANCE = 0.001f;
	constexpr f32_t MINIMUM_SIGNED_UNIT_DETERMINANT = 0.999f;

	// 판단 1. 본에서 위치를, 소유자의 단위 축에서 방향을 가져온다. 검증을 마친 뒤에만 호출자의 행렬을 바꾼다.
	if (!Is_ValidAnchorTransform(RawBone) || !Is_ValidAnchorTransform(PresentationRoot) ||
		!Is_ValidAnchorTransform(OwnerWorld))
	{
		return false;
	}

	float4x4_t Candidate = OwnerWorld;

	for (size_t iAxis = 0u; iAxis < 3u; ++iAxis)
	{
		f32_t* const Axis = &Candidate.m[iAxis][0u];
		const f32_t Length = Get_BasisLength(Axis[0u], Axis[1u], Axis[2u]);
		Axis[0u] /= Length;
		Axis[1u] /= Length;
		Axis[2u] /= Length;
		Axis[3u] = 0.f;
	}

	// 판단 1-1. 후보 변환의 축 사이 내적과 부호 있는 행렬식을 함께 확인한다.
	// 축이 직교하지 않거나 기준 방향이 뒤집히면 올바른 단위 기저로 사용하지 않는다.
	if (std::abs(
			Get_BasisDot(Candidate._11, Candidate._12, Candidate._13, Candidate._21, Candidate._22, Candidate._23)) >
			ORTHOGONAL_TOLERANCE ||
		std::abs(
			Get_BasisDot(Candidate._11, Candidate._12, Candidate._13, Candidate._31, Candidate._32, Candidate._33)) >
			ORTHOGONAL_TOLERANCE ||
		std::abs(
			Get_BasisDot(Candidate._21, Candidate._22, Candidate._23, Candidate._31, Candidate._32, Candidate._33)) >
			ORTHOGONAL_TOLERANCE ||
		Get_BasisDeterminant(Candidate) < MINIMUM_SIGNED_UNIT_DETERMINANT)
	{
		return false;
	}

	float4x4_t BonePresentationWorld{};

	XMStoreFloat4x4(&BonePresentationWorld, XMLoadFloat4x4(&RawBone) * XMLoadFloat4x4(&PresentationRoot));

	if (!Is_ValidAnchorTransform(BonePresentationWorld))
	{
		return false;
	}

	Candidate._41 = BonePresentationWorld._41;
	Candidate._42 = BonePresentationWorld._42;
	Candidate._43 = BonePresentationWorld._43;
	Candidate._44 = 1.f;

	if (!Is_ValidAnchorTransform(Candidate))
	{
		return false;
	}

	OutWorld = Candidate;

	return true;
}
// 직접 호출 · CEffectObject::Advance_PreviewWithTransformHistory(Effect_Object.cpp)
// fPendingAccumulator가 유한하지 않은 경우 또는 fPendingAccumulator 값이 0.0 미만인 경우 false를 반환한다. true 값을 m_bFrameInputsDirty에 기록한다. 입력 strOutError와 FinalSample.ParticleParameters를 Set_CurrentParticleParameters에 전달한다.
bool_t CEffectPlayback::Update_WithTransformHistory(
	const f32_t fTimeDelta, const IEffectTransformSource& TransformProvider, string& strOutError)
{
	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Playback.HistoryUpdate");
	string GateStatus;

	// 판단 1. fTimeDelta가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if ((!m_bReconstructedSourceRuntimeActive && !m_bSourceVisualProgramActive &&
		 !m_ReconstructedRuntimeBoundary.Admit_Execution(GateStatus)) ||
		!std::isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		strOutError = GateStatus.empty() ? "Effect transform-history update request is invalid." : GateStatus;
		return false;
	}

	const f64_t fPendingAccumulator = m_fAccumulatorSeconds + static_cast<f64_t>(fTimeDelta);

	if (!std::isfinite(fPendingAccumulator) || fPendingAccumulator < 0.0)
	{
		strOutError = "Effect transform-history accumulator is invalid.";
		return false;
	}

	/* This typed path must never claim animation-clock equality after applying
	   only part of a backlog.  The deferred Tool start absorbs cache-build wall
	   time; a later hitch larger than the bounded 60-step transaction is rejected
	   before any provider call or playback mutation. */
	if (fPendingAccumulator > (static_cast<f64_t>(MAX_CATCH_UP_STEPS) + 1.0) * FIXED_STEP_SECONDS_EXACT)
	{
		strOutError = "Effect transform-history update exceeds the 60-step catch-up transaction.";
		return false;
	}

	const uint64_t iAvailableSteps =
		static_cast<uint64_t>(std::floor((fPendingAccumulator + FIXED_STEP_EPSILON) / FIXED_STEP_SECONDS_EXACT));

	if (iAvailableSteps > static_cast<uint64_t>(MAX_CATCH_UP_STEPS))
	{
		strOutError = "Effect transform-history update exceeds the 60-step catch-up transaction.";
		return false;
	}

	const uint32_t iStepCount = static_cast<uint32_t>(iAvailableSteps);
	std::vector<EFFECT_FIXED_STEP_TRANSFORM_SAMPLE> Samples;
	Samples.reserve(iStepCount);

	for (uint32_t iStep = 0u; iStep < iStepCount; ++iStep)
	{
		const f32_t fStepTime =
			static_cast<f32_t>(static_cast<f64_t>(m_iSimulationStep + iStep + 1u) * FIXED_STEP_SECONDS_EXACT);
		EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Sample;

		// 판단 2. Collect_TransformHistorySample도 TransformProvider를 사용하므로 먼저 Collect_TransformHistorySample의
		// 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Collect_TransformHistorySample(fStepTime, TransformProvider, Sample, strOutError))
		{
			return false;
		}

		Samples.push_back(std::move(Sample));
	}

	const f32_t fTargetSampleTime =
		static_cast<f32_t>(static_cast<f64_t>(m_iSimulationStep) * FIXED_STEP_SECONDS_EXACT + fPendingAccumulator);
	const f64_t fSteppedTime = static_cast<f64_t>(m_iSimulationStep + iStepCount) * FIXED_STEP_SECONDS_EXACT;
	EFFECT_FIXED_STEP_TRANSFORM_SAMPLE FinalSample;

	if (!Samples.empty() && std::abs(static_cast<f64_t>(fTargetSampleTime) - fSteppedTime) <= FIXED_STEP_EPSILON)
	{
		FinalSample = Samples.back();
	}
	else if (!Collect_TransformHistorySample(fTargetSampleTime, TransformProvider, FinalSample, strOutError))
	{
		return false;
	}

	if (m_bShowtimeBurstPresentation && fTimeDelta > 0.f)
	{
		m_MissedShowtimeBursts.clear();
		m_bFrameInputsDirty = true;
	}

	f64_t fCommittedAccumulator = fPendingAccumulator;
	float4x4_t FinalRoot = m_Frame.RootWorld;

	for (EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& Sample : Samples)
	{
		m_SourceAnchorWorlds = std::move(Sample.SourceAnchorWorlds);

		if (!Set_CurrentParticleParameters(Sample.ParticleParameters, strOutError))
		{
			return false;
		}

		FinalRoot = Sample.RootWorld;

		if (!Step(FIXED_STEP_SECONDS, FinalRoot))
		{
			strOutError = m_strSourceVisualProgramStatus;
			return false;
		}

		Capture_MissedShowtimeBursts(FinalRoot);
		fCommittedAccumulator = (std::max)(0.0, fCommittedAccumulator - FIXED_STEP_SECONDS_EXACT);
	}

	m_fAccumulatorSeconds = fCommittedAccumulator;
	m_fSampleTimeSeconds = fTargetSampleTime;
	Set_SourceAnchorWorlds(std::move(FinalSample.SourceAnchorWorlds));

	if (!Set_CurrentParticleParameters(FinalSample.ParticleParameters, strOutError))
	{
		return false;
	}

	m_bFrameInputsDirty = true;
	Rebuild_Frame(FinalSample.RootWorld);
	Append_MissedShowtimeBursts();
	strOutError.clear();

	return true;
}

// 직접 호출 · CEffectObject::Set_SampleTimeWithTransformHistory(Effect_Object.cpp)
// FinalSample.SourceAnchorWorlds의 내용을 m_SourceAnchorWorlds로 이동해 보관한다.
bool_t CEffectPlayback::Seek_WithTransformHistory(
	const f32_t fSampleTimeSeconds, const IEffectTransformSource& TransformProvider, string& strOutError)
{
	string GateStatus;

	// 판단 1. 실행 가능한 원본 또는 승인된 복원 경로와 유한한 목표 시각을 요구한다. 유효하지 않은 요청은 현재 입자 이력을 초기화하기 전에 되돌린다.
	if ((!m_bReconstructedSourceRuntimeActive && !m_bSourceVisualProgramActive &&
		 !m_ReconstructedRuntimeBoundary.Admit_Execution(GateStatus)) ||
		!std::isfinite(fSampleTimeSeconds))
	{
		strOutError = GateStatus.empty() ? "Effect transform-history seek request is invalid." : GateStatus;
		return false;
	}

	const f32_t fTarget = std::clamp(fSampleTimeSeconds, 0.f, Get_DurationSeconds());
	const uint64_t iTargetSteps =
		static_cast<uint64_t>(std::floor(static_cast<f64_t>(fTarget) / FIXED_STEP_SECONDS_EXACT + FIXED_STEP_EPSILON));
	std::vector<EFFECT_FIXED_STEP_TRANSFORM_SAMPLE> Samples;
	Samples.reserve(static_cast<size_t>(iTargetSteps));

	// 판단 2. 목표 시각까지의 고정 틱마다 해당 시각의 월드 변환·앵커·입자 입력값을 먼저 모은다. 이력이 비면 기존 재생 상태를 그대로 둔 채 탐색 실패를 알린다.
	for (uint64_t iStep = 0u; iStep < iTargetSteps; ++iStep)
	{
		const f32_t fStepTime = static_cast<f32_t>(static_cast<f64_t>(iStep + 1u) * FIXED_STEP_SECONDS_EXACT);
		EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Sample;

		// 판단 2-1. 각 틱의 표본은 그때의 본과 외부 변환에서 얻는다. 하나라도 읽지 못하면 다른 시각의 자세로 빈 표본을 메우지 않는다.
		if (!Collect_TransformHistorySample(fStepTime, TransformProvider, Sample, strOutError))
		{
			return false;
		}

		Samples.push_back(std::move(Sample));
	}

	const f64_t fSteppedTime = static_cast<f64_t>(iTargetSteps) * FIXED_STEP_SECONDS_EXACT;
	EFFECT_FIXED_STEP_TRANSFORM_SAMPLE FinalSample;

	// 판단 2-2. 목표가 마지막 고정 틱 경계와 같으면 이미 검증한 표본을 쓴다. 중간 시각이면 최종 화면에 사용할 변환을 그 시각에 한 번 더 읽는다.
	if (!Samples.empty() && std::abs(static_cast<f64_t>(fTarget) - fSteppedTime) <= FIXED_STEP_EPSILON)
	{
		FinalSample = Samples.back();
	}
	else if (!Collect_TransformHistorySample(fTarget, TransformProvider, FinalSample, strOutError))
	{
		return false;
	}

	// 판단 3. 모든 입력 표본을 확보한 뒤에만 시뮬레이션을 처음으로 되감는다. 표본 순서대로 고정 틱을 재생하고 나머지 시간은 다음 프레임의 누적값으로 남긴다.
	Reset();
	m_bFrameInputsDirty = true;

	for (EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& Sample : Samples)
	{
		m_SourceAnchorWorlds = std::move(Sample.SourceAnchorWorlds);

		if (!Set_CurrentParticleParameters(Sample.ParticleParameters, strOutError))
		{
			return false;
		}

		if (!Step(FIXED_STEP_SECONDS, Sample.RootWorld))
		{
			strOutError = m_strSourceVisualProgramStatus;
			return false;
		}
	}

	m_fAccumulatorSeconds = (std::max)(0.0, static_cast<f64_t>(fTarget) - fSteppedTime);
	m_fSampleTimeSeconds = fTarget;
	m_SourceAnchorWorlds = std::move(FinalSample.SourceAnchorWorlds);

	if (!Set_CurrentParticleParameters(FinalSample.ParticleParameters, strOutError))
	{
		return false;
	}

	Rebuild_Frame(FinalSample.RootWorld);
	Mark_ShowtimeBurstsPresented();
	strOutError.clear();

	return true;
}

// m_strWorldParameterContractError가 비어 있지 않은 경우 false를 반환한다. 입력 Inputs와 resolved, strOutError를 CEffectDistribution::Resolve_WorldParameter에 전달한다.
bool_t CEffectPlayback::Validate_ParticleParameters(
	const std::vector<EFFECT_PARAMETER_INPUT>& Inputs, string& strOutError) const
{
	if (!m_strWorldParameterContractError.empty())
	{
		strOutError = m_strWorldParameterContractError;
		return false;
	}

	// 판단 1. CEffectDistribution::Resolve_WorldParameter도 Inputs를 사용하므로 먼저 Validate_ParameterInputs의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!CEffectDistribution::Validate_ParameterInputs(Inputs, strOutError))
	{
		return false;
	}

	for (const auto* Distribution : m_WorldParameterDistributions)
	{
		float4_t resolved{};

		if (!CEffectDistribution::Resolve_WorldParameter(*Distribution, Inputs, resolved, strOutError))
		{
			return false;
		}
	}

	strOutError.clear();

	return true;
}

// Validate_ParticleParameters에서 Inputs, strOutError를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CEffectPlayback::Set_CurrentParticleParameters(
	const std::vector<EFFECT_PARAMETER_INPUT>& Inputs, string& strOutError)
{
	// 판단 1. CEffectDistribution::Resolve_WorldParameter도 Inputs를 사용하므로 먼저 Validate_ParticleParameters의
	// 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_ParticleParameters(Inputs, strOutError))
	{
		return false;
	}

	unordered_map<const EFFECT_DISTRIBUTION_DESC*, float4_t> values;
	values.reserve(m_WorldParameterDistributions.size());

	for (const auto* distribution : m_WorldParameterDistributions)
	{
		float4_t resolved{};

		if (!CEffectDistribution::Resolve_WorldParameter(*distribution, Inputs, resolved, strOutError))
		{
			return false;
		}

		values.emplace(distribution, resolved);
	}

	m_ParticleParameters = Inputs;
	m_WorldParameterValues = std::move(values);
	m_bFrameInputsDirty = true;

	return true;
}

// SourceAnchorWorlds 값을 m_SourceAnchorWorlds에 기록한다.
void CEffectPlayback::Set_SourceAnchorWorlds(const unordered_map<string, float4x4_t>& SourceAnchorWorlds)
{
	if (!m_bFrameInputsDirty && !Same_SourceAnchorWorlds(m_SourceAnchorWorlds, SourceAnchorWorlds))
	{
		m_bFrameInputsDirty = true;
	}

	m_SourceAnchorWorlds = SourceAnchorWorlds;
}

// m_SourceAnchorWorlds와 SourceAnchorWorlds의 내용을 교환해 준비한 결과를 반영한다.
void CEffectPlayback::Set_SourceAnchorWorlds(unordered_map<string, float4x4_t>&& SourceAnchorWorlds)
{
	/* Swap returns the previous frame's buckets to the caller scratch map, so
	   FOLLOW anchor resolution reuses both maps without copying or reallocating. */
	if (!m_bFrameInputsDirty && !Same_SourceAnchorWorlds(m_SourceAnchorWorlds, SourceAnchorWorlds))
	{
		m_bFrameInputsDirty = true;
	}

	m_SourceAnchorWorlds.swap(SourceAnchorWorlds);
}

void CEffectPlayback::Set_ModelCueOwner(CEffectObject* pOwner)
{
	bool_t bNeeded = false;

	// 판단 1. 표시 중인 요소가 모델의 본을 참조할 때만 다음 프레임까지 제공자를 보관한다.
	for (const auto& Element : Get_StagedDocument().Elements)
	{
		if (Element.bVisible && !Element.ActionCueAttachment.strModelCueId.empty())
		{
			bNeeded = true;
			break;
		}
	}

	m_pModelCueOwner = bNeeded ? pOwner : nullptr;
	m_bFrameInputsDirty = true;
}
// 호출 위치 · CEffectPlayback::Update_WithTransformHistory
// 입력 fSampleTimeSeconds로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutSample로 옮긴다.
bool_t CEffectPlayback::Collect_TransformHistorySample(
	const f32_t fSampleTimeSeconds,
	const IEffectTransformSource& TransformProvider,
	EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample,
	string& strOutError) const
{
	// 판단 1. fSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(fSampleTimeSeconds) || fSampleTimeSeconds < 0.f || !TransformProvider.Is_Available())
	{
		strOutError = "Effect transform history request is invalid.";
		return false;
	}

	EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Staged;
	string ProviderError;

	if (!TransformProvider.Sample_Transform(fSampleTimeSeconds, Staged, ProviderError))
	{
		strOutError =
			ProviderError.empty() ? "Effect transform history provider rejected the sample." : std::move(ProviderError);
		return false;
	}

	if (!Is_FiniteAffineMatrix(Staged.RootWorld))
	{
		strOutError = "Effect transform history root is not a finite affine matrix.";
		return false;
	}

	if (!Validate_ParticleParameters(Staged.ParticleParameters, strOutError))
	{
		return false;
	}

	if (m_pModelCueOwner &&
		!m_pModelCueOwner
			 ->Sample_ModelCueAnchors(fSampleTimeSeconds, Staged.RootWorld, Staged.SourceAnchorWorlds, strOutError))
	{
		return false;
	}

	for (const auto& [AnchorId, AnchorWorld] : Staged.SourceAnchorWorlds)
	{
		if (AnchorId.empty() || !Is_FiniteAffineMatrix(AnchorWorld))
		{
			strOutError = "Effect transform history contains an invalid source anchor.";
			return false;
		}
	}

	for (const EFFECT_ELEMENT_DESC& Element : Get_StagedDocument().Elements)
	{
		const EFFECT_ACTION_CUE_ATTACHMENT_DESC& Attachment = Element.ActionCueAttachment;

		if (Element.bVisible && Attachment.bEnabled && Attachment.bFollow &&
			(Attachment.strRuntimeAnchorSlotId.empty() ||
			 !Staged.SourceAnchorWorlds.contains(Attachment.strRuntimeAnchorSlotId)))
		{
			strOutError = "Effect transform history is missing required anchor: " + Attachment.strRuntimeAnchorSlotId;
			return false;
		}
	}

	const auto Preparation = m_ReconstructedRuntimeBoundary.Get_Preparation();

	if (m_bReconstructedSourceRuntimeActive && nullptr != Preparation)
	{
		for (const EFFECT_RECONSTRUCTED_ANCHOR_BINDING& Binding : Preparation->Get_AnchorRequests())
		{
			const EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST& Request = Binding.Request;

			if (Request.bFollow && (Request.strRuntimeAnchorSlotId.empty() ||
									!Staged.SourceAnchorWorlds.contains(Request.strRuntimeAnchorSlotId)))
			{
				strOutError = "Effect transform history is missing prepared anchor: " + Request.strRuntimeAnchorSlotId;
				return false;
			}
		}
	}

	OutSample = std::move(Staged);
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffectPlayback::Step
// 모델 큐 앵커 공급자가 없으면 기존 상태로 성공한다. 공급자가 있으면 임시 결과를 갱신한 뒤 앵커 데이터를 반영한다.
bool_t CEffectPlayback::Refresh_ModelCueAnchors(const f32_t fSampleTimeSeconds, const float4x4_t& RootWorld)
{
	// 판단 1. m_pModelCueOwner의 멤버 Sample_ModelCueAnchors에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pModelCueOwner)
	{
		return true;
	}

	auto Staged = m_SourceAnchorWorlds;
	string Error;

	if (!m_pModelCueOwner->Sample_ModelCueAnchors(fSampleTimeSeconds, RootWorld, Staged, Error))
	{
		m_strSourceVisualProgramStatus = "Model Cue anchor sampling failed: " + Error;
		return false;
	}

	Set_SourceAnchorWorlds(std::move(Staged));

	return true;
}

NS_END
