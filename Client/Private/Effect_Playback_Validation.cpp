#include "Effect_Playback_Internal.h"

// 문서에 연결된 궤적과 방출기, 입자 이벤트가 함께 실행 가능한지 확인한다.

NS_BEGIN(Client::EffectPlaybackDetail)

// 대표 호출 위치 · Matches_TrailTiming (fLeft에 Packet.fStartDelaySeconds 전달)
// fLeft, fRight에 NaN·무한대가 없는지 허용 범위와 함께 검사한다.
bool_t Nearly_EqualTrailValue(const double fLeft, const double fRight)
{
	return std::isfinite(fLeft) && std::isfinite(fRight) && std::abs(fLeft - fRight) <= 1.0e-5;
}

// 대표 호출 위치 · Validate_CascadeRibbonPacket (Packet에 Packet.Timing 전달)
// Packet.fDissolveStartNormalized, Target.fDissolveStartNormalized를 Nearly_EqualTrailValue에 넘긴다.
static bool_t Matches_TrailTiming(
	const Client::EFFECT_VISUAL_PROGRAM_TRAIL_TIMING& Packet, const Client::EFFECT_TIMING_DESC& Target)
{
	return Nearly_EqualTrailValue(Packet.fStartDelaySeconds, Target.fStartDelaySeconds) &&
		   Nearly_EqualTrailValue(Packet.fLifeTimeSeconds, Target.fLifeTimeSeconds) &&
		   Nearly_EqualTrailValue(Packet.fAfterImageSeconds, Target.fAfterImageSeconds) &&
		   Nearly_EqualTrailValue(Packet.fDissolveStartNormalized, Target.fDissolveStartNormalized);
}

static bool_t Matches_TrailVector(const array<double, 3u>& Left, const float3_t& Right)
{
	return Nearly_EqualTrailValue(Left[0u], Right.x) && Nearly_EqualTrailValue(Left[1u], Right.y) &&
		   Nearly_EqualTrailValue(Left[2u], Right.z);
}

static bool_t Matches_LightColor(const array<double, 4u>& Left, const float4_t& Right)
{
	return Nearly_EqualTrailValue(Left[0u], Right.x) && Nearly_EqualTrailValue(Left[1u], Right.y) &&
		   Nearly_EqualTrailValue(Left[2u], Right.z) && Nearly_EqualTrailValue(Left[3u], Right.w);
}

// 대표 호출 위치 · Validate_CascadeRibbonPacket (Packet에 Packet.Attachment 전달)
// bEnabled, bFollow, strSourceAnchorSlotId, strRuntimeAnchorSlotId 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
static bool_t Matches_TrailAttachment(
	const Client::EFFECT_VISUAL_PROGRAM_TRAIL_ATTACHMENT& Packet,
	const Client::EFFECT_ACTION_CUE_ATTACHMENT_DESC& Target)
{
	return Packet.bEnabled == Target.bEnabled && Packet.bFollow == Target.bFollow &&
		   Packet.strSourceAnchorSlotId == Target.strSourceAnchorSlotId &&
		   Packet.strRuntimeAnchorSlotId == Target.strRuntimeAnchorSlotId &&
		   Packet.strRuntimeBoneName == Target.strRuntimeBoneName &&
		   Nearly_EqualTrailValue(
			   Packet.fSnapshotRootSourceBasisYawDegrees,
			   Target.fSnapshotRootSourceBasisYawDegrees) &&
		   Matches_TrailVector(Packet.vPosition, Target.SocketLocalTransform.vPosition) &&
		   Matches_TrailVector(Packet.vRotationDegrees, Target.SocketLocalTransform.vRotationDegrees) &&
		   Matches_TrailVector(Packet.vScale, Target.SocketLocalTransform.vScale);
}

