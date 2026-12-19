#pragma once

#include "Client_StdDefines.h"

// Explicit selected Artist source material branches. Engine prefix/fog/depth adapters
// are in Shader_EffectArtistNative.hlsli, not unnamed JSON fallbacks.
#include "EffectDataFormat.h"

NS_BEGIN(Client)

// Effect_ArtistMaterial.h의 Build_ArtistParameters에서 strName 값을 읽는다.
struct ARTIST_PARAMETER_DESC final
{
	string_view strName;
	uint32_t iRow;
	uint32_t iLane;
	bool bVector;
};
// Effect_ArtistMaterial.h의 Has_ArtistMaterialContract에서 bValue·strName 값을 읽는다.
struct ARTIST_SWITCH_DESC final
{
	string_view strName;
	bool bValue;
};
// Effect_ArtistMaterial.h의 Has_ArtistMaterialContract에서 bMesh·iProfileIndex 값을 읽는다.
struct ARTIST_PROGRAM_DESC final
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
	span<const ARTIST_PARAMETER_DESC> Parameters;
	span<const ARTIST_SWITCH_DESC> StaticSwitches;
	bool bSourceTransformMesh = false;
	bool bUsesOneLayerDistortion = false;
};

// Native material tables are compiled once; generators use native_material_tables.py.
// native-material-tables: ../Private/Effect_ArtistMaterial_Tables.inl
extern const span<const ARTIST_PROGRAM_DESC> ARTIST_PROGRAMS;
// native-material-tables-end

// 대표 호출 위치 · Build_ArtistParameters (runtimeId에 Source.strRuntimeShaderProfileId 전달)
// ARTIST_PROGRAMS를 순회해 조건에 맞는 항목의 &Program를 반환한다. 찾지 못하면 nullptr다.
inline const ARTIST_PROGRAM_DESC* Find_ArtistProgram(const string_view runtimeId)
{
	// 판단 1. ARTIST_PROGRAMS의 항목이 조건을 만족하면 &Program을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& Program : ARTIST_PROGRAMS)
	{
		if (Program.strRuntimeProfileId == runtimeId)
		{
			return &Program;
		}
	}
	return nullptr;
}

// The shared native carrier namespace is admitted by its generated descriptor.
// Unregistered values fail closed; installing another class movie does not need
// to edit a second numeric upper bound in every decal/trail/screen-post caller.
// 대표 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Decal (profile에 Resource.iSourceMaterialProfile 전달)
// profile 값이 2304u 미만인 경우 nullptr를 반환한다. ARTIST_PROGRAMS를 순회해 조건에 맞는 항목의 &Program를 반환한다. 찾지 못하면 nullptr다.
inline const ARTIST_PROGRAM_DESC* Find_ArtistNativeCarrierProgram(const uint32_t profile)
{
	if (profile < 2304u)
	{
		return nullptr;
	}
	// 판단 1. ARTIST_PROGRAMS의 항목이 조건을 만족하면 &Program을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& Program : ARTIST_PROGRAMS)
	{
		if (Program.iProfileIndex == profile)
		{
			return &Program;
		}
	}
	return nullptr;
}

