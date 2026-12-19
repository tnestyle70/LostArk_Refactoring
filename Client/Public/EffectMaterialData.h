#pragma once

#include "EffectResourceData.h"
#include "Client_StdDefines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

enum class EFFECT_SOURCE_MATERIAL_STATUS : uint8_t
{
	SOURCE_EXACT,
	RUNTIME_EXACT,
	RECONSTRUCTED_PROFILE,
	UNSUPPORTED,
	MISSING_RESOURCE,
	END
};

/* Compiler-captured source render evidence. UNKNOWN is deliberately the
   default so existing v13 documents stay byte-identical until their compiler
   explicitly supplies the field. */
enum class EFFECT_SOURCE_BLEND_CLASS : uint8_t
{
	UNKNOWN,
	ADDITIVE,
	TRANSLUCENT,
	MASKED,
	END
};

// Effect_MaterialTemplate.h의 Is_EffectSourceMaterialStagingSignatureEqual에서 지역 선언에 쓰고, Effect_DocumentRenderer_MaterialHelpers.cpp의 EffectDocumentRendererDetail::SourceScalar에서 매개변수로 받는다.
struct EFFECT_NAMED_FLOAT_DESC final
{
	string strName;
	string strGroup;
	f32_t fValue = 0.f;
};

// Effect_MaterialTemplate.h의 Is_EffectSourceMaterialStagingSignatureEqual에서 지역 선언에 쓰고, Effect_DocumentRenderer_MaterialHelpers.cpp의 EffectDocumentRendererDetail::SourceVector에서 매개변수로 받는다.
struct EFFECT_NAMED_FLOAT4_DESC final
{
	string strName;
	string strGroup;
	float4_t vValue{};
};

// Effect_MaterialTemplate.h의 Is_EffectSourceMaterialStagingSignatureEqual에서 지역 선언에 쓰고, Effect_DocumentRenderer_MaterialHelpers.cpp의 EffectDocumentRendererDetail::SourceStaticSwitch에서 매개변수로 받는다.
struct EFFECT_NAMED_BOOL_DESC final
{
	string strName;
	string strGroup;
	bool_t bValue = false;
};

enum class EFFECT_TEXTURE_ADDRESS_MODE : uint8_t
{
	WRAP,
	CLAMP,
	END
};

enum class EFFECT_TEXTURE_COLOR_SPACE : uint8_t
{
	LINEAR,
	SRGB,
	END
};

enum class EFFECT_MATERIAL_EXECUTION_BACKEND : uint8_t
{
	GENERIC,
	RUNTIME_MATERIAL_V2,
	ARTIST_VISUAL_V4,
	LOCAL_DECAL,
	STANDARD_COLOR_V1,
	END
};

enum class EFFECT_STANDARD_COLOR_CHANNEL : uint8_t
{
	INVALID,
	R,
	G,
	B,
	A,
	RGB,
	END
};

enum class EFFECT_STANDARD_COLOR_EMISSIVE_MODE : uint8_t
{
	NONE,
	BASE_RADIANCE,
	END
};

enum class EFFECT_STANDARD_COLOR_LIFETIME_ENVELOPE : uint8_t
{
	INVALID,
	CARRIER_ALPHA,
	END
};

enum class EFFECT_STANDARD_COLOR_DISSOLVE_MODE : uint8_t
{
	NONE,
	LANE_THRESHOLD,
	END
};

enum class EFFECT_STANDARD_COLOR_MISSING_LANE_POLICY : uint8_t
{
	INVALID,
	FAIL_CLOSED,
	END
};

enum class EFFECT_MATERIAL_TEXTURE_FILTER : uint8_t
{
	POINT,
	LINEAR,
	ANISOTROPIC,
	END
};

enum class EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE : uint8_t
{
	WRAP,
	MIRROR,
	CLAMP,
	BORDER,
	END
};