// 대표 호출 위치 · Validate_CascadeRibbonPacket (Packet에 Packet.Trail 전달)
// iMaxPoints, bFaceCamera 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool_t Matches_TrailGeometry(
	const Client::EFFECT_VISUAL_PROGRAM_TRAIL_GEOMETRY& Packet, const Client::EFFECT_TRAIL_DESC& Target)
{
	return Packet.iMaxPoints == Target.iMaxPoints &&
		   Nearly_EqualTrailValue(Packet.fPointLifeTimeSeconds, Target.fPointLifeTimeSeconds) &&
		   Nearly_EqualTrailValue(Packet.fSampleIntervalSeconds, Target.fSampleIntervalSeconds) &&
		   Nearly_EqualTrailValue(Packet.fMinimumDistance, Target.fMinimumDistance) &&
		   Nearly_EqualTrailValue(Packet.fStartWidth, Target.fStartWidth) &&
		   Nearly_EqualTrailValue(Packet.fEndWidth, Target.fEndWidth) && Packet.bFaceCamera == Target.bFaceCamera;
}

static bool_t Is_RibbonModule(const EFFECT_SOURCE_MODULE_DESC& Module)
{
	return SourceClass_Matches(Module, "particlemoduletypedataribbon");
}

static bool_t Is_DecalModule(const EFFECT_SOURCE_MODULE_DESC& Module)
{
	return SourceClass_Matches(Module, "particlemoduletypedatadecal");
}