// 대표 호출 위치 · Build_ArtistMaterialTrackBindings (Source에 Element.Material.SourceMaterial 전달)
// Candidate 값을 인자 Output에 기록한다. Find_ArtistProgram에 Source.strRuntimeShaderProfileId를 인자로 전달한다.
inline bool Build_ArtistParameters(const EFFECT_SOURCE_MATERIAL_DESC& Source, array<float4_t, 32>& Output)
{
	const auto* Program = Find_ArtistProgram(Source.strRuntimeShaderProfileId);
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

// The native program owns the named parameter packing. Curves reuse those exact lanes.
// 대표 호출 위치 · Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_ElementResource (Bindings에 Staged.ArtistMaterialTrackBindings 전달)
// Candidate의 값을 출력 참조 Bindings로 옮긴다.
inline bool Build_ArtistMaterialTrackBindings(
	const EFFECT_ELEMENT_DESC& Element, vector<ARTIST_PARAMETER_DESC>& Bindings, string& Error)
{
	// 판단 1. Element.SourceTransformTrack의 멤버 MaterialParameterTracks에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Element.SourceTransformTrack || Element.SourceTransformTrack->MaterialParameterTracks.empty())
	{
		Bindings.clear();
		return true;
	}
	const auto& Tracks = Element.SourceTransformTrack->MaterialParameterTracks;
	const auto* Program = Find_ArtistProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);
	array<float4_t, 32u> Parameters;
	const bool bSourceMesh =
		Program && Element.eKind == EFFECT_ELEMENT_KIND::MESH && Program->bMesh && Program->bSourceTransformMesh;
	// LocalDecal already binds the same named native parameter packet at the
	// document source clock. Keep that carrier's existing SourceRecipe contract.
	const bool bSourceDecal = Program && Element.eKind == EFFECT_ELEMENT_KIND::DECAL && !Program->bMesh &&
							  !Program->bModelCue && Program->strRuntimeProfileId.starts_with("effect.ue3.kouku-") &&
							  Program->strRendererShape == "decal" && Element.SourceRecipe.bEnabled &&
							  Element.SourceRecipe.strRendererShape == "decal";
	const bool bSourceScreenPost = Program && Element.eKind == EFFECT_ELEMENT_KIND::SCREEN_POST && !Program->bMesh &&
								   !Program->bModelCue && Program->strRendererShape == "screenPost" &&
								   Element.Detail.ScreenPost.bEnabled && Element.SourceRecipe.bEnabled &&
								   Element.SourceRecipe.strRendererShape == "screenPost";
	// 판단 2. Element.SourceTransformTrack->fSourceTimeOriginSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값
	// 비교로 걸러지지 않는다.
	if ((!bSourceMesh && !bSourceDecal && !bSourceScreenPost) || Tracks.size() > 64u ||
		!std::isfinite(Element.SourceTransformTrack->fSourceTimeOriginSeconds) ||
		!Build_ArtistParameters(Element.Material.SourceMaterial, Parameters))
	{
		Error = "Source material parameter tracks require an admitted native Mesh, LocalDecal or ScreenPost material.";
		return false;
	}
	vector<ARTIST_PARAMETER_DESC> Candidate;
	// 판단 3. Candidate에 넣을 값은 Tracks의 각 항목에서 가져온다.
	for (const auto& Track : Tracks)
	{
		const auto Parameter = std::find_if(
			Program->Parameters.begin(),
			Program->Parameters.end(),
			[&](const auto& Value)
			{
				return Value.strName == Track.strName && Value.bVector == Track.bVector;
			});
		// 판단 3-1. Program->Parameters의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Parameter == Program->Parameters.end() || Parameter->iRow >= 32u || Parameter->iLane >= 4u ||
			(Parameter->bVector && Parameter->iLane != 0u) ||
			std::any_of(
				Candidate.begin(),
				Candidate.end(),
				[&](const auto& Value)
				{
					return Value.strName == Track.strName;
				}) ||
			Track.Values.Keys.empty() || Track.Values.iOperation != 1u ||
			Track.Values.iComponentCount != (Track.bVector ? 3u : 1u) ||
			!CEffectDistribution::Validate(Track.Values, Error))
		{
			if (Error.empty())
			{
				Error = "Missing, duplicate or invalid native material parameter track: " + Track.strName;
			}
			return false;
		}
		Candidate.push_back(*Parameter);
	}
	Bindings = std::move(Candidate);
	return true;
}

