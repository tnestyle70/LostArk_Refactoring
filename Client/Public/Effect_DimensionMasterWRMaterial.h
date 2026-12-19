#pragma once

#include "Client_StdDefines.h"

// Explicit selected W/R unlit material branches. Engine prefix/fog/depth adapters
// are in Shader_EffectDimensionMasterWRNative.hlsli, not unnamed JSON fallbacks.
#include "EffectDataFormat.h"

NS_BEGIN(Client)

// Effect_DimensionMasterWRMaterial.h의 Build_DimensionMasterWRParameters에서 strName 값을 읽는다.
struct DIMENSIONMASTER_WR_PARAMETER_DESC final
{
	string_view strName;
	uint32_t iRow;
	uint32_t iLane;
	bool bVector;
};
// Effect_DimensionMasterWRMaterial.h의 Has_DimensionMasterWRMaterialContract에서 bValue·strName 값을 읽는다.
struct DIMENSIONMASTER_WR_SWITCH_DESC final
{
	string_view strName;
	bool bValue;
};
// Effect_DimensionMasterWRMaterial.h의 Build_DimensionMasterWRParameters에서 Parameters 값을 읽는다.
struct DIMENSIONMASTER_WR_PROGRAM_DESC final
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
	span<const DIMENSIONMASTER_WR_PARAMETER_DESC> Parameters;
	span<const DIMENSIONMASTER_WR_SWITCH_DESC> StaticSwitches;
};

// Native material tables are compiled once; generators use native_material_tables.py.
// native-material-tables: ../Private/Effect_DimensionMasterWRMaterial_Tables.inl
// native-material-public-constants-begin
inline constexpr uint32_t DIMENSIONMASTER_WR_260_CPU_ROTATION_ROW = 13u;
// native-material-public-constants-end
extern const span<const DIMENSIONMASTER_WR_PROGRAM_DESC> DIMENSIONMASTER_WR_PROGRAMS;
// native-material-tables-end

// 대표 호출 위치 · Build_DimensionMasterWRParameters (runtimeId에 Source.strRuntimeShaderProfileId 전달)
// DIMENSIONMASTER_WR_PROGRAMS를 순회해 조건에 맞는 항목의 &Program를 반환한다. 찾지 못하면 nullptr다.
inline const DIMENSIONMASTER_WR_PROGRAM_DESC* Find_DimensionMasterWRProgram(const string_view runtimeId)
{
	// 판단 1. DIMENSIONMASTER_WR_PROGRAMS의 항목이 조건을 만족하면 &Program을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& Program : DIMENSIONMASTER_WR_PROGRAMS)
	{
		if (Program.strRuntimeProfileId == runtimeId)
		{
			return &Program;
		}
	}
	return nullptr;
}

// 대표 호출 위치 · Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_ElementResource (Output에 Staged.VSourceMaterialParameters 전달)
// Candidate 값을 인자 Output에 기록한다. Find_DimensionMasterWRProgram에 Source.strRuntimeShaderProfileId를 인자로 전달한다.
inline bool Build_DimensionMasterWRParameters(const EFFECT_SOURCE_MATERIAL_DESC& Source, array<float4_t, 32>& Output)
{
	const auto* Program = Find_DimensionMasterWRProgram(Source.strRuntimeShaderProfileId);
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
	if (Program->iProfileIndex == 260u)
	{
		// Source FMaterialUniformExpressionSine evaluates this material-only
		// rotation on the CPU before upload, including edited rotator values.
		const float fDissolveRadians = Candidate[1u].w * 0.25f;
		auto& Rotation = Candidate[DIMENSIONMASTER_WR_260_CPU_ROTATION_ROW];
		Rotation.x = std::cos(fDissolveRadians);
		Rotation.y = std::sin(fDissolveRadians);
	}
	Output = Candidate;
	return true;
}

// 대표 호출 위치 · Effect_Object.cpp의 Requires_ParticleSceneColor
// Source, Parameters를 Build_DimensionMasterWRParameters에 전달하고 이 단계의 결과를 호출자에게 반환한다.
inline bool Has_DimensionMasterWRMaterialContract(const EFFECT_ELEMENT_DESC& Element)
{
	const auto& Source = Element.Material.SourceMaterial;
	const auto* Program = Find_DimensionMasterWRProgram(Source.strRuntimeShaderProfileId);
	// 판단 1. Program의 멤버 bMesh에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Program || Element.Material.Execution.bEnabled || Element.Material.Execution.bFailClosed ||
		Element.Material.eRenderProfile != Program->eRenderProfile ||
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
	return Build_DimensionMasterWRParameters(Source, Parameters);
}
NS_END
