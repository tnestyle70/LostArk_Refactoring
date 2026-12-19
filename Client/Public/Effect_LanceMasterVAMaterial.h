#pragma once

#include "Client_StdDefines.h"

// Explicit selected LanceMasterVA source material branches. Engine prefix/fog/depth adapters
// are in Shader_EffectLanceMasterVANative.hlsli, not unnamed JSON fallbacks.
#include "EffectDataFormat.h"

NS_BEGIN(Client)

// Effect_LanceMasterVAMaterial.h의 Build_LanceMasterVAParameters에서 strName 값을 읽는다.
struct LANCEMASTER_VA_PARAMETER_DESC final
{
	string_view strName;
	uint32_t iRow;
	uint32_t iLane;
	bool bVector;
};
// Effect_LanceMasterVAMaterial.h의 Has_LanceMasterVAMaterialContract에서 bValue·strName 값을 읽는다.
struct LANCEMASTER_VA_SWITCH_DESC final
{
	string_view strName;
	bool bValue;
};
// Effect_LanceMasterVAMaterial.h의 Has_LanceMasterVAModelCueMaterialContract에서 iProfileIndex·strSourceMaterialPath 값을 읽는다.
struct LANCEMASTER_VA_PROGRAM_DESC final
{
	uint32_t iProfileIndex;
	string_view strRuntimeProfileId;
	string_view strSourceMaterialPath;
	string_view strParentMaterialPath;
	string_view strProfileId;
	bool bMesh;
	bool bModelCue;
	string_view strRendererShape;
	bool bNeedsSceneColor;
	bool bNeedsDepthSample;
	bool bNeedsTangentView;
	bool bDynamicVertexFactory;
	EFFECT_RENDER_PROFILE eRenderProfile;
	span<const string_view> TextureNames;
	span<const LANCEMASTER_VA_PARAMETER_DESC> Parameters;
	span<const LANCEMASTER_VA_SWITCH_DESC> StaticSwitches;
};

// Native material tables are compiled once; generators use native_material_tables.py.
// native-material-tables: ../Private/Effect_LanceMasterVAMaterial_Tables.inl
extern const span<const LANCEMASTER_VA_PROGRAM_DESC> LANCEMASTER_VA_PROGRAMS;
// native-material-tables-end

// 호출 위치 · Has_LanceMasterVAMaterialContract 내부 람다 (Program에 Program->iProfileIndex 전달)
// 창술사 VA 프로그램 번호마다 정해진 정적 메시 에셋 ID를 비교한다. 등록되지 않은 번호나 다른 에셋 경로는 거절한다.
inline bool Has_LanceVAStaticSourceAsset(uint32_t Program, const string& AssetId)
{
	switch (Program)
	{
	case 781u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/LV_MATTE/sky_mirror_sm.section0.wmodel";
	case 782u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01a_sm.section0.wmodel";
	case 783u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01a_sm.section1.wmodel";
	case 784u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section9.wmodel" ||
			   AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01a_sm.section2.wmodel";
	case 785u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01a_sm.section3.wmodel";
	case 786u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01b_sm.section0.wmodel";
	case 787u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01b_sm.section1.wmodel";
	case 788u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01b_sm.section2.wmodel";
	case 789u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01c_sm.section0.wmodel";
	case 790u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section0.wmodel";
	case 791u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section1.wmodel";
	case 792u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section2.wmodel";
	case 793u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section3.wmodel";
	case 794u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section4.wmodel";
	case 795u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section5.wmodel";
	case 796u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section6.wmodel";
	case 797u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section7.wmodel";
	case 798u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section8.wmodel";
	case 799u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section10.wmodel";
	case 800u:
		return AssetId == "Effect/LanceMaster/Meshes/Native/BG_GDOGODS_C/bg_gdogods_skillfloor01_sm.section11.wmodel";
	default:
		return false;
	}
}

// 대표 호출 위치 · Build_LanceMasterVAParameters (runtimeId에 Source.strRuntimeShaderProfileId 전달)
// LANCEMASTER_VA_PROGRAMS를 순회해 조건에 맞는 항목의 &Program를 반환한다. 찾지 못하면 nullptr다.
inline const LANCEMASTER_VA_PROGRAM_DESC* Find_LanceMasterVAProgram(const string_view runtimeId)
{
	// 판단 1. LANCEMASTER_VA_PROGRAMS의 항목이 조건을 만족하면 &Program을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& Program : LANCEMASTER_VA_PROGRAMS)
	{
		if (Program.strRuntimeProfileId == runtimeId)
		{
			return &Program;
		}
	}
	return nullptr;
}