// 대표 호출 위치 · Effect_DocumentRenderer_MaterialBinding.cpp의 CEffectDocumentRenderer::Bind_MaterialInputs (Bindings에 Resource.ArtistMaterialTrackBindings 전달)
// Bindings.size() 값이 Track.MaterialParameterTracks.size()와 다른 경우 false를 반환한다. Candidate 값을 인자 Parameters에 기록한다. CEffectDistribution::Evaluate에 Curve.Values, SourceTime, 0.f를 인자로 전달한다.
inline bool Apply_ArtistMaterialTrackSamples(
	const EFFECT_SOURCE_TRANSFORM_TRACK& Track,
	span<const ARTIST_PARAMETER_DESC> Bindings,
	const f32_t SampleTimeSeconds,
	array<float4_t, 32u>& Parameters)
{
	if (Bindings.size() != Track.MaterialParameterTracks.size())
	{
		return false;
	}
	// 판단 1. Bindings에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Bindings.empty())
	{
		return true;
	}
	const f32_t SourceTime = SampleTimeSeconds + Track.fSourceTimeOriginSeconds;
	// 판단 2. SourceTime가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(SourceTime))
	{
		return false;
	}
	auto Candidate = Parameters;
	for (size_t i = 0u; i < Bindings.size(); ++i)
	{
		const auto& Binding = Bindings[i];
		const auto& Curve = Track.MaterialParameterTracks[i];
		// 판단 3. Binding.iRow를 Candidate의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (Binding.iRow >= Candidate.size() || Binding.iLane >= 4u || Binding.strName != Curve.strName ||
			Binding.bVector != Curve.bVector)
		{
			return false;
		}
		const auto Value = CEffectDistribution::Evaluate(Curve.Values, SourceTime, 0.f);
		if (!std::isfinite(Value.x) || (Binding.bVector && (!std::isfinite(Value.y) || !std::isfinite(Value.z))))
		{
			return false;
		}
		auto& Row = Candidate[Binding.iRow];
		if (Binding.bVector)
		{
			Row.x = Value.x;
			Row.y = Value.y;
			Row.z = Value.z;
		}
		else if (Binding.iLane == 0u)
		{
			Row.x = Value.x;
		}
		else if (Binding.iLane == 1u)
		{
			Row.y = Value.x;
		}
		else if (Binding.iLane == 2u)
		{
			Row.z = Value.x;
		}
		else
		{
			Row.w = Value.x;
		}
	}
	Parameters = Candidate;
	return true;
}

// 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// 입력 Error와 track.Values를 CEffectDistribution::Validate에 전달한다.
inline bool Validate_SourceCharacterModelCueMaterialTracks(const EFFECT_MODEL_CUE_DESC& Cue, string& Error)
{
	// 판단 1. Cue.SourceMaterialProfile의 멤버 parameters에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Cue.SourceMaterialProfile || Cue.MaterialParameterTracks.size() > 64u)
	{
		return false;
	}
	vector<string_view> names;
	// 판단 2. names에 넣을 값은 Cue.MaterialParameterTracks의 각 항목에서 가져온다.
	for (const auto& track : Cue.MaterialParameterTracks)
	{
		const auto count = track.Values.iComponentCount;
		if (!Cue.SourceMaterialProfile->parameters.contains(track.strName) ||
			std::find(names.begin(), names.end(), track.strName) != names.end() || track.Values.Keys.empty() ||
			track.Values.iOperation != 1u || (track.bVector ? (count != 3u && count != 4u) : count != 1u) ||
			!CEffectDistribution::Validate(track.Values, Error))
		{
			if (Error.empty())
			{
				Error = "Invalid CMaterial parameter track: " + track.strName;
			}
			return false;
		}
		names.push_back(track.strName);
	}
	return true;
}

// Model Cue scalar curves (PlaySkeletalMesh material fades) sampled at cue-local time.
// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// Candidate의 값을 출력 참조 Bindings로 옮긴다.
inline bool Build_ArtistModelCueMaterialTrackBindings(
	const EFFECT_MODEL_CUE_DESC& Cue, vector<ARTIST_PARAMETER_DESC>& Bindings, string& Error)
{
	Bindings.clear();
	// 판단 1. Cue.MaterialParameterTracks에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Cue.MaterialParameterTracks.empty())
	{
		return true;
	}
	const auto* Program =
		Cue.Material ? Find_ArtistProgram(Cue.Material->SourceMaterial.strRuntimeShaderProfileId) : nullptr;
	array<float4_t, 32u> Parameters;
	// 판단 2. std::find_if도 Parameters를 사용하므로 먼저 Build_ArtistParameters의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Program || !Program->bModelCue || Cue.MaterialParameterTracks.size() > 64u ||
		!Build_ArtistParameters(Cue.Material->SourceMaterial, Parameters))
	{
		Error = "Model Cue material parameter tracks require an admitted native skeletal material: " + Cue.strCueId;
		return false;
	}
	vector<ARTIST_PARAMETER_DESC> Candidate;
	// 판단 3. Candidate에 넣을 값은 Cue.MaterialParameterTracks의 각 항목에서 가져온다.
	for (const auto& Track : Cue.MaterialParameterTracks)
	{
		const auto Parameter = std::find_if(
			Program->Parameters.begin(),
			Program->Parameters.end(),
			[&](const auto& Value)
			{
				return Value.strName == Track.strName && !Value.bVector;
			});
		// 판단 3-1. Program->Parameters의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Track.bVector || Parameter == Program->Parameters.end() || Parameter->iRow >= 32u ||
			Parameter->iLane >= 4u ||
			std::any_of(
				Candidate.begin(),
				Candidate.end(),
				[&](const auto& Value)
				{
					return Value.strName == Track.strName;
				}) ||
			Track.Values.Keys.empty() || Track.Values.iOperation != 1u || Track.Values.iComponentCount != 1u ||
			!CEffectDistribution::Validate(Track.Values, Error))
		{
			if (Error.empty())
			{
				Error = "Missing, duplicate or invalid Model Cue scalar material track: " + Track.strName;
			}
			return false;
		}
		Candidate.push_back(*Parameter);
	}
	Bindings = std::move(Candidate);
	return true;
}

