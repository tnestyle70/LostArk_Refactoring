#include "Effect_Playback_Internal.h"
#include "Effect_Transform.h"

// 요소의 위치와 색을 평가하고 부착 방식에 맞게 소유자 행렬을 합성한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 호출 위치 · CEffectPlayback::Evaluate_ElementWorld
// 원본의 시각과 좌표 변환을 트랙 평가기에 맡긴다.
float4x4_t CEffectPlayback::Sample_SourceTransformTrack(
	const EFFECT_SOURCE_TRANSFORM_TRACK& Track, const f32_t fSampleTimeSeconds)
{
	float4x4_t Result;

	XMStoreFloat4x4(&Result, CEffect_Transform::Evaluate_Track(Track, fSampleTimeSeconds));

	return Result;
}
// 설치한 이펙트 문서와 발생별 루트 확보 상태를 확인해 요소의 월드 변환을 평가할 수 있는지 판정한다.
bool_t CEffectPlayback::Can_EvaluateElementWorld(const EFFECT_ELEMENT_DESC& Element) const
{
	const EFFECT_DOCUMENT_DESC& Document = Get_StagedDocument();
	const auto MasterIndex = m_TransformMasterIndices.find(Element.strElementId);

	// 판단 1. MasterIndex가 m_TransformMasterIndices의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (MasterIndex != m_TransformMasterIndices.end())
	{
		// 판단 1-1. MasterIndex->second를 Document.Elements의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (MasterIndex->second >= Document.Elements.size())
		{
			return false;
		}

		return Can_EvaluateElementWorld(Document.Elements[MasterIndex->second]);
	}

	const EFFECT_ACTION_CUE_ATTACHMENT_DESC& Attachment = Element.ActionCueAttachment;

	if (!Attachment.bEnabled)
	{
		return true;
	}

	if (Attachment.bFollow)
	{
		return m_SourceAnchorWorlds.contains(Attachment.strRuntimeAnchorSlotId);
	}

	const auto Iterator = m_States.find(Element.strElementId);

	return Iterator != m_States.end() && Iterator->second.bActionRootCaptured;
}

// 호출 위치 · CEffectPlayback::Step
float4x4_t CEffectPlayback::Evaluate_ElementWorld(
	const EFFECT_ELEMENT_DESC& Element, const f32_t fSampleTimeSeconds, const float4x4_t& RootWorld) const
{
	const EFFECT_DOCUMENT_DESC& Document = Get_StagedDocument();
	const auto MasterIndex = m_TransformMasterIndices.find(Element.strElementId);

	// 판단 1. MasterIndex->second를 Document.Elements의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (MasterIndex != m_TransformMasterIndices.end() && MasterIndex->second < Document.Elements.size())
	{
		return Evaluate_ElementWorld(Document.Elements[MasterIndex->second], fSampleTimeSeconds, RootWorld);
	}

	const EFFECT_DETAIL_DESC& Detail = Element.Detail;
	const f32_t fLocalTime = (std::max)(0.f, fSampleTimeSeconds - Detail.Timing.fStartDelaySeconds);
	const bool_t bHasExplicitMotionDuration = Detail.Timing.fTransformMotionDurationSeconds > 0.f;
	const f32_t fMotionDuration =
		bHasExplicitMotionDuration ? Detail.Timing.fTransformMotionDurationSeconds : Detail.Timing.fLifeTimeSeconds;

	/* Before Motion/Hold existed, Life normalized authored lerps but never
	   clamped velocity or Revolution accumulation.  Only an explicit Motion
	   Duration opts an Element into the new frozen-root contract. */
	const f32_t fMotionTime = bHasExplicitMotionDuration ? (std::min)(fLocalTime, fMotionDuration) : fLocalTime;
	const f32_t T = Clamp01(fMotionTime / fMotionDuration);
	const EFFECT_LINEAR_LERP_DESC& Lerp = Detail.LinearLerp;

	float3_t Position =
		Lerp.bPosition ? Lerp3(Detail.Transform.vPosition, Lerp.vEndPosition, T) : Detail.Transform.vPosition;
	const float3_t StartVelocity = Detail.Transform.vVelocityPerSecond;
	const float3_t EndVelocity = Lerp.bVelocity ? Lerp.vEndVelocityPerSecond : StartVelocity;
	Position = Add3(Position, Integrate_EffectLinearRate(StartVelocity, EndVelocity, fMotionTime, fMotionDuration));

	const float3_t Rotation = Lerp.bRotation ? Lerp3(Detail.Transform.vRotationDegrees, Lerp.vEndRotationDegrees, T)
											 : Detail.Transform.vRotationDegrees;

	//Revolution은 각도가 아닌 degree/second다. 끝 속도에 전체 시간을 곱하지 않는다.
	const float3_t Revolution = Integrate_EffectLinearRate(
		Detail.Transform.vRevolutionDegreesPerSecond,
		Lerp.bRevolution ? Lerp.vEndRevolutionDegreesPerSecond : Detail.Transform.vRevolutionDegreesPerSecond,
		fMotionTime,
		fMotionDuration);
	const float3_t Scale = Lerp.bScale ? Lerp3(Detail.Transform.vScale, Lerp.vEndScale, T) : Detail.Transform.vScale;

	matrix_t Local = XMMatrixScaling(Scale.x, Scale.y, Scale.z) *
					 XMMatrixRotationRollPitchYaw(
						 XMConvertToRadians(Rotation.x + Revolution.x),
						 XMConvertToRadians(Rotation.y + Revolution.y),
						 XMConvertToRadians(Rotation.z + Revolution.z)) *
					 XMMatrixTranslation(Position.x, Position.y, Position.z);

	if (Element.SourceTransformTrack)
	{
		const auto SourceWorld = Sample_SourceTransformTrack(*Element.SourceTransformTrack, fSampleTimeSeconds);
		Local = Local * XMLoadFloat4x4(&SourceWorld);
	}

	matrix_t Parent = XMLoadFloat4x4(&RootWorld);
	const EFFECT_ACTION_CUE_ATTACHMENT_DESC& Attachment = Element.ActionCueAttachment;

	if (Attachment.bEnabled)
	{
		if (Attachment.bFollow)
		{
			const auto Iterator = m_SourceAnchorWorlds.find(Attachment.strRuntimeAnchorSlotId);

			// 판단 2. Iterator가 m_SourceAnchorWorlds의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (Iterator != m_SourceAnchorWorlds.end())
			{
				Parent = XMLoadFloat4x4(&Iterator->second);
			}
		}
		else
		{
			const auto Iterator = m_States.find(Element.strElementId);

			if (Iterator != m_States.end() && Iterator->second.bActionRootCaptured)
			{
				Parent = XMLoadFloat4x4(&Iterator->second.ActionRootWorld);
			}
		}
	}

	if (Is_ParticleSimulationElement(Element, Is_SourceVisualProgramElementAdmitted(Element)))
	{
		const EFFECT_PARTICLE_SYSTEM_DESC& ParticleSystem = Get_StagedDocument().ParticleSystem;
		Parent = XMMatrixScaling(
					 ParticleSystem.fUniformScaleMultiplier,
					 ParticleSystem.fUniformScaleMultiplier,
					 ParticleSystem.fUniformScaleMultiplier) *
				 XMMatrixRotationY(XMConvertToRadians(ParticleSystem.fYawOffsetDegrees)) * Parent;
	}

	matrix_t SnapshotRootSourceBasis = XMMatrixIdentity();

	if (Attachment.bEnabled && !Attachment.bFollow)
	{
		SnapshotRootSourceBasis = XMMatrixRotationY(XMConvertToRadians(Attachment.fSnapshotRootSourceBasisYawDegrees));
	}

	float4x4_t Result{};
	matrix_t World = Local * SnapshotRootSourceBasis * Parent;

	if (Element.eKind == EFFECT_ELEMENT_KIND::MESH && !Detail.Mesh.bInheritParentRotation)
	{
		// bApplyLocalRotation=false changes the basis, not the attached position.
		const vector_t PositionWorld = World.r[3];
		const matrix_t ParentScale = XMMatrixScaling(
			XMVectorGetX(XMVector3Length(Parent.r[0])),
			XMVectorGetX(XMVector3Length(Parent.r[1])),
			XMVectorGetX(XMVector3Length(Parent.r[2])));

		World = Local * SnapshotRootSourceBasis * ParentScale;
		World.r[3] = PositionWorld;
	}

	XMStoreFloat4x4(&Result, World);

	return Result;
}

