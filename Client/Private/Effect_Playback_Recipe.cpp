#include "Effect_Playback_Internal.h"

// 반복 중 이름 검색을 줄이도록 모듈과 분포 인덱스를 준비한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 없는 분포는 기존 미등록 인덱스를 유지해 매 프레임 경로 문자열을 다시 검색하지 않는다.
static void Bind_Distribution(const EFFECT_SOURCE_MODULE_DESC& Module, size_t& iIndex, string_view Path)
{
	const auto* pDistribution = Find_SourceDistribution(&Module, Path);

	if (nullptr != pDistribution)
	{
		iIndex = static_cast<size_t>(pDistribution - Module.Distributions.data());
	}
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedDocumentInternal
// 반환할 Result의 iModuleIndex에 iModule를 기록한다.
CEffectPlayback::SOURCE_UPDATE_MODULE CEffectPlayback::SOURCE_UPDATE_MODULE::Prepare(
	const EFFECT_ELEMENT_DESC& Element, const size_t iModule)
{
	SOURCE_UPDATE_MODULE Result;
	Result.iModuleIndex = iModule;

	const auto& Module = Element.SourceRecipe.Modules[iModule];
	Result.eKind = Classify_SourceUpdateModule(Module);
	Result.bUpdateEnabled = SourceBool(Module, "bupdatemodule", true);

	// 판단 1. 먼저 분류한 갱신 모듈 종류가 읽을 분포와 상수를 정한다. 수명에 따른 가속, 회전, 소용돌이가 서로 다른 원본 속성 이름을 사용하므로 해당 연산에 맞춰 미리 연결한다.
	switch (Result.eKind)
	{
	case SOURCE_UPDATE_MODULE_KIND::LOCATION_DIRECT:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "location");
		Bind_Distribution(Module, Result.DistributionIndices[1u], "locationoffset");
		Bind_Distribution(Module, Result.DistributionIndices[2u], "scalefactor");
		Bind_Distribution(Module, Result.DistributionIndices[3u], "direction");
		Result.bDirectScaleIdentity = Is_Warlord17090ChainTypedScaleIdentity(Element, Module);
		break;
	case SOURCE_UPDATE_MODULE_KIND::ACCELERATION:
	{
		const bool_t bOverLife = SourceClass_Matches(Module, "particlemoduleaccelerationoverlifetime");
		Result.bEffectAcceleration = bOverLife || Module.strClassName.starts_with("ef");
		Bind_Distribution(
			Module,
			Result.DistributionIndices[0u],
			bOverLife ? "acceloverlife" : (Result.bEffectAcceleration ? "acceldata" : "acceleration"));
		Result.bWorldSpace = SourceBool(Module, "balwaysinworldspace", false);
		break;
	}
	case SOURCE_UPDATE_MODULE_KIND::VELOCITY_OVER_LIFETIME:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "veloverlife");
		Result.bAbsoluteVelocity = SourceBool(Module, "absolute", false) || SourceBool(Module, "babsolute", false);
		break;
	case SOURCE_UPDATE_MODULE_KIND::SIZE_MULTIPLY_LIFE:
	case SOURCE_UPDATE_MODULE_KIND::SIZE_MULTIPLY_VELOCITY:
		Bind_Distribution(
			Module,
			Result.DistributionIndices[0u],
			Result.eKind == SOURCE_UPDATE_MODULE_KIND::SIZE_MULTIPLY_LIFE ? "lifemultiplier" : "velocitymultiplier");
		Result.MultiplyAxis = {
			SourceBool(Module, "multiplyx", true),
			SourceBool(Module, "multiplyy", true),
			SourceBool(Module, "multiplyz", true)};
		Result.SizeVelocityMask = UE3_SizeToClient(
			Element,
			float3_t(
				Result.MultiplyAxis[0u] ? 1.f : 0.f,
				Result.MultiplyAxis[1u] ? 1.f : 0.f,
				Result.MultiplyAxis[2u] ? 1.f : 0.f));
		Result.SizeCapMin = UE3_StartSizeToClient(
			Element,
			float3_t(
				SourceNumber(Module, "capminsize.x", 0.f),
				SourceNumber(Module, "capminsize.y", 0.f),
				SourceNumber(Module, "capminsize.z", 0.f)));
		Result.SizeCapMax = UE3_StartSizeToClient(
			Element,
			float3_t(
				SourceNumber(Module, "capmaxsize.x", 0.f),
				SourceNumber(Module, "capmaxsize.y", 0.f),
				SourceNumber(Module, "capmaxsize.z", 0.f)));
		break;
	case SOURCE_UPDATE_MODULE_KIND::SIZE_SCALE_BY_TIME:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "sizescalebytime");
		break;
	case SOURCE_UPDATE_MODULE_KIND::SIZE_SCALE:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "sizescale");
		break;
	case SOURCE_UPDATE_MODULE_KIND::COLOR_OVER_LIFE:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "coloroverlife");
		Bind_Distribution(Module, Result.DistributionIndices[1u], "alphaoverlife");
		break;
	case SOURCE_UPDATE_MODULE_KIND::COLOR_SCALE_OVER_LIFE:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "colorscaleoverlife");
		Bind_Distribution(Module, Result.DistributionIndices[1u], "alphascaleoverlife");
		Result.UseEmitterTime[0u] = SourceBool(Module, "bemittertime", false);
		break;
	case SOURCE_UPDATE_MODULE_KIND::MESH_ROTATION_RATE_MULTIPLY_LIFE:
	case SOURCE_UPDATE_MODULE_KIND::ROTATION_RATE_MULTIPLY_LIFE:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "lifemultiplier");
		break;
	case SOURCE_UPDATE_MODULE_KIND::MESH_ROTATION_RATE_OVER_LIFE:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "rotrate");
		break;
	case SOURCE_UPDATE_MODULE_KIND::CAMERA_OFFSET:
	{
		Bind_Distribution(Module, Result.DistributionIndices[0u], "cameraoffset");

		const auto Method = SourceString(Module, "updatemethod");
		Result.iCameraMethod = Method.ends_with("additive") ? 1u : Method.ends_with("scalar") ? 2u : 0u;
		break;
	}
	case SOURCE_UPDATE_MODULE_KIND::SUB_UV:
	{
		Result.bSubUVMovie = SourceClass_Matches(Module, "particlemodulesubuvmovie");
		Bind_Distribution(
			Module,
			Result.DistributionIndices[0u],
			Result.bSubUVMovie                                         ? "framerate"
			: SourceClass_Matches(Module, "particlemodulesubuvselect") ? "subimageselect"
																	   : "subimageindex");
		Result.UseEmitterTime[0u] = SourceBool(Module, "buseemittertime", false);

		if (const auto* Required = Find_SourceModule(Element, "particlemodulerequired"))
		{
			Result.iRequiredModuleIndex = static_cast<size_t>(Required - Element.SourceRecipe.Modules.data());

			const uint32_t Columns = static_cast<uint32_t>(SourceNumber(*Required, "subimages_horizontal", 1.f));
			const uint32_t Rows = static_cast<uint32_t>(SourceNumber(*Required, "subimages_vertical", 1.f));
			Result.iSubUVCount = (std::max)(1u, Columns * Rows);
			Result.fRandomImageChanges = SourceNumber(*Required, "randomimagechanges", 0.f);
			Result.fRandomImageTime = SourceNumber(*Required, "randomimagetime", 1.f);
		}

		break;
	}
	case SOURCE_UPDATE_MODULE_KIND::PARAMETER_DYNAMIC:
		for (size_t Slot = 0u; Slot < 4u; ++Slot)
		{
			const auto& Paths = DYNAMIC_PARAMETER_PATHS[Slot];

			Bind_Distribution(Module, Result.DistributionIndices[Slot], Paths.strValue);
			Result.Process[Slot] = !SourceBool(Module, Paths.strSpawnTimeOnly, false);
			Result.UseEmitterTime[Slot] = SourceBool(Module, Paths.strUseEmitterTime, false);
			Result.ScaleVelocityByValue[Slot] = SourceBool(Module, Paths.strScaleVelocityByValue, false);
		}
		break;
	case SOURCE_UPDATE_MODULE_KIND::ORBIT:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "offsetamount");
		Bind_Distribution(Module, Result.DistributionIndices[1u], "rotationamount");
		Bind_Distribution(Module, Result.DistributionIndices[2u], "rotationrateamount");
		Result.Process[0u] = SourceBool(Module, "offsetoptions.bprocessduringupdate", false);
		Result.Process[1u] = SourceBool(Module, "rotationoptions.bprocessduringupdate", false);
		Result.Process[2u] = SourceBool(Module, "rotationrateoptions.bprocessduringupdate", false);
		Result.UseEmitterTime[0u] = SourceBool(Module, "offsetoptions.buseemittertime", false);
		Result.UseEmitterTime[1u] = SourceBool(Module, "rotationoptions.buseemittertime", false);
		Result.UseEmitterTime[2u] = SourceBool(Module, "rotationrateoptions.buseemittertime", false);
		break;
	case SOURCE_UPDATE_MODULE_KIND::KILL_HEIGHT:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "height");
		break;
	case SOURCE_UPDATE_MODULE_KIND::KILL_LENGTH:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "length");
		break;
	case SOURCE_UPDATE_MODULE_KIND::ATTRACTOR_POINT:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "position");
		Bind_Distribution(Module, Result.DistributionIndices[1u], "range");
		Bind_Distribution(Module, Result.DistributionIndices[2u], "strength");
		break;
	case SOURCE_UPDATE_MODULE_KIND::VORTEX:
		Bind_Distribution(Module, Result.DistributionIndices[0u], "poweracceleration");
		Result.fPower = SourceNumber(Module, "power", 1.f);
		break;
	default:
		break;
	}

	return Result;
}