// 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Bind_ModelCueNativeMaterial (Bindings에 Resource.ArtistMaterialTrackBindings 전달)
// Bindings.size() 값이 Cue.MaterialParameterTracks.size()와 다른 경우 또는 CueLocalSeconds가 유한하지 않은 경우 false를 반환한다. Bindings에 size를 전달한다.
inline bool Apply_ArtistModelCueMaterialTrackSamples(
	const EFFECT_MODEL_CUE_DESC& Cue,
	span<const ARTIST_PARAMETER_DESC> Bindings,
	const f32_t CueLocalSeconds,
	array<float4_t, 32u>& Parameters)
{
	// 판단 1. CueLocalSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (Bindings.size() != Cue.MaterialParameterTracks.size() || !std::isfinite(CueLocalSeconds))
	{
		return false;
	}
	for (size_t i = 0u; i < Bindings.size(); ++i)
	{
		const auto& Binding = Bindings[i];
		const f32_t Value =
			CEffectDistribution::Evaluate(Cue.MaterialParameterTracks[i].Values, CueLocalSeconds, 0.f).x;
		if (!std::isfinite(Value) || Binding.iRow >= Parameters.size() || Binding.iLane >= 4u)
		{
			return false;
		}
		auto& Row = Parameters[Binding.iRow];
		(Binding.iLane == 0u ? Row.x : Binding.iLane == 1u ? Row.y : Binding.iLane == 2u ? Row.z : Row.w) = Value;
	}
	return true;
}

