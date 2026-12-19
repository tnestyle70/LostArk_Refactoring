#pragma once

#include "Client_StdDefines.h"

// Warlord A/S/F/V native material programs with exact named source inputs.
// Runtime scene, depth and vertex-factory adapters are explicit in HLSL.
#include "EffectDataFormat.h"

NS_BEGIN(Client)

// Effect_WarlordNativeMaterial.h의 Build_WarlordNativeParameters에서 strName 값을 읽는다.
struct WARLORD_NATIVE_PARAMETER_DESC final
{
	string_view strName;
	uint32_t iRow;
	uint32_t iLane;
	bool bVector;
};
// Effect_WarlordNativeMaterial.h의 Has_WarlordNativeMaterialContract에서 bValue·strName 값을 읽는다.
struct WARLORD_NATIVE_SWITCH_DESC final
{
	string_view strName;
	bool bValue;
};
// Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_ElementResource에서 bNeedsDepthSample·bNeedsSceneColor 값을 읽는다.
struct WARLORD_NATIVE_PROGRAM_DESC final
{
	uint32_t iProfileIndex;
	string_view strRuntimeProfileId;
	string_view strSourceMaterialPath;
	string_view strParentMaterialPath;
	string_view strProfileId;
	bool bMesh;
	string_view strRendererShape;
	bool bNeedsSceneColor;
	bool bNeedsDepthSample;
	bool bNeedsTangentView;
	bool bDynamicVertexFactory;
	EFFECT_RENDER_PROFILE eRenderProfile;
	span<const string_view> TextureNames;
	span<const WARLORD_NATIVE_PARAMETER_DESC> Parameters;
	span<const WARLORD_NATIVE_SWITCH_DESC> StaticSwitches;
};

// Native material tables are compiled once; generators use native_material_tables.py.
// native-material-tables: ../Private/Effect_WarlordNativeMaterial_Tables.inl
extern const span<const WARLORD_NATIVE_PROGRAM_DESC> WARLORD_NATIVE_PROGRAMS;
// native-material-tables-end

// 대표 호출 위치 · Build_WarlordNativeParameters (runtimeId에 Source.strRuntimeShaderProfileId 전달)
// WARLORD_NATIVE_PROGRAMS를 순회해 조건에 맞는 항목의 &Program를 반환한다. 찾지 못하면 nullptr다.
inline const WARLORD_NATIVE_PROGRAM_DESC* Find_WarlordNativeProgram(const string_view runtimeId)
{
	// 판단 1. WARLORD_NATIVE_PROGRAMS의 항목이 조건을 만족하면 &Program을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& Program : WARLORD_NATIVE_PROGRAMS)
	{
		if (Program.strRuntimeProfileId == runtimeId)
		{
			return &Program;
		}
	}
	return nullptr;
}

// 대표 호출 위치 · Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_ElementResource (Output에 Staged.VSourceMaterialParameters 전달)
// Candidate 값을 인자 Output에 기록한다. Find_WarlordNativeProgram에 Source.strRuntimeShaderProfileId를 인자로 전달한다.
inline bool Build_WarlordNativeParameters(const EFFECT_SOURCE_MATERIAL_DESC& Source, array<float4_t, 32>& Output)
{
	const auto* Program = Find_WarlordNativeProgram(Source.strRuntimeShaderProfileId);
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
// Source, Parameters를 Build_WarlordNativeParameters에 전달하고 이 단계의 결과를 호출자에게 반환한다.
inline bool Has_WarlordNativeMaterialContract(const EFFECT_ELEMENT_DESC& Element)
{
	const auto& Source = Element.Material.SourceMaterial;
	const auto* Program = Find_WarlordNativeProgram(Source.strRuntimeShaderProfileId);
	// 판단 1. Program의 멤버 bMesh에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Program || Element.Material.Execution.bEnabled || Element.Material.eRenderProfile != Program->eRenderProfile ||
		Element.eKind != (Program->strRendererShape == "screenPost" ? EFFECT_ELEMENT_KIND::SCREEN_POST
																	: EFFECT_ELEMENT_KIND::PARTICLE) ||
		!Element.SourceRecipe.bEnabled || Element.Material.strSourceMaterialPath != Program->strSourceMaterialPath ||
		Element.SourceRecipe.strRendererShape != Program->strRendererShape)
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
	// These vertex programs consume the recovered native COLOR stream and bounds.
	if (Program->iProfileIndex == 418u || Program->iProfileIndex == 446u)
	{
		const string_view asset = Program->iProfileIndex == 418u
									  ? "Effect/Warlord/FullRestore/Meshes/fm_d_berchain_06.wmodel"
									  : "Effect/Warlord/FullRestore/Meshes/fm_d_electric_05_vertexcolor.wmodel";
		if (std::count_if(
				Element.ResourceBindings.begin(),
				Element.ResourceBindings.end(),
				[&](const auto& B)
				{
					return B.strSlotId == "meshModel" && B.strAssetId == asset;
				}) != 1)
		{
			return false;
		}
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
	return Build_WarlordNativeParameters(Source, Parameters);
}
NS_END