// 대표 호출 위치 · CEffectPlayback::Sample_Trail
// Target.eKind, SourceRecipe.strRendererShape 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t Is_CascadeRibbonTarget(const Client::EFFECT_ELEMENT_DESC& Target)
{
	return Target.eKind == Client::EFFECT_ELEMENT_KIND::TRAIL && Target.SourceRecipe.bEnabled &&
		   Target.SourceRecipe.strRendererShape == "ribbon" &&
		   ranges::any_of(Target.SourceRecipe.Modules, Is_RibbonModule);
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedVisualProgramDocument
// 해당 검증에서 처리를 중단할 때 strOutError에 “CascadeRibbon supplemental target or immutable packet is invalid.”를 기록하고 해당 요청을 종료한다. strAdapterId 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool_t Validate_CascadeRibbonPacket(
	const Client::EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Supplemental,
	const Client::EFFECT_ELEMENT_DESC& Target,
	string& strOutError)
{
	// 판단 1. Supplemental.CascadeRibbonPacket가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!Supplemental.CascadeRibbonPacket.has_value() || Supplemental.AnimationTrailPacket.has_value() ||
		!Is_CascadeRibbonTarget(Target))
	{
		strOutError = "CascadeRibbon supplemental target or immutable packet is invalid.";
		return false;
	}

	const Client::EFFECT_VISUAL_PROGRAM_CASCADE_RIBBON_PACKET& Packet = *Supplemental.CascadeRibbonPacket;
	bool_t bTypeDataExact = false;

	for (const auto& Module : Target.SourceRecipe.Modules)
	{
		if (Is_RibbonModule(Module) && Module.strStableId == Packet.strTypeDataStableId &&
			Module.strClassName == Packet.strTypeDataClassName && Module.strObjectPath == Packet.strTypeDataObjectPath)
		{
			bTypeDataExact = true;
			break;
		}
	}

	// 판단 1-1. CascadeRibbon은 제한 재생·리본 렌더 형태와 원본 TypeData, 테셀레이션 거리와 단위를 보존해야 한다.
	// 실제 Trail의 시간·부착·기하가 달라지면 해당 투영을 거절한다.
	if (0u == Packet.iPacketVersion || Packet.strAdapterId != Supplemental.strAdapterId ||
		!Packet.bBoundedSemanticReplay || Packet.bNativeExecution || Packet.strRuntimeCarrier.empty() ||
		Packet.strTypeDataModuleSha256.empty() || Packet.strResolvedRendererShape != "ribbon" ||
		Packet.strSourceRecipeSha256.empty() || Packet.strModuleClosureSha256.empty() ||
		Packet.strPacketSha256.empty() || !bTypeDataExact ||
		Packet.iModuleCount != Target.SourceRecipe.Modules.size() ||
		Packet.iOperationalMaxPoints != Target.Detail.Trail.iMaxPoints ||
		!Nearly_EqualTrailValue(Packet.fTilingDistance, Target.Detail.Trail.fTilingDistanceWorldUnits) ||
		!Nearly_EqualTrailValue(
			Packet.fDistanceTessellationStepSize,
			Target.Detail.Trail.fDistanceTessellationStepWorldUnits) ||
		!Matches_TrailTiming(Packet.Timing, Target.Detail.Timing) ||
		!Matches_TrailAttachment(Packet.Attachment, Target.ActionCueAttachment) ||
		!Matches_TrailGeometry(Packet.Trail, Target.Detail.Trail))
	{
		strOutError = "CascadeRibbon immutable packet does not match its projected Trail target.";
		return false;
	}

	return true;
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedVisualProgramDocument
// 해당 검증에서 처리를 중단할 때 strOutError에 “AnimationTrail supplemental target or immutable packet is invalid.”를 기록하고 해당 요청을 종료한다. strAdapterId, strSourceEventId 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool_t Validate_AnimationTrailPacket(
	const Client::EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Supplemental,
	const Client::EFFECT_ELEMENT_DESC& Target,
	string& strOutError)
{
	const bool_t bNativeRecipe =
		Target.SourceRecipe.strRendererShape == "animationTrail" && Target.Material.SourceMaterial.bEnabled &&
		Target.Material.SourceMaterial.strRuntimeShaderProfileId.starts_with("effect.ue3.kouku-");

	// 판단 1. Supplemental.AnimationTrailPacket가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!Supplemental.AnimationTrailPacket.has_value() || Supplemental.CascadeRibbonPacket.has_value() ||
		Target.eKind != Client::EFFECT_ELEMENT_KIND::TRAIL || Target.SourceRecipe.bEnabled)
	{
		strOutError = "AnimationTrail supplemental target or immutable packet is invalid.";
		return false;
	}

	const Client::EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_PACKET& Packet = *Supplemental.AnimationTrailPacket;
	const bool_t bLegacyPacket =
		1u == Packet.iPacketVersion && Packet.strRuntimeCarrier == "EFFECT_TYPED_ANIMATION_TRAIL_V1";
	const bool_t bBakedEdgePacket =
		2u == Packet.iPacketVersion && Packet.strRuntimeCarrier == "EFFECT_TYPED_ANIMATION_TRAIL_BAKED_EDGE_V1" &&
		!Packet.strHistoryId.empty() && !Packet.strHistorySha256.empty() && Packet.fPlaybackClampSeconds > 0.0 &&
		Packet.strCoordinateBasis == "UE3_CM_X_Z_NEG_Y_TO_RUNTIME_METERS";

	// 판단 1-1. AnimationTrail은 구형 또는 baked-edge 패킷의 원본 notify·이벤트를 기준으로 한다.
	// native 권한과 재생기, 대상 Trail의 시간·부착·기하가 다르면 같은 궤적으로 사용할 수 없다.
	if ((!bLegacyPacket && !bBakedEdgePacket) || Packet.strAdapterId != Supplemental.strAdapterId ||
		!Packet.bBoundedSemanticReplay || Packet.bNativeExecution || Packet.strRuntimeCarrier.empty() ||
		Packet.strSourceNotifyType.empty() || Packet.strSourceEventId != Supplemental.strSourceEventId ||
		Packet.strSourceEventRecordSha256.empty() || Packet.strSourceAsset.empty() || Packet.strClip.empty() ||
		Packet.strTargetElementId != Target.strElementId ||
		Packet.strTargetElementId != Supplemental.TargetIdentity.strTargetElementId || Packet.strPacketSha256.empty() ||
		!Nearly_EqualTrailValue(Packet.fLocalTimeSeconds, Supplemental.fLocalTimeSeconds) ||
		!Nearly_EqualTrailValue(Packet.fGlobalTimeSeconds, Supplemental.fSourceTimelineSeconds) ||
		!Nearly_EqualTrailValue(Packet.fDurationSeconds, Supplemental.fDurationSeconds) ||
		(bNativeRecipe && (!bBakedEdgePacket || Packet.fPlaybackClampSeconds > Packet.fDurationSeconds + 1.e-5)) ||
		(bBakedEdgePacket && !bNativeRecipe &&
		 !Nearly_EqualTrailValue(Packet.fPlaybackClampSeconds, Packet.fDurationSeconds)) ||
		!Matches_TrailTiming(Packet.TargetTiming, Target.Detail.Timing) ||
		!Matches_TrailAttachment(Packet.Attachment, Target.ActionCueAttachment) ||
		!Matches_TrailGeometry(Packet.Trail, Target.Detail.Trail))
	{
		strOutError = "AnimationTrail immutable notify packet does not match its projected Trail target.";
		return false;
	}

	return true;
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedVisualProgramDocument
// 해당 검증에서 처리를 중단할 때 strOutError에 “Baked-edge Light target or immutable packet is invalid.”를 기록하고 해당 요청을 종료한다. strAdapterId, strSourceEventId 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool_t Validate_BakedEdgeLightPacket(
	const Client::EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Supplemental,
	const Client::EFFECT_ELEMENT_DESC& Target,
	string& strOutError)
{
	// 판단 1. Supplemental.BakedEdgeLightPacket가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!Supplemental.BakedEdgeLightPacket.has_value() || Supplemental.CascadeRibbonPacket.has_value() ||
		Supplemental.AnimationTrailPacket.has_value() || Target.eKind != Client::EFFECT_ELEMENT_KIND::LIGHT ||
		!Target.bVisible || Target.SourceRecipe.bEnabled)
	{
		strOutError = "Baked-edge Light target or immutable packet is invalid.";
		return false;
	}

	const Client::EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LIGHT_PACKET& Packet = *Supplemental.BakedEdgeLightPacket;
	const auto& Profile = Packet.TargetLight;

	// 판단 1-1. 라이트 패킷의 어댑터·제한 실행과 점광원 프로필을 대조한다.
	// 범위·세기·색·주변광·감쇠까지 투영 대상과 같아야 원본 라이트의 재생으로 인정한다.
	if (1u != Packet.iPacketVersion || Packet.strAdapterId != Supplemental.strAdapterId ||
		!Packet.bBoundedSemanticReplay || Packet.bNativeExecution ||
		Packet.strRuntimeCarrier != "EFFECT_TYPED_LIGHT_BAKED_EDGE_ATTACHMENT_V1" ||
		Packet.strSourceEventId != Supplemental.strSourceEventId || Packet.strSourceEventRecordSha256.empty() ||
		Packet.strTargetElementId != Target.strElementId ||
		Packet.strTargetElementId != Supplemental.TargetIdentity.strTargetElementId || Packet.strPacketSha256.empty() ||
		Packet.eLane != Client::EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LANE::FIRST_EDGE ||
		!Nearly_EqualTrailValue(Packet.fActiveStartSeconds, Supplemental.fLocalTimeSeconds) ||
		!Nearly_EqualTrailValue(Packet.fActiveDurationSeconds, Supplemental.fDurationSeconds) ||
		!Nearly_EqualTrailValue(Packet.fActiveEndSeconds, Packet.fActiveStartSeconds + Packet.fActiveDurationSeconds) ||
		!Nearly_EqualTrailValue(Packet.fActiveStartSeconds, Target.Detail.Timing.fStartDelaySeconds) ||
		!Nearly_EqualTrailValue(Packet.fActiveDurationSeconds, Target.Detail.Timing.fLifeTimeSeconds) ||
		!Profile.bEnabled || Profile.strProfileId != "light.point.reconstructed.v1" ||
		Profile.strStatus != "reconstructed_profile" || !Target.Detail.Light.bEnabled ||
		Target.Detail.Light.eProfile != Client::EFFECT_LIGHT_PROFILE::POINT_RECONSTRUCTED_V1 ||
		Target.Detail.Light.eStatus != Client::EFFECT_PRESENTATION_RUNTIME_STATUS::RECONSTRUCTED_PROFILE ||
		!Nearly_EqualTrailValue(Profile.fRange, Target.Detail.Light.fRange) ||
		!Nearly_EqualTrailValue(Profile.fIntensity, Target.Detail.Light.fIntensity) ||
		!Matches_LightColor(Profile.vColor, Target.Detail.Light.vColor) ||
		!Matches_LightColor(Profile.vAmbient, Target.Detail.Light.vAmbient) ||
		!Nearly_EqualTrailValue(Profile.fFalloffExponent, Target.Detail.Light.fFalloffExponent))
	{
		strOutError = "Baked-edge Light packet does not match its projected target.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · CEffectPlayback::Step
// eKind, eType, eSourceSpace 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Is_PortableAuthoredParticleCarrier(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Element.eKind == Client::EFFECT_ELEMENT_KIND::PARTICLE &&
		   Element.Renderer.eType == Client::EFFECT_RENDERER_TYPE::END &&
		   Element.Renderer.eSourceSpace == Client::EFFECT_SOURCE_SPACE::END && Element.SourceRecipe.bEnabled &&
		   (Element.SourceRecipe.strRendererShape == "mesh" || Element.SourceRecipe.strRendererShape == "sprite");
}

