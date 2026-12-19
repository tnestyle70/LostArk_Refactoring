#include "Effect_Playback_Internal.h"

// 원본 모듈의 종류와 분포, 원본 값의 해석 규칙을 공유한다.

using namespace Client;

NS_BEGIN(Client::EffectPlaybackDetail)

constexpr string_view WARLORD_CHAIN_SOURCE_MATERIAL_PATH = "fx_m_mi_d_00.fx_mi.fx_d_me_chain_01_101_ma";
constexpr string_view WARLORD_CHAIN_BASE_ALIAS_ASSET_ID = "Effect/Warlord/Textures/FX_TEX_02/fx_d_atypical_028.dds";
constexpr string_view WARLORD_CHAIN_SOURCE_PROFILE_ID = "ue3.material.fx.m.mi.00.fx.m.fx.d.me.chain.01.ma.a8a92d2a6abc";
constexpr string_view WARLORD_CHAIN_PARENT_MATERIAL_PATH = "fx_m_mi_00.fx_m.fx_d_me_chain_01_ma";
constexpr string_view WARLORD_CHAIN_RUNTIME_PROFILE_ID = "effect.ue3.grouped-translucent.v1";
constexpr string_view WARLORD_CHAIN_06_MODEL_ASSET_ID = "Effect/Warlord/Meshes/FX_SM_01/fm_d_berchain_06.wmodel";
constexpr string_view WARLORD_CHAIN_07_MODEL_ASSET_ID = "Effect/Warlord/Meshes/FX_SM_01/fm_d_berchain_07.wmodel";
constexpr array<string_view, 12u> WARLORD_CHAIN_ORIGIN_ELEMENT_IDS = {
	{"authored.source-particle.fe0d3291da32d9c797705c72",
	 "authored.source-particle.1bb7a50a0c3ff729ca586851",
	 "authored.source-particle.eedca4cf57247af0f82fba11",
	 "authored.source-particle.cd8d5f0dbedb3e620880378d",
	 "authored.source-particle.a3cbc6a5ccb3876669945ebd",
	 "authored.source-particle.6ad86a3bed5164050280ee47",
	 "authored.source-particle.3903aa4912d4eeeba9d7d951",
	 "authored.source-particle.71f0b215e9cff2426ac0ce47",
	 "authored.source-particle.a7fae01987d89775468563e4",
	 "authored.source-particle.a2d9eabb94a5702c933cd727",
	 "authored.source-particle.72835f216dd26bb28166301f",
	 "authored.source-particle.78efab80dc7c76fc2b416cba"}};
// 대표 호출 위치 · CEffectPlayback::Step (반환값을 ribbon에 저장)
// Element.SourceRecipe.Modules에서 strClassName 값이 pClassName와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::EFFECT_SOURCE_MODULE_DESC* Find_SourceModule(
	const Client::EFFECT_ELEMENT_DESC& Element, const char_t* pClassName)
{
	const auto Iterator =
		ranges::find(Element.SourceRecipe.Modules, pClassName, &EFFECT_SOURCE_MODULE_DESC::strClassName);

	return Iterator == Element.SourceRecipe.Modules.end() ? nullptr : &*Iterator;
}

// 대표 호출 위치 · CEffectPlayback::Step (반환값을 pRateScaleDistribution에 저장)
// pModule의 Distributions 값을 입력으로 사용한다.
const Client::EFFECT_DISTRIBUTION_DESC* Find_SourceDistribution(
	const Client::EFFECT_SOURCE_MODULE_DESC* pModule, const string_view PropertyPath)
{
	// 판단 1. pModule의 멤버 Distributions에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModule)
	{
		return nullptr;
	}

	const auto Iterator =
		ranges::find(pModule->Distributions, PropertyPath, &EFFECT_DISTRIBUTION_DESC::strPropertyPath);

	return Iterator == pModule->Distributions.end() ? nullptr : &*Iterator;
}

