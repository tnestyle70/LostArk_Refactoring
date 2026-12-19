#include "Model.h"
#include "Engine_StdDefines.h"
#include "Animation.h"
#include "Bone.h"
#include "Mesh.h"
#include "Shader.h"
#include "BinaryAsset/ModelAssetData.h"
#include "Profiler.h"
#include "GameInstance.h"
#include <cstring>

// 각 모델 인스턴스가 소유한 클립 시계와 본 포즈를 평가한다. 읽기 전용 샘플 결과와 현재 프레임의 스키닝 팔레트를 구분한다.

// 대표 호출 위치 · Model_Animation.cpp의 Try_BlendLocalMatrix
// 샘플링·보간 결과의 모든 행렬 성분을 검사한다. NaN이나 무한대가 하나라도 있으면 그 포즈를 다음 계산으로 넘길 수 없다.
static bool Is_FiniteMatrix(const float4x4_t& Matrix)
{
	const f32_t* const Values = &Matrix._11;

	// 판단 1. 샘플링·보간 결과의 모든 행렬 성분을 검사한다. NaN이나 무한대가 하나라도 있으면 그 포즈를 다음 계산으로 넘길 수 없다.
	for (size_t i = 0u; i < 16u; ++i)
	{
		if (!std::isfinite(Values[i]))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Build_AnimationTransitionPose
// 두 본 로컬 행렬을 배율·회전·이동으로 분해해 보간한 뒤 대상 행렬을 조립하고 결과의 유한성을 검사한다.
static bool Try_BlendLocalMatrix(const float4x4_t& From, const f32_t fWeight, float4x4_t& InOutTarget)
{
	vector_t FromScale{};
	vector_t FromRotation{};
	vector_t FromTranslation{};
	vector_t TargetScale{};
	vector_t TargetRotation{};
	vector_t TargetTranslation{};

	// 판단 1. 두 본 로컬 행렬을 배율·회전·이동으로 분해해 보간한 뒤 대상 행렬을 조립하고 결과의 유한성을 검사한다.
	if (!XMMatrixDecompose(&FromScale, &FromRotation, &FromTranslation, XMLoadFloat4x4(&From)) ||
		!XMMatrixDecompose(&TargetScale, &TargetRotation, &TargetTranslation, XMLoadFloat4x4(&InOutTarget)))
	{
		return false;
	}

	XMStoreFloat4x4(
		&InOutTarget,
		XMMatrixAffineTransformation(
			XMVectorLerp(FromScale, TargetScale, fWeight),
			XMVectorZero(),
			XMQuaternionSlerp(FromRotation, TargetRotation, fWeight),
			XMVectorLerp(FromTranslation, TargetTranslation, fWeight)));

	return Is_FiniteMatrix(InOutTarget);
}

// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_WaterGunPresentation
// 이름으로 찾은 본의 현재 누적 행렬을 값으로 반환한다. 해당 이름이 없으면 항등행렬을 돌려준다.

NS_BEGIN(Engine)
// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Initialize
// 유효한 클립 인덱스의 이름을 조회한다. UI에서 표시할 때 모델이 소유한 애니메이션 순서를 기준으로 한다.
const char_t* CModel::Get_AnimationName(uint32_t iAnimIndex) const
{
	// 판단 1. 유효한 클립 인덱스의 이름을 조회한다. UI에서 표시할 때 모델이 소유한 애니메이션 순서를 기준으로 한다.
	if (iAnimIndex >= m_Animations.size())
	{
		return nullptr;
	}

	return m_Animations[iAnimIndex]->Get_Name();
}

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_Playback
// 현재 클립의 트랙 위치와 길이를 읽어 진행 상태를 출력한다. 유효한 애니메이션을 고르지 못하면 false다.
bool_t CModel::Get_AnimationProgress(uint32_t iAnimIndex, f32_t& fOutPosition, f32_t& fOutDuration) const
{
	// 판단 1. 현재 클립의 트랙 위치와 길이를 읽어 진행 상태를 출력한다. 유효한 애니메이션을 고르지 못하면 false다.
	if (iAnimIndex >= m_Animations.size())
	{
		return false;
	}

	fOutPosition = m_Animations[iAnimIndex]->Get_CurrentTrackPosition();
	fOutDuration = m_Animations[iAnimIndex]->Get_Duration();

	return true;
}

matrix_t CModel::Get_BoneMatrix(const char_t* pBoneName)
{
	auto iter = find_if(
		m_Bones.begin(),
		m_Bones.end(),
		[&](shared_ptr<CBone> pBone) -> bool_t
		{
			if (true == pBone->Compare_Name(pBoneName))
			{
				return true;
			}

			return false;
		});

	// 판단 1. 지정한 이름의 본이 없으면 단위행렬을 돌려준다. 본을 찾지 못했다는 이유만으로 뒤에서 곱하는 부모 변환이 0으로 소실되지 않는다.
	if (iter == m_Bones.end())
	{
		return XMMatrixIdentity();
	}

	return (*iter)->Get_CombinedTransformationMatrix();
}

// 대표 호출 위치 · Character.cpp의 CCharacter::Load_EffectCues
// 이름이 같은 실제 본이 있는지 확인한다. 소켓 연결 전 존재만 검사하는 경로는 본 행렬을 꺼낼 필요가 없다.
bool_t CModel::Has_Bone(const char_t* pBoneName)
{
	// 판단 1. 이름이 같은 실제 본이 있는지 확인한다. 소켓 연결 전 존재만 검사하는 경로는 본 행렬을 꺼낼 필요가 없다.
	if (nullptr == pBoneName || '\0' == pBoneName[0])
	{
		return false;
	}

	return m_Bones.end() != find_if(
								m_Bones.begin(),
								m_Bones.end(),
								[&](const shared_ptr<CBone>& pBone)
								{
									return nullptr != pBone && pBone->Compare_Name(pBoneName);
								});
}

// 대표 호출 위치 · Loading_CharacterBoneAnimation.cpp의 AppendRestRelativePose
// 현재 골격의 본 이름을 호출자 소유 목록으로 모아 반환한다. 도구가 골격 내부의 포인터를 보관하지 않고 항목을 나열할 수 있다.
vector<string> CModel::Get_BoneNames() const
{
	vector<string> names;
	names.reserve(m_Bones.size());

	for (const auto& bone : m_Bones)
	{
		if (bone)
		{
			names.emplace_back(bone->Get_Name());
		}
	}

	return names;
}

// 대표 호출 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Sample
// 본 이름을 현재 골격 배열의 인덱스로 바꾸며 찾지 못하면 -1을 돌려준다. 이 인덱스는 해당 모델의 골격에 종속된다.
int32_t CModel::Find_BoneIndex(const char_t* pBoneName) const
{
	// 판단 1. 본 이름을 현재 골격 배열의 인덱스로 바꾸며 찾지 못하면 -1을 돌려준다.
	if (nullptr == pBoneName || '\0' == pBoneName[0])
	{
		return -1;
	}

	for (size_t i = 0; i < m_Bones.size(); ++i)
	{
		if (nullptr != m_Bones[i] && m_Bones[i]->Compare_Name(pBoneName))
		{
			return static_cast<int32_t>(i);
		}
	}

	return -1;
}

// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render_Keys
// 현재 골격의 부모 인덱스를 읽어 소켓이나 포즈 샘플러가 조상 경로를 따라갈 수 있게 한다.
int32_t CModel::Get_BoneParentIndex(const uint32_t iBoneIndex) const
{
	// 판단 1. 현재 골격의 부모 인덱스를 읽어 소켓이나 포즈 샘플러가 조상 경로를 따라갈 수 있게 한다.
	if (iBoneIndex >= m_Bones.size() || nullptr == m_Bones[iBoneIndex])
	{
		return -1;
	}

	return m_Bones[iBoneIndex]->Get_ParentBoneIndex();
}

// 대표 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Pose_FlightMount
// 본 인덱스를 검증한 뒤 현재 부모 기준 로컬 행렬을 출력에 복사한다. 포즈를 갱신하지 않는 조회다.
bool_t CModel::Get_BoneLocalMatrix(const uint32_t iBoneIndex, matrix_t& outMatrix) const
{
	// 판단 1. 본 인덱스를 검증한 뒤 현재 부모 기준 로컬 행렬을 출력에 복사한다.
	if (iBoneIndex >= m_Bones.size() || nullptr == m_Bones[iBoneIndex])
	{
		return false;
	}

	outMatrix = m_Bones[iBoneIndex]->Get_TransformationMatrix();

	return true;
}

// 대표 호출 위치 · Loading_CharacterBoneAnimation.cpp의 AppendRestRelativePose
// 애니메이션이 적용되기 전 해당 본의 정지 로컬 행렬을 복사해 루트 이동·포즈 비교의 기준으로 사용한다.
bool_t CModel::Get_BoneRestLocalMatrix(const uint32_t iBoneIndex, matrix_t& outMatrix) const
{
	// 판단 1. 애니메이션이 적용되기 전 해당 본의 정지 로컬 행렬을 복사해 루트 이동·포즈 비교의 기준으로 사용한다.
	if (iBoneIndex >= m_BoneRestLocalTransforms.size())
	{
		return false;
	}

	outMatrix = XMLoadFloat4x4(&m_BoneRestLocalTransforms[iBoneIndex]);

	return true;
}

// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Compute_SkinnedBounds
// 본의 현재 누적 변환을 출력에 복사한다. 부모 기준 로컬 변환을 원하는 호출자는 Get_BoneLocalMatrix를 사용한다.
bool_t CModel::Get_BoneCombinedMatrix(const uint32_t iBoneIndex, matrix_t& outMatrix) const
{
	// 판단 1. 본의 현재 누적 변환을 출력에 복사한다.
	if (iBoneIndex >= m_Bones.size() || nullptr == m_Bones[iBoneIndex])
	{
		return false;
	}

	outMatrix = m_Bones[iBoneIndex]->Get_CombinedTransformationMatrix();

	return true;
}

// 호출자가 예상하는 클립 인덱스와 지정 tick을 현재 블렌드 경과 초에 조합해 필요한 본들만 샘플링한다.
// 호출 위치 · AnimationTargetService.cpp의 CAnimationTargetService::Sample_HistoricalPose
bool_t CModel::Sample_CurrentAnimationBoneCombinedMatrices(
	const uint32_t iExpectedAnimationIndex,
	const f32_t fTrackPositionTicks,
	const span<const uint32_t> BoneIndices,
	const span<float4x4_t> OutCombinedMatrices) const
{
	return Sample_CurrentAnimationBoneCombinedMatricesAtBlendElapsed(
		iExpectedAnimationIndex,
		fTrackPositionTicks,
		m_fBlendElapsed,
		BoneIndices,
		OutCombinedMatrices);
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Sample_CurrentAnimationBoneCombinedMatrices
// 명시한 블렌드 경과 초를 적용해 애니메이션 트랙의 요청 tick에서 누적 행렬을 얻는다. 표시 중인 재생 시계와 독립적인 조회다.
bool_t CModel::Sample_CurrentAnimationBoneCombinedMatricesAtBlendElapsed(
	const uint32_t iExpectedAnimationIndex,
	const f32_t fTrackPositionTicks,
	const f32_t fBlendElapsedSeconds,
	const span<const uint32_t> BoneIndices,
	const span<float4x4_t> OutCombinedMatrices) const
{
	// 판단 1. 명시한 블렌드 경과 초를 적용해 애니메이션 트랙의 요청 tick에서 누적 행렬을 얻는다.
	if (m_bExplicitAnimationPose && iExpectedAnimationIndex == m_iCurrentAnimIndex)
	{
		if (BoneIndices.empty() || BoneIndices.size() != OutCombinedMatrices.size() ||
			iExpectedAnimationIndex >= m_Animations.size())
		{
			return false;
		}

		auto pose = m_ExplicitAnimationPose;
		const float tps = Get_AnimationTickPerSecond(iExpectedAnimationIndex);

		if (!std::isfinite(tps) || tps <= 0.f)
		{
			return false;
		}

		pose.elapsedSeconds =
			(std::max)(0.f, pose.elapsedSeconds + (fTrackPositionTicks - pose.targetTicks) / (tps * pose.playRate));
		pose.targetTicks = fTrackPositionTicks;
		vector<float4x4_t> local, combined;

		if (!Build_AnimationTransitionPose(pose, local, combined))
		{
			return false;
		}

		for (const auto index : BoneIndices)
		{
			if (index >= combined.size())
			{
				return false;
			}
		}

		for (size_t i = 0; i < BoneIndices.size(); ++i)
		{
			OutCombinedMatrices[i] = combined[BoneIndices[i]];
		}

		return true;
	}

	return Sample_BoneCombinedMatricesForAnimation(
		iExpectedAnimationIndex,
		fTrackPositionTicks,
		true,
		fBlendElapsedSeconds,
		BoneIndices,
		OutCombinedMatrices);
}

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Sample_SourceBones
// 클립 이름과 트랙 tick을 해석해 요청한 본들의 누적 행렬을 별도 출력에 샘플링한다. 활성 재생 시계를 이동시키지 않는다.
bool_t CModel::Sample_AnimationBoneCombinedMatrices(
	const char_t* pAnimationName,
	const f32_t fTrackPositionTicks,
	const span<const uint32_t> BoneIndices,
	const span<float4x4_t> OutCombinedMatrices) const
{
	// 판단 1. 클립 이름과 트랙 tick을 해석해 요청한 본들의 누적 행렬을 별도 출력에 샘플링한다.
	if (nullptr == pAnimationName || '\0' == pAnimationName[0])
	{
		return false;
	}

	uint32_t iAnimationIndex = UINT32_MAX;

	for (size_t i = 0u; i < m_Animations.size(); ++i)
	{
		if (nullptr == m_Animations[i] || !m_Animations[i]->Compare_Name(pAnimationName))
		{
			continue;
		}

		if (iAnimationIndex != UINT32_MAX)
		{
			return false;
		}

		iAnimationIndex = static_cast<uint32_t>(i);
	}

	return iAnimationIndex != UINT32_MAX && Sample_BoneCombinedMatricesForAnimation(
												iAnimationIndex,
												fTrackPositionTicks,
												false,
												0.f,
												BoneIndices,
												OutCombinedMatrices);
}

// 대표 호출 위치 · KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::Prepare
// 지정 클립·시각에서 루트 포즈를 샘플링해 rest 대비 이동량을 모델 공간으로 계산한다. 런타임 억제를 적용하기 전 이동량이다.
bool_t CModel::Sample_AnimationRootTranslation(
	const char_t* name,
	const f32_t ticks,
	const uint32_t rootIndex,
	const int32_t verticalAxis,
	const f32_t verticalScale,
	float3_t& output) const
{
	if (!name || !*name || !std::isfinite(ticks) || ticks < 0.f || verticalAxis < 0 || verticalAxis > 2 ||
		!std::isfinite(verticalScale) || verticalScale < 0.f || rootIndex >= m_Bones.size() ||
		m_BoneRestLocalTransforms.size() != m_Bones.size() || !Is_FiniteMatrix(m_PreTransformMatrix))
	{
		return false;
	}

	const CAnimation* animation = nullptr;

	for (const auto& candidate : m_Animations)
	{
		if (candidate && candidate->Compare_Name(name))
		{
			if (animation)
			{
				return false;
			}

			animation = candidate.get();
		}
	}

	if (!animation || ticks > animation->Get_Duration())
	{
		return false;
	}

	auto local = m_BoneRestLocalTransforms;
	auto initial = m_BoneRestLocalTransforms;

	if (!animation->Sample_LocalBoneTransforms(ticks, local) || !animation->Sample_LocalBoneTransforms(0.f, initial))
	{
		return false;
	}

	const auto& raw = local[rootIndex];
	const auto& rest = m_BoneRestLocalTransforms[rootIndex];

	if (!m_Bones[rootIndex] || !Is_FiniteMatrix(raw) || !Is_FiniteMatrix(rest))
	{
		return false;
	}

	matrix_t basis = XMMatrixIdentity();
	int32_t parent = m_Bones[rootIndex]->Get_ParentBoneIndex();
	uint32_t child = rootIndex;

	while (parent >= 0)
	{
		// 판단 1. 부모 변환이 자식보다 먼저 준비돼야 루트 이동을 모델 공간으로 누적할 수 있다. 손상된 인덱스나 순환하는 골격을 따라가지 않는다.
		if (static_cast<uint32_t>(parent) >= child || !m_Bones[parent] || !Is_FiniteMatrix(local[parent]) ||
			!Is_FiniteMatrix(initial[parent]) || !animation->Is_BoneTransformConstant(static_cast<uint32_t>(parent)))
		{
			return false;
		}

		// 판단 2. 조상 본의 원본 키가 일정한지는 위에서 확인했다. 같은 쿼터니언 키를
		// 다시 샘플링해도 배율 100인 행렬에서는 반올림 차이가 생긴다(알비온의
		// 5 ms 표본에서 2.38e-5). 이 차이를 조상 본의
		// 움직임으로 해석하지 않도록 샘플 시각에 관계없이 검증한 초기 기저를 쓴다.
		basis = basis * XMLoadFloat4x4(&initial[parent]);
		child = static_cast<uint32_t>(parent);
		parent = m_Bones[parent]->Get_ParentBoneIndex();
	}

	if (parent != -1)
	{
		return false;
	}

	float3_t delta{raw._41 - rest._41, raw._42 - rest._42, raw._43 - rest._43};

	if (verticalAxis == 0)
	{
		delta.x *= verticalScale;
	}
	else if (verticalAxis == 1)
	{
		delta.y *= verticalScale;
	}
	else
	{
		delta.z *= verticalScale;
	}

	float3_t result;

	XMStoreFloat3(
		&result,
		XMVector3TransformNormal(XMLoadFloat3(&delta), basis * XMLoadFloat4x4(&m_PreTransformMatrix)));

	if (!std::isfinite(result.x) || !std::isfinite(result.y) || !std::isfinite(result.z))
	{
		return false;
	}

	output = result;

	return true;
}

// 호출 위치 · KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::Begin_Suppression
// 루트 본 번호·수직축·원래 이동량과 소유 모델을 함께 복사해 일시 보정 후 같은 모델에 복원할 기준을 만든다.
CModel::ROOT_MOTION_SUPPRESSION_STATE CModel::Capture_RootMotionSuppression() const
{
	return {
		this,
		m_iRootMotionBoneIndex,
		m_iRootMotionVerticalAxis,
		m_vRootMotionRestTranslation,
		m_vRootMotionUnscaledTranslation,
		m_fRootMotionVerticalScale};
}

// 호출 위치 · KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::Begin_Suppression
// 정지 로컬 포즈를 기준으로 지정 본의 이동 억제를 준비한다. 사용할 본과 축을 확인한 뒤에만 보정 상태를 구성한다.
bool_t CModel::Configure_RootMotionSuppressionFromRest(
	const uint32_t rootIndex, const int32_t verticalAxis, const f32_t verticalScale)
{
	// 판단 1. 정지 로컬 포즈를 기준으로 지정 본의 이동 억제를 준비한다. 사용할 본과 축을 확인한 뒤에만 보정 상태를 구성한다.
	if (rootIndex >= m_Bones.size() || !m_Bones[rootIndex] || rootIndex >= m_BoneRestLocalTransforms.size() ||
		verticalAxis < 0 || verticalAxis > 2 || !std::isfinite(verticalScale) || verticalScale < 0.f ||
		!Is_FiniteMatrix(m_BoneRestLocalTransforms[rootIndex]))
	{
		return false;
	}

	const auto& rest = m_BoneRestLocalTransforms[rootIndex];

	m_iRootMotionBoneIndex = static_cast<int32_t>(rootIndex);
	m_iRootMotionVerticalAxis = verticalAxis;
	m_vRootMotionRestTranslation = {rest._41, rest._42, rest._43};
	float4x4_t current;

	XMStoreFloat4x4(&current, m_Bones[rootIndex]->Get_TransformationMatrix());
	m_vRootMotionUnscaledTranslation = {current._41, current._42, current._43};
	m_bAnimationEnvelopeAttempted = false;
	m_fRootMotionVerticalScale = verticalScale;

	return true;
}

// 호출 위치 · KoukuSaydonPreviewRootMotion.cpp의 CKoukuSaydonPreviewRootMotion::Reset
// 캡처한 owner와 본 상태를 검사한 뒤 루트 이동 억제를 복원한다. 다른 모델에서 캡처한 상태는 적용하지 않는다.
bool_t CModel::Restore_RootMotionSuppression(const ROOT_MOTION_SUPPRESSION_STATE& state)
{
	// 판단 1. 캡처한 owner와 본 상태를 검사한 뒤 루트 이동 억제를 복원한다.
	if (state.owner != this || state.boneIndex < -1 ||
		(state.boneIndex >= 0 && static_cast<size_t>(state.boneIndex) >= m_Bones.size()))
	{
		return false;
	}

	m_iRootMotionBoneIndex = state.boneIndex;
	m_iRootMotionVerticalAxis = state.verticalAxis;
	m_vRootMotionRestTranslation = state.restTranslation;
	m_vRootMotionUnscaledTranslation = state.unscaledTranslation;
	m_bAnimationEnvelopeAttempted = false;
	m_fRootMotionVerticalScale = state.verticalScale;

	return true;
}

// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Sample_KoukuSaydonCompositionPreview
// 전환 입력으로 본별 로컬 행렬을 먼저 구성하고 검증한 뒤 현재 골격과 명시적 포즈 상태에 적용한다.
bool_t CModel::Set_AnimationTransitionPose(const ANIMATION_TRANSITION_POSE& pose)
{
	// Engine::CProfilerModelAnimationScope modelAnimationScope(CGameInstance::Get().Get_Profiler(), this);
	vector<float4x4_t> local, combined;
	float3_t unscaledRoot = m_vRootMotionUnscaledTranslation;

	// 판단 1. 전환 입력으로 본별 로컬 행렬을 먼저 구성하고 검증한 뒤 현재 골격과 명시적 포즈 상태에 적용한다.
	if (!Build_AnimationTransitionPose(pose, local, combined, &unscaledRoot))
	{
		return false;
	}

	// 허용 조건을 모두 확인한 뒤 cursor와 현재 palette를 변경한다.
	if (pose.targetIndex != UINT32_MAX)
	{
		m_iCurrentAnimIndex = pose.targetIndex;
		m_Animations[pose.targetIndex]->Set_TrackPosition(pose.targetTicks);
	}

	for (size_t i = 0; i < local.size(); ++i)
	{
		m_Bones[i]->Update_TransformationMatrix(XMLoadFloat4x4(&local[i]));
	}

	Refresh_BoneCombinedMatrices();
	m_vRootMotionUnscaledTranslation = unscaledRoot;
	Skip_Blend();
	m_isAnimLoop = false;
	m_bAnimationEnvelopeExternalPose = true;
	m_ExplicitAnimationPose = pose;
	m_bExplicitAnimationPose = true;

	return true;
}

// 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Sample_SourceBones
// 출발·대상 클립을 전환 포즈에 저장한 tick에서 각각 샘플링해 지정한 본의 보간된 누적 행렬을 구한다.
bool_t CModel::Sample_AnimationTransitionBoneCombinedMatrices(
	const ANIMATION_TRANSITION_POSE& pose,
	const span<const uint32_t> BoneIndices,
	const span<float4x4_t> OutCombinedMatrices) const
{
	// 판단 1. 출발·대상 클립을 전환 포즈에 저장한 tick에서 각각 샘플링해 지정한 본의 보간된 누적 행렬을 구한다.
	if (BoneIndices.empty() || BoneIndices.size() != OutCombinedMatrices.size() ||
		std::any_of(
			BoneIndices.begin(),
			BoneIndices.end(),
			[this](uint32_t index)
			{
				return index >= m_Bones.size();
			}))
	{
		return false;
	}

	vector<float4x4_t> local, combined;

	if (!Build_AnimationTransitionPose(pose, local, combined))
	{
		return false;
	}

	for (size_t index = 0u; index < BoneIndices.size(); ++index)
	{
		OutCombinedMatrices[index] = combined[BoneIndices[index]];
	}

	return true;
}

// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Apply_Pose
// 해당 본의 로컬 행렬을 바꾸고 복사 포즈 revision을 무효화한다. 여기서는 자식까지의 누적 행렬을 다시 계산하지 않는다.
bool_t CModel::Set_BoneLocalMatrix(const uint32_t iBoneIndex, fmatrix_t Matrix)
{
	if (iBoneIndex >= m_Bones.size() || nullptr == m_Bones[iBoneIndex])
	{
		return false;
	}

	m_bAnimationEnvelopeExternalPose = true;
	m_Bones[iBoneIndex]->Update_TransformationMatrix(Matrix);
	// 판단 1. 전체 자세를 다시 계산하기 전에 Pose_BonesFrom이 의상에만 있는 본의 로컬 변환을 읽도록 복사본의 자세 버전을 무효화한다.
	m_iCopiedPoseRevision = 0u;

	return true;
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Set_AnimationTransitionPose
// 부모가 먼저 준비된 골격 순서로 로컬 행렬에서 누적 행렬을 다시 만들고 이전 스키닝 팔레트를 무효화한다.
void CModel::Refresh_BoneCombinedMatrices()
{
	Invalidate_SkinPalettes();

	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Animation.Bones.Combine");
	// 판단 1. 부모가 먼저 준비된 골격 순서로 로컬 행렬에서 누적 행렬을 다시 만들고 이전 스키닝 팔레트를 무효화한다.
	for (auto& pBone : m_Bones)
	{
		pBone->Update_CombinedTransformationMatrix(m_Bones, XMLoadFloat4x4(&m_PreTransformMatrix));
	}
}

// 대표 호출 위치 · Part_Equipment.cpp의 CPart_Equipment::Render_Translucent
// 다른 모델에서 대응되는 본의 포즈를 가져와 현재 골격에 적용한다. 실제 공급한 본 개수를 반환해 호출자가 부분 대응을 파악할 수 있다.
uint32_t CModel::Pose_BonesFrom(const CModel& source)
{
	m_bAnimationEnvelopeExternalPose = true;

	/* 몸체·장비 골격은 별도로 변환되어 순서와 개수가 다르므로 이름으로 본을 연결한다. */
	// weak owner로 같은 주소를 재사용한 새 모델을 구분한다. 소유자 없는 prototype은 수명을 늘리지 않는 비cache 경로를 사용한다.
	const auto sourceOwner = source.weak_from_this().lock();
	const bool sameSource = sourceOwner && m_pSourcePoseModel == &source && m_SourcePoseOwner.lock() == sourceOwner;

	// 판단 1. 다른 모델에서 대응되는 본의 포즈를 가져와 현재 골격에 적용한다. 실제 공급한 본 개수를 반환해 호출자가 부분 대응을 파악할 수 있다.
	if (sameSource && m_iSourcePoseRevision == source.m_iBonePoseRevision &&
		m_iCopiedPoseRevision == m_iBonePoseRevision)
	{
		return m_iSourcePoseSuppliedBones;
	}

	if (!sameSource || m_SourcePoseBoneIndices.size() != m_Bones.size())
	{
		m_SourcePoseBoneIndices.assign(m_Bones.size(), -1);

		for (size_t index = 0; index < m_Bones.size(); ++index)
		{
			if (nullptr == m_Bones[index])
			{
				continue;
			}

			for (size_t other = 0; other < source.m_Bones.size(); ++other)
			{
				if (nullptr == source.m_Bones[other] ||
					!source.m_Bones[other]->Compare_Name(m_Bones[index]->Get_Name()))
				{
					continue;
				}

				m_SourcePoseBoneIndices[index] = static_cast<int32_t>(other);
				break;
			}
		}

		m_pSourcePoseModel = &source;
		m_SourcePoseOwner = sourceOwner;
	}

	uint32_t supplied = 0u;

	for (size_t index = 0; index < m_Bones.size(); ++index)
	{
		if (nullptr == m_Bones[index])
		{
			continue;
		}

		const int32_t other = m_SourcePoseBoneIndices[index];

		if (other >= 0)
		{
			m_Bones[index]->Set_CombinedTransformationMatrix(
				source.m_Bones[static_cast<size_t>(other)]->Get_CombinedTransformationMatrix());
			++supplied;
			continue;
		}

		/* 장비 전용 본은 먼저 계산한 부모 pose에 자신의 rest local을 결합한다. */
		m_Bones[index]->Update_CombinedTransformationMatrix(m_Bones, XMLoadFloat4x4(&m_PreTransformMatrix));
	}

	Invalidate_SkinPalettes();
	m_iSourcePoseRevision = source.m_iBonePoseRevision;
	m_iCopiedPoseRevision = m_iBonePoseRevision;
	m_iSourcePoseSuppliedBones = supplied;

	return supplied;
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Initialize
// 지정한 본을 찾아 모델의 루트 이동 억제 대상으로 설정한다. 이후 애니메이션 평가가 이동을 적용할 때 이 상태를 읽는다.
bool_t CModel::Enable_RootMotionSuppression(const char_t* pBoneName, const int32_t iVerticalAxis)
{
	// 판단 1. 지정한 본을 찾아 모델의 루트 이동 억제 대상으로 설정한다. 이후 애니메이션 평가가 이동을 적용할 때 이 상태를 읽는다.
	if (nullptr == pBoneName || '\0' == pBoneName[0] || iVerticalAxis < -1 || iVerticalAxis > 2)
	{
		return false;
	}

	for (size_t i = 0; i < m_Bones.size(); ++i)
	{
		if (nullptr == m_Bones[i] || !m_Bones[i]->Compare_Name(pBoneName))
		{
			continue;
		}

		float4x4_t rest{};

		XMStoreFloat4x4(&rest, m_Bones[i]->Get_TransformationMatrix());
		m_vRootMotionRestTranslation = {rest._41, rest._42, rest._43};
		m_vRootMotionUnscaledTranslation = m_vRootMotionRestTranslation;
		m_iRootMotionBoneIndex = static_cast<int32_t>(i);
		m_iRootMotionVerticalAxis = iVerticalAxis;
		m_bAnimationEnvelopeAttempted = false;
		return true;
	}

	return false;
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Play_NetworkAction
// 루트 본 수직 이동에 사용할 배율을 검증하고 현재 포즈에 반영한다. 이후 샘플도 동일한 억제 상태를 사용한다.
bool_t CModel::Set_RootMotionVerticalScale(const f32_t fScale)
{
	// 판단 1. 루트 본 수직 이동에 사용할 배율을 검증하고 현재 포즈에 반영한다. 이후 샘플도 동일한 억제 상태를 사용한다.
	if (!std::isfinite(fScale) || fScale < 0.f || fScale > 1.f ||
		(fScale != 1.f && (m_iRootMotionBoneIndex < 0 || m_iRootMotionVerticalAxis < 0)))
	{
		return false;
	}

	if (m_fRootMotionVerticalScale == fScale)
	{
		return true;
	}

	const f32_t previousScale = m_fRootMotionVerticalScale;

	m_fRootMotionVerticalScale = fScale;
	m_bAnimationEnvelopeAttempted = false;

	if (m_iRootMotionBoneIndex >= 0 && static_cast<size_t>(m_iRootMotionBoneIndex) < m_Bones.size() &&
		m_Bones[m_iRootMotionBoneIndex])
	{
		float4x4_t local{};

		XMStoreFloat4x4(&local, m_Bones[m_iRootMotionBoneIndex]->Get_TransformationMatrix());

		if (previousScale != 1.f)
		{
			Restore_UnscaledRootVertical(local);
		}
		else
		{
			m_vRootMotionUnscaledTranslation = {local._41, local._42, local._43};
		}

		Apply_RootMotionTranslation(local);
		m_Bones[m_iRootMotionBoneIndex]->Update_TransformationMatrix(XMLoadFloat4x4(&local));
		Refresh_BoneCombinedMatrices();
	}

	return true;
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Start_Animation
// 이름으로 클립을 찾아 재생 상태를 바꾼다. 등록되지 않은 이름이면 false로 돌려 호출자가 이전 선택을 구별할 수 있다.
bool_t CModel::Set_Animation(const char_t* pAnimationName, bool_t isLoop, f32_t fBlendSeconds)
{
	// 판단 1. 이름으로 클립을 찾아 재생 상태를 바꾼다. 등록되지 않은 이름이면 false로 돌려 호출자가 이전 선택을 구별할 수 있다.
	if (nullptr == pAnimationName)
	{
		return false;
	}

	for (uint32_t i = 0; i < m_Animations.size(); ++i)
	{
		if (!m_Animations[i]->Compare_Name(pAnimationName))
		{
			continue;
		}

		if (i != m_iCurrentAnimIndex)
		{
			Begin_AnimBlend(fBlendSeconds);
		}

		m_bExplicitAnimationPose = false;
		m_iCurrentAnimIndex = i;
		m_isAnimLoop = isLoop;
		return true;
	}

	return false;
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Start_Animation
// 클립·루프 입력에 맞춰 재생을 시작한다. 이름으로 요청한 경로도 유효한 인덱스를 찾은 뒤 같은 재생 경로를 사용한다.
bool_t CModel::Start_Animation(const uint32_t iAnimIndex, const bool_t isLoop)
{
	// 판단 1. 클립·루프 입력에 맞춰 재생을 시작한다. 이름으로 요청한 경로도 유효한 인덱스를 찾은 뒤 같은 재생 경로를 사용한다.
	if (iAnimIndex >= m_Animations.size())
	{
		return false;
	}

	m_bExplicitAnimationPose = false;
	m_iCurrentAnimIndex = iAnimIndex;
	m_isAnimLoop = isLoop;
	m_isAnimPaused = false;
	m_Animations[iAnimIndex]->Set_TrackPosition(0.f);
	Play_Animation(0.f);

	return true;
}

// 대표 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::Start_PreviewClip
// 클립·루프 입력에 맞춰 재생을 시작한다. 이름으로 요청한 경로도 유효한 인덱스를 찾은 뒤 같은 재생 경로를 사용한다.
bool_t CModel::Start_Animation(const char_t* pAnimationName, const bool_t isLoop)
{
	// 판단 1. 클립·루프 입력에 맞춰 재생을 시작한다. 이름으로 요청한 경로도 유효한 인덱스를 찾은 뒤 같은 재생 경로를 사용한다.
	if (!Set_Animation(pAnimationName, isLoop))
	{
		return false;
	}

	return Start_Animation(m_iCurrentAnimIndex, isLoop);
}

// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
// 현재 애니메이션의 일시정지 플래그를 세워 다음 갱신에서 시계가 더 진행되지 않게 한다.
void CModel::Stop_Animation()
{
	m_isAnimPaused = true;
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Initialize
// 재생 속도 배수를 -16에서 16 사이로 제한한다. 비유한 입력이면 이후 프레임에 쓸 속도를 1로 돌린다.
void CModel::Set_AnimationSpeed(const f32_t speed)
{
	m_fAnimationSpeed = isfinite(speed) ? clamp(speed, -16.f, 16.f) : 1.f;
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update_DefaultAnimation
// 일시정지 여부를 확인하고 프레임 경과 초에 재생 속도를 곱해 클립 평가로 전달한다.
bool_t CModel::Update_Animation(const f32_t fTimeDelta)
{
	// 판단 1. 프레임 시간이 유한해야 배속을 곱한 값을 재생 시계에 보낼 수 있다. 비정상 표본은 시간을 진행하지 않고 실패로 돌려준다.
	if (!isfinite(fTimeDelta))
	{
		return false;
	}

	return Play_Animation(fTimeDelta * m_fAnimationSpeed);
}

// 호출 위치 · ActorObject.cpp의 CActorObject::Update_DefaultAnimation
// 본 포즈 제출과 별도로 현재 클립의 재생 시각을 전진시키고 클립 끝에 도달했는지 반환한다.
bool_t CModel::Advance_AnimationClock(const f32_t fTimeDelta, const bool_t applyAnimationSpeed)
{
	// 판단 1. 명시적으로 지정한 포즈와 자동 재생 시계를 같은 프레임에 함께 진행하지 않는다. 시간과 재생률이 유한할 때만 경과분을 클립에 넘긴다.
	if (!std::isfinite(fTimeDelta) || m_bExplicitAnimationPose || m_Animations.empty() ||
		m_iCurrentAnimIndex >= m_Animations.size() || !m_Animations[m_iCurrentAnimIndex])
	{
		return false;
	}

	const float delta = m_isAnimPaused ? 0.f : fTimeDelta * (applyAnimationSpeed ? m_fAnimationSpeed : 1.f);

	if (!std::isfinite(delta))
	{
		return false;
	}

	const bool_t finished = m_Animations[m_iCurrentAnimIndex]->Advance_Clock(delta, m_isAnimLoop);

	if (m_fBlendElapsed < m_fBlendDuration && m_BlendFromPose.size() == m_Bones.size())
	{
		m_fBlendElapsed += delta;
	}

	return finished;
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Pose_BonesFrom
// 본 포즈의 revision을 올려 이전 포즈에서 준비한 팔레트 재사용을 막는다. revision이 순환하면 캐시 상태도 정리한다.
void CModel::Invalidate_SkinPalettes()
{
	m_iCopiedPoseRevision = 0u;

	// 판단 1. 본 포즈의 revision을 올려 이전 포즈에서 준비한 팔레트 재사용을 막는다.
	if (++m_iBonePoseRevision == 0u)
	{
		m_SkinPalettes.clear();
		m_iBonePoseRevision = 1u;
	}
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Sample_AnimationBoneCombinedMatrices
// 요청한 본이 필요로 하는 조상과 로컬 포즈를 샘플링해 누적 행렬을 만든다. 블렌드·루트 처리 여부는 호출 경로가 넘긴 조건을 따른다.
bool_t CModel::Sample_BoneCombinedMatricesForAnimation(
	const uint32_t iExpectedAnimationIndex,
	const f32_t fTrackPositionTicks,
	const bool_t bUseCurrentPoseAndBlend,
	const f32_t fBlendElapsedSeconds,
	const span<const uint32_t> BoneIndices,
	const span<float4x4_t> OutCombinedMatrices) const
{
	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Animation.History.Sample");
	// 판단 1. 요청한 본이 필요로 하는 조상과 로컬 포즈를 샘플링해 누적 행렬을 만든다.
	// 판단 1-1. 현재 포즈·블렌드 요청의 클립과 시각이 유효한지, 본 인덱스와 출력 행렬·휴식 변환 배열이 같은 크기 계약을 따르는지 확인한다.
	// 어긋나면 샘플링을 시작하지 않는다.
	if ((bUseCurrentPoseAndBlend && iExpectedAnimationIndex != m_iCurrentAnimIndex) ||
		iExpectedAnimationIndex >= m_Animations.size() || nullptr == m_Animations[iExpectedAnimationIndex] ||
		!std::isfinite(fTrackPositionTicks) || !std::isfinite(fBlendElapsedSeconds) || fBlendElapsedSeconds < 0.f ||
		fTrackPositionTicks < 0.f || fTrackPositionTicks > m_Animations[iExpectedAnimationIndex]->Get_Duration() ||
		!std::isfinite(m_Animations[iExpectedAnimationIndex]->Get_Duration()) || BoneIndices.empty() ||
		BoneIndices.size() != OutCombinedMatrices.size() || m_Bones.empty() ||
		(!bUseCurrentPoseAndBlend && m_BoneRestLocalTransforms.size() != m_Bones.size()))
	{
		return false;
	}

	for (const uint32_t iBoneIndex : BoneIndices)
	{
		if (iBoneIndex >= m_Bones.size() || nullptr == m_Bones[iBoneIndex])
		{
			return false;
		}
	}

	const auto BuildCombined =
		[this, iExpectedAnimationIndex, bUseCurrentPoseAndBlend, fTrackPositionTicks, fBlendElapsedSeconds](
			vector<float4x4_t>& OutCombined)
	{
		vector<float4x4_t> LocalTransforms(m_Bones.size());

		for (size_t iBone = 0u; iBone < m_Bones.size(); ++iBone)
		{
			if (nullptr == m_Bones[iBone])
			{
				return false;
			}

			if (bUseCurrentPoseAndBlend)
			{
				XMStoreFloat4x4(&LocalTransforms[iBone], m_Bones[iBone]->Get_TransformationMatrix());
			}
			else
			{
				LocalTransforms[iBone] = m_BoneRestLocalTransforms[iBone];
			}

			if (!Is_FiniteMatrix(LocalTransforms[iBone]))
			{
				return false;
			}
		}

		if (bUseCurrentPoseAndBlend && m_fRootMotionVerticalScale != 1.f && m_iRootMotionBoneIndex >= 0 &&
			static_cast<size_t>(m_iRootMotionBoneIndex) < LocalTransforms.size())
		{
			Restore_UnscaledRootVertical(LocalTransforms[m_iRootMotionBoneIndex]);
		}

		if (!m_Animations[iExpectedAnimationIndex]->Sample_LocalBoneTransforms(fTrackPositionTicks, LocalTransforms))
		{
			return false;
		}

		if (bUseCurrentPoseAndBlend && (!std::isfinite(m_fBlendElapsed) || !std::isfinite(m_fBlendDuration) ||
										m_fBlendElapsed < 0.f || m_fBlendDuration < 0.f))
		{
			return false;
		}

		/* 현재 blend 전환 중일 때만 m_BlendFromPose를 사용한다. 전환 완료나 새 blend 없는 재시작에서는 이전 pose를 무시한다. */
		if (bUseCurrentPoseAndBlend && m_fBlendElapsed < m_fBlendDuration && fBlendElapsedSeconds < m_fBlendDuration)
		{
			if (m_fBlendDuration <= 0.f || m_BlendFromPose.size() != LocalTransforms.size())
			{
				return false;
			}

			const f32_t fRatio = (min)(fBlendElapsedSeconds / m_fBlendDuration, 1.f);

			for (size_t iBone = 0u; iBone < LocalTransforms.size(); ++iBone)
			{
				if (!Is_FiniteMatrix(m_BlendFromPose[iBone]) ||
					!Try_BlendLocalMatrix(m_BlendFromPose[iBone], fRatio, LocalTransforms[iBone]))
				{
					return false;
				}
			}
		}

		if (m_iRootMotionBoneIndex >= 0)
		{
			if (static_cast<size_t>(m_iRootMotionBoneIndex) >= LocalTransforms.size() ||
				m_iRootMotionVerticalAxis < -1 || m_iRootMotionVerticalAxis > 2)
			{
				return false;
			}

			float4x4_t& Root = LocalTransforms[static_cast<size_t>(m_iRootMotionBoneIndex)];

			Apply_RootMotionTranslation(Root);
		}

		OutCombined.resize(LocalTransforms.size());

		const matrix_t PreTransform = XMLoadFloat4x4(&m_PreTransformMatrix);

		if (!Is_FiniteMatrix(m_PreTransformMatrix))
		{
			return false;
		}

		for (size_t iBone = 0u; iBone < LocalTransforms.size(); ++iBone)
		{
			const int32_t iParent = m_Bones[iBone]->Get_ParentBoneIndex();
			matrix_t Combined;

			if (-1 == iParent)
			{
				Combined = XMLoadFloat4x4(&LocalTransforms[iBone]) * PreTransform;
			}
			else
			{
				if (iParent < 0 || static_cast<size_t>(iParent) >= iBone)
				{
					return false;
				}

				Combined = XMLoadFloat4x4(&LocalTransforms[iBone]) *
						   XMLoadFloat4x4(&OutCombined[static_cast<size_t>(iParent)]);
			}

			XMStoreFloat4x4(&OutCombined[iBone], Combined);

			if (!Is_FiniteMatrix(OutCombined[iBone]))
			{
				return false;
			}
		}

		return true;
	};

#if defined(_DEBUG)
	const uint32_t iCurrentAnimationBefore = m_iCurrentAnimIndex;
	const bool_t bPausedBefore = m_isAnimPaused;
	const bool_t bLoopBefore = m_isAnimLoop;
	const f32_t fBlendElapsedBefore = m_fBlendElapsed;
	const f32_t fBlendDurationBefore = m_fBlendDuration;
	const f32_t fTrackPositionBefore = m_Animations[iExpectedAnimationIndex]->Get_CurrentTrackPosition();
	const vector<uint32_t> LeftKeyFrameIndicesBefore = m_Animations[iExpectedAnimationIndex]->m_iLeftKeyFrameIndices;
	vector<float4x4_t> LiveLocalBefore(m_Bones.size());
	vector<float4x4_t> LiveCombinedBefore(m_Bones.size());
	for (size_t iBone = 0u; iBone < m_Bones.size(); ++iBone)
	{
		XMStoreFloat4x4(&LiveLocalBefore[iBone], m_Bones[iBone]->Get_TransformationMatrix());
		XMStoreFloat4x4(&LiveCombinedBefore[iBone], m_Bones[iBone]->Get_CombinedTransformationMatrix());
	}
#endif

	vector<float4x4_t> StagedCombined;

	// 판단 2. 본별 로컬 포즈가 모두 준비돼도 부모 연결이 잘못되면 결합 행렬을 사용할 수 없다. 임시 결과가 완성된 경우에만 호출자의 출력으로 넘긴다.
	if (!BuildCombined(StagedCombined))
	{
		return false;
	}

#if defined(_DEBUG)
	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Animation.History.DebugVerify");
		vector<float4x4_t> DeterministicCombined;

		// 판단 2-1. 디버그에서는 같은 시각을 다시 계산해 행렬 크기와 바이트를 대조한다.
		// 그 사이 재생 클립·일시정지·루프·블렌드·트랙 위치나 키 캐시가 변했으면 과거 포즈를 읽기만 했다는 보장이 깨진다.
		if (!BuildCombined(DeterministicCombined) || iCurrentAnimationBefore != m_iCurrentAnimIndex ||
			bPausedBefore != m_isAnimPaused || bLoopBefore != m_isAnimLoop || fBlendElapsedBefore != m_fBlendElapsed ||
			fBlendDurationBefore != m_fBlendDuration || DeterministicCombined.size() != StagedCombined.size() ||
			0 != std::memcmp(
					 DeterministicCombined.data(),
					 StagedCombined.data(),
					 StagedCombined.size() * sizeof(float4x4_t)) ||
			fTrackPositionBefore != m_Animations[iExpectedAnimationIndex]->Get_CurrentTrackPosition() ||
			LeftKeyFrameIndicesBefore != m_Animations[iExpectedAnimationIndex]->m_iLeftKeyFrameIndices)
		{
			return false;
		}

		for (size_t iBone = 0u; iBone < m_Bones.size(); ++iBone)
		{
			float4x4_t LiveLocalAfter{};
			float4x4_t LiveCombinedAfter{};

			XMStoreFloat4x4(&LiveLocalAfter, m_Bones[iBone]->Get_TransformationMatrix());
			XMStoreFloat4x4(&LiveCombinedAfter, m_Bones[iBone]->Get_CombinedTransformationMatrix());

			if (0 != std::memcmp(&LiveLocalBefore[iBone], &LiveLocalAfter, sizeof(float4x4_t)) ||
				0 != std::memcmp(&LiveCombinedBefore[iBone], &LiveCombinedAfter, sizeof(float4x4_t)))
			{
				return false;
			}
		}
	}
#endif

	vector<float4x4_t> StagedOutput(BoneIndices.size());

	for (size_t i = 0u; i < BoneIndices.size(); ++i)
	{
		StagedOutput[i] = StagedCombined[BoneIndices[i]];
	}

	std::copy(StagedOutput.begin(), StagedOutput.end(), OutCombinedMatrices.begin());

	return true;
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Sample_AnimationTransitionBoneCombinedMatrices
// 두 클립과 재생 시점·전환 시간을 확인해 이후 샘플링에 넘길 포즈 설명을 작성한다. 사용할 수 없는 클립이면 실패한다.
bool_t CModel::Build_AnimationTransitionPose(
	const ANIMATION_TRANSITION_POSE& pose,
	vector<float4x4_t>& local,
	vector<float4x4_t>& combined,
	float3_t* unscaledRoot) const
{
	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Animation.Transition.Build");
	// 판단 1. 두 클립과 재생 시점·전환 시간을 확인해 이후 샘플링에 넘길 포즈 설명을 작성한다. 사용할 수 없는 클립이면 실패한다.
	if (m_Bones.empty() || m_BoneRestLocalTransforms.size() != m_Bones.size() || !std::isfinite(pose.durationSeconds) ||
		pose.durationSeconds <= 0.f || pose.durationSeconds > 1.f || !std::isfinite(pose.elapsedSeconds) ||
		pose.elapsedSeconds < 0.f || !std::isfinite(pose.playRate) || pose.playRate <= 0.f ||
		!Is_FiniteMatrix(m_PreTransformMatrix))
	{
		return false;
	}

	auto sample = [&](uint32_t index, float ticks, vector<float4x4_t>& out)
	{
		if (!std::isfinite(ticks) || ticks < 0.f)
		{
			return false;
		}

		out = m_BoneRestLocalTransforms;

		if (index == UINT32_MAX)
		{
			return ticks == 0.f;
		}

		return index < m_Animations.size() && m_Animations[index] &&
			   std::isfinite(m_Animations[index]->Get_Duration()) && ticks <= m_Animations[index]->Get_Duration() &&
			   m_Animations[index]->Sample_LocalBoneTransforms(ticks, out);
	};
	vector<float4x4_t> from;

	if (!sample(pose.sourceIndex, pose.sourceTicks, from) || !sample(pose.targetIndex, pose.targetTicks, local))
	{
		return false;
	}

	const float alpha = (std::min)(pose.elapsedSeconds / pose.durationSeconds, 1.f);
	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Animation.Blend");
		for (size_t i = 0; i < local.size(); ++i)
		{
			if (!m_Bones[i] || !Is_FiniteMatrix(from[i]) || !Is_FiniteMatrix(local[i]) ||
				(alpha < 1.f && !Try_BlendLocalMatrix(from[i], alpha, local[i])))
			{
				return false;
			}
		}
	}

	if (m_iRootMotionBoneIndex >= 0)
	{
		if (size_t(m_iRootMotionBoneIndex) >= local.size())
		{
			return false;
		}

		const auto& root = local[m_iRootMotionBoneIndex];

		if (unscaledRoot)
		{
			*unscaledRoot = {root._41, root._42, root._43};
		}

		Apply_RootMotionTranslation(local[m_iRootMotionBoneIndex]);
	}

	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Animation.Bones.Combine");
		combined.resize(local.size());

		for (size_t i = 0; i < local.size(); ++i)
		{
			const int parent = m_Bones[i]->Get_ParentBoneIndex();

			// 판단 2. 부모 번호는 루트 표식이거나 현재 본보다 앞선 인덱스여야 한다. 아직 계산하지 않은 행렬을 부모로 읽어 전환 포즈에 섞지 않는다.
			if (parent < -1 || (parent >= 0 && size_t(parent) >= i))
			{
				return false;
			}

			XMStoreFloat4x4(
				&combined[i],
				XMLoadFloat4x4(&local[i]) *
					(parent == -1 ? XMLoadFloat4x4(&m_PreTransformMatrix) : XMLoadFloat4x4(&combined[parent])));

			if (!Is_FiniteMatrix(combined[i]))
			{
				return false;
			}
		}
	}
	return true;
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Set_Animation
// 전환 직전 본별 로컬 포즈와 지속 초를 보관한다. 전환할 시간이나 본이 없으면 이전 포즈를 보간할 필요가 없다.
void CModel::Begin_AnimBlend(f32_t fBlendSeconds)
{
	// 판단 1. 전환 직전 본별 로컬 포즈와 지속 초를 보관한다. 전환할 시간이나 본이 없으면 이전 포즈를 보간할 필요가 없다.
	if (fBlendSeconds <= 0.f || m_Bones.empty())
	{
		m_fBlendDuration = 0.f;
		m_fBlendElapsed = 0.f;
		return;
	}

	m_BlendFromPose.resize(m_Bones.size());

	for (size_t i = 0; i < m_Bones.size(); ++i)
	{
		XMStoreFloat4x4(&m_BlendFromPose[i], m_Bones[i]->Get_TransformationMatrix());
	}

	if (m_fRootMotionVerticalScale != 1.f && m_iRootMotionBoneIndex >= 0 &&
		static_cast<size_t>(m_iRootMotionBoneIndex) < m_BlendFromPose.size())
	{
		Restore_UnscaledRootVertical(m_BlendFromPose[m_iRootMotionBoneIndex]);
	}

	m_fBlendDuration = fBlendSeconds;
	m_fBlendElapsed = 0.f;
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Begin_AnimBlend
// 이전에 저장한 원래 수직 이동을 선택한 로컬 축에 복구한다. 배율을 다시 적용할 때 보정이 중첩되지 않게 한다.
void CModel::Restore_UnscaledRootVertical(float4x4_t& Local) const
{
	// 판단 1. 이전에 저장한 원래 수직 이동을 선택한 로컬 축에 복구한다. 배율을 다시 적용할 때 보정이 중첩되지 않게 한다.
	if (0 == m_iRootMotionVerticalAxis)
	{
		Local._41 = m_vRootMotionUnscaledTranslation.x;
	}

	if (1 == m_iRootMotionVerticalAxis)
	{
		Local._42 = m_vRootMotionUnscaledTranslation.y;
	}

	if (2 == m_iRootMotionVerticalAxis)
	{
		Local._43 = m_vRootMotionUnscaledTranslation.z;
	}
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Build_AnimationTransitionPose
// 선택한 수직축과 정지 위치를 기준으로 루트 행렬의 이동 성분을 조정한다. 수평 이동 억제와 수직 배율 처리가 이 지점에 모인다.
void CModel::Apply_RootMotionTranslation(float4x4_t& Local) const
{
	// 판단 1. 루트 이동을 억제할 때 수평 성분은 정지 위치에 고정하고 선택한 수직축의 차이에만 배율을 적용한다. 축 지정에 따라 위아래 이동까지 잘못 지우지 않게 한다.
	if (0 != m_iRootMotionVerticalAxis)
	{
		Local._41 = m_vRootMotionRestTranslation.x;
	}
	else if (m_fRootMotionVerticalScale != 1.f)
	{
		Local._41 =
			m_vRootMotionRestTranslation.x + (Local._41 - m_vRootMotionRestTranslation.x) * m_fRootMotionVerticalScale;
	}

	if (1 != m_iRootMotionVerticalAxis)
	{
		Local._42 = m_vRootMotionRestTranslation.y;
	}
	else if (m_fRootMotionVerticalScale != 1.f)
	{
		Local._42 =
			m_vRootMotionRestTranslation.y + (Local._42 - m_vRootMotionRestTranslation.y) * m_fRootMotionVerticalScale;
	}

	if (2 != m_iRootMotionVerticalAxis)
	{
		Local._43 = m_vRootMotionRestTranslation.z;
	}
	else if (m_fRootMotionVerticalScale != 1.f)
	{
		Local._43 =
			m_vRootMotionRestTranslation.z + (Local._43 - m_vRootMotionRestTranslation.z) * m_fRootMotionVerticalScale;
	}
}

// 호출 위치 · Model_Animation.cpp의 CModel::Play_Animation
// 경과 초를 전환 구간의 가중치로 바꾸고 저장했던 이전 로컬 행렬을 이번 본 포즈와 보간한다.
void CModel::Update_AnimBlend(f32_t fTimeDelta)
{
	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Animation.Blend");
	// 판단 1. 경과 초를 전환 구간의 가중치로 바꾸고 저장했던 이전 로컬 행렬을 이번 본 포즈와 보간한다.
	if (m_fBlendElapsed >= m_fBlendDuration || m_BlendFromPose.size() != m_Bones.size())
	{
		return;
	}

	m_fBlendElapsed += fTimeDelta;

	const f32_t fRatio = m_fBlendDuration > 0.f ? (min)(m_fBlendElapsed / m_fBlendDuration, 1.f) : 1.f;

	for (size_t i = 0; i < m_Bones.size(); ++i)
	{
		m_Bones[i]->Blend_TransformationMatrix(XMLoadFloat4x4(&m_BlendFromPose[i]), fRatio);
	}
}
NS_END

/* 트랙 위치(틱)를 시간으로 환산할 때 쓴다. 유효하지 않으면 0을 돌려주므로
호출부가 자체 기본값을 쓸지 판단할 수 있다. */
NS_BEGIN(Engine)
// 대표 호출 위치 · Model_Animation.cpp의 CModel::Sample_CurrentAnimationBoneCombinedMatricesAtBlendElapsed
f32_t CModel::Get_AnimationTickPerSecond(uint32_t iAnimIndex) const
{
	if (iAnimIndex >= m_Animations.size())
	{
		return 0.f;
	}

	return m_Animations[iAnimIndex]->Get_TickPerSecond();
}

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Select_Clip
// iAnimIndex 범위를 확인한 뒤 해당 클립의 트랙 커서에 fTrackPosition을 전달한다. 이 함수는 본 포즈를 평가하지 않는다.
bool_t CModel::Set_AnimTrackPosition(uint32_t iAnimIndex, f32_t fTrackPosition)
{
	// 판단 1. iAnimIndex 범위를 확인한 뒤 해당 클립의 트랙 커서에 fTrackPosition을 전달한다.
	if (iAnimIndex >= m_Animations.size())
	{
		return false;
	}

	m_Animations[iAnimIndex]->Set_TrackPosition(fTrackPosition);

	return true;
}

// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
// 외부 클립 묶음을 이 모델의 골격과 대조해 실행 가능한 애니메이션으로 연결한다. 반환값으로 적용 실패를 전달한다.
HRESULT CModel::Attach_AnimationSet(const CModel& animationSet)
{
	// 판단 1. 외부 클립 묶음을 이 모델의 골격과 대조해 실행 가능한 애니메이션으로 연결한다. 반환값으로 적용 실패를 전달한다.
	if (MODEL::ANIM != m_eType || MODEL::ANIM != animationSet.m_eType || m_Bones.empty() ||
		animationSet.m_Bones.empty() || 0 == m_iSkeletonHash || m_iSkeletonHash != animationSet.m_iSkeletonHash ||
		m_Bones.size() != animationSet.m_Bones.size())
	{
		return E_FAIL;
	}

	for (const auto& pIncoming : animationSet.m_Animations)
	{
		for (const auto& pExisting : m_Animations)
		{
			if (pExisting->Compare_Name(pIncoming->Get_Name()))
			{
				return E_FAIL;
			}
		}
	}

	m_Animations.reserve(m_Animations.size() + animationSet.m_Animations.size());

	for (const auto& pIncoming : animationSet.m_Animations)
	{
		m_Animations.push_back(pIncoming->Clone());
	}

	m_iNumAnimations = static_cast<uint32_t>(m_Animations.size());
	m_bAnimationEnvelopeAttempted = false;

	return S_OK;
}

// 호출 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Sample
// 지정 클립의 트랙 위치에서 본별 로컬 행렬을 샘플링해 출력으로 넘긴다. 실행 중 포즈 자체는 덮어쓰지 않는다.
bool_t CModel::Sample_AnimationLocalTransforms(
	const char_t* name, const f32_t seconds, vector<float4x4_t>& output) const
{
	// 판단 1. 클립 이름·골격·시간이 유효할 때 임시 배열에 로컬 행렬을 샘플링한다. 성공한 결과만 넘겨 도구의 조회가 실행 중 포즈나 이전 출력을 바꾸지 않게 한다.
	if (!name || !std::isfinite(seconds) || seconds < 0.f || m_Bones.empty() ||
		m_BoneRestLocalTransforms.size() != m_Bones.size())
	{
		return false;
	}

	const CAnimation* selected = nullptr;

	for (const auto& animation : m_Animations)
	{
		if (animation && animation->Compare_Name(name))
		{
			if (selected)
			{
				return false;
			}

			selected = animation.get();
		}
	}

	if (!selected || selected->Get_TickPerSecond() <= 0.f)
	{
		return false;
	}

	const auto ticks = seconds * selected->Get_TickPerSecond();

	if (!std::isfinite(ticks) || ticks > selected->Get_Duration() + .001f)
	{
		return false;
	}

	auto staged = m_BoneRestLocalTransforms;

	if (!selected->Sample_LocalBoneTransforms((std::min)(ticks, selected->Get_Duration()), staged))
	{
		return false;
	}

	for (const auto& local : staged)
	{
		if (!Is_FiniteMatrix(local))
		{
			return false;
		}
	}

	output = std::move(staged);

	return true;
}

// 대표 호출 위치 · Loading_CharacterBoneAnimation.cpp의 CBoneAnimationDocument::Install
// 저작한 애니메이션 이름·클립 데이터를 확인하고 모델에서 선택할 수 있는 클립 목록에 설치한다.
bool_t CModel::Install_AuthoredAnimations(const vector<MODEL_ANIMATION_DATA>& input, string& status)
{
	try
	{
		// 판단 1. 애니메이션 골격과 저작 클립을 함께 검증한 뒤 목록을 교체한다. 잘못된 본·이름·키가 하나라도 있으면 기존 재생 목록이 부분적으로 바뀌지 않는다.
		if (MODEL::ANIM != m_eType || !m_iSkeletonHash || m_Bones.empty() || input.size() > 32u)
		{
			throw runtime_error("Authored clips need an admitted animated skeleton");
		}

		auto staged = m_Animations;
		auto names = m_AuthoredAnimationNames;
		set<string> incoming;
		size_t totalKeys = 0u;

		for (auto animation : input)
		{
			if (!animation.name.starts_with("authored.") || animation.name.size() >= 128u ||
				!std::all_of(
					animation.name.begin(),
					animation.name.end(),
					[](unsigned char c)
					{
						return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
							   c == '_' || c == '-';
					}) ||
				!incoming.insert(animation.name).second || animation.skeletonHash != m_iSkeletonHash ||
				!std::isfinite(animation.durationTicks) || animation.durationTicks <= 0.f ||
				animation.durationTicks > 1800.f || animation.ticksPerSecond != CAnimation::COOKED_TICK_RATE ||
				animation.channels.size() != m_Bones.size())
			{
				throw runtime_error("Invalid authored clip identity, skeleton or duration");
			}

			set<int32_t> bones;

			for (auto& channel : animation.channels)
			{
				// 판단 2. 채널이 가리키는 본이 이 골격에 있어야 새 클립을 평가할 수 있다. 어느 채널이라도 잘못되면 임시 목록만 버리고 기존 클립을 유지한다.
				if (channel.resolvedBoneIndex < 0 ||
					channel.resolvedBoneIndex >= static_cast<int32_t>(m_Bones.size()) ||
					!bones.insert(channel.resolvedBoneIndex).second || channel.positionKeys.empty() ||
					channel.rotationKeys.empty() || channel.scaleKeys.empty())
				{
					throw runtime_error("Invalid authored bone channels");
				}

				const auto validateTimes = [&](const auto& keys)
				{
					float previous = -1.f;

					if (keys.size() > 8192u)
					{
						throw runtime_error("Authored key count exceeds limit");
					}

					totalKeys += keys.size();

					if (totalKeys > 6000000u)
					{
						throw runtime_error("Authored clip key budget exceeded");
					}

					for (const auto& key : keys)
					{
						if (!std::isfinite(key.timeTicks) || key.timeTicks < 0.f || key.timeTicks <= previous ||
							key.timeTicks > animation.durationTicks + .001f)
						{
							throw runtime_error("Invalid authored key time");
						}

						previous = key.timeTicks;
					}
				};

				validateTimes(channel.positionKeys);
				validateTimes(channel.scaleKeys);
				validateTimes(channel.rotationKeys);

				for (const auto& key : channel.positionKeys)
				{
					if (!std::isfinite(key.value.x) || !std::isfinite(key.value.y) || !std::isfinite(key.value.z))
					{
						throw runtime_error("Nonfinite authored translation");
					}
				}

				for (const auto& key : channel.scaleKeys)
				{
					if (!std::isfinite(key.value.x) || !std::isfinite(key.value.y) || !std::isfinite(key.value.z) ||
						std::abs(key.value.x) <= .000001f || std::abs(key.value.y) <= .000001f ||
						std::abs(key.value.z) <= .000001f)
					{
						throw runtime_error("Invalid authored scale");
					}
				}

				for (auto& key : channel.rotationKeys)
				{
					auto q = XMLoadFloat4(&key.value);
					const auto length = XMVectorGetX(XMVector4LengthSq(q));

					if (!std::isfinite(length) || length <= .000001f)
					{
						throw runtime_error("Invalid authored quaternion");
					}

					XMStoreFloat4(&key.value, XMQuaternionNormalize(q));
				}
			}

			const auto existing = std::find_if(
				staged.begin(),
				staged.end(),
				[&](const auto& clip)
				{
					return clip && clip->Compare_Name(animation.name.c_str());
				});

			if (existing != staged.end() && !names.contains(animation.name))
			{
				throw runtime_error("Authored animation cannot replace a native clip");
			}

			auto compiled = CAnimation::Create(animation, m_Bones);

			if (!compiled)
			{
				throw runtime_error("Authored animation channel creation failed");
			}

			if (existing == staged.end())
			{
				staged.push_back(std::move(compiled));
			}
			else
			{
				*existing = std::move(compiled);
			}

			names.insert(animation.name);
		}

		m_Animations.swap(staged);
		m_AuthoredAnimationNames.swap(names);
		m_bAnimationEnvelopeAttempted = false;
		m_iNumAnimations = static_cast<uint32_t>(m_Animations.size());
		status = "Authored animation channels installed";
		return true;
	}
	catch (const exception& error)
	{
		status = error.what();
		return false;
	}
}

// 대표 호출 위치 · Model_Animation.cpp의 CModel::Start_Animation
// 현재 클립의 경과 초를 본별 포즈에 적용한다. 루트 이동 보정과 전환 보간을 반영한 뒤 누적 행렬을 갱신한다.
bool_t CModel::Play_Animation(f32_t fTimeDelta)
{
	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Animation.Play");
	// 판단 1. 현재 클립의 경과 초를 본별 포즈에 적용한다. 루트 이동 보정과 전환 보간을 반영한 뒤 누적 행렬을 갱신한다.
	if (m_bExplicitAnimationPose && m_isAnimPaused)
	{
		return false;
	}

	if (m_Animations.empty() || m_iCurrentAnimIndex >= m_Animations.size())
	{
		return false;
	}

	// Engine::CProfilerModelAnimationScope modelAnimationScope(CGameInstance::Get().Get_Profiler(), this);
	// 기본 배율에서는 외부 local-pose 편집을 유지한다. 배율을 적용한 pose만 다음 채널·blend 계산 전에 복원한다.
	if (m_fRootMotionVerticalScale != 1.f && m_iRootMotionBoneIndex >= 0 &&
		static_cast<size_t>(m_iRootMotionBoneIndex) < m_Bones.size() && m_Bones[m_iRootMotionBoneIndex])
	{
		float4x4_t local{};

		XMStoreFloat4x4(&local, m_Bones[m_iRootMotionBoneIndex]->Get_TransformationMatrix());
		Restore_UnscaledRootVertical(local);
		m_Bones[m_iRootMotionBoneIndex]->Update_TransformationMatrix(XMLoadFloat4x4(&local));
	}

	bool_t isFinished = {false};
	/* 내가 로드한 애니메이션 중,
    현재 취해야하는 애니메이션의 포즈뼈들의 m_TransformationMatrix를 갱신해준다. */
	/* 일시정지 중에는 재생 위치를 전진시키지 않되, 뼈 행렬은 그대로 다시 계산해
    현재 프레임의 포즈를 유지한다. */
	isFinished = m_Animations[m_iCurrentAnimIndex]->Update_TransformationMatrix(
		m_isAnimPaused ? 0.f : fTimeDelta,
		m_Bones,
		m_isAnimLoop);

	Update_AnimBlend(m_isAnimPaused ? 0.f : fTimeDelta);

	if (m_iRootMotionBoneIndex >= 0 && static_cast<size_t>(m_iRootMotionBoneIndex) < m_Bones.size())
	{
		const shared_ptr<CBone>& pRoot = m_Bones[m_iRootMotionBoneIndex];

		if (nullptr != pRoot)
		{
			float4x4_t local{};

			XMStoreFloat4x4(&local, pRoot->Get_TransformationMatrix());
			m_vRootMotionUnscaledTranslation = {local._41, local._42, local._43};
			Apply_RootMotionTranslation(local);
			pRoot->Update_TransformationMatrix(XMLoadFloat4x4(&local));
		}
	}

	/* 뼈들 자체 행렬은 갱신이 됐지만, 최종행렬은 아직 미완성(m_Transformation * Parent`s CombinedTransfor4mationMatrix). */
	Refresh_BoneCombinedMatrices();

	return isFinished;
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Initialize
// 이 모델의 애니메이션 시각 샘플 재사용 선택을 전달해 포즈 계산에서 이미 준비된 표본을 사용할지 결정한다.
void CModel::Enable_AnimationSampleReuse()
{
	for (const auto& animation : m_Animations)
	{
		if (animation)
		{
			animation->Enable_SampleReuse();
		}
	}
}

// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Render
// 메시의 본 팔레트를 현재 포즈에서 준비해 스키닝 셰이더에 바인딩한다. 포즈 revision으로 이전 계산 결과 사용 여부를 정한다.
HRESULT CModel::Bind_BoneMatrices(shared_ptr<class CShader> pShader, const char_t* pConstantName, uint32_t iMeshIndex)
{
	if (nullptr == pShader || iMeshIndex >= m_Meshes.size() || !m_Meshes[iMeshIndex])
	{
		return E_INVALIDARG;
	}

	const CMesh& mesh = *m_Meshes[iMeshIndex];

	// 판단 1. WModel은 전체 골격 palette를 공유하고 Assimp mesh는 slot 1..N의 자체 본 부분집합·inverse-bind를 유지한다.
	const size_t paletteIndex = mesh.m_bUsesSkeletonPalette ? 0u : iMeshIndex + 1u;

	if (m_SkinPalettes.size() <= paletteIndex)
	{
		m_SkinPalettes.resize(paletteIndex + 1u);
	}

	SKIN_PALETTE& palette = m_SkinPalettes[paletteIndex];

	if (palette.iPoseRevision != m_iBonePoseRevision)
	{
		// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Animation.SkinPalette.Build");
		palette.Matrices.resize(mesh.m_iNumBones);
		mesh.Build_SkinPalette(m_Bones, palette.Matrices.data());
		palette.iPoseRevision = m_iBonePoseRevision;
	}

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Animation.SkinPalette.Bind");
	return pShader->Bind_Matrices(pConstantName, palette.Matrices.data(), mesh.m_iNumBones);
}

// 호출 위치 · SkeletalAfterimage.cpp의 CSkeletalAfterimage::Capture_Sample
// iMeshIndex의 본 매핑으로 스키닝 팔레트를 임시 배열에 구성한다. 모든 행렬을 검증한 뒤 outMatrices로 넘겨 프레임 뒤에도 독립적으로 사용할 수 있게 한다.
bool_t CModel::Capture_BoneMatrices(const uint32_t iMeshIndex, vector<float4x4_t>& outMatrices) const
{
	// 판단 1. iMeshIndex의 본 매핑으로 스키닝 팔레트를 임시 배열에 구성한다. 모든 행렬을 검증한 뒤 outMatrices로 넘겨 프레임 뒤에도 독립적으로 사용할 수 있게 한다.
	if (!Is_Skinned() || iMeshIndex >= m_Meshes.size() || !m_Meshes[iMeshIndex])
	{
		return false;
	}

	const CMesh& mesh = *m_Meshes[iMeshIndex];

	if (mesh.m_iNumBones == 0u || mesh.m_iNumBones > 512u)
	{
		return false;
	}

	vector<float4x4_t> staged(mesh.m_iNumBones);
	mesh.Build_SkinPalette(m_Bones, staged.data());

	if (!std::all_of(staged.begin(), staged.end(), Is_FiniteMatrix))
	{
		return false;
	}

	outMatrices = std::move(staged);

	return true;
}
NS_END