// 대표 호출 위치 · Is_SourceVisualDecalParticle
// eKind, eType, eSourceSpace 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
static bool_t Is_PortableAuthoredDecalCarrier(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Element.eKind == Client::EFFECT_ELEMENT_KIND::DECAL &&
		   Element.Renderer.eType == Client::EFFECT_RENDERER_TYPE::END &&
		   Element.Renderer.eSourceSpace == Client::EFFECT_SOURCE_SPACE::END && Element.SourceRecipe.bEnabled &&
		   Element.SourceRecipe.strRendererShape == "decal" &&
		   ranges::any_of(Element.SourceRecipe.Modules, Is_DecalModule);
}

// 대표 호출 위치 · CEffectPlayback::Step
// eKind 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Is_PortableAuthoredRibbonCarrier(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Element.eKind == Client::EFFECT_ELEMENT_KIND::TRAIL && Element.SourceRecipe.bEnabled &&
		   Element.SourceRecipe.strRendererShape == "ribbon" &&
		   Element.RuntimeCarrier.eKind == Client::EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1;
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules
// Element를 Is_PortableAuthoredParticleCarrier에 넘긴다.
bool_t Is_PortableAuthoredEmitterCarrier(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Is_PortableAuthoredParticleCarrier(Element) || Is_PortableAuthoredDecalCarrier(Element) ||
		   Is_PortableAuthoredRibbonCarrier(Element);
}

// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame (반환값을 bSourceVisualDecalParticle에 저장)
// SourceRecipe.strRendererShape 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t Is_SourceVisualDecalParticle(const Client::EFFECT_ELEMENT_DESC& Element, const bool_t bSourceVisualProgramActive)
{
	return (bSourceVisualProgramActive || Is_PortableAuthoredDecalCarrier(Element)) &&
		   Client::EFFECT_ELEMENT_KIND::DECAL == Element.eKind && Element.SourceRecipe.bEnabled &&
		   Element.SourceRecipe.strRendererShape == "decal" &&
		   ranges::any_of(Element.SourceRecipe.Modules, Is_DecalModule);
}

// 호출 위치 · Is_ParticleSimulationElement
// SourceRecipe.strRendererShape 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
static bool_t Is_SourceVisualMeshOrSpriteParticle(
	const Client::EFFECT_ELEMENT_DESC& Element, const bool_t bSourceVisualProgramActive)
{
	if (!bSourceVisualProgramActive || !Element.SourceRecipe.bEnabled)
	{
		return false;
	}

	return (Client::EFFECT_ELEMENT_KIND::MESH == Element.eKind && Element.SourceRecipe.strRendererShape == "mesh") ||
		   (Client::EFFECT_ELEMENT_KIND::SPRITE == Element.eKind && Element.SourceRecipe.strRendererShape == "sprite");
}