// 대표 호출 위치 · CEffectPlayback::Evaluate_SourceFloat
// pModule, pPropertyPath를 Find_SourceDistribution에 넘긴다.
const Client::EFFECT_DISTRIBUTION_DESC* Resolve_SourceDistribution(
	const Client::EFFECT_ELEMENT_DESC& Element, const char_t* pModuleClass, const char_t* pPropertyPath)
{
	const Client::EFFECT_SOURCE_MODULE_DESC* pModule = Find_SourceModule(Element, pModuleClass);

	if (nullptr == pModule)
	{
		const string strSeeded = string(pModuleClass) + "_seeded";
		pModule = Find_SourceModule(Element, strSeeded.c_str());
	}

	// 판단 1. 요청한 원본 모듈을 찾지 못했다면 지원하는 클래스 이름 변형을 확인한다. 같은 모듈을 확인한 뒤에만 그 소유의 분포를 읽는다.
	if (nullptr == pModule && 0u == string_view(pModuleClass).find("particlemodule"))
	{
		const string strEffect = string("ef") + pModuleClass;
		pModule = Find_SourceModule(Element, strEffect.c_str());

		if (nullptr == pModule)
		{
			const string strEffectSeeded = strEffect + "_seeded";
			pModule = Find_SourceModule(Element, strEffectSeeded.c_str());
		}
	}

	return Find_SourceDistribution(pModule, pPropertyPath);
}

// 대표 호출 위치 · CEffectPlayback::Evaluate_ModuleFloat (PropertyPath에 pDistribution->strPropertyPath 전달)
// Distribution.LookupTable가 비어 있지 않은 경우 또는 Distribution.Keys가 비어 있지 않은 경우 false를 반환한다.
bool_t Uses_ImplicitAlphaIdentity(const Client::EFFECT_DISTRIBUTION_DESC& Distribution, const string_view PropertyPath)
{
	if (!Distribution.LookupTable.empty() || !Distribution.Keys.empty())
	{
		return false;
	}

	if (Distribution.vDefaultMinimum.x != 0.f || Distribution.vDefaultMaximum.x != 0.f)
	{
		return false;
	}

	return PropertyPath == "startalpha" || PropertyPath == "alphaoverlife" || PropertyPath == "alphascaleoverlife";
}

static bool_t Is_ZeroVector(const float4_t& Value)
{
	return Value.x == 0.f && Value.y == 0.f && Value.z == 0.f && Value.w == 0.f;
}

// 대표 호출 위치 · CEffectPlayback::Step
// iComponentCount, iOperation, iRandomLockAxes 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Is_SourceNullCdoDistribution(
	const Client::EFFECT_DISTRIBUTION_DESC& Distribution, const uint32_t iExpectedComponentCount)
{
	return Distribution.strSourceClass.empty() && Distribution.strSourceObjectPath.empty() &&
		   Distribution.iComponentCount == iExpectedComponentCount && Distribution.iOperation == 1u &&
		   Distribution.iRandomLockAxes == 0u && Distribution.iLookupTableChunkSize == 0u &&
		   Distribution.iLookupTableNumElements == 0u && Distribution.fLookupTableTimeScale == 0.f &&
		   Distribution.fLookupTableStartTime == 0.f && Is_ZeroVector(Distribution.vDefaultMinimum) &&
		   Is_ZeroVector(Distribution.vDefaultMaximum) && Distribution.LookupTable.empty() && Distribution.Keys.empty();
}

