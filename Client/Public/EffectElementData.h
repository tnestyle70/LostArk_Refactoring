#pragma once

#include "EffectResourceData.h"
#include "EffectMaterialData.h"
#include "EffectElementTransformData.h"
#include "EffectSourceRecipeData.h"
#include "EffectDetailData.h"
#include "EffectAttachmentData.h"
#include "EffectAuthoringOverrideData.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, EffectElementData.h의 Is_EffectWorldMarkCarrier에서 매개변수로 받는다.
struct EFFECT_ELEMENT_DESC final
{
	string strElementId;
	string strDisplayName;
	string strGroupId;
	string strSourceNode;
	bool_t bVisible = true;
	EFFECT_ELEMENT_KIND eKind = EFFECT_ELEMENT_KIND::END;
	EFFECT_AUTHORED_RUNTIME_CARRIER_DESC RuntimeCarrier;
	EFFECT_COMPOSITION_LAYER eCompositionLayer = EFFECT_COMPOSITION_LAYER::NORMAL;
	EFFECT_RENDERER_DESC Renderer;
	vector<EFFECT_RESOURCE_BINDING_DESC> ResourceBindings;
	/* Resources-relative ids the original emitter referenced but that did not
	   fit the material template's slots. Kept so nothing the source declared
	   is lost, and so the Tool can offer them as swap candidates. They are
	   never bound or drawn on their own. */
	vector<string> UnboundSourceResources;
	EFFECT_MATERIAL_DESC Material;
	EFFECT_ACTION_CUE_ATTACHMENT_DESC ActionCueAttachment;
	EFFECT_TRANSFORM_INHERITANCE_DESC TransformInheritance;
	optional<EFFECT_SOURCE_TRANSFORM_TRACK> SourceTransformTrack;
	EFFECT_DETAIL_DESC Detail;
	EFFECT_CASCADE_RECIPE_DESC SourceRecipe;
	EFFECT_SOURCE_PRESENTATION_DESC SourcePresentation;
	EFFECT_AUTHORING_OVERRIDES_DESC AuthoringOverrides;
};

inline constexpr string_view EFFECT_PORTABLE_AUTHORED_COPY_PREFIX = "authored-copy:";

// 대표 호출 위치 · Effect_Playback.cpp의 Hash_RuntimeRandomIdentity
// Element.strSourceNode의 접두사를 EFFECT_PORTABLE_AUTHORED_COPY_PREFIX와 비교해 문자열을 분류한다.
inline string_view Resolve_EffectPortableOriginElementId(const EFFECT_ELEMENT_DESC& Element)
{
	if (Element.strSourceNode.starts_with(EFFECT_PORTABLE_AUTHORED_COPY_PREFIX) &&
		Element.strSourceNode.size() > EFFECT_PORTABLE_AUTHORED_COPY_PREFIX.size())
	{
		return string_view(Element.strSourceNode).substr(EFFECT_PORTABLE_AUTHORED_COPY_PREFIX.size());
	}
	return Element.strElementId;
}