// 대표 호출 위치 · CEffectPlayback::Step
// 요소 종류와 원본 시각 프로그램의 승인 상태를 함께 검사해 CPU 파티클 시뮬레이션 대상으로 구분한다.
bool_t Is_ParticleSimulationElement(const Client::EFFECT_ELEMENT_DESC& Element, const bool_t bSourceVisualProgramActive)
{
	return Client::EFFECT_ELEMENT_KIND::PARTICLE == Element.eKind || Is_PortableAuthoredRibbonCarrier(Element) ||
		   Is_SourceVisualMeshOrSpriteParticle(Element, bSourceVisualProgramActive) ||
		   Is_SourceVisualDecalParticle(Element, bSourceVisualProgramActive);
}

// 대표 호출 위치 · CEffectPlayback::Step
// eKind, eType, eSourceSpace 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Is_ManualBurstOnlyParticle(const Client::EFFECT_ELEMENT_DESC& Element, const bool_t bSourceVisualElementActive)
{
	return Element.eKind == Client::EFFECT_ELEMENT_KIND::PARTICLE && !Element.SourceRecipe.bEnabled &&
		   !Element.SourcePresentation.bEnabled && Element.Renderer.eType == Client::EFFECT_RENDERER_TYPE::END &&
		   Element.Renderer.eSourceSpace == Client::EFFECT_SOURCE_SPACE::END && !bSourceVisualElementActive &&
		   Element.Detail.Particle.iBurstCount > 0u && Element.Detail.Particle.fSpawnRatePerSecond == 0.f;
}

// 대표 호출 위치 · CEffectPlayback::Step
// 수동 버스트의 출생 시각을 고정 시뮬레이션 스텝 번호로 환산하고 첫 유효 스텝보다 작지 않게 한다.
uint64_t Calculate_ManualBurstFirstSpawnStep(const f32_t fStartDelaySeconds)
{
	uint64_t iFirstStep = (std::max)(uint64_t{1u},
									 static_cast<uint64_t>(std::floor(
										 static_cast<f64_t>(fStartDelaySeconds) / FIXED_STEP_SECONDS_EXACT)));

	/* Step compares float sample times. A float 0.1 start belongs to step 6,
       even though converting that start to double and applying ceil gives 7. */
	if (static_cast<f32_t>(static_cast<f64_t>(iFirstStep) * FIXED_STEP_SECONDS_EXACT) < fStartDelaySeconds)
	{
		++iFirstStep;
	}

	return iFirstStep;
}

// 대표 호출 위치 · CEffectPlayback::Calculate_ElementEndSeconds
// 수동 파티클의 생성 스텝 시각에 최소 수명이 반영된 초 단위 지속 시간을 더해 종료 시각을 계산한다.
f32_t Calculate_ManualParticleEndSeconds(const uint64_t iSpawnSimulationStep, const f32_t fLifeTimeSeconds)
{
	/* Match Spawn_Particles' minimum lifetime and use the same float deadline
       for duration and fractional Seek eviction, including rounded-down ends. */
	return static_cast<f32_t>(
		static_cast<f64_t>(iSpawnSimulationStep) * FIXED_STEP_SECONDS_EXACT +
		static_cast<f64_t>((std::max)(0.001f, fLifeTimeSeconds)));
}

/* Detail.Particle.SourceScale.fCount applied to a particle count the source
   produced.  Only source-owned Elements consult it: an authored Element
   already owns iMaxParticles and iBurstCount outright, so scaling those
   again would apply the trim twice.  Rounds to nearest so a trim that lands
   above half still emits, and saturates rather than wrapping. */