enum class EFFECT_MATERIAL_COMPARISON_FUNCTION : uint8_t
{
	NEVER,
	LESS,
	EQUAL,
	LESS_EQUAL,
	GREATER,
	NOT_EQUAL,
	GREATER_EQUAL,
	ALWAYS,
	END
};

// Effect_DocumentRenderer_CacheHelpers.cpp의 EffectDocumentRendererDetail::Try_ToAuthoredSampler에서 지역 선언에 쓰는 형식이다.
struct EFFECT_MATERIAL_SAMPLER_DESC final
{
	EFFECT_MATERIAL_TEXTURE_FILTER eFilter = EFFECT_MATERIAL_TEXTURE_FILTER::LINEAR;
	EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE eAddressU = EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::CLAMP;
	EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE eAddressV = EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::CLAMP;
	EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE eAddressW = EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::CLAMP;
	f32_t fMipLodBias = 0.f;
	uint32_t iMaxAnisotropy = 1u;
	EFFECT_MATERIAL_COMPARISON_FUNCTION eComparison = EFFECT_MATERIAL_COMPARISON_FUNCTION::NEVER;
	float4_t vBorderColor = {0.f, 0.f, 0.f, 0.f};
	f32_t fMinLod = 0.f;
	f32_t fMaxLod = 1000.f;
};

// Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource에서 지역 선언에 쓰고, Effect_DocumentRenderer_MaterialHelpers.cpp의 EffectDocumentRendererDetail::Is_LanceDragonLane에서 매개변수로 받는다.
struct EFFECT_MATERIAL_TEXTURE_LANE_DESC final
{
	string strLaneId;
	string strRole;
	string strAssetId;
	uint32_t iTextureRegister = 0u;
	uint32_t iSamplerRegister = 0u;
	string strSourceChannel;
	EFFECT_TEXTURE_COLOR_SPACE eColorSpace = EFFECT_TEXTURE_COLOR_SPACE::LINEAR;
	EFFECT_MATERIAL_SAMPLER_DESC Sampler;
};

// Effect_MaterialProgramRegistry.cpp의 Materialize_Binding에서 지역 선언에 쓰고, Same_StandardColorBits에서 매개변수로 받는다.
struct EFFECT_STANDARD_COLOR_V1_DESC final
{
	uint32_t iPacketVersion = 0u;
	string strBaseRadianceLaneId;
	EFFECT_STANDARD_COLOR_CHANNEL eBaseRadianceChannel = EFFECT_STANDARD_COLOR_CHANNEL::INVALID;
	string strCoverageLaneId;
	EFFECT_STANDARD_COLOR_CHANNEL eCoverageChannel = EFFECT_STANDARD_COLOR_CHANNEL::INVALID;
	EFFECT_STANDARD_COLOR_EMISSIVE_MODE eEmissiveMode = EFFECT_STANDARD_COLOR_EMISSIVE_MODE::NONE;
	EFFECT_STANDARD_COLOR_LIFETIME_ENVELOPE eLifetimeEnvelope = EFFECT_STANDARD_COLOR_LIFETIME_ENVELOPE::INVALID;
	EFFECT_STANDARD_COLOR_DISSOLVE_MODE eDissolveMode = EFFECT_STANDARD_COLOR_DISSOLVE_MODE::NONE;
	string strDissolveLaneId;
	EFFECT_STANDARD_COLOR_CHANNEL eDissolveChannel = EFFECT_STANDARD_COLOR_CHANNEL::INVALID;
	f32_t fDissolveSoftness = 0.f;
	EFFECT_STANDARD_COLOR_MISSING_LANE_POLICY eMissingLanePolicy = EFFECT_STANDARD_COLOR_MISSING_LANE_POLICY::INVALID;
};

// Effect_Tool_MaterialDetail.cpp의 CEffect_Tool::Render_ProjectTunedSurfaceParameters에서 지역 선언에 쓰는 형식이다.
struct EFFECT_MATERIAL_SCALAR_PARAMETER_DESC final
{
	string strName;
	uint32_t iPackedIndex = 0u;
	f32_t fValue = 0.f;
};

// Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_AuthoredMaterialExecution에서 지역 선언에 쓰는 형식이다.
struct EFFECT_MATERIAL_VECTOR_PARAMETER_DESC final
{
	string strName;
	uint32_t iPackedIndex = 0u;
	float4_t vValue{};
};

/* Fidelity of an executable material packet.  This is deliberately separate
   from bAuthoringApproximate: the latter is a disabled, fail-closed editor
   placeholder, while PROJECT_TUNED_APPROX is a real admitted runtime program
   whose equation/ABI is project-authored rather than source-exact. */
enum class EFFECT_MATERIAL_EXECUTION_FIDELITY : uint8_t
{
	SOURCE_EXACT,
	PROJECT_TUNED_APPROX,
	END,
};

// Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh에서 지역 선언에 쓰고, EffectElementData.h의 Get_EffectAuthoringFidelity에서 매개변수로 받는다.
struct EFFECT_MATERIAL_EXECUTION_DESC final
{
	bool_t bEnabled = false;
	/* A disabled recipe normally means ordinary generic rendering. FailClosed
	   instead means the source pass is unresolved and must never fall back to
	   generic/white rendering. */
	bool_t bFailClosed = false;
	/* Authoring-only relaxation of the FailClosed marker. It is set only when
	   the element already owns its exact source resources - an exact WModel for
	   a mesh carrier, an existing exact DDS for a sprite carrier - and only the
	   material semantics remain unproven. Such an element draws an explicitly
	   approximate preview so the artist can tune transform, size and colour.
	   Product use requires a hash-pinned, exact-cue user approval and keeps the
	   PRODUCT_APPROVED_APPROXIMATE label; an unapproved carrier remains denied.
	   It never stands on its own: it is meaningless unless bFailClosed is also
	   true. */
	bool_t bAuthoringApproximate = false;
	EFFECT_MATERIAL_EXECUTION_FIDELITY eFidelity = EFFECT_MATERIAL_EXECUTION_FIDELITY::SOURCE_EXACT;
	uint32_t iVersion = 1u;
	EFFECT_MATERIAL_EXECUTION_BACKEND eBackend = EFFECT_MATERIAL_EXECUTION_BACKEND::GENERIC;
	uint32_t iOpcode = 0u;
	uint32_t iPassIndex = 0u;
	string strRasterizerState;
	string strDepthStencilState;
	string strBlendState;
	uint32_t iStencilReference = 0u;
	uint32_t iTextureLaneCount = 0u;
	uint32_t iTextureMask = 0u;
	vector<EFFECT_MATERIAL_TEXTURE_LANE_DESC> TextureLanes;
	EFFECT_STANDARD_COLOR_V1_DESC StandardColorV1;
	uint32_t iDynamicConsumedMask = 0u;
	uint32_t iDynamicSuppressedMask = 0u;
	uint32_t iParticleColorPolicy = 0u;
	uint32_t iParticleColorConsumedMask = 0u;
	uint32_t iParticleColorSuppressedMask = 0u;
	uint32_t iScalarCount = 0u;
	uint32_t iVectorCount = 0u;
	uint32_t iInputCount = 0u;
	array<uint32_t, 2u> InputConsumedMask{};
	array<uint32_t, 2u> InputSuppressedMask{};
	array<uint32_t, 3u> VectorComponentConsumedMask{};
	array<uint32_t, 3u> VectorComponentSuppressedMask{};
	uint32_t iStaticInputCount = 0u;
	uint32_t iStaticSelectedMask = 0u;
	uint32_t iStaticConsumedMask = 0u;
	uint32_t iStaticSuppressedMask = 0u;
	uint32_t iRenderInputCount = 0u;
	uint32_t iRenderConsumedMask = 0u;
	uint32_t iRenderSuppressedMask = 0u;
	vector<EFFECT_MATERIAL_SCALAR_PARAMETER_DESC> Scalars;
	vector<EFFECT_MATERIAL_VECTOR_PARAMETER_DESC> Vectors;
	vector<EFFECT_MATERIAL_VECTOR_PARAMETER_DESC> ArtistParameters;
	vector<EFFECT_MATERIAL_VECTOR_PARAMETER_DESC> Colors;
};

