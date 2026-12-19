#include "Effect_Presentation_Internal.h"

// 시간을 되돌려 재생할 때도 같은 위치를 사용하도록 본과 변환의 표본을 관리한다.
NS_BEGIN(EffectPresentationPrivate)

// 호출 위치 · Has_ExactArtist31470AnchorContract (Value에 First.SocketLocalTransform 전달)
// Value.vPosition.x, Value.vPosition.y, Value.vPosition.z, Value.vRotationDegrees.x 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t Is_FiniteTransform(const Client::EFFECT_TRANSFORM_DESC& Value)
{
	return std::isfinite(Value.vPosition.x) && std::isfinite(Value.vPosition.y) && std::isfinite(Value.vPosition.z) &&
		   std::isfinite(Value.vRotationDegrees.x) && std::isfinite(Value.vRotationDegrees.y) &&
		   std::isfinite(Value.vRotationDegrees.z) && std::isfinite(Value.vScale.x) && std::isfinite(Value.vScale.y) &&
		   std::isfinite(Value.vScale.z);
}

// 대표 호출 위치 · CEffectPresentationService::Spawn
// Client::EFFECT_ORIENTATION_POLICY::ANCHOR 값이 Desc.eOrientationPolicy와 같은 경우 true를 반환한다.
bool_t Is_ValidOrientationDescriptor(const Client::EFFECT_SPAWN_DESC& Desc)
{
	// 판단 1. Desc.fActionFacingYawDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (Desc.eOrientationPolicy >= Client::EFFECT_ORIENTATION_POLICY::END ||
		(Desc.bUseWorldRoot &&
		 (Client::EFFECT_ORIENTATION_POLICY::ANCHOR != Desc.eOrientationPolicy || Desc.bHasActionFacingYaw)) ||
		(Desc.bHasActionFacingYaw && !std::isfinite(Desc.fActionFacingYawDegrees)))
	{
		return false;
	}

	if (Client::EFFECT_ORIENTATION_POLICY::ANCHOR == Desc.eOrientationPolicy)
	{
		return true;
	}

	return "root" == Desc.strAnchorSlotId && Desc.bHasActionFacingYaw && std::isfinite(Desc.fActionFacingYawDegrees) &&
		   0u != Desc.iActionStartTick;
}

// 호출 위치 · Has_ExactArtist31470AnchorContract 내부 람다 (Left에 Request.SocketLocalTransform 전달)
// x, y, z 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Has_EqualTransform(const Client::EFFECT_TRANSFORM_DESC& Left, const Client::EFFECT_TRANSFORM_DESC& Right)
{
	return Left.vPosition.x == Right.vPosition.x && Left.vPosition.y == Right.vPosition.y &&
		   Left.vPosition.z == Right.vPosition.z && Left.vRotationDegrees.x == Right.vRotationDegrees.x &&
		   Left.vRotationDegrees.y == Right.vRotationDegrees.y && Left.vRotationDegrees.z == Right.vRotationDegrees.z &&
		   Left.vScale.x == Right.vScale.x && Left.vScale.y == Right.vScale.y && Left.vScale.z == Right.vScale.z;
}

// 대표 호출 위치 · Build_Artist31470TransformSample (Requests에 Effect.SourceAnchorRequests 전달)
// ARTIST_31470_ANCHOR_BINDING_COUNT 값이 Requests.size()와 다른 경우 false를 반환한다. Requests의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Has_ExactArtist31470AnchorContract(const vector<SOURCE_ANCHOR_REQUEST>& Requests)
{
	if (ARTIST_31470_ANCHOR_BINDING_COUNT != Requests.size())
	{
		return false;
	}

	const SOURCE_ANCHOR_REQUEST& First = Requests.front();

	if (First.strRuntimeAnchorSlotId != ARTIST_31470_RUNTIME_ANCHOR_SLOT_ID ||
		First.strRuntimeBoneName != ARTIST_31470_RUNTIME_BONE_NAME || !First.bNormalizeSourceImportScale ||
		!Is_FiniteTransform(First.SocketLocalTransform))
	{
		return false;
	}

	return std::all_of(
		Requests.begin(),
		Requests.end(),
		[&First](const SOURCE_ANCHOR_REQUEST& Request)
		{
			return Request.strRuntimeAnchorSlotId == ARTIST_31470_RUNTIME_ANCHOR_SLOT_ID &&
				   Request.strRuntimeBoneName == ARTIST_31470_RUNTIME_BONE_NAME &&
				   Request.bNormalizeSourceImportScale && Is_FiniteTransform(Request.SocketLocalTransform) &&
				   Has_EqualTransform(Request.SocketLocalTransform, First.SocketLocalTransform);
		});
}