// 대표 호출 위치 · CEffectPlayback::Spawn_Particles (iCount에 Desc.iMaxParticles 전달)
// 원본 요소의 개수 배율을 적용하고 uint32_t 범위에서 표현할 수 있는 생성 수로 제한한다.
uint32_t Scale_SourceCount(const Client::EFFECT_ELEMENT_DESC& Element, const uint32_t iCount)
{
	const f32_t fFactor = Element.Detail.Particle.SourceScale.fCount;

	if (!Element.SourceRecipe.bEnabled || 1.f == fFactor || 0u == iCount)
	{
		return iCount;
	}

	const f64_t fScaled = std::round(static_cast<f64_t>(iCount) * static_cast<f64_t>(fFactor));

	return static_cast<uint32_t>((std::min)((std::max)(fScaled, 0.0), static_cast<f64_t>(UINT32_MAX)));
}

// 호출 위치 · CEffectPlayback::Rebuild_Frame
// Element.Renderer.eType가 Client::EFFECT_RENDERER_TYPE::CASCADE_RIBBON인 분기에서는 true를 반환한다. Client::EFFECT_RENDERER_TYPE::SCREEN_POST 분기의 결과는 false다.
bool_t Is_GpuVisualOccurrence(const Client::EFFECT_ELEMENT_DESC& Element)
{
	switch (Element.Renderer.eType)
	{
	case Client::EFFECT_RENDERER_TYPE::STANDALONE_MESH:
	case Client::EFFECT_RENDERER_TYPE::MESH_PARTICLE:
	case Client::EFFECT_RENDERER_TYPE::LEGACY_STANDALONE_SPRITE:
	case Client::EFFECT_RENDERER_TYPE::SPRITE_PARTICLE:
	case Client::EFFECT_RENDERER_TYPE::DECAL_PARTICLE:
	case Client::EFFECT_RENDERER_TYPE::ANIM_TRAIL:
	case Client::EFFECT_RENDERER_TYPE::CASCADE_RIBBON:
		return true;
	case Client::EFFECT_RENDERER_TYPE::LIGHT_PARTICLE:
	case Client::EFFECT_RENDERER_TYPE::SCREEN_POST:
		return false;
	case Client::EFFECT_RENDERER_TYPE::END:
		/* Legacy authored/source-recipe documents up through format v13 do
           not carry the native-v14 renderer descriptor.  Their drawable
           Element kind remains the occurrence authority.  Native-v14 and
           reconstructed Artist documents are validated separately and carry
           a non-END typed renderer before reaching this compatibility path. */
		switch (Element.eKind)
		{
		case Client::EFFECT_ELEMENT_KIND::MESH:
		case Client::EFFECT_ELEMENT_KIND::SPRITE:
		case Client::EFFECT_ELEMENT_KIND::PARTICLE:
		case Client::EFFECT_ELEMENT_KIND::DECAL:
		case Client::EFFECT_ELEMENT_KIND::TRAIL:
			return true;
		case Client::EFFECT_ELEMENT_KIND::LIGHT:
		case Client::EFFECT_ELEMENT_KIND::SCREEN_POST:
		case Client::EFFECT_ELEMENT_KIND::END:
		default:
			return false;
		}
	default:
		return false;
	}
}

// 이름이 같아도 종류가 다르면 다른 이벤트다. 구분 문자를 포함한 전체 문자열을 키로 쓴다.
static string Make_RouteKey(string_view Type, string_view Name)
{
	string Result(Type);
	Result.push_back('\0');
	Result.append(Name);

	return Result;
}