static bool_t Is_ActiveDynamicParameter(const EFFECT_SOURCE_MODULE_DESC& Module)
{
	return SourceModule_Enabled(Module) && SourceClass_Matches(Module, "particlemoduleparameterdynamic");
}

static bool_t Has_StartSize(const EFFECT_SOURCE_MODULE_DESC& Module)
{
	if (!SourceModule_Enabled(Module) || !SourceClass_Matches(Module, "particlemodulesize"))
	{
		return false;
	}

	const auto* pDistribution = Find_SourceDistribution(&Module, "startsize");

	return nullptr != pDistribution && !Is_SourceNullCdoDistribution(*pDistribution, 3u);
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedDocumentInternal
// 반환할 Result의 bNullDynamicParameter에 true를 기록한다. bHasEventGenerator에는 true를 대응시킨다.
CEffectPlayback::SOURCE_SPAWN_RECIPE CEffectPlayback::SOURCE_SPAWN_RECIPE::Prepare(const EFFECT_ELEMENT_DESC& Element)
{
	SOURCE_SPAWN_RECIPE Result;
	const auto* pQProgram = Find_DimensionMasterQProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);
	const auto* pVProgram = Find_DimensionMasterVProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);

	if (Element.Material.SourceMaterial.bEnabled &&
		((nullptr != pQProgram && (45u == pQProgram->iProfileIndex || 49u == pQProgram->iProfileIndex)) ||
		 (nullptr != pVProgram && 69u == pVProgram->iProfileIndex)) &&
		ranges::none_of(Element.SourceRecipe.Modules, Is_ActiveDynamicParameter))
	{
		// These source sprite VFs use the all-one Null Dynamic stream when
		// no module supplies it. Zero collapses Q45 UVs, Q45/Q49 opacity,
		// and V69 splitline opacity through floor(texture.r + dynamic.z).
		Result.bNullDynamicParameter = true;
	}

	const auto* pALTVProgram =
		Find_DimensionMasterALTVProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);
	const auto* pLanceProgram = Find_LanceMasterVAProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);
	const auto* pWarlordProgram = Find_WarlordNativeProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);
	const auto* pArtistProgram = Find_ArtistProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);
	const auto* pWRProgram = Find_DimensionMasterWRProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);

	if (Element.Material.SourceMaterial.bEnabled &&
		((nullptr != pALTVProgram && pALTVProgram->bDynamicVertexFactory) ||
		 (nullptr != pWRProgram && pWRProgram->bDynamicVertexFactory) ||
		 (nullptr != pArtistProgram && pArtistProgram->bDynamicVertexFactory) ||
		 (nullptr != pLanceProgram && pLanceProgram->bDynamicVertexFactory) ||
		 (nullptr != pWarlordProgram && pWarlordProgram->bDynamicVertexFactory)) &&
		ranges::none_of(Element.SourceRecipe.Modules, Is_ActiveDynamicParameter))
	{
		// Selected native dynamic VF with no module uses the UE Null Dynamic stream.
		Result.bNullDynamicParameter = true;
	}

	Result.bHasStartSize = ranges::any_of(Element.SourceRecipe.Modules, Has_StartSize);

	for (size_t iModule = 0u; iModule < Element.SourceRecipe.Modules.size(); ++iModule)
	{
		const auto& Module = Element.SourceRecipe.Modules[iModule];

		// 판단 1. 준비 배열에는 실제 활성 모듈만 들어간다. 이벤트 생성기는 별도로 식별하고 지원하는 생성 모듈만 종류별 목록에 올려 꺼진 모듈이 입자를 만들지 않게 한다.
		if (!SourceModule_Enabled(Module))
		{
			continue;
		}

		if (SourceClass_Matches(Module, "particlemoduleeventgenerator"))
		{
			Result.bHasEventGenerator = true;
		}

		const auto Kind = Classify_SourceSpawnModule(Module);

		if (Kind != SOURCE_SPAWN_MODULE_KIND::NONE)
		{
			Result.Modules.push_back({iModule, Kind});
		}
	}

	return Result;
}

NS_END