// 대표 호출 위치 · Effect_DocumentRenderer_MaterialHelpers.cpp의 EffectDocumentRendererDetail::Validate_LanceDragonMaskedExecution (strExpectedElementId에 pRow->strElementId 전달)
// EFFECT_PORTABLE_AUTHORED_COPY_PREFIX 접두사를 항목 식별값과 결합해 호출자가 사용할 안정 ID를 만든다.
inline bool_t Is_EffectSourceIdentityOrPortableCopy(
	const EFFECT_ELEMENT_DESC& Element, const string_view strExpectedElementId, const string_view strExpectedSourceNode)
{
	return (Element.strElementId == strExpectedElementId && Element.strSourceNode == strExpectedSourceNode) ||
		   (Element.strSourceNode == string(EFFECT_PORTABLE_AUTHORED_COPY_PREFIX) + string(strExpectedElementId));
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// Element.ResourceBindings의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
inline bool_t Is_EffectOwnerRadialMaskCarrier(const EFFECT_ELEMENT_DESC& Element)
{
	// The first admitted consumer is the recovered dark-aura source sprite.
	// A mask never changes the original native material identity or program.
	return Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && Element.SourceRecipe.bEnabled &&
		   Element.SourceRecipe.strRendererShape == "sprite" && Element.Material.SourceMaterial.bEnabled &&
		   !Element.Material.Execution.bEnabled &&
		   Element.Material.SourceMaterial.strRuntimeShaderProfileId == "effect.ue3.kouku-3171-native.v1" &&
		   Element.Material.eRenderProfile == EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ &&
		   !Element.ActionCueAttachment.bEnabled &&
		   std::none_of(
			   Element.ResourceBindings.begin(),
			   Element.ResourceBindings.end(),
			   [](const auto& Binding)
			   {
				   return Binding.strSlotId == "meshModel";
			   });
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// eKind, eRenderProfile 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
inline bool_t Is_EffectSceneBackdropCarrier(const EFFECT_ELEMENT_DESC& Element)
{
	return Element.eKind == EFFECT_ELEMENT_KIND::MESH &&
		   Element.Material.eRenderProfile == EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE;
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// Element.eKind 값이 EFFECT_ELEMENT_KIND::DECAL와 같은 경우 true를 반환한다.
inline bool_t Is_EffectWorldMarkCarrier(const EFFECT_ELEMENT_DESC& Element)
{
	if (Element.Material.eRenderProfile == EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE)
	{
		return false;
	}
	/* Local Decal projection may preserve a source recipe or a typed material;
	   composition and receiver filtering do not replace either contract. */
	if (Element.eKind == EFFECT_ELEMENT_KIND::DECAL)
	{
		return true;
	}
	const bool_t bDirectHandAuthored =
		Element.strSourceNode.empty() || Element.strSourceNode.starts_with(EFFECT_PORTABLE_AUTHORED_COPY_PREFIX);
	if (!bDirectHandAuthored || Element.SourceRecipe.bEnabled || Element.SourcePresentation.bEnabled ||
		Element.Renderer.eType != EFFECT_RENDERER_TYPE::END || Element.Material.strTemplateId != "effect.standard" ||
		!Element.Material.strSourceMaterialPath.empty() || Element.Material.SourceMaterial.bEnabled ||
		Element.Material.Execution.bEnabled || Element.Material.Execution.bFailClosed ||
		Element.Material.Execution.bAuthoringApproximate)
	{
		return false;
	}
	if (Element.eKind == EFFECT_ELEMENT_KIND::SPRITE)
	{
		return true;
	}
	if (Element.eKind != EFFECT_ELEMENT_KIND::PARTICLE)
	{
		return false;
	}
	// 판단 1. Element.ResourceBindings의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
	{
		if (Binding.strSlotId == "meshModel")
		{
			return false;
		}
	}
	return true;
}

/* Admission is still validated by the codec and resource stage. This gate
   lets one occurrence use its complete slot set without activating the unused
   primary Required.Material (often EngineMaterials.DefaultMaterial). */
// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame
// Element.eKind 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
inline bool_t Is_EffectSimulationOnlyParticle(const EFFECT_ELEMENT_DESC& Element)
{
	return Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && Element.SourceRecipe.bEnabled &&
		   Element.SourceRecipe.bSimulationOnly;
}

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
// Element.Detail.Mesh.SourceMaterialSlots가 비어 있는 경우 Is_EffectAuthoringExecutionTarget(Element.Material.Execution)를 반환한다.
inline bool_t Is_EffectElementAuthoringExecutionTarget(const EFFECT_ELEMENT_DESC& Element)
{
	if (Element.Detail.Mesh.SourceMaterialSlots.empty())
	{
		return Is_EffectAuthoringExecutionTarget(Element.Material.Execution);
	}
	if (Element.eKind != EFFECT_ELEMENT_KIND::PARTICLE || !Element.SourceRecipe.bEnabled ||
		Element.SourceRecipe.strRendererShape != "mesh")
	{
		return false;
	}
	// 판단 1. Element.Detail.Mesh.SourceMaterialSlots의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const EFFECT_SOURCE_MATERIAL_SLOT_DESC& Slot : Element.Detail.Mesh.SourceMaterialSlots)
	{
		if (!Slot.Material.SourceMaterial.bEnabled || !Is_EffectAuthoringExecutionTarget(Slot.Material.Execution))
		{
			return false;
		}
	}
	return true;
}

// 호출 위치 · Effect_Tool.h의 Is_EffectToolPresentationPreviewAdmitted
// 효과 요소 종류와 개별 설정을 검사해 실제 연출 실행 대상으로 제출할지 판정한다.
inline bool_t Is_EffectPresentationExecutionTarget(const EFFECT_ELEMENT_DESC& Element)
{
	switch (Element.eKind)
	{
	case EFFECT_ELEMENT_KIND::LIGHT:
		return Element.Detail.Light.bEnabled && Element.Detail.Light.eProfile != EFFECT_LIGHT_PROFILE::END &&
			   Element.Detail.Light.eStatus != EFFECT_PRESENTATION_RUNTIME_STATUS::END;
	case EFFECT_ELEMENT_KIND::SCREEN_POST:
		return Element.Detail.ScreenPost.bEnabled &&
			   Element.Detail.ScreenPost.eProfile != EFFECT_SCREEN_POST_PROFILE::END &&
			   Element.Detail.ScreenPost.eStatus != EFFECT_PRESENTATION_RUNTIME_STATUS::END;
	case EFFECT_ELEMENT_KIND::MESH:
	case EFFECT_ELEMENT_KIND::SPRITE:
	case EFFECT_ELEMENT_KIND::PARTICLE:
	case EFFECT_ELEMENT_KIND::DECAL:
	case EFFECT_ELEMENT_KIND::TRAIL:
	case EFFECT_ELEMENT_KIND::END:
	default:
		return false;
	}
}

/* A typed visual program may admit source geometry before its material ABI is
   known.  This is deliberately narrower than an authoring execution target:
   the carrier can build deterministic history/geometry only after immutable
   visual-program admission, while resource preparation and drawing remain
   fail-closed.  It therefore never turns unresolved colour into a generic or
   white-material fallback. */
// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Is_PlaybackElementAdmitted
// Element.eKind 값이 EFFECT_ELEMENT_KIND::TRAIL와 같은 경우 Element.SourceRecipe.strRendererShape == "ribbon"를 반환한다.
inline bool_t Is_EffectFailClosedSourceGeometryCarrier(const EFFECT_ELEMENT_DESC& Element)
{
	const EFFECT_MATERIAL_EXECUTION_DESC& Execution = Element.Material.Execution;
	if (!Execution.bFailClosed || Execution.bAuthoringApproximate || Execution.bEnabled ||
		!Element.SourceRecipe.bEnabled)
	{
		return false;
	}
	if (Element.eKind == EFFECT_ELEMENT_KIND::TRAIL)
	{
		return Element.SourceRecipe.strRendererShape == "ribbon";
	}
	if (Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
		return Element.SourceRecipe.strRendererShape == "mesh" || Element.SourceRecipe.strRendererShape == "sprite";
	}
	return false;
}

/* G3's compiler-derived authoring family is intentionally separate from the
   Effect Tool's legacy six-way creation selector. It is a read-only
   classification of renderer shape, source blend evidence, and SubUV. */
enum class EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE : uint8_t
{
	UNKNOWN,
	SPRITE,
	MESH,
	DECAL,
	END
};

enum class EFFECT_GENERIC_AUTHORING_SUBUV_CLASS : uint8_t
{
	UNKNOWN,
	NONE,
	SUBUV,
	END
};

enum class EFFECT_GENERIC_AUTHORING_FAMILY : uint8_t
{
	SPRITE_ADDITIVE,
	SPRITE_TRANSLUCENT,
	MESH_TRANSLUCENT,
	SPRITE_TRANSLUCENT_SUBUV,
	MESH_ADDITIVE,
	SPRITE_ADDITIVE_SUBUV,
	MESH_MASKED,
	DECAL_TRANSLUCENT,
	SPRITE_MASKED,
	MESH_MASKED_SUBUV,
	MESH_TRANSLUCENT_SUBUV,
	DECAL_ADDITIVE,
	MESH_UNKNOWN,
	END
};

// 호출 위치 · Resolve_EffectGenericAuthoringFamily (반환값을 eShape에 저장)
// Element.SourceRecipe.strRendererShape == "sprite" 조건이 맞는 경우 EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::SPRITE를 반환한다.
inline EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE Resolve_EffectGenericAuthoringRendererShape(
	const EFFECT_ELEMENT_DESC& Element)
{
	if (Element.SourceRecipe.strRendererShape == "sprite")
	{
		return EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::SPRITE;
	}
	if (Element.SourceRecipe.strRendererShape == "mesh")
	{
		return EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::MESH;
	}
	if (Element.SourceRecipe.strRendererShape == "decal" || Element.eKind == EFFECT_ELEMENT_KIND::DECAL)
	{
		return EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::DECAL;
	}
	return EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::UNKNOWN;
}

// 호출 위치 · Resolve_EffectGenericAuthoringFamily (반환값을 eBlend에 저장)
// Element.Material.eRenderProfile가 EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ인 분기에서는 EFFECT_SOURCE_BLEND_CLASS::TRANSLUCENT를 반환한다. EFFECT_RENDER_PROFILE::ADDITIVE_ONE_SIDED_DEPTH_READ 분기의 결과는 EFFECT_SOURCE_BLEND_CLASS::ADDITIVE다.
inline EFFECT_SOURCE_BLEND_CLASS Resolve_EffectGenericAuthoringBlendClass(const EFFECT_ELEMENT_DESC& Element)
{
	if (Element.Material.SourceMaterial.eSourceBlendClass != EFFECT_SOURCE_BLEND_CLASS::UNKNOWN)
	{
		return Element.Material.SourceMaterial.eSourceBlendClass;
	}

	/* renderProfile is the compiler's bounded fallback when source evidence was
	   unavailable. Opaque is not guessed as Masked; only explicit source
	   evidence may make that claim. */
	switch (Element.Material.eRenderProfile)
	{
	case EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ:
	case EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ:
		return EFFECT_SOURCE_BLEND_CLASS::TRANSLUCENT;
	case EFFECT_RENDER_PROFILE::ADDITIVE_TWO_SIDED_DEPTH_READ:
	case EFFECT_RENDER_PROFILE::ADDITIVE_ONE_SIDED_DEPTH_READ:
		return EFFECT_SOURCE_BLEND_CLASS::ADDITIVE;
	case EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE:
	case EFFECT_RENDER_PROFILE::END:
	default:
		return EFFECT_SOURCE_BLEND_CLASS::UNKNOWN;
	}
}

// 호출 위치 · Resolve_EffectGenericAuthoringFamily (반환값을 eSubUV에 저장)
// strMode가 "none"이면 EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::NONE로 대응한다.
inline EFFECT_GENERIC_AUTHORING_SUBUV_CLASS Resolve_EffectGenericAuthoringSubUVClass(const EFFECT_ELEMENT_DESC& Element)
{
	const string& strMode = Element.Material.SourceMaterial.strSubUVMode;
	if (strMode == "none")
	{
		return EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::NONE;
	}
	if (strMode == "psuvim_random" || strMode == "psuvim_linear_blend" ||
		strMode == "psuvim_linear_blend_random_flip_square")
	{
		return EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::SUBUV;
	}
	return EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::UNKNOWN;
}

// 요소의 렌더러 형태를 해석해 대응하는 일반 저작 계열을 반환한다. 대응할 수 없는 형태는 END다.
inline EFFECT_GENERIC_AUTHORING_FAMILY Resolve_EffectGenericAuthoringFamily(const EFFECT_ELEMENT_DESC& Element)
{
	const EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE eShape = Resolve_EffectGenericAuthoringRendererShape(Element);
	const EFFECT_SOURCE_BLEND_CLASS eBlend = Resolve_EffectGenericAuthoringBlendClass(Element);
	const EFFECT_GENERIC_AUTHORING_SUBUV_CLASS eSubUV = Resolve_EffectGenericAuthoringSubUVClass(Element);

	if (eShape == EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::MESH && eBlend == EFFECT_SOURCE_BLEND_CLASS::UNKNOWN)
	{
		return EFFECT_GENERIC_AUTHORING_FAMILY::MESH_UNKNOWN;
	}
	// 판단 1. EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::UNKNOWN 상태에서는 호출자에게
	// EFFECT_GENERIC_AUTHORING_FAMILY::END를 반환한다.
	if (eSubUV == EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::UNKNOWN)
	{
		return EFFECT_GENERIC_AUTHORING_FAMILY::END;
	}

	if (eShape == EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::SPRITE)
	{
		if (eBlend == EFFECT_SOURCE_BLEND_CLASS::ADDITIVE)
		{
			return eSubUV == EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::SUBUV
					   ? EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_ADDITIVE_SUBUV
					   : EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_ADDITIVE;
		}
		if (eBlend == EFFECT_SOURCE_BLEND_CLASS::TRANSLUCENT)
		{
			return eSubUV == EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::SUBUV
					   ? EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_TRANSLUCENT_SUBUV
					   : EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_TRANSLUCENT;
		}
		if (eBlend == EFFECT_SOURCE_BLEND_CLASS::MASKED && eSubUV == EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::NONE)
		{
			return EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_MASKED;
		}
	}
	else if (eShape == EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::MESH)
	{
		if (eBlend == EFFECT_SOURCE_BLEND_CLASS::ADDITIVE && eSubUV == EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::NONE)
		{
			return EFFECT_GENERIC_AUTHORING_FAMILY::MESH_ADDITIVE;
		}
		if (eBlend == EFFECT_SOURCE_BLEND_CLASS::TRANSLUCENT)
		{
			return eSubUV == EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::SUBUV
					   ? EFFECT_GENERIC_AUTHORING_FAMILY::MESH_TRANSLUCENT_SUBUV
					   : EFFECT_GENERIC_AUTHORING_FAMILY::MESH_TRANSLUCENT;
		}
		if (eBlend == EFFECT_SOURCE_BLEND_CLASS::MASKED)
		{
			return eSubUV == EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::SUBUV
					   ? EFFECT_GENERIC_AUTHORING_FAMILY::MESH_MASKED_SUBUV
					   : EFFECT_GENERIC_AUTHORING_FAMILY::MESH_MASKED;
		}
	}
	else if (
		eShape == EFFECT_GENERIC_AUTHORING_RENDERER_SHAPE::DECAL &&
		eSubUV == EFFECT_GENERIC_AUTHORING_SUBUV_CLASS::NONE)
	{
		if (eBlend == EFFECT_SOURCE_BLEND_CLASS::ADDITIVE)
		{
			return EFFECT_GENERIC_AUTHORING_FAMILY::DECAL_ADDITIVE;
		}
		if (eBlend == EFFECT_SOURCE_BLEND_CLASS::TRANSLUCENT)
		{
			return EFFECT_GENERIC_AUTHORING_FAMILY::DECAL_TRANSLUCENT;
		}
	}
	return EFFECT_GENERIC_AUTHORING_FAMILY::END;
}

// eFamily의 EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_ADDITIVE 분기는 "Sprite Additive"로 대응한다. 별도 분기가 없는 값은 "Unknown"를 반환한다.
inline const char_t* Get_EffectGenericAuthoringFamilyLabel(const EFFECT_GENERIC_AUTHORING_FAMILY eFamily)
{
	switch (eFamily)
	{
	case EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_ADDITIVE:
		return "Sprite Additive";
	case EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_TRANSLUCENT:
		return "Sprite Translucent";
	case EFFECT_GENERIC_AUTHORING_FAMILY::MESH_TRANSLUCENT:
		return "Mesh Translucent";
	case EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_TRANSLUCENT_SUBUV:
		return "Sprite Translucent SubUV";
	case EFFECT_GENERIC_AUTHORING_FAMILY::MESH_ADDITIVE:
		return "Mesh Additive";
	case EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_ADDITIVE_SUBUV:
		return "Sprite Additive SubUV";
	case EFFECT_GENERIC_AUTHORING_FAMILY::MESH_MASKED:
		return "Mesh Masked";
	case EFFECT_GENERIC_AUTHORING_FAMILY::DECAL_TRANSLUCENT:
		return "Decal Translucent";
	case EFFECT_GENERIC_AUTHORING_FAMILY::SPRITE_MASKED:
		return "Sprite Masked";
	case EFFECT_GENERIC_AUTHORING_FAMILY::MESH_MASKED_SUBUV:
		return "Mesh Masked SubUV";
	case EFFECT_GENERIC_AUTHORING_FAMILY::MESH_TRANSLUCENT_SUBUV:
		return "Mesh Translucent SubUV";
	case EFFECT_GENERIC_AUTHORING_FAMILY::DECAL_ADDITIVE:
		return "Decal Additive";
	case EFFECT_GENERIC_AUTHORING_FAMILY::MESH_UNKNOWN:
		return "Mesh Unknown";
	case EFFECT_GENERIC_AUTHORING_FAMILY::END:
	default:
		return "Unknown";
	}
}

// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail (반환값을 eFidelity에 저장)
// 재질 실행 백엔드와 적용 상태를 기준으로 저작 이펙트 표현의 복원 수준을 분류한다.
inline EFFECT_AUTHORING_FIDELITY Get_EffectAuthoringFidelity(const EFFECT_MATERIAL_EXECUTION_DESC& Execution)
{
	/* StandardColorV1 is the shared PROJECT_TUNED category: its typed packet,
	   adapter and draw can be bit-exact internally while the source UE3
	   material graph remains unevaluated.  A future SOURCE_EXACT use needs a
	   separate, evidence-bearing fidelity field before this category can claim
	   EXACT. */
	if (Execution.bEnabled && Execution.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::STANDARD_COLOR_V1)
	{
		return EFFECT_AUTHORING_FIDELITY::APPROXIMATE;
	}
	if (Execution.bEnabled)
	{
		if (Execution.eFidelity == EFFECT_MATERIAL_EXECUTION_FIDELITY::PROJECT_TUNED_APPROX)
		{
			return EFFECT_AUTHORING_FIDELITY::PROJECT_TUNED_APPROX;
		}
		return EFFECT_AUTHORING_FIDELITY::EXACT;
	}
	if (Execution.bAuthoringApproximate)
	{
		return EFFECT_AUTHORING_FIDELITY::APPROXIMATE;
	}
	if (Execution.bFailClosed)
	{
		return EFFECT_AUTHORING_FIDELITY::INCOMPLETE;
	}
	return EFFECT_AUTHORING_FIDELITY::RECONSTRUCTED;
}

// eFidelity의 EFFECT_AUTHORING_FIDELITY::EXACT 분기는 "EXACT"로 대응한다. 별도 분기가 없는 값은 "UNKNOWN"를 반환한다.
inline const char_t* Get_EffectAuthoringFidelityLabel(const EFFECT_AUTHORING_FIDELITY eFidelity)
{
	// 판단 1. eFidelity의 각 값에 대응하는 문자열을 여기서 선택한다. EFFECT_AUTHORING_FIDELITY::EXACT에는 "EXACT"이 대응한다.
	switch (eFidelity)
	{
	case EFFECT_AUTHORING_FIDELITY::EXACT:
		return "EXACT";
	case EFFECT_AUTHORING_FIDELITY::RECONSTRUCTED:
		return "RECONSTRUCTED";
	case EFFECT_AUTHORING_FIDELITY::APPROXIMATE:
		return "APPROXIMATE";
	case EFFECT_AUTHORING_FIDELITY::PROJECT_TUNED_APPROX:
		return "PROJECT_TUNED_APPROX";
	case EFFECT_AUTHORING_FIDELITY::INCOMPLETE:
		return "INCOMPLETE";
	default:
		return "UNKNOWN";
	}
}

NS_END