// ParticleSystem.fDirectionYawDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
float3_t CEffectPlayback::Apply_ParticleEmissionModifier(const float3_t& Velocity) const
{
	const EFFECT_PARTICLE_SYSTEM_DESC& ParticleSystem = Get_StagedDocument().ParticleSystem;
	const vector_t Rotated = XMVector3TransformNormal(
		XMLoadFloat3(&Velocity),
		XMMatrixRotationY(XMConvertToRadians(ParticleSystem.fDirectionYawDegrees)));
	float3_t Result{};

	XMStoreFloat3(&Result, XMVectorScale(Rotated, ParticleSystem.fInitialSpeedMultiplier));

	return Result;
}

// 호출 위치 · CEffectPlayback::Sample_Trail
// Color에 vColorOffset, vColorMultiply 값을 모아 결과로 반환한다.
Client::EFFECT_COLOR_DESC CEffectPlayback::Evaluate_Color(
	const EFFECT_ELEMENT_DESC& Element, const f32_t fNormalizedLife) const
{
	EFFECT_COLOR_DESC Color = Element.Detail.Color;
	const EFFECT_LINEAR_LERP_DESC& Lerp = Element.Detail.LinearLerp;

	if (Lerp.bColorOffset)
	{
		Color.vColorOffset = Lerp4(Color.vColorOffset, Lerp.vEndColorOffset, fNormalizedLife);
	}

	if (Lerp.bColorMultiply)
	{
		Color.vColorMultiply = Lerp4(Color.vColorMultiply, Lerp.vEndColorMultiply, fNormalizedLife);
	}

	if (Lerp.bEmissiveIntensity)
	{
		Color.fEmissiveIntensity += (Lerp.fEndEmissiveIntensity - Color.fEmissiveIntensity) * fNormalizedLife;
	}

	// 판단 1. 색 보간 뒤에도 원본 트랙이 지정한 알파 배율이 남을 수 있다. 단일 배율과 이어지는 배율 요인을 적용해 재생 시각의 최종 색을 얻는다.
	if (Element.SourceTransformTrack && Element.SourceTransformTrack->AlphaScale)
	{
		Color.vColorMultiply.w *= CEffectDistribution::Evaluate(
									  *Element.SourceTransformTrack->AlphaScale,
									  m_fSampleTimeSeconds + Element.SourceTransformTrack->fSourceTimeOriginSeconds,
									  0.f)
									  .x;
	}

	if (Element.SourceTransformTrack)
	{
		for (const auto& Factor : Element.SourceTransformTrack->AlphaScaleFactors)
		{
			Color.vColorMultiply.w *= CEffectDistribution::Evaluate(
										  Factor,
										  m_fSampleTimeSeconds + Element.SourceTransformTrack->fSourceTimeOriginSeconds,
										  0.f)
										  .x;
		}
	}

	return Color;
}

NS_END
