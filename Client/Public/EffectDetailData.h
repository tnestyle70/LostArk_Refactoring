#pragma once

#include "EffectElementTransformData.h"
#include "EffectGeometryData.h"
#include "EffectParticleData.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// Effect_VisualProgramCorpus.cpp의 Validate_SourceRuntimeTrailTarget에서 지역 선언에 쓰고, Effect_Playback.cpp의 Matches_TrailGeometry에서 매개변수로 받는다.
struct EFFECT_TRAIL_DESC final
{
	uint32_t iMaxPoints = 64u;
	f32_t fPointLifeTimeSeconds = 0.35f;
	f32_t fSampleIntervalSeconds = 1.f / 60.f;
	f32_t fMinimumDistance = 0.01f;
	f32_t fStartWidth = 0.2f;
	f32_t fEndWidth = 0.f;
	/* Reconstructed Ribbon-only geometry inputs.  Zero keeps the authored
	   legacy Trail contract (point-index U and no typed tessellation). */
	f32_t fTilingDistanceWorldUnits = 0.f;
	f32_t fDistanceTessellationStepWorldUnits = 0.f;
	bool_t bFaceCamera = true;
};

// EFFECT_DETAIL_DESC가 AfterImage 멤버로 함께 보관하는 상태다. fSampleIntervalSeconds, iMaxCopies 값은 이 멤버에 속한다.
struct EFFECT_AFTERIMAGE_DESC final
{
	f32_t fSampleIntervalSeconds = 0.05f;
	uint32_t iMaxCopies = 16u;
	f32_t fAlphaExponent = 1.f;
};

enum class EFFECT_PRESENTATION_RUNTIME_STATUS : uint8_t
{
	RECONSTRUCTED_PROFILE,
	END
};

enum class EFFECT_LIGHT_PROFILE : uint8_t
{
	POINT_RECONSTRUCTED_V1,
	SPOT_RECONSTRUCTED_V1,
	DIRECTIONAL_RECONSTRUCTED_V1,
	END
};

enum class EFFECT_SCREEN_POST_PROFILE : uint8_t
{
	RGB_NOISE_RECONSTRUCTED_V1,
	ZOOM_BLUR_RECONSTRUCTED_V1,
	FILM_NOISE_RECONSTRUCTED_V1,
	MOTION_BLUR_RECONSTRUCTED_V1,
	SCENE_COLLAPSE_CAPTURE_V1,
	SCENE_CAPTURE_CUBE_V1,
	CHROMATIC_ABERRATION_RECONSTRUCTED_V1,
	END
};

// Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_KindDetail에서 지역 선언에 쓰는 형식이다.
struct EFFECT_LIGHT_DETAIL_DESC final
{
	bool_t bEnabled = false;
	EFFECT_LIGHT_PROFILE eProfile = EFFECT_LIGHT_PROFILE::END;
	EFFECT_PRESENTATION_RUNTIME_STATUS eStatus = EFFECT_PRESENTATION_RUNTIME_STATUS::END;
	f32_t fRange = 1.f;
	f32_t fIntensity = 1.f;
	float4_t vColor = {1.f, 1.f, 1.f, 1.f};
	float4_t vAmbient = {0.f, 0.f, 0.f, 1.f};
	f32_t fFalloffExponent = 1.f;
	// Local direction is transformed once by the evaluated element/source/root basis.
	float3_t vDirection = {1.f, 0.f, 0.f};
	f32_t fInnerConeDegrees = 0.f;
	f32_t fOuterConeDegrees = 44.f;
	// Zero preserves legacy diffuse-only documents.
	f32_t fSpecularIntensity = 0.f;
};

// Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SCREEN_POST_DETAIL_DESC final
{
	// Cube capture ends at this ModelCue's first pose; stable ID, never a row index.
	string strCaptureTargetModelCueId;
	// Zero uses Timing lifetime; a shorter duration holds the final rectangle/black.
	f32_t fCaptureShrinkSeconds = 0.f;
	// Left, right, top, bottom; values above one reach the target edge sooner.
	float4_t vCaptureEdgeSpeed = {1.f, 1.f, 1.f, 1.f};
	float2_t vCaptureDestinationOffsetUV = {0.f, 0.f};
	f32_t fCaptureRotationDegrees = 0.f;
	bool_t bCaptureSquare = false;
	f32_t fCaptureBackgroundDim = 0.f;
	// Cube-only: preserve the legacy screen center unless explicitly authored.
	bool_t bCaptureUseModelCenter = false;
	bool_t bEnabled = false;
	EFFECT_SCREEN_POST_PROFILE eProfile = EFFECT_SCREEN_POST_PROFILE::END;
	EFFECT_PRESENTATION_RUNTIME_STATUS eStatus = EFFECT_PRESENTATION_RUNTIME_STATUS::END;
	f32_t fIntensity = 0.f;
	// Optional authored base fade; existing source curves retain their precedence.
	bool_t bIntensityLerp = false;
	f32_t fIntensityEnd = 0.f;
	f32_t fSecondaryIntensity = 0.f;
	f32_t fFrequency = 1.f;
	float4_t vTint = {1.f, 1.f, 1.f, 1.f};
	uint32_t iRandomSeed = 1u;
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Effect_Tool_Detail.cpp의 CEffect_Tool::Render_UVDetail에서 매개변수로 받는다.
struct EFFECT_DETAIL_DESC final
{
	EFFECT_TRANSFORM_DESC Transform;
	EFFECT_COLOR_DESC Color;
	EFFECT_UV_DESC UV;
	EFFECT_TIMING_DESC Timing;
	EFFECT_MESH_DETAIL_DESC Mesh;
	EFFECT_SPRITE_DETAIL_DESC Sprite;
	EFFECT_DECAL_DETAIL_DESC Decal;
	EFFECT_LINEAR_LERP_DESC LinearLerp;
	EFFECT_PARTICLE_DESC Particle;
	EFFECT_TRAIL_DESC Trail;
	EFFECT_AFTERIMAGE_DESC AfterImage;
	EFFECT_LIGHT_DETAIL_DESC Light;
	EFFECT_SCREEN_POST_DETAIL_DESC ScreenPost;
};

NS_END
