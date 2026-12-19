#pragma once

#include "EffectMaterialData.h"
#include "Client_StdDefines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Validate_Events에서 지역 선언에 쓰고, Loading_EffectCatalog.cpp의 EffectCatalogSource::Is_Identity에서 매개변수로 받는다.
struct EFFECT_TRANSFORM_DESC final
{
	float3_t vPosition = {0.f, 0.f, 0.f};
	float3_t vRotationDegrees = {0.f, 0.f, 0.f};
	float3_t vRevolutionDegreesPerSecond = {0.f, 0.f, 0.f};
	float3_t vScale = {1.f, 1.f, 1.f};
	float3_t vVelocityPerSecond = {0.f, 0.f, 0.f};
};

//속도/각속도의 선형 보간을 적분해 m 또는 degree 변위를 얻는다.
//호출자가 Motion Duration에 맞춰 시간을 고정하며, legacy tail은 끝 속도를 유지한다.
// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Evaluate_ElementWorld
inline float3_t Integrate_EffectLinearRate(
	const float3_t& StartRate, const float3_t& EndRate, const f32_t fTimeSeconds, const f32_t fDurationSeconds)
{
	const f32_t fTime = (std::max)(0.f, fTimeSeconds);
	const f32_t fRampTime = (std::min)(fTime, fDurationSeconds);
	const f32_t fEndRateWeight =
		fDurationSeconds > 0.f ? 0.5f * fRampTime * (fRampTime / fDurationSeconds) + (fTime - fRampTime) : fTime;
	return {
		StartRate.x * fTime + (EndRate.x - StartRate.x) * fEndRateWeight,
		StartRate.y * fTime + (EndRate.y - StartRate.y) * fEndRateWeight,
		StartRate.z * fTime + (EndRate.z - StartRate.z) * fEndRateWeight};
}

// Effect_Playback.cpp의 CEffectPlayback::Evaluate_Color에서 지역 선언에 쓰고, Effect_DocumentRenderer_MaterialBinding.cpp의 CEffectDocumentRenderer::Bind_Common에서 매개변수로 받는다.
struct EFFECT_COLOR_DESC final
{
	float4_t vColorOffset = {0.f, 0.f, 0.f, 0.f};
	float4_t vColorMultiply = {1.f, 1.f, 1.f, 1.f};
	f32_t fColorClip = 0.f;
	f32_t fEmissiveIntensity = 1.f;
	f32_t fDistortionIntensity = 0.f;
	bool_t bDistortionOnBaseMaterial = false;
	f32_t fRadialTime = 0.f;
	f32_t fRadialIntensity = 0.f;
};

// Effect_Tool_Detail.cpp의 CEffect_Tool::Render_UVKeyframes에서 지역 선언에 쓰는 형식이다.
struct EFFECT_UV_DESC final
{
	float2_t vStart = {0.f, 0.f};
	float2_t vSpeed = {0.f, 0.f};
	bool_t bWave = false;
	float2_t vWaveAmplitude = {0.f, 0.f};
	f32_t fWaveFrequency = 1.f;
	bool_t bSequence = false;
	bool_t bLoop = false;
	f32_t fSequenceTerm = 0.1f;
	int32_t iTileColumns = 1;
	int32_t iTileRows = 1;
	int32_t iTileIndex = 0;
};

// Effect_Playback.cpp의 CEffectPlayback::Calculate_ElementEndSeconds에서 지역 선언에 쓰고, Matches_TrailTiming에서 매개변수로 받는다.
struct EFFECT_TIMING_DESC final
{
	f32_t fStartDelaySeconds = 0.f;
	f32_t fLifeTimeSeconds = 1.f;
	/* Optional root-transform hold clock. Zero preserves the legacy contract:
	   Life normalizes authored lerps/visibility while velocity and Revolution
	   keep accumulating with local time. A positive value freezes the Element
	   root transform at that time while the Life clock continues. */
	f32_t fTransformMotionDurationSeconds = 0.f;
	f32_t fAfterImageSeconds = 0.f;
	f32_t fDissolveStartNormalized = 1.f;
};

enum class EFFECT_LINEAR_REVEAL_AXIS : uint8_t
{
	U,
	V,
	END
};

/* World marks are opaque-world overlays that must be composed before ordinary
   translucent Effect rows.  NORMAL remains the omission/default identity for
   every document written before this contract existed. */
enum class EFFECT_COMPOSITION_LAYER : uint8_t
{
	NORMAL,
	WORLD_MARK,
	SCENE_BACKDROP,
	END
};

/* Direct-authored generic sprite coverage. Geometry stays fully sized and
   stationary; only the raw carrier UV coverage advances, with an HDR band at
   the moving boundary. V + invert maps DirectX texture bottom to progress 0. */
// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_LinearReveal에서 매개변수로 받는다.
struct EFFECT_LINEAR_REVEAL_DESC final
{
	// 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
	// vEdgeColor.x, vEdgeColor.y, vEdgeColor.z 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
	bool_t Is_Default() const
	{
		return !bEnabled && eAxis == EFFECT_LINEAR_REVEAL_AXIS::V && bInvert && fStartSeconds == 0.f &&
			   fDurationSeconds == 0.55f && fEdgeWidth == 0.045f && fSoftness == 0.03f && vEdgeColor.x == 1.f &&
			   vEdgeColor.y == 1.f && vEdgeColor.z == 1.f && vEdgeColor.w == 1.f && fEdgeEmissive == 7.f;
	}
	bool_t bEnabled = false;
	EFFECT_LINEAR_REVEAL_AXIS eAxis = EFFECT_LINEAR_REVEAL_AXIS::V;
	bool_t bInvert = true;
	f32_t fStartSeconds = 0.f;
	f32_t fDurationSeconds = 0.55f;
	f32_t fEdgeWidth = 0.045f;
	f32_t fSoftness = 0.03f;
	float4_t vEdgeColor = {1.f, 1.f, 1.f, 1.f};
	f32_t fEdgeEmissive = 7.f;
};

enum class EFFECT_RING_FILL_DIRECTION : uint8_t
{
	INNER_TO_OUTER,
	OUTER_TO_INNER,
	END
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_MeshRingFill에서 매개변수로 받는다.
struct EFFECT_MESH_RING_FILL_DESC final
{
	// 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
	// 링 채우기 활성 여부·진행률·방향 등이 기본 설정인지 검사한다.
	bool_t Is_Default() const
	{
		return !bEnabled && fProgress == 1.f && eDirection == EFFECT_RING_FILL_DIRECTION::INNER_TO_OUTER &&
			   fFeather == 0.05f && !bInvert;
	}
	bool_t bEnabled = false;
	f32_t fProgress = 1.f;
	EFFECT_RING_FILL_DIRECTION eDirection = EFFECT_RING_FILL_DIRECTION::INNER_TO_OUTER;
	f32_t fFeather = 0.05f;
	/* Corrects carrier models whose raw radial V axis is authored backwards.
	   This is applied before the conceptual fill direction. */
	bool_t bInvert = false;
};

// Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_SourceMaterialSlots에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SOURCE_MATERIAL_SLOT_DESC final
{
	// Stable source material slot retained by CModel, never a mesh vector index.
	uint32_t iSourceMaterialIndex = 0u;
	EFFECT_MATERIAL_DESC Material;
};

NS_END
