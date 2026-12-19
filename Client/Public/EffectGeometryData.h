#pragma once

#include "EffectElementTransformData.h"
#include "Client_StdDefines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// EFFECT_DETAIL_DESC가 Mesh 멤버로 함께 보관하는 상태다. bUseModelMaterial, bInheritParentRotation 값은 이 멤버에 속한다.
struct EFFECT_MESH_DETAIL_DESC final
{
	bool_t bUseModelMaterial = true;
	// Source static actors can keep their authored rotation in world axes.
	bool_t bInheritParentRotation = true;
	/* Geometry import scale applied by CModel exactly once before particle
	   StartSize/Element Transform. Track A WModel carriers use 0.01. */
	f32_t fModelPreScale = 1.f;
	// UE source order: roll(X), pitch(Y), yaw(Z), in degrees.
	float3_t vSourceTypeDataRotationDegrees = {0.f, 0.f, 0.f};
	EFFECT_MESH_RING_FILL_DESC RingFill;
	// When present, these exact source slots own all mesh material execution.
	vector<EFFECT_SOURCE_MATERIAL_SLOT_DESC> SourceMaterialSlots;
};

/* PROJECT_AUTHORED coverage in Effect-origin XZ units. ParticleSystem scale/yaw
   and Frame.RootWorld place this circle; individual particle size does not. */
// Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_OwnerRadialMask의 매개변수 형식으로 쓰인다.
struct EFFECT_OWNER_RADIAL_MASK_DESC final
{
	// 호출 위치 · EFFECT_OWNER_RADIAL_MASK_DESC::Is_Valid
	// x, y, fRadius, fFeather 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
	bool_t Is_Default() const
	{
		return !bEnabled && vCenterXZ.x == 0.f && vCenterXZ.y == 0.f && fRadius == 1.f && fFeather == 0.05f;
	}

	// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
	// 이펙트 원점 기준 XZ 마스크의 중심·반경·경계 폭이 유한한지 확인한다. 반경은 0보다 크고 10000 이하, 경계 폭은 0부터 반경까지이며 비활성 마스크는 기본값이어야 한다.
	bool_t Is_Valid() const
	{
		return std::isfinite(vCenterXZ.x) && std::isfinite(vCenterXZ.y) && std::isfinite(fRadius) && fRadius > 0.f &&
			   fRadius <= 10000.f && std::isfinite(fFeather) && fFeather >= 0.f && fFeather <= fRadius &&
			   (bEnabled || Is_Default());
	}
	bool_t bEnabled = false;
	float2_t vCenterXZ = {0.f, 0.f};
	f32_t fRadius = 1.f;
	f32_t fFeather = 0.05f;
};

// EFFECT_DETAIL_DESC가 Sprite 멤버로 함께 보관하는 상태다. bBillboard, bFollowEmitterAxisRotation 값은 이 멤버에 속한다.
struct EFFECT_SPRITE_DETAIL_DESC final
{
	bool_t bBillboard = true;
	// Fixed source-axis sprites may rotate with the authored emitter basis.
	bool_t bFollowEmitterAxisRotation = false;
	// Authored native-sprite culling only; the source blend/depth contract stays intact.
	bool_t bTwoSided = false;
	f32_t fBillboardRollDegrees = 0.f;
	// Camera-facing billboards use roll; fixed source-axis sprites can also
	// opt into emitter Transform rotation with bFollowEmitterAxisRotation.
	f32_t fBillboardRollDegreesPerSecond = 0.f;
	EFFECT_LINEAR_REVEAL_DESC LinearReveal;
	EFFECT_OWNER_RADIAL_MASK_DESC OwnerRadialMask;
};

enum class EFFECT_DECAL_RECEIVER_MODE : uint8_t
{
	ALL_OPAQUE,
	UPWARD_SURFACES,
	END
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_DecalReceiver에서 매개변수로 받는다.
struct EFFECT_DECAL_DETAIL_DESC final
{
	// 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
	// eReceiverMode 값이 EFFECT_DECAL_RECEIVER_MODE::ALL_OPAQUE와 같은 경우 그리고 fNormalCutoff 값이 -1.f와 같은 경우 그리고 fEdgeFade 값이 0.f와 같은 경우 true를 반환한다.
	bool_t Is_ReceiverDefault() const
	{
		return eReceiverMode == EFFECT_DECAL_RECEIVER_MODE::ALL_OPAQUE && fNormalCutoff == -1.f && fEdgeFade == 0.f;
	}
	float2_t vSize = {1.f, 1.f};
	f32_t fDepth = 0.25f;
	EFFECT_DECAL_RECEIVER_MODE eReceiverMode = EFFECT_DECAL_RECEIVER_MODE::ALL_OPAQUE;
	/* -1 preserves the legacy all-opaque projector.  Upward receivers use a
	   normalized world-normal dot cutoff in [0, 1]. */
	f32_t fNormalCutoff = -1.f;
	/* Normalized distance from the projector volume boundary over which alpha
	   fades in.  Zero preserves the legacy hard projector edge. */
	f32_t fEdgeFade = 0.f;
};

// Effect_Playback.cpp의 CEffectPlayback::Evaluate_Color에서 지역 선언에 쓰는 형식이다.
struct EFFECT_LINEAR_LERP_DESC final
{
	bool_t bPosition = false;
	float3_t vEndPosition = {0.f, 0.f, 0.f};
	bool_t bRotation = false;
	float3_t vEndRotationDegrees = {0.f, 0.f, 0.f};
	bool_t bRevolution = false;
	float3_t vEndRevolutionDegreesPerSecond = {0.f, 0.f, 0.f};
	bool_t bScale = false;
	float3_t vEndScale = {1.f, 1.f, 1.f};
	bool_t bVelocity = false;
	float3_t vEndVelocityPerSecond = {0.f, 0.f, 0.f};
	bool_t bColorOffset = false;
	float4_t vEndColorOffset = {0.f, 0.f, 0.f, 0.f};
	bool_t bColorMultiply = false;
	float4_t vEndColorMultiply = {1.f, 1.f, 1.f, 1.f};
	bool_t bEmissiveIntensity = false;
	f32_t fEndEmissiveIntensity = 1.f;
	bool_t bRingFillProgress = false;
	f32_t fEndRingFillProgress = 1.f;
};

NS_END