// 탐색 중인 방출기로 이벤트가 되돌아오면 같은 프레임에 무한히 입자가 생성될 수 있다.
static bool_t Visit_EventRoute(
	const unordered_map<string, vector<string>>& Edges, unordered_map<string, uint8_t>& Visit, const string& Node)
{
	uint8_t& State = Visit[Node];

	if (State == 1u)
	{
		return false;
	}

	if (State == 2u)
	{
		return true;
	}

	State = 1u;

	const auto Iterator = Edges.find(Node);

	// 판단 1. Iterator가 Edges의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (Iterator != Edges.end())
	{
		for (const string& Target : Iterator->second)
		{
			if (!Visit_EventRoute(Edges, Visit, Target))
			{
				return false;
			}
		}
	}

	State = 2u;

	return true;
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedDocumentInternal
// iMaximumQueuedEvents 값이 MAX_SOURCE_EVENTS_PER_STEP 초과인 경우 false를 반환한다. false 값을 인자 bOutHasEvents에 기록한다.
bool_t Validate_PortableSourceEventRoutes(
	const Client::EFFECT_DOCUMENT_DESC& Document, bool_t& bOutHasEvents, string& strOutError)
{
	bOutHasEvents = false;
	unordered_map<string, std::vector<string>> Generators;
	unordered_map<string, std::vector<string>> Receivers;
	uint64_t iMaximumQueuedEvents = 0u;

	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (!Element.bVisible || !Client::Is_EffectElementAuthoringExecutionTarget(Element) ||
			!Is_PortableAuthoredEmitterCarrier(Element))
		{
			continue;
		}

		uint32_t iGeneratorCount = 0u;

		for (const Client::EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
		{
			if (!SourceModule_Enabled(Module))
			{
				continue;
			}

			if (SourceClass_Matches(Module, "particlemoduleeventgenerator"))
			{
				const string_view Type = SourceString(Module, "events[0].type");
				const string_view Name = SourceString(Module, "events[0].customname");

				if ((Type != "epet_spawn" && Type != "epet_death" && Type != "epet_collision") || Name.empty())
				{
					strOutError = "Portable source event generator route is invalid: " + Element.strElementId + ".";
					return false;
				}

				Generators[Make_RouteKey(Type, Name)].push_back(Element.strElementId);
				++iGeneratorCount;
				bOutHasEvents = true;
			}
			else if (SourceClass_Matches(Module, "particlemoduleeventreceiverspawn"))
			{
				const string_view Type = SourceString(Module, "eventgeneratortype");
				const string_view Name = SourceString(Module, "eventname");

				if ((Type != "epet_spawn" && Type != "epet_death" && Type != "epet_collision") || Name.empty())
				{
					strOutError = "Portable source event receiver route is invalid: " + Element.strElementId + ".";
					return false;
				}

				Receivers[Make_RouteKey(Type, Name)].push_back(Element.strElementId);
				bOutHasEvents = true;
			}
		}

		iMaximumQueuedEvents +=
			static_cast<uint64_t>(Element.Detail.Particle.iMaxParticles) * static_cast<uint64_t>(iGeneratorCount);
	}

	if (!bOutHasEvents)
	{
		strOutError.clear();
		return true;
	}

	if (iMaximumQueuedEvents > MAX_SOURCE_EVENTS_PER_STEP)
	{
		strOutError = "Portable source event queue has an unbounded per-step upper limit.";
		return false;
	}

	// An original Cascade generator may have no local listener. Its bounded event
	// is inert here; only connected routes participate in cycle validation.
	unordered_map<string, std::vector<string>> Edges;

	for (const auto& [Route, SourceElements] : Generators)
	{
		const auto Receiver = Receivers.find(Route);

		// 판단 1. Receivers의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (Receiver == Receivers.end())
		{
			continue;
		}

		const std::vector<string>& TargetElements = Receiver->second;

		for (const string& SourceElement : SourceElements)
		{
			auto& Targets = Edges[SourceElement];
			Targets.insert(Targets.end(), TargetElements.begin(), TargetElements.end());
		}
	}

	unordered_map<string, uint8_t> Visit;

	for (const auto& [Node, Targets] : Edges)
	{
		UNREFERENCED_PARAMETER(Targets);

		if (!Visit_EventRoute(Edges, Visit, Node))
		{
			strOutError = "Portable source event route graph contains a cycle.";
			return false;
		}
	}

	strOutError.clear();

	return true;
}

NS_END
