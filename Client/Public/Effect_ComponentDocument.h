#pragma once

#include "Client_Defines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Client)

// Loading_EffectCatalog.cpp의 EffectCatalogSource::Parse_Component에서 지역 선언에 쓰고, Effect_Tool_Editing.cpp의 CEffect_Tool::Try_SelectEmitter에서 매개변수로 받는다.
struct EFFECT_COMPONENT_EMITTER_DESC final
{
	string strEmitterId;
	string strElementId;
	uint32_t iSourceElementIndex = 0u;
	string strRendererType;
	bool_t bVisible = true;
	uint32_t iResourceBindingCount = 0u;
	uint32_t iModuleCount = 0u;
};

// Loading_EffectCatalog.cpp의 EffectCatalogSource::Parse_Component에서 지역 선언에 쓰는 형식이다.
struct EFFECT_COMPONENT_DESC final
{
	string strComponentAssetId;
	string strDisplayName;
	string strComponentType;
	string strSourceEffectAssetId;
	string strSourceGroupId;
	vector<string> SourceNodes;
	string strSourceElementSha256;
	vector<EFFECT_COMPONENT_EMITTER_DESC> Emitters;
	EFFECT_DOCUMENT_DESC Document;
};

// Loading_EffectCatalog.cpp의 EffectCatalogSource::Parse_Assembly에서 지역 선언에 쓰고, Effect_Tool_Detail.cpp의 CEffect_Tool::Render_ComponentSelectionDetail에서 매개변수로 받는다.
struct EFFECT_COMPONENT_CUE_DESC final
{
	string strCueId;
	string strComponentAssetId;
	f32_t fStartDelaySeconds = 0.f;
	bool_t bVisible = true;
	string strAnchorSlotId = "root";
	EFFECT_TRANSFORM_DESC LocalTransform;
};

// Loading_EffectCatalog.cpp의 EffectCatalogSource::Parse_Assembly에서 지역 선언에 쓰고, EffectCatalogSource::Compile_Assembly에서 매개변수로 받는다.
struct EFFECT_ASSEMBLY_DESC final
{
	string strEffectAssetId;
	string strDisplayName;
	uint32_t iSourceAuthoringVersion = 0u;
	string strSourceDocumentSha256;
	string strSourceDocumentFileSha256;
	EFFECT_PARTICLE_SYSTEM_DESC ParticleSystem;
	vector<EFFECT_MODEL_CUE_DESC> ModelCues;
	vector<EFFECT_OWNER_CONTROL_DESC> OwnerControls;
	vector<EFFECT_COMPONENT_CUE_DESC> ComponentCues;
};

NS_END