// 대표 호출 위치 · Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_ElementResource (Output에 Staged.LanceVASourceMaterialParameters 전달)
// Candidate 값을 인자 Output에 기록한다. Find_LanceMasterVAProgram에 Source.strRuntimeShaderProfileId를 인자로 전달한다.
inline bool Build_LanceMasterVAParameters(const EFFECT_SOURCE_MATERIAL_DESC& Source, array<float4_t, 32>& Output)
{
	const auto* Program = Find_LanceMasterVAProgram(Source.strRuntimeShaderProfileId);
	// 판단 1. Program의 멤버 Parameters에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Program || !Source.bEnabled || Source.strProfileId != Program->strProfileId ||
		Source.strParentMaterialPath != Program->strParentMaterialPath)
	{
		return false;
	}
	array<float4_t, 32> Candidate{};
	const auto vectorCount = std::count_if(
		Program->Parameters.begin(),
		Program->Parameters.end(),
		[](const auto& P)
		{
			return P.bVector;
		});
	if (Source.Vectors.size() != static_cast<size_t>(vectorCount) ||
		Source.Scalars.size() != Program->Parameters.size() - static_cast<size_t>(vectorCount))
	{
		return false;
	}
	for (const auto& P : Program->Parameters)
	{
		if (P.bVector)
		{
			const auto count = std::count_if(
				Source.Vectors.begin(),
				Source.Vectors.end(),
				[&](const auto& V)
				{
					return V.strName == P.strName;
				});
			if (count != 1)
			{
				return false;
			}
			const auto it = std::find_if(
				Source.Vectors.begin(),
				Source.Vectors.end(),
				[&](const auto& V)
				{
					return V.strName == P.strName;
				});
			const auto& V = it->vValue;
			// 판단 2. V.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(V.x) || !std::isfinite(V.y) || !std::isfinite(V.z) || !std::isfinite(V.w))
			{
				return false;
			}
			Candidate[P.iRow] = V;
		}
		else
		{
			const auto count = std::count_if(
				Source.Scalars.begin(),
				Source.Scalars.end(),
				[&](const auto& V)
				{
					return V.strName == P.strName;
				});
			if (count != 1)
			{
				return false;
			}
			const auto it = std::find_if(
				Source.Scalars.begin(),
				Source.Scalars.end(),
				[&](const auto& V)
				{
					return V.strName == P.strName;
				});
			if (!std::isfinite(it->fValue))
			{
				return false;
			}
			auto& V = Candidate[P.iRow];
			if (P.iLane == 0u)
			{
				V.x = it->fValue;
			}
			else if (P.iLane == 1u)
			{
				V.y = it->fValue;
			}
			else if (P.iLane == 2u)
			{
				V.z = it->fValue;
			}
			else
			{
				V.w = it->fValue;
			}
		}
	}
	Output = Candidate;
	return true;
}

// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Build_NativeScreenPost
// Source, Parameters를 Build_LanceMasterVAParameters에 전달하고 이 단계의 결과를 호출자에게 반환한다.
inline bool Has_LanceMasterVAMaterialContract(const EFFECT_ELEMENT_DESC& Element)
{
	const auto& Source = Element.Material.SourceMaterial;
	const auto* Program = Find_LanceMasterVAProgram(Source.strRuntimeShaderProfileId);
	// 판단 1. Program의 멤버 strRendererShape에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Program || Program->bModelCue || Element.Material.Execution.bEnabled ||
		Element.Material.Execution.bFailClosed || Element.Material.eRenderProfile != Program->eRenderProfile ||
		Element.Material.strSourceMaterialPath != Program->strSourceMaterialPath)
	{
		return false;
	}
	const bool bStaticAction = Program->strRendererShape == "staticMesh";
	if (bStaticAction)
	{
		const auto& Attachment = Element.ActionCueAttachment;
		if (Element.eKind != EFFECT_ELEMENT_KIND::MESH || Element.SourceRecipe.bEnabled || !Attachment.bEnabled ||
			Attachment.bFollow || Attachment.eOrientation != EFFECT_ATTACHMENT_ORIENTATION::BONE ||
			Attachment.strSourceAnchorSlotId != "EffectRoot" || Attachment.strRuntimeAnchorSlotId != "root" ||
			!Attachment.strRuntimeBoneName.empty() || Attachment.fSnapshotRootSourceBasisYawDegrees != -90.f ||
			Element.Detail.Mesh.bUseModelMaterial || Element.Detail.Mesh.fModelPreScale != .01f)
		{
			return false;
		}
		if (std::count_if(
				Element.ResourceBindings.begin(),
				Element.ResourceBindings.end(),
				[&](const auto& B)
				{
					return B.strSlotId == "meshModel" &&
						   Has_LanceVAStaticSourceAsset(Program->iProfileIndex, B.strAssetId);
				}) != 1)
		{
			return false;
		}
	}
	else if (
		Element.eKind != (Program->strRendererShape == "screenPost" ? EFFECT_ELEMENT_KIND::SCREEN_POST
																	: EFFECT_ELEMENT_KIND::PARTICLE) ||
		!Element.SourceRecipe.bEnabled || Element.SourceRecipe.strRendererShape != Program->strRendererShape)
	{
		return false;
	}
	const auto meshCount = std::count_if(
		Element.ResourceBindings.begin(),
		Element.ResourceBindings.end(),
		[](const auto& B)
		{
			return B.strSlotId == "meshModel" && !B.strAssetId.empty();
		});
	if (meshCount != (Program->bMesh ? 1 : 0))
	{
		return false;
	}
	if (Source.Textures.size() != Program->TextureNames.size() ||
		Source.StaticSwitches.size() != Program->StaticSwitches.size())
	{
		return false;
	}
	for (const auto name : Program->TextureNames)
	{
		if (std::count_if(
				Source.Textures.begin(),
				Source.Textures.end(),
				[&](const auto& T)
				{
					return T.strName == name && !T.strAssetId.empty() && !T.strSourceObjectPath.empty();
				}) != 1)
		{
			return false;
		}
	}
	for (const auto& S : Program->StaticSwitches)
	{
		if (std::count_if(
				Source.StaticSwitches.begin(),
				Source.StaticSwitches.end(),
				[&](const auto& V)
				{
					return V.strName == S.strName && V.bValue == S.bValue;
				}) != 1)
		{
			return false;
		}
	}
	array<float4_t, 32> Parameters{};
	return Build_LanceMasterVAParameters(Source, Parameters);
}
// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// Cue.Material가 유효해야 Build_LanceMasterVAParameters의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
inline bool Has_LanceMasterVAModelCueMaterialContract(const EFFECT_MODEL_CUE_DESC& Cue)
{
	if (!Cue.Material)
	{
		return false;
	}
	const auto& Material = *Cue.Material;
	const auto& Source = Material.SourceMaterial;
	const auto* Program = Find_LanceMasterVAProgram(Source.strRuntimeShaderProfileId);
	// 판단 1. Program의 멤버 strSourceMaterialPath에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Program || !Program->bModelCue || Material.Execution.bEnabled || Material.Execution.bFailClosed ||
		Material.eRenderProfile != Program->eRenderProfile ||
		Material.strSourceMaterialPath != Program->strSourceMaterialPath ||
		Source.Textures.size() != Program->TextureNames.size() ||
		Source.StaticSwitches.size() != Program->StaticSwitches.size())
	{
		return false;
	}
	const string_view expected = Program->strSourceMaterialPath == "sk_flm_hor_01.mat.sk_flm_hor_01_01_mi_dead"
									 ? "Effect/LanceMaster/Models/SK_FLM_HOR_00/sk_flm_hor_00_sk.section0.wmodel"
								 : Program->strSourceMaterialPath == "sk_flm_hor_01.mat.sk_flm_hor_01_02_mi_dead"
									 ? "Effect/LanceMaster/Models/SK_FLM_HOR_00/sk_flm_hor_00_sk.section1.wmodel"
								 : Program->strSourceMaterialPath == "sk_flm_hor_01.mat.sk_flm_hor_01_03_dead"
									 ? "Effect/LanceMaster/Models/SK_FLM_HOR_00/sk_flm_hor_00_sk.section2.wmodel"
									 : "Effect/LanceMaster/Models/SK_FLM_HOR_00/sk_flm_hor_00_sk.section3.wmodel";
	const bool bTDragon = Program->iProfileIndex == 1360u &&
						  Program->strSourceMaterialPath == "fx_m_mi_t_00.fx_mi.fx_t_me_master_02_01_sk_dt_tr";
	if (bTDragon)
	{
		if (Cue.strModelAssetId != "Effect/LanceMaster/Models/SK_FLM_GDR_01/sk_flm_pmshb_00_sk.section0.wmodel" &&
			Cue.strModelAssetId != "Effect/LanceMaster/Models/SK_FLM_GDR_01/sk_flm_pmshb_00_sk.section1.wmodel")
		{
			return false;
		}
		if (Cue.strClipName != "sk_dragoncleave_03")
		{
			return false;
		}
	}
	else if (Cue.strModelAssetId != expected)
	{
		return false;
	}
	for (const auto name : Program->TextureNames)
	{
		if (std::count_if(
				Source.Textures.begin(),
				Source.Textures.end(),
				[&](const auto& T)
				{
					return T.strName == name && !T.strAssetId.empty() && !T.strSourceObjectPath.empty();
				}) != 1)
		{
			return false;
		}
	}
	for (const auto& S : Program->StaticSwitches)
	{
		if (std::count_if(
				Source.StaticSwitches.begin(),
				Source.StaticSwitches.end(),
				[&](const auto& V)
				{
					return V.strName == S.strName && V.bValue == S.bValue;
				}) != 1)
		{
			return false;
		}
	}
	array<float4_t, 32> Parameters{};
	return Build_LanceMasterVAParameters(Source, Parameters);
}
NS_END
