#pragma once

#include "Engine_Defines.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)

inline constexpr uint32_t EFFECT_AUTHORING_FORMAT_VERSION = 13u;
inline constexpr uint32_t EFFECT_AUTHORING_MIN_SUPPORTED_VERSION = 3u;
inline constexpr uint32_t EFFECT_SOURCE_CONTRACT_FORMAT_VERSION = 14u;
inline constexpr uint32_t EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION = 15u;
inline constexpr uint32_t EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION = 1u;
inline constexpr uint32_t EFFECT_AUTHORING_MAX_SUPPORTED_VERSION = EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION;

enum class EFFECT_ELEMENT_KIND : uint8_t
{
	MESH,
	SPRITE,
	PARTICLE,
	DECAL,
	TRAIL,
	LIGHT,
	SCREEN_POST,
	END
};

enum class EFFECT_RENDERER_TYPE : uint8_t
{
	STANDALONE_MESH,
	LEGACY_STANDALONE_SPRITE,
	MESH_PARTICLE,
	SPRITE_PARTICLE,
	DECAL_PARTICLE,
	ANIM_TRAIL,
	CASCADE_RIBBON,
	LIGHT_PARTICLE,
	SCREEN_POST,
	END
};

enum class EFFECT_SOURCE_SPACE : uint8_t
{
	CLIENT_METERS_V1,
	UE3_CASCADE_V1,
	SCREEN_SPACE_V1,
	END
};

// EFFECT_ELEMENT_DESC가 Renderer 멤버로 함께 보관하는 상태다. eType, eSourceSpace 값은 이 멤버에 속한다.
struct EFFECT_RENDERER_DESC final
{
	EFFECT_RENDERER_TYPE eType = EFFECT_RENDERER_TYPE::END;
	EFFECT_SOURCE_SPACE eSourceSpace = EFFECT_SOURCE_SPACE::END;
};

enum class EFFECT_RESOURCE_SLOT : uint8_t
{
	MESH_MODEL,
	BASE_TEXTURE,
	NOISE_TEXTURE,
	MASK_TEXTURE,
	EMISSIVE_TEXTURE,
	DISSOLVE_TEXTURE,
	/* Second layer of the three slots the original Cascade materials actually
	   duplicate: diff_tex1/diff_tex2, opacity_tex/alpha_tex and
	   uv_noise_tex/uv_noise_01_tex. Appended after DISSOLVE_TEXTURE so the
	   existing serialized slot token order stays stable. */
	BASE2_TEXTURE,
	MASK2_TEXTURE,
	NOISE2_TEXTURE,
	END
};

enum class EFFECT_RESOURCE_FILE_KIND : uint8_t
{
	MODEL,
	TEXTURE,
	END
};

enum class EFFECT_RENDER_PROFILE : uint8_t
{
	OPAQUE_BACK_DEPTH_WRITE,
	ALPHA_TWO_SIDED_DEPTH_READ,
	ADDITIVE_TWO_SIDED_DEPTH_READ,
	ALPHA_ONE_SIDED_DEPTH_READ,
	ADDITIVE_ONE_SIDED_DEPTH_READ,
	MULTIPLY_ONE_SIDED_DEPTH_READ,
	END
};

// Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource에서 지역 선언에 쓰고, Effect_Tool_ResourceBrowser.cpp의 EffectToolDetail::Resource_FileKind에서 매개변수로 받는다.
struct EFFECT_RESOURCE_BINDING_DESC final
{
	string strSlotId;
	string strAssetId;
};

inline constexpr string_view EFFECT_MATERIAL_EXECUTION_LANE_STABLE_SLOT_PREFIX = "materialExecutionLane:";
inline constexpr string_view EFFECT_SOURCE_MATERIAL_TEXTURE_STABLE_SLOT_PREFIX = "sourceMaterialTexture:";

// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots (반환값을 strSlotId에 저장)
// EFFECT_MATERIAL_EXECUTION_LANE_STABLE_SLOT_PREFIX 접두사를 항목 식별값과 결합해 호출자가 사용할 안정 ID를 만든다.
inline string Build_EffectMaterialExecutionLaneStableSlotId(const string_view strLaneId)
{
	return string(EFFECT_MATERIAL_EXECUTION_LANE_STABLE_SLOT_PREFIX) + string(strLaneId);
}

// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Try_ParseMaterialExecutionLaneSlotId
// strOutLaneId.empty()의 참·거짓을 반전해 반환한다.
inline bool_t Try_ParseEffectMaterialExecutionLaneStableSlotId(const string_view strSlotId, string_view& strOutLaneId)
{
	if (strSlotId.size() <= EFFECT_MATERIAL_EXECUTION_LANE_STABLE_SLOT_PREFIX.size() ||
		0 != strSlotId.compare(
				 0u,
				 EFFECT_MATERIAL_EXECUTION_LANE_STABLE_SLOT_PREFIX.size(),
				 EFFECT_MATERIAL_EXECUTION_LANE_STABLE_SLOT_PREFIX))
	{
		strOutLaneId = {};
		return false;
	}
	strOutLaneId = strSlotId.substr(EFFECT_MATERIAL_EXECUTION_LANE_STABLE_SLOT_PREFIX.size());
	return !strOutLaneId.empty();
}

// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots (strParameterName에 Texture.strName 전달)
// EFFECT_SOURCE_MATERIAL_TEXTURE_STABLE_SLOT_PREFIX 접두사를 항목 식별값과 결합해 호출자가 사용할 안정 ID를 만든다.
inline string Build_EffectSourceMaterialTextureStableSlotId(const string_view strParameterName)
{
	return string(EFFECT_SOURCE_MATERIAL_TEXTURE_STABLE_SLOT_PREFIX) + string(strParameterName);
}

// 호출 위치 · Effect_Tool_MaterialDetail.cpp의 EffectToolDetail::Find_SourceMaterialTexture
// strOutParameterName.empty()의 참·거짓을 반전해 반환한다.
inline bool_t Try_ParseEffectSourceMaterialTextureStableSlotId(
	const string_view strSlotId, string_view& strOutParameterName)
{
	if (strSlotId.size() <= EFFECT_SOURCE_MATERIAL_TEXTURE_STABLE_SLOT_PREFIX.size() ||
		0 != strSlotId.compare(
				 0u,
				 EFFECT_SOURCE_MATERIAL_TEXTURE_STABLE_SLOT_PREFIX.size(),
				 EFFECT_SOURCE_MATERIAL_TEXTURE_STABLE_SLOT_PREFIX))
	{
		strOutParameterName = {};
		return false;
	}
	strOutParameterName = strSlotId.substr(EFFECT_SOURCE_MATERIAL_TEXTURE_STABLE_SLOT_PREFIX.size());
	return !strOutParameterName.empty();
}

NS_END