// 호출 위치 · Prepare_Artist31470TransformHistory 내부 람다 (OutAnchorWorld에 Sample.AnchorWorld 전달)
// Local.vRotationDegrees.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool_t Sample_Artist31470AnchorWorld(
	const shared_ptr<Engine::CModel>& pModel,
	const ARTIST_31470_TRANSFORM_HISTORY& History,
	const vector<SOURCE_ANCHOR_REQUEST>& Requests,
	const f32_t fSampleTimeSeconds,
	float4x4_t& OutAnchorWorld,
	string& strOutError)
{
	OutAnchorWorld = {};

	const char_t* pCurrentClip =
		nullptr == pModel ? nullptr : pModel->Get_AnimationName(pModel->Get_CurrentAnimIndex());

	// 판단 1. fSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 판단 1-1. 과거 본 샘플은 기록이 활성화된 모델의 지정 클립·인덱스와 기준 루트를 사용한다.
	// 앵커 요구, 표본 시각·클립 길이와 루트 행렬이 맞지 않으면 현재 포즈로 대체하지 않는다.
	if (nullptr == pModel || !History.bEnabled || !Has_ExactArtist31470AnchorContract(Requests) ||
		pModel->Get_CurrentAnimIndex() != History.iAnimationIndex || nullptr == pCurrentClip ||
		History.strAnimationClipName != pCurrentClip ||
		History.strAnimationClipName != ARTIST_31470_ANIMATION_CLIP_NAME || !std::isfinite(fSampleTimeSeconds) ||
		fSampleTimeSeconds < 0.f || !std::isfinite(History.fAnimationDurationSeconds) ||
		History.fAnimationDurationSeconds <= 0.f || !Is_NonDegenerateAffineMatrix(History.ActionStartRootWorld))
	{
		strOutError = "Artist 31470 historical model/clip identity is invalid.";
		return false;
	}

	const f32_t fAnimationTimeSeconds = std::clamp(fSampleTimeSeconds, 0.f, History.fAnimationDurationSeconds);
	const f32_t fTrackPositionTicks =
		(std::min)(History.fAnimationDurationTicks, fAnimationTimeSeconds * History.fAnimationTickRate);
	array<float4x4_t, ARTIST_31470_ANCHOR_BINDING_COUNT> RawBoneMatrices{};

	if (!std::isfinite(fTrackPositionTicks) || !pModel->Sample_CurrentAnimationBoneCombinedMatricesAtBlendElapsed(
												   History.iAnimationIndex,
												   fTrackPositionTicks,
												   fAnimationTimeSeconds,
												   History.BoneIndices,
												   RawBoneMatrices))
	{
		strOutError = "Artist 31470 side-effect-free historical bone sample failed.";
		return false;
	}

	float4x4_t FirstAnchorWorld{};

	for (size_t iBinding = 0u; iBinding < Requests.size(); ++iBinding)
	{
		if (0u != iBinding &&
			0 != std::memcmp(&RawBoneMatrices.front(), &RawBoneMatrices[iBinding], sizeof(float4x4_t)))
		{
			strOutError = "Artist 31470 equal bone bindings sampled different poses.";
			return false;
		}

		Client::EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC AnchorBuild;
		AnchorBuild.RawBone = RawBoneMatrices[iBinding];
		AnchorBuild.OwnerWorld = History.ActionStartRootWorld;
		float4x4_t BoneWorld{};

		// 판단 2. XMLoadFloat4x4도 BoneWorld를 사용하므로 먼저 Build_SourceBoneAnchorWorld의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!Client::CEffectPresentationService::Build_SourceBoneAnchorWorld(AnchorBuild, BoneWorld))
		{
			strOutError = "Artist 31470 historical b_wp_1 import scale is invalid.";
			return false;
		}

		const Client::EFFECT_TRANSFORM_DESC& Local = Requests[iBinding].SocketLocalTransform;
		const matrix_t SocketLocal = XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
									 XMMatrixRotationRollPitchYaw(
										 XMConvertToRadians(Local.vRotationDegrees.x),
										 XMConvertToRadians(Local.vRotationDegrees.y),
										 XMConvertToRadians(Local.vRotationDegrees.z)) *
									 XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z);
		float4x4_t AnchorWorld{};

		XMStoreFloat4x4(&AnchorWorld, SocketLocal * XMLoadFloat4x4(&BoneWorld));

		if (!Is_NonDegenerateAffineMatrix(AnchorWorld) ||
			(0u != iBinding && 0 != std::memcmp(&FirstAnchorWorld, &AnchorWorld, sizeof(float4x4_t))))
		{
			strOutError = "Artist 31470 equal anchor bindings produced different worlds.";
			return false;
		}

		if (0u == iBinding)
		{
			FirstAnchorWorld = AnchorWorld;
		}
	}

	OutAnchorWorld = FirstAnchorWorld;
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffectPresentationService::Spawn_ReconstructedArtist31470
// Staged의 값을 출력 참조 OutHistory로 옮긴다.
bool_t Prepare_Artist31470TransformHistory(
	const shared_ptr<Client::CCharacter>& pOwner,
	const vector<SOURCE_ANCHOR_REQUEST>& Requests,
	const float4x4_t& ActionStartRootWorld,
	const f32_t fInitialSampleTimeSeconds,
	ARTIST_31470_TRANSFORM_HISTORY& OutHistory,
	string& strOutError)
{
	OutHistory = {};

	const shared_ptr<Engine::CModel> pModel = nullptr == pOwner ? nullptr : pOwner->Get_BodyModel();

	// 판단 1. fInitialSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pModel || !Has_ExactArtist31470AnchorContract(Requests) ||
		!Is_NonDegenerateAffineMatrix(ActionStartRootWorld) || !std::isfinite(fInitialSampleTimeSeconds) ||
		fInitialSampleTimeSeconds < 0.f)
	{
		strOutError = "Artist 31470 action-start transform history input is invalid.";
		return false;
	}

	ARTIST_31470_TRANSFORM_HISTORY Staged;
	Staged.bEnabled = true;
	Staged.pModel = pModel;
	Staged.iAnimationIndex = pModel->Get_CurrentAnimIndex();

	const char_t* pClipName = pModel->Get_AnimationName(Staged.iAnimationIndex);

	if (Staged.iAnimationIndex >= pModel->Get_NumAnimations() || nullptr == pClipName ||
		string_view(pClipName) != ARTIST_31470_ANIMATION_CLIP_NAME)
	{
		strOutError = "Artist 31470 current animation is not sdm_sk_onestroke.";
		return false;
	}

	Staged.strAnimationClipName = pClipName;
	f32_t fCurrentTrackTicks = 0.f;

	if (!pModel->Get_AnimationProgress(Staged.iAnimationIndex, fCurrentTrackTicks, Staged.fAnimationDurationTicks))
	{
		strOutError = "Artist 31470 current animation progress is unavailable.";
		return false;
	}

	Staged.fAnimationTickRate = pModel->Get_AnimationTickPerSecond(Staged.iAnimationIndex);
	Staged.fAnimationDurationSeconds = Staged.fAnimationDurationTicks / Staged.fAnimationTickRate;

	const f32_t fExpectedTrackTicks =
		(std::min)(Staged.fAnimationDurationTicks, fInitialSampleTimeSeconds * Staged.fAnimationTickRate);

	if (!std::isfinite(fCurrentTrackTicks) || fCurrentTrackTicks < 0.f || !std::isfinite(Staged.fAnimationTickRate) ||
		Staged.fAnimationTickRate <= 0.f || !std::isfinite(Staged.fAnimationDurationTicks) ||
		Staged.fAnimationDurationTicks <= 0.f || !std::isfinite(Staged.fAnimationDurationSeconds) ||
		Staged.fAnimationDurationSeconds <= 0.f ||
		std::abs(fCurrentTrackTicks - fExpectedTrackTicks) > ARTIST_31470_TRACK_TOLERANCE_TICKS)
	{
		strOutError = "Artist 31470 action age and current animation cursor disagree.";
		return false;
	}

	int32_t iExpectedBoneIndex = -1;

	for (size_t iBinding = 0u; iBinding < Requests.size(); ++iBinding)
	{
		const int32_t iBoneIndex = pModel->Find_BoneIndex(Requests[iBinding].strRuntimeBoneName.c_str());

		if (iBoneIndex < 0 || (0u != iBinding && iBoneIndex != iExpectedBoneIndex))
		{
			strOutError = "Artist 31470 five binding rows do not resolve to one bone.";
			return false;
		}

		if (0u == iBinding)
		{
			iExpectedBoneIndex = iBoneIndex;
		}

		Staged.BoneIndices[iBinding] = static_cast<uint32_t>(iBoneIndex);
	}

	/* PlayerSkills 31470 has movementDistance=0.  The provider therefore
		   keeps this authoritative action-start root for every fixed step. */
	Staged.ActionStartRootWorld = ActionStartRootWorld;

	const f64_t fFixedStepCountEstimate =
		std::floor(static_cast<f64_t>(Staged.fAnimationDurationSeconds) / ARTIST_31470_FIXED_STEP_SECONDS_EXACT);

	if (!std::isfinite(fFixedStepCountEstimate) || fFixedStepCountEstimate < 0.0 ||
		fFixedStepCountEstimate + 3.0 > static_cast<f64_t>(ARTIST_31470_MAX_HISTORY_SAMPLE_COUNT))
	{
		strOutError = "Artist 31470 fixed-step transform history exceeds its instance bound.";
		return false;
	}

	Staged.Samples.reserve(static_cast<size_t>(fFixedStepCountEstimate) + 3u);

	const auto AppendSample = [&pModel, &Staged, &Requests, &strOutError](const f32_t fSampleTimeSeconds)
	{
		if (!std::isfinite(fSampleTimeSeconds) || fSampleTimeSeconds < 0.f ||
			fSampleTimeSeconds > Staged.fAnimationDurationSeconds)
		{
			strOutError = "Artist 31470 prepared history time is invalid.";
			return false;
		}

		const auto Existing = std::lower_bound(
			Staged.Samples.begin(),
			Staged.Samples.end(),
			fSampleTimeSeconds,
			[](const ARTIST_31470_ANCHOR_HISTORY_SAMPLE& Sample, const f32_t fTimeSeconds)
			{
				return Sample.fSampleTimeSeconds < fTimeSeconds;
			});

		if (Existing != Staged.Samples.end() && Existing->fSampleTimeSeconds == fSampleTimeSeconds)
		{
			return true;
		}

		if (Staged.Samples.size() >= ARTIST_31470_MAX_HISTORY_SAMPLE_COUNT)
		{
			strOutError = "Artist 31470 prepared history exceeded its instance bound.";
			return false;
		}

		ARTIST_31470_ANCHOR_HISTORY_SAMPLE Sample;
		Sample.fSampleTimeSeconds = fSampleTimeSeconds;

		if (!Sample_Artist31470AnchorWorld(
				pModel,
				Staged,
				Requests,
				fSampleTimeSeconds,
				Sample.AnchorWorld,
				strOutError))
		{
			return false;
		}

		Staged.Samples.insert(Existing, std::move(Sample));
		return true;
	};

	if (!AppendSample(0.f))
	{
		return false;
	}

	const uint64_t iFixedStepCount = static_cast<uint64_t>(fFixedStepCountEstimate);

	for (uint64_t iStep = 1u; iStep <= iFixedStepCount; ++iStep)
	{
		const f32_t fStepTimeSeconds =
			static_cast<f32_t>(static_cast<f64_t>(iStep) * ARTIST_31470_FIXED_STEP_SECONDS_EXACT);

		if (fStepTimeSeconds > Staged.fAnimationDurationSeconds)
		{
			break;
		}

		if (!AppendSample(fStepTimeSeconds))
		{
			return false;
		}
	}

	/* The exact end row is the immutable Natural-tail hold.  The arbitrary
		   authoritative action age is also cached because Seek requests it after
		   replaying all preceding fixed steps. */
	if (!AppendSample(Staged.fAnimationDurationSeconds) ||
		!AppendSample((std::min)(fInitialSampleTimeSeconds, Staged.fAnimationDurationSeconds)))
	{
		return false;
	}

	OutHistory = std::move(Staged);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · CEffectPresentationService::Update 내부 람다
