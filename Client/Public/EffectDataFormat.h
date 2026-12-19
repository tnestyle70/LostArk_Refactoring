#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "EffectResourceData.h"
#include "EffectElementData.h"
#include "EffectModelCueData.h"

NS_BEGIN(Client)

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Effect_DocumentRenderer_Particles.cpp의 Build_EffectOwnerRadialMaskInverse에서 매개변수로 받는다.
struct EFFECT_PARTICLE_SYSTEM_DESC final
{
	f32_t fUniformScaleMultiplier = 1.f;
	f32_t fYawOffsetDegrees = 0.f;
	f32_t fDirectionYawDegrees = 0.f;
	f32_t fInitialSpeedMultiplier = 1.f;
};

// Effect_Tool_Workspace.cpp의 CEffect_Tool::Build_KoukuPatternPreviewContext에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SOURCE_MODEL_ANIMATION final
{
	// EFFECT_SOURCE_MODEL_ANIMATION의 strRuntimeClip·iStartOffsetMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const EFFECT_SOURCE_MODEL_ANIMATION&) const = default;
	string strRuntimeClip;
	uint32_t iStartOffsetMs = 0u, iSourceStartMs = 0u, iPlayMs = 0u;
	f32_t fPlayRate = 1.f;
	string strEndPolicy = "EXACT";
};

// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Select_SceneEffectTarget에서 참조하는 자료형이다.
struct EFFECT_SOURCE_MODEL_PREVIEW final
{
	// EFFECT_SOURCE_MODEL_PREVIEW의 strGateId·Animations 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const EFFECT_SOURCE_MODEL_PREVIEW&) const = default;
	string strGateId, strActorProfileId, strTargetBossPlacementId;
	vector<EFFECT_SOURCE_MODEL_ANIMATION> Animations;
};

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate (value에 Document.fBloomIntensity 전달)
// value가 유한한 경우 그리고 value 값이 0.f 이상인 경우 그리고 value 값이 16.f 이하인 경우 true를 반환한다.
inline bool_t Is_ValidEffectBloomIntensity(const f32_t value) noexcept
{
	return std::isfinite(value) && value >= 0.f && value <= 16.f;
}

// Source notify data; the bounded envelope/recipient adapter remains explicit.
// EFFECT_OWNER_CONTROL_DESC가 Keys의 원소로 보관한다. 한 원소에는 fSeconds, Value 값이 함께 들어간다.
struct EFFECT_OWNER_CONTROL_KEY final
{
	f32_t fSeconds = 0.f;
	float4_t Value{};
};
// Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_OwnerControlEditor에서 지역 선언에 쓰는 형식이다.
struct EFFECT_OWNER_CONTROL_DESC final
{
	string strControlId;
	string strKind; // MATERIAL_VECTOR / DIRECTIONAL_BRIGHTNESS / DIRECTIONAL_COLOR
	string strParameter;
	string strMappingBasis = "PROJECT_ADAPTER";
	uint32_t iSourceTargetType = 4u;
	bool_t bOnlyLocalPlayer = false;
	f32_t fStartSeconds = 0.f;
	vector<EFFECT_OWNER_CONTROL_KEY> Keys;
	vector<f32_t> SourceValues; // Optional raw notify numbers, never silently normalized.
};

// Effect_Tool_Workspace.cpp의 CEffect_Tool::Open_ClassMovie에서 지역 선언에 쓰고, Loading_EffectDocumentCodec.cpp의 CEffectDocumentCodec::Load에서 매개변수로 받는다.
struct EFFECT_DOCUMENT_DESC final
{
	uint32_t iFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
	uint32_t iLoadedFormatVersion = EFFECT_AUTHORING_FORMAT_VERSION;
	bool_t bSourceContract = false;
	string strEffectAssetId;
	string strDisplayName;
	// The whole effect contributes bloom independently of its HDR scene color.
	f32_t fBloomIntensity = 1.3f;
	EFFECT_PARTICLE_SYSTEM_DESC ParticleSystem;
	vector<EFFECT_MODEL_CUE_DESC> ModelCues;
	optional<EFFECT_SOURCE_MODEL_PREVIEW> SourceModelPreview;
	vector<EFFECT_OWNER_CONTROL_DESC> OwnerControls;
	EFFECT_AUTHORED_RUNTIME_EXTENSIONS_DESC RuntimeExtensions;
	vector<EFFECT_ELEMENT_DESC> Elements;
};

NS_END