// 슬롯에 중복된 재정의가 있으면 어떤 원본을 사용했는지 확정할 수 없다.
static bool_t Resolve_CompilerAssetId(
	const EFFECT_ELEMENT_DESC& Element, const EFFECT_RESOURCE_BINDING_DESC& Binding, string_view& strOutCompilerAssetId)
{
	const auto& Overrides = Element.AuthoringOverrides.ResourceBindings;
	const auto Slot = &EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC::strSlotId;
	const auto First = ranges::find(Overrides, Binding.strSlotId, Slot);

	// 판단 1. Overrides의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 strOutCompilerAssetId에 Binding.strAssetId 값을 저장한다.
	if (First == Overrides.end())
	{
		strOutCompilerAssetId = Binding.strAssetId;
		return true;
	}

	if (ranges::find(next(First), Overrides.end(), Binding.strSlotId, Slot) != Overrides.end() ||
		First->strAssetId != Binding.strAssetId || First->strCompilerAssetId.empty())
	{
		return false;
	}

	strOutCompilerAssetId = First->strCompilerAssetId;

	return true;
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules
// 입력 Element를 Resolve_EffectPortableOriginElementId에 전달한다. Binding.strSlotId가 "base"인 분기에서는 bPreviewBase에 true를 기록한다.
bool_t Is_Warlord17090ChainTypedScaleIdentity(
	const Client::EFFECT_ELEMENT_DESC& Element, const Client::EFFECT_SOURCE_MODULE_DESC& Module)
{
	const EFFECT_SOURCE_MATERIAL_DESC& SourceProfile = Element.Material.SourceMaterial;
	const string_view OriginElementId = Resolve_EffectPortableOriginElementId(Element);
	const bool_t bExactOrigin =
		std::ranges::find(WARLORD_CHAIN_ORIGIN_ELEMENT_IDS, OriginElementId) != WARLORD_CHAIN_ORIGIN_ELEMENT_IDS.end();

	// 판단 1-1. 워로드의 지정 소스 모듈·이펙트 ID·노드와 원본 요소가 모두 같은 경우만 메시를 세부 대조한다.
	// 비슷한 모듈 이름이 다른 발생에 적용되는 것을 막는다.
	if (Module.strClassName != "particlemodulelocationdirect" || !bExactOrigin ||
		Element.Material.strSourceMaterialPath != WARLORD_CHAIN_SOURCE_MATERIAL_PATH ||
		Element.Material.strTemplateId != EFFECT_SOURCE_MATERIAL_TEMPLATE_ID || !SourceProfile.bEnabled ||
		SourceProfile.strProfileId != WARLORD_CHAIN_SOURCE_PROFILE_ID ||
		SourceProfile.strParentMaterialPath != WARLORD_CHAIN_PARENT_MATERIAL_PATH ||
		SourceProfile.strRuntimeShaderProfileId != WARLORD_CHAIN_RUNTIME_PROFILE_ID ||
		Element.Material.Execution.bEnabled || !Element.Material.Execution.bFailClosed ||
		!Element.Material.Execution.bAuthoringApproximate || Element.Detail.Mesh.bUseModelMaterial ||
		(!Element.strSourceNode.starts_with("authored-source-particle:effect.warlord.skill.17090.unified|") &&
		 Element.strSourceNode != string(Client::EFFECT_PORTABLE_AUTHORED_COPY_PREFIX) +
									  string(Client::Resolve_EffectPortableOriginElementId(Element))))
	{
		return false;
	}

	bool_t bExactMesh = false;
	bool_t bPreviewBase = false;

	for (const EFFECT_RESOURCE_BINDING_DESC& Binding : Element.ResourceBindings)
	{
		string_view strCompilerAssetId;

		if (!Resolve_CompilerAssetId(Element, Binding, strCompilerAssetId))
		{
			return false;
		}

		if (Binding.strSlotId == EFFECT_MESH_SHAPE_SLOT_ID && (strCompilerAssetId == WARLORD_CHAIN_06_MODEL_ASSET_ID ||
															   strCompilerAssetId == WARLORD_CHAIN_07_MODEL_ASSET_ID))
		{
			if (bExactMesh)
			{
				return false;
			}

			bExactMesh = true;
		}
		else if (Binding.strSlotId == "base" && strCompilerAssetId == WARLORD_CHAIN_BASE_ALIAS_ASSET_ID)
		{
			if (bPreviewBase)
			{
				return false;
			}

			bPreviewBase = true;
		}
		else
		{
			return false;
		}
	}

	const EFFECT_DISTRIBUTION_DESC* pScaleFactor = Find_SourceDistribution(&Module, "scalefactor");

	return bExactMesh && bPreviewBase && nullptr != pScaleFactor && Is_SourceNullCdoDistribution(*pScaleFactor, 3u);
}

// 대표 호출 위치 · CEffectPlayback::Reset
// Class의 접두사를 "efparticlemodule"와 비교해 문자열을 분류한다.
bool_t SourceClass_Matches(const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view BaseClass)
{
	string_view Class = Module.strClassName;

	if (Class.starts_with("efparticlemodule"))
	{
		Class.remove_prefix(2u);
	}

	if (Class.ends_with("_seeded"))
	{
		Class.remove_suffix(7u);
	}

	return Class == BaseClass;
}
// 대표 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules
// strClassName가 "particlemodulelocationemitterdirect", "efparticlemodulelocationemitterdirect" 허용 토큰 중 하나인지 확인한다.
bool Is_SourceEmitterDirect(const Client::EFFECT_SOURCE_MODULE_DESC& Module)
{
	return Module.strClassName == "particlemodulelocationemitterdirect" ||
		   Module.strClassName == "efparticlemodulelocationemitterdirect";
}

// 호출 위치 · CEffectPlayback::SOURCE_SPAWN_RECIPE::Prepare (반환값을 Kind에 저장)
// Module.strClassName == "particlemodulecollision" 조건이 맞는 경우 SOURCE_SPAWN_MODULE_KIND::COLLISION를 반환한다.
SOURCE_SPAWN_MODULE_KIND Classify_SourceSpawnModule(const Client::EFFECT_SOURCE_MODULE_DESC& Module)
{
	// 판단 1. 다른 이미터에서 출발 위치를 얻는 원본 모듈과 직접 배치 변형은 같은 생성 단계로 묶는다. 인식하지 못한 클래스에는 임의의 생성 연산을 배정하지 않는다.
	if (Module.strClassName == "particlemodulelocationemitter" ||
		Module.strClassName == "efparticlemodulelocationemitter" || Is_SourceEmitterDirect(Module))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION_EMITTER;
	}

	if (SourceClass_Matches(Module, "particlemodulelifetime"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LIFETIME;
	}

	if (SourceClass_Matches(Module, "particlemodulelocation"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationdirect"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION_DIRECT;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationonground"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION_ON_GROUND;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationbonesocket"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION_BONE_SOCKET;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationprimitivesphere"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION_PRIMITIVE_SPHERE;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationprimitivecylinder"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION_PRIMITIVE_CYLINDER;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationprimitivecylinderspin"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION_PRIMITIVE_CYLINDER_SPIN;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationcirclesurface"))
	{
		return SOURCE_SPAWN_MODULE_KIND::LOCATION_CIRCLE_SURFACE;
	}

	if (SourceClass_Matches(Module, "particlemodulevelocity"))
	{
		return SOURCE_SPAWN_MODULE_KIND::VELOCITY;
	}

	if (SourceClass_Matches(Module, "particlemodulevelocitycone"))
	{
		return SOURCE_SPAWN_MODULE_KIND::VELOCITY_CONE;
	}

	if (SourceClass_Matches(Module, "particlemodulevelocityinheritparent"))
	{
		return SOURCE_SPAWN_MODULE_KIND::VELOCITY_INHERIT_PARENT;
	}

	if (SourceClass_Matches(Module, "particlemodulevectorfieldscale"))
	{
		return SOURCE_SPAWN_MODULE_KIND::VECTOR_FIELD_SCALE;
	}

	if (SourceClass_Matches(Module, "particlemodulesize"))
	{
		return SOURCE_SPAWN_MODULE_KIND::SIZE;
	}

	if (SourceClass_Matches(Module, "particlemodulesizemultiplylife"))
	{
		return SOURCE_SPAWN_MODULE_KIND::SIZE_MULTIPLY_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulesizemultiplyvelocity"))
	{
		return SOURCE_SPAWN_MODULE_KIND::SIZE_MULTIPLY_VELOCITY;
	}

	if (SourceClass_Matches(Module, "particlemodulecolor"))
	{
		return SOURCE_SPAWN_MODULE_KIND::COLOR;
	}

	if (SourceClass_Matches(Module, "particlemodulecoloroverlife"))
	{
		return SOURCE_SPAWN_MODULE_KIND::COLOR_OVER_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulecolorscaleoverlife"))
	{
		return SOURCE_SPAWN_MODULE_KIND::COLOR_SCALE_OVER_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulerotation"))
	{
		return SOURCE_SPAWN_MODULE_KIND::ROTATION;
	}

	if (SourceClass_Matches(Module, "particlemodulemeshrotation"))
	{
		return SOURCE_SPAWN_MODULE_KIND::MESH_ROTATION;
	}

	if (SourceClass_Matches(Module, "particlemodulerotationrate"))
	{
		return SOURCE_SPAWN_MODULE_KIND::ROTATION_RATE;
	}

	if (SourceClass_Matches(Module, "particlemodulemeshrotationrate"))
	{
		return SOURCE_SPAWN_MODULE_KIND::MESH_ROTATION_RATE;
	}

	if (SourceClass_Matches(Module, "particlemodulecameraoffset"))
	{
		return SOURCE_SPAWN_MODULE_KIND::CAMERA_OFFSET;
	}

	if (SourceClass_Matches(Module, "particlemodulesubuv") || SourceClass_Matches(Module, "particlemodulesubuvselect"))
	{
		return SOURCE_SPAWN_MODULE_KIND::SUB_UV;
	}

	if (SourceClass_Matches(Module, "particlemodulesubuvmovie"))
	{
		return SOURCE_SPAWN_MODULE_KIND::SUB_UV_MOVIE;
	}

	if (Module.strClassName == "particlemodulecollision")
	{
		return SOURCE_SPAWN_MODULE_KIND::COLLISION;
	}

	if (SourceClass_Matches(Module, "particlemoduleparameterdynamic"))
	{
		return SOURCE_SPAWN_MODULE_KIND::PARAMETER_DYNAMIC;
	}

	if (SourceClass_Matches(Module, "particlemoduleorbit"))
	{
		return SOURCE_SPAWN_MODULE_KIND::ORBIT;
	}

	return SOURCE_SPAWN_MODULE_KIND::NONE;
}
// 대표 호출 위치 · CEffectPlayback::SOURCE_UPDATE_MODULE::Prepare
// Module.strClassName == "particlemodulekillheight" 조건이 맞는 경우 SOURCE_UPDATE_MODULE_KIND::KILL_HEIGHT를 반환한다.
SOURCE_UPDATE_MODULE_KIND Classify_SourceUpdateModule(const Client::EFFECT_SOURCE_MODULE_DESC& Module)
{
	// 판단 1. 위치를 직접 지정하는 모듈과 본·벡터장·속도에 의해 매 프레임 위치가 달라지는 모듈의 갱신 연산을 구분한다. 알려지지 않은 클래스는 NONE으로 남긴다.
	if (SourceClass_Matches(Module, "particlemodulelocationdirect"))
	{
		return SOURCE_UPDATE_MODULE_KIND::LOCATION_DIRECT;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationbonesocket"))
	{
		return SOURCE_UPDATE_MODULE_KIND::LOCATION_BONE_SOCKET;
	}

	if (SourceClass_Matches(Module, "particlemodulelocalvectorfield"))
	{
		return SOURCE_UPDATE_MODULE_KIND::LOCAL_VECTOR_FIELD;
	}

	if (SourceClass_Matches(Module, "particlemoduleacceleration") ||
		SourceClass_Matches(Module, "particlemoduleaccelerationoverlifetime"))
	{
		return SOURCE_UPDATE_MODULE_KIND::ACCELERATION;
	}

	if (SourceClass_Matches(Module, "particlemodulevelocityoverlifetime"))
	{
		return SOURCE_UPDATE_MODULE_KIND::VELOCITY_OVER_LIFETIME;
	}

	if (SourceClass_Matches(Module, "particlemodulesizemultiplylife"))
	{
		return SOURCE_UPDATE_MODULE_KIND::SIZE_MULTIPLY_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulesizemultiplyvelocity"))
	{
		return SOURCE_UPDATE_MODULE_KIND::SIZE_MULTIPLY_VELOCITY;
	}

	if (SourceClass_Matches(Module, "particlemodulesizescalebytime"))
	{
		return SOURCE_UPDATE_MODULE_KIND::SIZE_SCALE_BY_TIME;
	}

	if (SourceClass_Matches(Module, "particlemodulesizescale"))
	{
		return SOURCE_UPDATE_MODULE_KIND::SIZE_SCALE;
	}

	if (SourceClass_Matches(Module, "particlemodulecoloroverlife"))
	{
		return SOURCE_UPDATE_MODULE_KIND::COLOR_OVER_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulecolorscaleoverlife"))
	{
		return SOURCE_UPDATE_MODULE_KIND::COLOR_SCALE_OVER_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulemeshrotationratemultiplylife"))
	{
		return SOURCE_UPDATE_MODULE_KIND::MESH_ROTATION_RATE_MULTIPLY_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulerotationratemultiplylife"))
	{
		return SOURCE_UPDATE_MODULE_KIND::ROTATION_RATE_MULTIPLY_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulemeshrotationrateoverlife"))
	{
		return SOURCE_UPDATE_MODULE_KIND::MESH_ROTATION_RATE_OVER_LIFE;
	}

	if (SourceClass_Matches(Module, "particlemodulecameraoffset"))
	{
		return SOURCE_UPDATE_MODULE_KIND::CAMERA_OFFSET;
	}

	if (SourceClass_Matches(Module, "particlemodulesubuv") || SourceClass_Matches(Module, "particlemodulesubuvmovie") ||
		SourceClass_Matches(Module, "particlemodulesubuvselect"))
	{
		return SOURCE_UPDATE_MODULE_KIND::SUB_UV;
	}

	if (SourceClass_Matches(Module, "particlemoduleparameterdynamic"))
	{
		return SOURCE_UPDATE_MODULE_KIND::PARAMETER_DYNAMIC;
	}

	if (SourceClass_Matches(Module, "particlemoduleorbit"))
	{
		return SOURCE_UPDATE_MODULE_KIND::ORBIT;
	}

	if (Module.strClassName == "particlemodulekillheight")
	{
		return SOURCE_UPDATE_MODULE_KIND::KILL_HEIGHT;
	}

	if (SourceClass_Matches(Module, "particlemodulekilllength"))
	{
		return SOURCE_UPDATE_MODULE_KIND::KILL_LENGTH;
	}

	if (Module.strClassName == "particlemoduleattractorpoint")
	{
		return SOURCE_UPDATE_MODULE_KIND::ATTRACTOR_POINT;
	}

	if (SourceClass_Matches(Module, "particlemodulevortex"))
	{
		return SOURCE_UPDATE_MODULE_KIND::VORTEX;
	}

	return SOURCE_UPDATE_MODULE_KIND::NONE;
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedVisualProgramDocument (strElementId에 Row.TargetIdentity->strTargetElementId 전달)
// Document.Elements에서 strElementId 값이 strElementId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::EFFECT_ELEMENT_DESC* Find_ElementById(
	const Client::EFFECT_DOCUMENT_DESC& Document, const string_view strElementId)
{
	const auto Iterator = ranges::find(Document.Elements, strElementId, &EFFECT_ELEMENT_DESC::strElementId);

	return Iterator == Document.Elements.end() ? nullptr : &*Iterator;
}
// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame
// Module.Literals에서 strPropertyPath 값이 PropertyPath와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::EFFECT_SOURCE_LITERAL_DESC* Find_SourceLiteral(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view PropertyPath)
{
	const auto Iterator = ranges::find(Module.Literals, PropertyPath, &EFFECT_SOURCE_LITERAL_DESC::strPropertyPath);

	return Iterator == Module.Literals.end() ? nullptr : &*Iterator;
}

// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame (PropertyPath에 Paths.strSpawnTimeOnly 전달)
// 입력 Module와 PropertyPath를 Find_SourceLiteral에 전달한다.
bool_t SourceBool(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view PropertyPath, const bool_t bFallback)
{
	const Client::EFFECT_SOURCE_LITERAL_DESC* pLiteral = Find_SourceLiteral(Module, PropertyPath);

	return nullptr != pLiteral && Client::EFFECT_SOURCE_LITERAL_KIND::BOOLEAN == pLiteral->eKind ? pLiteral->bBoolean
																								 : bFallback;
}

// 대표 호출 위치 · CEffectPlayback::Sample_Trail
// 입력 Module와 PropertyPath를 Find_SourceLiteral에 전달한다.
f32_t SourceNumber(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view PropertyPath, const f32_t fFallback)
{
	const Client::EFFECT_SOURCE_LITERAL_DESC* pLiteral = Find_SourceLiteral(Module, PropertyPath);

	return nullptr != pLiteral && Client::EFFECT_SOURCE_LITERAL_KIND::NUMBER == pLiteral->eKind
			   ? static_cast<f32_t>(pLiteral->fNumber)
			   : fFallback;
}

static f32_t Scale_VelocityAxis(f32_t Size, f32_t Factor, f32_t Enabled, f32_t Minimum, f32_t Maximum)
{
	// 판단 1. 속도에 따른 크기 변경을 끈 축은 원래 값을 유지한다. 적용하는 축에만 최소·최대 설정을 반영해 다른 성분이 같이 바뀌지 않게 한다.
	if (Enabled == 0.f)
	{
		return Size;
	}

	f32_t Result = Size * Factor;

	if (Minimum > 0.f)
	{
		Result = (max)(Result, Minimum);
	}

	if (Maximum > 0.f)
	{
		Result = (min)(Result, Maximum);
	}

	return Result;
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceUpdateModules (CurrentSize에 Particle.vSize 전달)
// 원본 크기·속도를 클라이언트 축·단위 기준으로 변환해 파티클별 마스크와 상한·하한을 적용한다.
float3_t Apply_SourceSizeVelocity(
	const Client::EFFECT_ELEMENT_DESC& Element,
	const float3_t& CurrentSize,
	const float3_t& CurrentVelocity,
	const float3_t& SourceMultiplier,
	const float3_t& Mask,
	const float3_t& CapMin,
	const float3_t& CapMax)
{
	// Cascade multiplies live Size, leaving BaseSize for the next update.
	// Velocity is stored in metres/sec here; the source uses centimetres/sec.
	const float3_t Scale = Scale3(UE3_SizeToClient(Element, SourceMultiplier), Length3(CurrentVelocity) * 100.f);

	return {
		Scale_VelocityAxis(CurrentSize.x, Scale.x, Mask.x, CapMin.x, CapMax.x),
		Scale_VelocityAxis(CurrentSize.y, Scale.y, Mask.y, CapMin.y, CapMax.y),
		Scale_VelocityAxis(CurrentSize.z, Scale.z, Mask.z, CapMin.z, CapMax.z)};
}

// 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules (CurrentSize에 Particle.vSize 전달)
// Element, CurrentSize, CurrentVelocity를 Apply_SourceSizeVelocity에 넘긴다.
float3_t Apply_SourceSizeVelocity(
	const Client::EFFECT_ELEMENT_DESC& Element,
	const Client::EFFECT_SOURCE_MODULE_DESC& Module,
	const float3_t& CurrentSize,
	const float3_t& CurrentVelocity,
	const float3_t& SourceMultiplier)
{
	const float3_t Mask = UE3_SizeToClient(
		Element,
		float3_t(
			SourceBool(Module, "multiplyx", true) ? 1.f : 0.f,
			SourceBool(Module, "multiplyy", true) ? 1.f : 0.f,
			SourceBool(Module, "multiplyz", true) ? 1.f : 0.f));
	const float3_t CapMin = UE3_StartSizeToClient(
		Element,
		float3_t(
			SourceNumber(Module, "capminsize.x", 0.f),
			SourceNumber(Module, "capminsize.y", 0.f),
			SourceNumber(Module, "capminsize.z", 0.f)));
	const float3_t CapMax = UE3_StartSizeToClient(
		Element,
		float3_t(
			SourceNumber(Module, "capmaxsize.x", 0.f),
			SourceNumber(Module, "capmaxsize.y", 0.f),
			SourceNumber(Module, "capmaxsize.z", 0.f)));

	return Apply_SourceSizeVelocity(Element, CurrentSize, CurrentVelocity, SourceMultiplier, Mask, CapMin, CapMax);
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceUpdateModules (CurrentSize에 Particle.vSize 전달)
// CurrentSize, Scale를 Multiply3에 넘긴다.
float3_t Apply_SourceSizeLife(
	const Client::EFFECT_ELEMENT_DESC& Element,
	const array<bool_t, 3u>& MultiplyAxis,
	const float3_t& CurrentSize,
	const float3_t& SourceMultiplier)
{
	const float3_t Scale = UE3_SizeToClient(
		Element,
		float3_t(
			MultiplyAxis[0u] ? SourceMultiplier.x : 1.f,
			MultiplyAxis[1u] ? SourceMultiplier.y : 1.f,
			MultiplyAxis[2u] ? SourceMultiplier.z : 1.f));

	return Multiply3(CurrentSize, Scale);
}

// 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules (CurrentSize에 Particle.vSize 전달)
// Element, CurrentSize, SourceMultiplier를 Apply_SourceSizeLife에 넘긴다.
float3_t Apply_SourceSizeLife(
	const Client::EFFECT_ELEMENT_DESC& Element,
	const Client::EFFECT_SOURCE_MODULE_DESC& Module,
	const float3_t& CurrentSize,
	const float3_t& SourceMultiplier)
{
	return Apply_SourceSizeLife(
		Element,
		array<bool_t, 3u>{
			SourceBool(Module, "multiplyx", true),
			SourceBool(Module, "multiplyy", true),
			SourceBool(Module, "multiplyz", true)},
		CurrentSize,
		SourceMultiplier);
}

// 대표 호출 위치 · CEffectPlayback::Apply_SourceSubUV
// 입력 Module와 PropertyPath를 Find_SourceLiteral에 전달한다.
string_view SourceString(const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view PropertyPath)
{
	const Client::EFFECT_SOURCE_LITERAL_DESC* pLiteral = Find_SourceLiteral(Module, PropertyPath);

	return nullptr != pLiteral && Client::EFFECT_SOURCE_LITERAL_KIND::STRING == pLiteral->eKind
			   ? string_view(pLiteral->strString)
			   : string_view{};
}

// 대표 호출 위치 · CEffectPlayback::Reset
// SourceBool에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t SourceModule_Enabled(const Client::EFFECT_SOURCE_MODULE_DESC& Module)
{
	return SourceBool(Module, "benabled", true);
}

NS_END