// Staged의 값을 출력 참조 OutSample로 옮긴다.
bool_t Build_Artist31470TransformSample(
	ACTIVE_EFFECT& Effect,
	const f32_t fSampleTimeSeconds,
	Client::EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample,
	string& strOutError)
{
	OutSample = {};

	const ARTIST_31470_TRANSFORM_HISTORY& History = Effect.Artist31470TransformHistory;
	const shared_ptr<Client::CCharacter> pOwner = Effect.pOwner.lock();
	const shared_ptr<Engine::CModel> pModel = History.pModel.lock();

	// 판단 1. fSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!History.bEnabled || nullptr == pOwner || nullptr == pModel || pOwner->Get_BodyModel() != pModel ||
		Effect.strEffectAssetId != RECONSTRUCTED_ARTIST_31470_ASSET_ID ||
		!Has_ExactArtist31470AnchorContract(Effect.SourceAnchorRequests) || !std::isfinite(fSampleTimeSeconds) ||
		fSampleTimeSeconds < 0.f || !Is_NonDegenerateAffineMatrix(History.ActionStartRootWorld))
	{
		strOutError = "Artist 31470 instance-local transform history identity is invalid.";
		return false;
	}

	const f32_t fCanonicalTimeSeconds = (std::min)(fSampleTimeSeconds, History.fAnimationDurationSeconds);
	const auto Found = std::lower_bound(
		History.Samples.begin(),
		History.Samples.end(),
		fCanonicalTimeSeconds,
		[](const ARTIST_31470_ANCHOR_HISTORY_SAMPLE& Sample, const f32_t fTimeSeconds)
		{
			return Sample.fSampleTimeSeconds < fTimeSeconds;
		});

	// 판단 2. History.Samples의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Found == History.Samples.end() || Found->fSampleTimeSeconds != fCanonicalTimeSeconds)
	{
		strOutError = "Artist 31470 cache-only provider received an unprepared history time.";
		return false;
	}

	if (!Is_NonDegenerateAffineMatrix(Found->AnchorWorld))
	{
		strOutError = "Artist 31470 cached historical anchor became invalid.";
		return false;
	}

	Client::EFFECT_FIXED_STEP_TRANSFORM_SAMPLE Staged;
	Staged.RootWorld = History.ActionStartRootWorld;

	const auto [Iterator, bInserted] =
		Staged.SourceAnchorWorlds.emplace(ARTIST_31470_RUNTIME_ANCHOR_SLOT_ID, Found->AnchorWorld);

	if (!bInserted || Iterator->first != ARTIST_31470_RUNTIME_ANCHOR_SLOT_ID || Staged.SourceAnchorWorlds.size() != 1u)
	{
		strOutError = "Artist 31470 historical anchor map did not preserve one equal slot.";
		return false;
	}

	OutSample = std::move(Staged);
	strOutError.clear();

	return true;
}

NS_END
