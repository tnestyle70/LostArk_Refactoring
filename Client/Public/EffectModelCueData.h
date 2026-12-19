#pragma once

#include "EffectMaterialData.h"
#include "EffectElementTransformData.h"
#include "EffectAttachmentData.h"
#include "Engine_Defines.h"
#include "WorldObjectDataFormat.h"

NS_BEGIN(Client)

enum class EFFECT_MODEL_CUE_ALPHA_MODE : uint8_t
{
	OPAQUE_SURFACE,
	MASKED_SURFACE,
	TRANSLUCENT_SURFACE,
	END
};

// EFFECT_MODEL_CUE_DESC가 Afterimage에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_MODEL_CUE_AFTERIMAGE_DESC final
{
	f32_t fEmissionStartSeconds = 0.f;
	f32_t fEmissionEndSeconds = 1.f;
	f32_t fSampleIntervalSeconds = .05f;
	f32_t fSampleLifetimeSeconds = .25f;
	uint32_t iMaxSamples = 6u;
	// Only source notify timing is recovered; appearance remains authored.
	string strAppearanceBasis = "PROJECT_AUTHORED";
	bool_t bLiveOwnerPose = false;
	bool_t bOnlyLocalPlayer = false;
	bool_t bCaptureInitialPose = false;
	uint32_t iSourcePartType = 0u;
	optional<float4_t> EndColor;
	f32_t fSourceColorIntensity = 0.f;
};

// Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ModelCueDetail에서 지역 선언에 쓰고, EffectModelCueData.h의 Effect_ModelCueEndSeconds에서 매개변수로 받는다.
struct EFFECT_MODEL_CUE_DESC final
{
	string strCueId;
	string strModelAssetId;
	// Optional same-skeleton animation donor, attached through CModel.
	string strAnimationSetAssetId;
	string strClipName;
	// Optional source bone: suppress horizontal translation in the declared source basis.
	string strSuppressHorizontalRootMotionBone;
	uint32_t iRootMotionVerticalAxis = 1u;
	f32_t fRootMotionVerticalScale = 1.f;
	// Present draws history only; the source model preview owns the live body.
	optional<EFFECT_MODEL_CUE_AFTERIMAGE_DESC> Afterimage;
	f32_t fStartDelaySeconds = 0.f;
	f32_t fDurationSeconds = 1.f;
	f32_t fClipPlayRate = 1.f;
	EFFECT_TRANSFORM_DESC LocalTransform;
	float3_t vAssetPreScale = {1.f, 1.f, 1.f};
	float3_t vAssetPreRotationDegrees = {0.f, 0.f, 0.f};
	float4_t vColorMultiply = {1.f, 1.f, 1.f, 1.f};
	f32_t fOpacity = 1.f;
	EFFECT_MODEL_CUE_ALPHA_MODE eAlphaMode = EFFECT_MODEL_CUE_ALPHA_MODE::OPAQUE_SURFACE;
	bool_t bHoldLastFrame = false;
	// Repeat the source clip within this cue window; mutually exclusive with hold-last.
	bool_t bLoop = false;
	bool_t bVisible = true;
	// Opt-in live CModel shadow; absent on legacy documents keeps their draw contract.
	bool_t bCastsShadow = false;
	// Absent preserves the cooked CMaterial; present owns the recovered skeletal material.
	optional<EFFECT_MATERIAL_DESC> Material;
	// Reuse CModel/CMaterial source input for a recovered masked skeletal surface.
	optional<WORLD_SEQUENCE_MATERIAL_PROFILE> SourceMaterialProfile;
	// Native material parameter curves sampled at cue-local time; requires Material.
	vector<EFFECT_SOURCE_MATERIAL_PARAMETER_TRACK> MaterialParameterTracks;
};

// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlayRecoveryEffect
// 모델 큐의 시작 지연에 재생 길이를 더해 종료 시각을 초로 구한다. 잔상이 있으면 마지막 방출 시각에 샘플 수명을 더한 값까지 포함한다.
inline f32_t Effect_ModelCueEndSeconds(const EFFECT_MODEL_CUE_DESC& cue)
{
	return cue.fStartDelaySeconds +
		   (cue.Afterimage ? (std::max)(cue.fDurationSeconds,
										cue.Afterimage->fEmissionEndSeconds + cue.Afterimage->fSampleLifetimeSeconds)
						   : cue.fDurationSeconds);
}

NS_END