/* A hard fail-closed row is retained only as source evidence.  An explicitly
   authoring-approximate row is still an execution target and therefore must
   satisfy every ordinary runtime carrier/admission validator before preview. */
// 호출 위치 · EffectElementData.h의 Is_EffectElementAuthoringExecutionTarget
// Execution.bAuthoringApproximate가 참 또는 Execution.bFailClosed가 거짓인 조건이 하나라도 맞으면 true다.
inline bool_t Is_EffectAuthoringExecutionTarget(const EFFECT_MATERIAL_EXECUTION_DESC& Execution)
{
	return !Execution.bFailClosed || Execution.bAuthoringApproximate;
}

// Effect_MaterialTemplate.h의 Find_EffectUniqueNamedTexture에서 지역 선언에 쓰고, Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Load_SourceTexture에서 매개변수로 받는다.
struct EFFECT_NAMED_TEXTURE_DESC final
{
	string strName;
	string strGroup;
	string strSourceObjectPath;
	string strAssetId;
	EFFECT_TEXTURE_ADDRESS_MODE eAddressU = EFFECT_TEXTURE_ADDRESS_MODE::WRAP;
	EFFECT_TEXTURE_ADDRESS_MODE eAddressV = EFFECT_TEXTURE_ADDRESS_MODE::WRAP;
	EFFECT_TEXTURE_COLOR_SPACE eColorSpace = EFFECT_TEXTURE_COLOR_SPACE::LINEAR;
	string strSamplingEvidence = "legacy_default";
};

// Effect_MaterialTemplate.h의 Has_EffectCubeSampleSceneContract에서 지역 선언에 쓰고, Effect_ArtistMaterial.h의 Build_ArtistParameters에서 매개변수로 받는다.
struct EFFECT_SOURCE_MATERIAL_DESC final
{
	bool_t bEnabled = false;
	string strProfileId;
	string strRuntimeShaderProfileId;
	string strParentMaterialPath;
	EFFECT_SOURCE_MATERIAL_STATUS eStatus = EFFECT_SOURCE_MATERIAL_STATUS::UNSUPPORTED;
	EFFECT_SOURCE_BLEND_CLASS eSourceBlendClass = EFFECT_SOURCE_BLEND_CLASS::UNKNOWN;
	vector<EFFECT_NAMED_TEXTURE_DESC> Textures;
	vector<EFFECT_NAMED_FLOAT_DESC> Scalars;
	vector<EFFECT_NAMED_FLOAT4_DESC> Vectors;
	vector<EFFECT_NAMED_BOOL_DESC> StaticSwitches;
	array<string, 4u> DynamicParameterSemantics = {"unbound", "unbound", "unbound", "unbound"};
	string strSubUVMode = "none";
};

// Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh에서 지역 선언에 쓰고, Effect_DocumentRenderer_MaterialBinding.cpp의 CEffectDocumentRenderer::Bind_Common에서 매개변수로 받는다.
struct EFFECT_MATERIAL_DESC final
{
	string strTemplateId = "effect.standard";
	string strSourceMaterialPath;
	/* Opt-in colour decoding for generic authored material slots. Mask, noise,
	   and dissolve remain linear; false preserves the historical DDS loader. */
	bool_t bColorTexturesSRGB = false;
	EFFECT_RENDER_PROFILE eRenderProfile = EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ;
	EFFECT_SOURCE_MATERIAL_DESC SourceMaterial;
	EFFECT_MATERIAL_EXECUTION_DESC Execution;
};

NS_END