// 대표 호출 위치 · Supports_ArtistSpriteTwoSided
// Source, Parameters를 Build_ArtistParameters에 전달하고 이 단계의 결과를 호출자에게 반환한다.
inline bool Has_ArtistMaterialContract(const EFFECT_ELEMENT_DESC& Element)
{
	const auto& Source = Element.Material.SourceMaterial;
	const auto* Program = Find_ArtistProgram(Source.strRuntimeShaderProfileId);
	// Valtan's two armour MICs share the same base/static shader key and named
	// inputs. Plate 2 keeps its own textures and scalar values on program 2520.
	const bool bValtanPlate2 = Program && Program->iProfileIndex == 2520u &&
							   Program->strSourceMaterialPath == "mn_rpbf_01.mat.mn_rpbf_01_1_mi" &&
							   Element.Material.strSourceMaterialPath == "mn_rpbf_01.mat.mn_rpbf_01_2_mi";
	// 판단 1. Program의 멤버 bMesh에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Program || Program->bModelCue || Element.Material.Execution.bEnabled ||
		Element.Material.Execution.bFailClosed || Element.Material.eRenderProfile != Program->eRenderProfile ||
		(Element.Material.strSourceMaterialPath != Program->strSourceMaterialPath && !bValtanPlate2))
	{
		return false;
	}
	// Recovered CEF PlayStaticMesh actors share the native mesh draw path, but
	// must not enter the Cascade emitter carrier merely because its VF is mesh.
	const bool bGuardianStaticAction = Program->bMesh && Program->strRendererShape == "mesh" &&
									   (Program->iProfileIndex == 4530u || Program->iProfileIndex == 4531u);
	const bool bStaticAction = Program->strRendererShape == "staticMesh" || bGuardianStaticAction;
	if (Program->bSourceTransformMesh)
	{
		if (!Program->bMesh || Program->strRendererShape != "mesh" || Element.eKind != EFFECT_ELEMENT_KIND::MESH ||
			Element.SourceRecipe.bEnabled || !Element.SourceTransformTrack ||
			Element.SourceTransformTrack->Nodes.empty() || Element.ActionCueAttachment.bEnabled ||
			Element.Detail.Mesh.bUseModelMaterial)
		{
			return false;
		}
	}
	else if (bStaticAction)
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
		if (bGuardianStaticAction && (!Element.SourceTransformTrack || Element.SourceTransformTrack->Nodes.empty()))
		{
			return false;
		}
		// 판단 1-1. 원본 sky mirror의 메시 슬롯에는 허용된 경로의 모델이 정확히 한 번 대응해야 한다.
		// 비슷한 환경 메시나 중복 바인딩을 같은 직업 재질로 분류하지 않는다.
		if (std::count_if(
				Element.ResourceBindings.begin(),
				Element.ResourceBindings.end(),
				[&](const auto& B)
				{
					if (B.strSlotId != "meshModel")
					{
						return false;
					}
					if (!bGuardianStaticAction)
					{
						return B.strAssetId == "Effect/Artist/Meshes/Native/LV_MATTE/sky_mirror_sm.wmodel";
					}
					if (Program->iProfileIndex == 4530u)
					{
						return B.strAssetId == "Effect/GuardianKnight/FullRestore/StaticActors/sky_seamless_sm.wmodel";
					}
					return B.strAssetId ==
							   "Effect/GuardianKnight/FullRestore/StaticActors/bg_chs_stone_foothold01_sm_lkj.wmodel" ||
						   B.strAssetId ==
							   "Effect/GuardianKnight/FullRestore/StaticActors/bg_chs_stone_foothold02_sm_lkj.wmodel";
				}) != 1)
		{
			return false;
		}
	}
	else if (
		Program->strRuntimeProfileId.starts_with("effect.ue3.kouku-") && Program->strRendererShape == "animationTrail")
	{
		if (Element.eKind != EFFECT_ELEMENT_KIND::TRAIL || Element.SourceRecipe.bEnabled ||
			Element.SourceRecipe.strRendererShape != "animationTrail" ||
			Element.RuntimeCarrier.eKind != EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::ANIMATION_TRAIL_BAKED_EDGE_V1)
		{
			return false;
		}
	}
	// Sk12_9 also uses this exact material on a Cascade sprite emitter.
	// Admit only that measured VF; the original ribbon contract remains below.
	else if (Program->iProfileIndex == 3008u && Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
		if (!Element.SourceRecipe.bEnabled || Element.SourceRecipe.strRendererShape != "sprite" ||
			!Element.RuntimeCarrier.Is_Empty())
		{
			return false;
		}
	}
	else if (
		Program->strRuntimeProfileId.starts_with("effect.ue3.kouku-") &&
		(Program->strRendererShape == "ribbon" || Program->strRendererShape == "beam"))
	{
		const auto eCarrier = Program->strRendererShape == "beam"
								  ? EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1
								  : EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1;
		if (Element.eKind != EFFECT_ELEMENT_KIND::TRAIL || !Element.SourceRecipe.bEnabled ||
			Element.SourceRecipe.strRendererShape != Program->strRendererShape ||
			Element.RuntimeCarrier.eKind != eCarrier ||
			Element.RuntimeCarrier.eAdmission != EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION::BOUNDED)
		{
			return false;
		}
	}
	else if (Program->strRuntimeProfileId.starts_with("effect.ue3.kouku-") && Program->strRendererShape == "decal")
	{
		if (Element.eKind != EFFECT_ELEMENT_KIND::DECAL || !Element.SourceRecipe.bEnabled ||
			Element.SourceRecipe.strRendererShape != "decal")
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
	return Build_ArtistParameters(Source, Parameters);
}
// A carrier-local option, not a replacement source material or native ABI.
// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// 원본 도화가 스프라이트의 단면 알파·가산 재질을 양면으로 전환할 수 있는지 판정한다. 원본 재질 계약, 실행 방식, 메시 슬롯과 런타임 대체 리소스 유무를 함께 확인한다.
inline bool Supports_ArtistSpriteTwoSided(const EFFECT_ELEMENT_DESC& Element)
{
	const auto Profile = Element.Material.eRenderProfile;
	return Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && Element.SourceRecipe.bEnabled &&
		   Element.SourceRecipe.strRendererShape == "sprite" && Element.Material.SourceMaterial.bEnabled &&
		   !Element.Material.Execution.bAuthoringApproximate && Element.RuntimeCarrier.Is_Empty() &&
		   Element.Detail.Mesh.SourceMaterialSlots.empty() &&
		   (Profile == EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ ||
			Profile == EFFECT_RENDER_PROFILE::ADDITIVE_ONE_SIDED_DEPTH_READ) &&
		   Has_ArtistMaterialContract(Element);
}

