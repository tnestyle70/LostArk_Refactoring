#pragma once

#include "EffectDataFormat.h"

NS_BEGIN(Client)

// 한 시각의 계산 결과다. 요소 포인터는 원본 문서를 빌리며 렌더러는 재생기가 갱신되기 전에 소비한다.

// Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame에서 지역 선언에 쓰고, Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh에서 매개변수로 받는다.
struct EFFECT_EVALUATED_ELEMENT final
{
	const EFFECT_ELEMENT_DESC* pElement = nullptr;
	float4x4_t World{};
	EFFECT_COLOR_DESC Color{};
	f32_t fLocalTimeSeconds = 0.f;
	f32_t fNormalizedLife = 0.f;
	/* Source-visual DecalParticle owns its evaluated X/Yaw/Z footprint and
	   projection depth in World exactly once.  Authored/static decals leave
	   this false and continue to use Detail.Decal shader constants. */
	bool_t bWorldOwnsDecalProjectionVolume = false;
};

enum class EFFECT_PARTICLE_SPRITE_ALIGNMENT : uint8_t
{
	CAMERA_SQUARE,
	CAMERA_RECTANGLE,
	CAMERA_VELOCITY,
	AXIS_POSITIVE_X,
	AXIS_NEGATIVE_X,
	AXIS_POSITIVE_Y,
	AXIS_NEGATIVE_Y,
	AXIS_POSITIVE_Z,
	AXIS_NEGATIVE_Z,
	ROTATE_X,
	ROTATE_Y,
	ROTATE_Z,
	END
};

// Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame에서 지역 선언에 쓰고, CEffectPlayback::Resolve_ParticleSpriteSubUV에서 매개변수로 받는다.
struct EFFECT_EVALUATED_PARTICLE final
{
	const EFFECT_ELEMENT_DESC* pElement = nullptr;
	float4x4_t World{};
	// Native particle material WorldToLocal uses the emitter, before sprite size/rotation.
	float4x4_t SourceEmitterWorld{};
	// MacroUV belongs to the current particle-system occurrence even when
	// individual world-space particles retain their frozen birth transforms.
	bool_t bSourceMacroUV = false;
	float3_t vSourceMacroUVWorldCenter{};
	f32_t fSourceMacroUVWorldRadius = 0.f;
	float4_t Color = {1.f, 1.f, 1.f, 1.f};
	float4_t vDynamicParameter{};
	float3_t vWorldVelocity{};
	float2_t vSpritePivot = {0.5f, 0.5f};
	/* UE3 Cascade can encode horizontal/vertical image flipping with signed
	   StartSize axes.  World decomposition loses those signs, so a source
	   Sprite that explicitly allows image flipping carries them separately to
	   the final current/next atlas-cell UV transform.  Zero is deliberately
	   represented as +1 here; CAMERA_SQUARE may legally derive Y from X. */
	float2_t vSourceImageFlipSign = {1.f, 1.f};
	EFFECT_PARTICLE_SPRITE_ALIGNMENT eSpriteAlignment = EFFECT_PARTICLE_SPRITE_ALIGNMENT::CAMERA_RECTANGLE;
	bool_t bSourceImageFlipping = false;
	f32_t fSpriteRotationDegrees = 0.f;
	f32_t fCameraOffset = 0.f;
	f32_t fSubImageIndex = 0.f;
	f32_t fDistributionRandom = 0.f;
	f32_t fNormalizedLife = 0.f;
	// Retained one-display burst rows sample material inputs at their live step.
	// Negative uses the ordinary frame clock; no source lifetime is extended.
	f32_t fMaterialSampleTimeSeconds = -1.f;
};

// Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh에서 지역 선언에 쓰고, Effect_Playback.cpp의 CEffectPlayback::Resolve_ParticleSpriteSubUV에서 매개변수로 받는다.
struct EFFECT_SUBUV_FRAME_DESC final
{
	float4_t Current = {1.f, 1.f, 0.f, 0.f};
	float4_t Next = {1.f, 1.f, 0.f, 0.f};
	f32_t fBlend = 0.f;
};

// Effect_Playback.cpp의 CEffectPlayback::Sample_Trail에서 지역 선언에 쓰고, Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Trails에서 매개변수로 받는다.
struct EFFECT_EVALUATED_TRAIL_POINT final
{
	float3_t vWorldPosition{};
	f32_t fNormalizedAge = 0.f;
	/* Geometry-derived distance in world units from the beginning of the
	   current connected trail.  It is independent of point eviction and is
	   suitable for a later typed tiling-distance consumer. */
	f32_t fCumulativeDistance = 0.f;
	/* Source TypeDataRibbon width after StartSize and every admitted size
	   distribution have been evaluated for this point. Zero means that the
	   legacy authored start/end-width carrier remains authoritative. */
	f32_t fSourceWidth = 0.f;
	/* Only lanes selected by the corresponding mask were evaluated from staged
	   source distributions or an explicit authored execution carrier. Unselected
	   color/dynamic lanes are identity/zero placeholders. Source provenance is
	   still owned by the Element recipe, not inferred from this transient mask. */
	float4_t vSourceColor = {1.f, 1.f, 1.f, 1.f};
	float4_t vDynamicParameter{};
	uint32_t iSourceColorComponentMask = 0u;
	uint32_t iDynamicParameterComponentMask = 0u;
};

// Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Trails에서 지역 선언에 쓰는 형식이다.
struct EFFECT_EVALUATED_TRAIL_EDGE_PAIR final
{
	float3_t vFirstEdgeWorld{};
	float3_t vControlPointWorld{};
	float3_t vSecondEdgeWorld{};
	EFFECT_EVALUATED_TRAIL_POINT Payload;
};

// Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame에서 지역 선언에 쓰고, CEffectPlayback::Build_BakedAnimationTrail에서 매개변수로 받는다.
struct EFFECT_EVALUATED_TRAIL final
{
	const EFFECT_ELEMENT_DESC* pElement = nullptr;
	vector<EFFECT_EVALUATED_TRAIL_POINT> Points;
	vector<EFFECT_EVALUATED_TRAIL_EDGE_PAIR> EdgePairs;
};

// Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_AfterImages에서 참조하는 자료형이다.
struct EFFECT_EVALUATED_AFTERIMAGE final
{
	const EFFECT_ELEMENT_DESC* pElement = nullptr;
	float4x4_t World{};
	f32_t fAlpha = 1.f;
};

// Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame에서 지역 선언에 쓰고, PointLightFalloffContractHarness.cpp의 PreservesOutputOnFailure에서 매개변수로 받는다.
struct EFFECT_EVALUATED_LIGHT final
{
	const EFFECT_ELEMENT_DESC* pElement = nullptr;
	float3_t vWorldPosition{};
	f32_t fRange = 0.f;
	f32_t fIntensity = 0.f;
	float4_t vColor = {1.f, 1.f, 1.f, 1.f};
	float4_t vAmbient = {0.f, 0.f, 0.f, 1.f};
	f32_t fFalloffExponent = 0.f;
	f32_t fNormalizedLife = 0.f;
	EFFECT_LIGHT_PROFILE eProfile = EFFECT_LIGHT_PROFILE::POINT_RECONSTRUCTED_V1;
	float3_t vWorldDirection = {1.f, 0.f, 0.f};
	f32_t fInnerConeDegrees = 0.f;
	f32_t fOuterConeDegrees = 44.f;
	// Zero preserves legacy diffuse-only documents.
	f32_t fSpecularIntensity = 0.f;
};

// Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame에서 지역 선언에 쓰고, Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Build_NativeScreenPost에서 매개변수로 받는다.
struct EFFECT_EVALUATED_SCREEN_POST final
{
	const EFFECT_ELEMENT_DESC* pElement = nullptr;
	EFFECT_SCREEN_POST_PROFILE eProfile = EFFECT_SCREEN_POST_PROFILE::END;
	uint32_t iSourceOrder = 0u;
	uint32_t iRandomSeed = 1u;
	f32_t fSampleTimeSeconds = 0.f;
	f32_t fIntensity = 0.f;
	f32_t fSecondaryIntensity = 0.f;
	f32_t fFrequency = 1.f;
	float4_t vTint = {1.f, 1.f, 1.f, 1.f};
	// Raw source lanes stay independent from the legacy post intensity controls.
	float4_t vSourceColor = {1.f, 1.f, 1.f, 1.f};
	float4_t vSourceDynamicParameter = {1.f, 1.f, 1.f, 1.f};
	float4x4_t SourceWorld{};
	float4x4_t SourceEmitterWorld{};
	f32_t fSourceCameraOffset = 0.f;
	f32_t fNormalizedLife = 0.f;
};

// Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame에서 지역 선언에 쓰는 형식이다.
struct EFFECT_EVALUATED_GPU_OCCURRENCE final
{
	const EFFECT_ELEMENT_DESC* pElement = nullptr;
	bool_t bActive = false;
	uint32_t iCandidateRowCount = 0u;
};

// Effect_Object.cpp의 CEffectObject::Submit_Presentation에서 지역 선언에 쓰고, Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render에서 매개변수로 받는다.
struct EFFECT_EVALUATED_FRAME final
{
	f32_t fSampleTimeSeconds = 0.f;
	float4x4_t RootWorld{};
	vector<EFFECT_EVALUATED_GPU_OCCURRENCE> GpuOccurrences;
	vector<EFFECT_EVALUATED_ELEMENT> Elements;
	vector<EFFECT_EVALUATED_PARTICLE> Particles;
	vector<EFFECT_EVALUATED_TRAIL> Trails;
	vector<EFFECT_EVALUATED_AFTERIMAGE> AfterImages;
	vector<EFFECT_EVALUATED_LIGHT> Lights;
	vector<EFFECT_EVALUATED_SCREEN_POST> ScreenPosts;
};

NS_END