// 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Particles
// 양면 요청이 없으면 기존 프로필을 돌려준다. 허용된 도화가 스프라이트는 알파·가산 방식을 유지한 양면 프로필로 바꾸고, 지원하지 않는 요청은 END로 표시한다.
inline EFFECT_RENDER_PROFILE Resolve_ArtistSpriteRenderProfile(const EFFECT_ELEMENT_DESC& Element)
{
	if (!Element.Detail.Sprite.bTwoSided)
	{
		return Element.Material.eRenderProfile;
	}
	if (!Supports_ArtistSpriteTwoSided(Element))
	{
		return EFFECT_RENDER_PROFILE::END;
	}
	return Element.Material.eRenderProfile == EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ
			   ? EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ
			   : EFFECT_RENDER_PROFILE::ADDITIVE_TWO_SIDED_DEPTH_READ;
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// Cue.Material가 유효해야 Build_ArtistParameters의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
inline bool Has_ArtistModelCueMaterialContract(const EFFECT_MODEL_CUE_DESC& Cue)
{
	if (!Cue.Material)
	{
		return false;
	}
	const auto& Material = *Cue.Material;
	const auto& Source = Material.SourceMaterial;
	const auto* Program = Find_ArtistProgram(Source.strRuntimeShaderProfileId);
	// 판단 1. Program의 멤버 iProfileIndex에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Program || !Program->bModelCue || Material.Execution.bEnabled || Material.Execution.bFailClosed ||
		Material.eRenderProfile != Program->eRenderProfile ||
		Material.strSourceMaterialPath != Program->strSourceMaterialPath ||
		Source.Textures.size() != Program->TextureNames.size() ||
		Source.StaticSwitches.size() != Program->StaticSwitches.size())
	{
		return false;
	}
	const string_view expected =
		Program->iProfileIndex == 460u    ? "Effect/Artist/Models/SK_SDM_TIG_00/sk_sdm_tig_00_sk.wmodel"
		: Program->iProfileIndex == 3828u ? "Effect/Vehicle/Terpeion/TerpeionWing/TerpeionWing.wmodel"
		: Program->iProfileIndex == 3831u ? "Effect/Vehicle/Aufstehen/AufstehenDoll/AufstehenDoll.wmodel"
		: Program->iProfileIndex == 3832u ? "Effect/Vehicle/Aufstehen/AufstehenDollHair/AufstehenDollHair.wmodel"
		: Program->iProfileIndex == 3833u ? "Effect/Vehicle/Aufstehen/AufstehenPuppet/AufstehenPuppet.wmodel"
										  : "Effect/Artist/Models/SK_SDM_DRA_00/sk_sdm_dra_00_sk.wmodel";
	// The Aufstehen doll's eyelash section shares its body skin material.
	const bool bSharedDollSkin =
		Program->iProfileIndex == 3831u &&
		Cue.strModelAssetId == "Effect/Vehicle/Aufstehen/AufstehenDollLashes/AufstehenDollLashes.wmodel";
	if (Cue.strModelAssetId != expected && !bSharedDollSkin)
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
	return Build_ArtistParameters(Source, Parameters);
}
NS_END
