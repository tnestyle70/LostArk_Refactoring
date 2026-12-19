#include "Effect_ManualParticleAuthoring.h"
#include "Shared_Macros.h"
#include "Effect_ArtistMaterial.h"
#include "Effect_MaterialTemplate.h"

using namespace Client;

NS_BEGIN(EffectManualParticleAuthoringPrivate)
constexpr string_view MANUAL_EMITTER_NAME = "manual.particle.v1";
constexpr array MODULE_TYPES{
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::REQUIRED, "Required", "particlemodulerequired"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{EFFECT_MANUAL_PARTICLE_MODULE_KIND::SPAWN, "Spawn Rate", "particlemodulespawn"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::LIFETIME, "Lifetime", "particlemodulelifetime"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{EFFECT_MANUAL_PARTICLE_MODULE_KIND::SIZE, "Start Size", "particlemodulesize"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{EFFECT_MANUAL_PARTICLE_MODULE_KIND::COLOR, "Start Color", "particlemodulecolor"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::COLOR_SCALE_OVER_LIFE,
		"Color Scale Over Life",
		"particlemodulecolorscaleoverlife"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::SIZE_BY_TIME, "Size Scale By Time", "particlemodulesizescalebytime"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::SIZE_OVER_LIFE, "Size Multiply Life", "particlemodulesizemultiplylife"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::DYNAMIC_PARAMETER, "Dynamic Parameters", "particlemoduleparameterdynamic"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::SPAWN_PER_UNIT, "Spawn Per Unit", "particlemodulespawnperunit"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::LOCATION, "Start Location", "particlemodulelocation"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::SPHERE_LOCATION,
		"Sphere Location",
		"particlemodulelocationprimitivesphere"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::VELOCITY, "Initial Velocity", "particlemodulevelocity"},
	EFFECT_MANUAL_PARTICLE_MODULE_TYPE{
		EFFECT_MANUAL_PARTICLE_MODULE_KIND::RIBBON_TYPE_DATA, "Ribbon Geometry", "particlemoduletypedataribbon"}};
constexpr array MATERIAL_TYPES{
	EFFECT_MANUAL_PARTICLE_MATERIAL_TYPE{
		"Water Ribbon 2836", "effect.ue3.kouku-2836-native.v1", EFFECT_ELEMENT_KIND::TRAIL},
	EFFECT_MANUAL_PARTICLE_MATERIAL_TYPE{
		"Water Ribbon 3007", "effect.ue3.kouku-3007-native.v1", EFFECT_ELEMENT_KIND::TRAIL},
	EFFECT_MANUAL_PARTICLE_MATERIAL_TYPE{
		"RGB Split 2428", "effect.ue3.kouku-2428-native.v1", EFFECT_ELEMENT_KIND::PARTICLE}};

// 대표 호출 위치 · Is_ManualParticleElement
// Element.ResourceBindings의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
bool Is_BlankParticleFamily(const EFFECT_ELEMENT_DESC& Element)
{
	return (Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE || Element.eKind == EFFECT_ELEMENT_KIND::TRAIL) &&
		   std::none_of(
			   Element.ResourceBindings.begin(),
			   Element.ResourceBindings.end(),
			   [](const auto& Binding)
			   {
				   return Binding.strSlotId == EFFECT_MESH_SHAPE_SLOT_ID;
			   });
}

// 호출 위치 · Make_Module
// 원본 속성 경로와 진릿값을 하나의 이펙트 리터럴 설명으로 만들어 등록한다.
void Add_Bool(EFFECT_SOURCE_MODULE_DESC& Module, const string& Path, bool Value)
{
	EFFECT_SOURCE_LITERAL_DESC Literal;
	Literal.strPropertyPath = Path;
	Literal.eKind = EFFECT_SOURCE_LITERAL_KIND::BOOLEAN;
	Literal.bBoolean = Value;
	Module.Literals.push_back(std::move(Literal));
}
// 호출 위치 · Make_Module
// 원본 속성 경로와 숫자 값을 하나의 이펙트 리터럴 설명으로 만들어 등록한다.
void Add_Number(EFFECT_SOURCE_MODULE_DESC& Module, const string& Path, double Value)
{
	EFFECT_SOURCE_LITERAL_DESC Literal;
	Literal.strPropertyPath = Path;
	Literal.eKind = EFFECT_SOURCE_LITERAL_KIND::NUMBER;
	Literal.fNumber = Value;
	Module.Literals.push_back(std::move(Literal));
}
// 호출 위치 · Make_Module
// 원본 속성 경로와 문자열 값을 하나의 이펙트 리터럴 설명으로 만들어 등록한다.
void Add_String(EFFECT_SOURCE_MODULE_DESC& Module, const string& Path, const string& Value)
{
	EFFECT_SOURCE_LITERAL_DESC Literal;
	Literal.strPropertyPath = Path;
	Literal.eKind = EFFECT_SOURCE_LITERAL_KIND::STRING;
	Literal.strString = Value;
	Module.Literals.push_back(std::move(Literal));
}

// 빈 모듈에는 LUT나 원본 key를 넣지 않는다. cm 기반 simulation 값은 module editor에서
// 그대로 편집하며, 실제 cm→m 변환은 기존 CEffectPlayback의 한 경로가 책임진다.
// 대표 호출 위치 · Add_Scalar
void Add_Constant(EFFECT_SOURCE_MODULE_DESC& Module, const char* Path, uint32_t Components, const float4_t& Value)
{
	EFFECT_DISTRIBUTION_DESC Distribution;
	Distribution.strPropertyPath = Path;
	Distribution.strSourceClass = Components == 1u ? "distributionfloatconstant" : "distributionvectorconstant";
	Distribution.strSourceObjectPath = Module.strObjectPath + "." + Path;
	Distribution.iComponentCount = Components;
	Distribution.vDefaultMinimum = Distribution.vDefaultMaximum = Value;
	Module.Distributions.push_back(std::move(Distribution));
}
// 호출 위치 · Make_Module
// 입력 Module와 Path, 1u를 Add_Constant에 전달한다.
void Add_Scalar(EFFECT_SOURCE_MODULE_DESC& Module, const char* Path, float Value)
{
	Add_Constant(Module, Path, 1u, {Value, 0.f, 0.f, 0.f});
}
// 호출 위치 · Make_Module
// 입력 Module와 Path, 3u를 Add_Constant에 전달한다.
void Add_Vector(EFFECT_SOURCE_MODULE_DESC& Module, const char* Path, float Value)
{
	Add_Constant(Module, Path, 3u, {Value, Value, Value, 0.f});
}

// 호출 위치 · Try_AddManualParticleModule
EFFECT_SOURCE_MODULE_DESC Make_Module(const EFFECT_MANUAL_PARTICLE_MODULE_TYPE& Type)
{
	EFFECT_SOURCE_MODULE_DESC Module;
	Module.strClassName = Type.pClassName;
	Module.strStableId = "manual." + Module.strClassName;
	Module.strObjectPath = Module.strStableId;
	Add_Bool(Module, "benabled", true);
	Add_Bool(Module, "bspawnmodule", true);
	Add_Bool(Module, "bupdatemodule", true);

	switch (Type.eKind)
	{
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::REQUIRED:
		Add_Scalar(Module, "spawnrate", 0.f);
		// Required의 spawnrate는 portable ABI의 비실행 null CDO 자리다.
		// 실제 발생량은 독립 Spawn 모듈의 rate에서만 편집한다.
		Module.Distributions.back().strSourceClass.clear();
		Module.Distributions.back().strSourceObjectPath.clear();
		Add_Number(Module, "subimages_horizontal", 1.0);
		Add_Number(Module, "subimages_vertical", 1.0);
		Add_Number(Module, "offsetcenterx", 0.5);
		Add_Number(Module, "offsetcentery", 0.5);
		Add_Number(Module, "randomimagetime", 1.0);
		Add_Bool(Module, "bkilloncompleted", false);
		Add_Bool(Module, "buselegacyemittertime", false);
		Add_Bool(Module, "ballowimageflipping", false);
		Add_Bool(Module, "bsquareimageflipping", false);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::SPAWN:
		Add_Scalar(Module, "rate", 20.f);
		Add_Scalar(Module, "ratescale", 1.f);
		Add_Bool(Module, "bprocessspawnrate", true);
		Add_Bool(Module, "bprocessburstlist", true);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::LIFETIME:
		Add_Scalar(Module, "lifetime", 1.f);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::SIZE:
		Add_Vector(Module, "startsize", 10.f);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::COLOR:
		Add_Scalar(Module, "startalpha", 1.f);
		Add_Vector(Module, "startcolor", 1.f);
		Add_Bool(Module, "bclampalpha", true);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::COLOR_SCALE_OVER_LIFE:
		Add_Scalar(Module, "alphascaleoverlife", 1.f);
		Add_Vector(Module, "colorscaleoverlife", 1.f);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::SIZE_BY_TIME:
		Add_Vector(Module, "sizescalebytime", 1.f);
		for (const char* Axis : {"benablex", "benabley", "benablez"})
		{
			Add_Bool(Module, Axis, true);
		}
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::SIZE_OVER_LIFE:
		Add_Vector(Module, "lifemultiplier", 1.f);
		for (const char* Axis : {"multiplyx", "multiplyy", "multiplyz"})
		{
			Add_Bool(Module, Axis, true);
		}
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::DYNAMIC_PARAMETER:
		Add_Number(Module, "updateflags", 15.0);
		for (uint32_t Index = 0u; Index < 4u; ++Index)
		{
			const string Prefix = "dynamicparams[" + std::to_string(Index) + "].";

			Add_Scalar(Module, (Prefix + "paramvalue").c_str(), 1.f);
			Add_String(Module, Prefix + "paramname", "Parameter" + std::to_string(Index));
			Add_String(Module, Prefix + "valuemethod", "edpv_userset");
			Add_Bool(Module, Prefix + "bspawntimeonly", false);
			Add_Bool(Module, Prefix + "buseemittertime", false);
			Add_Bool(Module, Prefix + "bscalevelocitybyparamvalue", false);
		}
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::SPAWN_PER_UNIT:
		Add_Scalar(Module, "spawnperunit", 1.f);
		Add_Number(Module, "unitscalar", 100.0);
		Add_Number(Module, "movementtolerance", 0.0);
		Add_Bool(Module, "bprocessspawnrate", true);
		Add_Bool(Module, "bprocessburstlist", true);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::LOCATION:
		Add_Vector(Module, "startlocation", 0.f);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::SPHERE_LOCATION:
		Add_Vector(Module, "startlocation", 0.f);
		Add_Scalar(Module, "startradius", 0.f);
		Add_Scalar(Module, "velocityscale", 0.f);
		for (const char* Axis : {"positive_x", "positive_y", "positive_z", "negative_x", "negative_y", "negative_z"})
		{
			Add_Bool(Module, Axis, true);
		}
		Add_Bool(Module, "surfaceonly", false);
		Add_Bool(Module, "velocity", false);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::VELOCITY:
		Add_Vector(Module, "startvelocity", 0.f);
		Add_Scalar(Module, "startvelocityradial", 0.f);
		Add_Bool(Module, "binworldspace", false);
		Add_Bool(Module, "bapplyownerscale", false);
		break;
	case EFFECT_MANUAL_PARTICLE_MODULE_KIND::RIBBON_TYPE_DATA:
		Add_Number(Module, "sheetspertrail", 1.0);
		Add_Number(Module, "maxtrailcount", 1.0);
		Add_Number(Module, "maxparticleintrailcount", 64.0);
		Add_Number(Module, "distancetessellationstepsize", 10.0);
		Add_Number(Module, "maxtessellationbetweenparticles", 1.0);
		Add_Number(Module, "tangenttessellationscalar", 0.0);
		Add_Number(Module, "tilingdistance", 100.0);
		Add_Bool(Module, "brendergeometry", true);
		Add_Bool(Module, "bclipsourcesegement", false);
		Add_Bool(Module, "bspawninitialparticle", true);
		Add_Bool(Module, "bdeadtrailsondeactivate", true);
		Add_Bool(Module, "bdeadtrailsonsourceloss", true);
		Add_Bool(Module, "benableprevioustangentrecalculation", false);
		Add_Bool(Module, "btangentrecalculationeveryframe", false);
		break;
	default:
		break;
	}

	return Module;
}

// 호출 위치 · Try_AssignManualMaterial
// Name의 npos 값을 입력으로 사용한다.
float Neutral_Scalar(const string_view Name)
{
	// 배율/지수는1, 이동/편향/색 제거/왜곡은0인 수동 시작값이다.
	// registry에는 parameter 이름/packing만 있으므로 특정 원본 MIC의 값을 암묵적으로 채우지 않는다.
	return Name.find("panner") != Name.npos || Name.ends_with("_pos") || Name.ends_with("_bias") ||
				   Name.ends_with("_des") || Name == "desaturation" || Name == "distort_str"
			   ? 0.f
			   : 1.f;
}
NS_END

using namespace EffectManualParticleAuthoringPrivate;

span<const Client::EFFECT_MANUAL_PARTICLE_MODULE_TYPE> Client::Get_ManualParticleModuleTypes()
{
	return MODULE_TYPES;
}
// 수동 파티클 편집 화면에 제공할 재질 종류 목록을 고정 MATERIAL_TYPES 표에서 반환한다.
span<const Client::EFFECT_MANUAL_PARTICLE_MATERIAL_TYPE> Client::Get_ManualParticleMaterialTypes()
{
	return MATERIAL_TYPES;
}

// 대표 호출 위치 · Effect_ParticleDomainAuthoring.cpp의 Read_Control
// Recipe.strEmitterName 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t Client::Is_ManualParticleElement(const EFFECT_ELEMENT_DESC& Element)
{
	const auto& Recipe = Element.SourceRecipe;

	return Recipe.bEnabled && Recipe.bAuthoredModuleOverrides && Recipe.strEmitterName == MANUAL_EMITTER_NAME &&
		   Recipe.strSourceContractProfileId.empty() && Recipe.strSourceContractSha256.empty() &&
		   Recipe.strSourceGraphSha256.empty() && Is_BlankParticleFamily(Element) &&
		   ((Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && Recipe.strRendererShape == "sprite") ||
			(Element.eKind == EFFECT_ELEMENT_KIND::TRAIL && Recipe.strRendererShape == "ribbon"));
}

bool_t Client::Try_AssignManualMaterial(
	const string_view strRuntimeProfileId, EFFECT_ELEMENT_DESC& Element, string& strOutError)
{
	const auto Type = std::find_if(
		MATERIAL_TYPES.begin(),
		MATERIAL_TYPES.end(),
		[&](const auto& Value)
		{
			return Value.pRuntimeProfileId == strRuntimeProfileId;
		});
	const auto* Program = Find_ArtistProgram(strRuntimeProfileId);

	// 판단 1. Program의 멤버 strSourceMaterialPath에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (Type == MATERIAL_TYPES.end() || !Program || Type->eElementKind != Element.eKind ||
		!Is_ManualParticleElement(Element) || Program->bMesh || Program->bModelCue ||
		Program->strRendererShape != Element.SourceRecipe.strRendererShape)
	{
		strOutError = "Choose a compatible manual Sprite Particle or Ribbon material.";
		return false;
	}

	EFFECT_MATERIAL_DESC Material;
	Material.strTemplateId = "effect.source_material";
	Material.strSourceMaterialPath = Program->strSourceMaterialPath;
	Material.eRenderProfile = Program->eRenderProfile;
	auto& Source = Material.SourceMaterial;
	Source.bEnabled = true;
	Source.eStatus = EFFECT_SOURCE_MATERIAL_STATUS::RECONSTRUCTED_PROFILE;
	Source.strProfileId = Program->strProfileId;
	Source.strRuntimeShaderProfileId = Program->strRuntimeProfileId;
	Source.strParentMaterialPath = Program->strParentMaterialPath;

	// 판단 2. Source.Textures에 넣을 값은 Program->TextureNames의 각 항목에서 가져온다.
	for (const auto Name : Program->TextureNames)
	{
		EFFECT_NAMED_TEXTURE_DESC Texture;
		Texture.strName = Name;
		Texture.strSamplingEvidence = "manual.texture-binding.v1";
		Source.Textures.push_back(std::move(Texture));
	}

	for (const auto& Parameter : Program->Parameters)
	{
		if (Parameter.bVector)
		{
			EFFECT_NAMED_FLOAT4_DESC Value;
			Value.strName = Parameter.strName;
			Value.vValue = {0.f, 0.f, 0.f, 1.f};
			Source.Vectors.push_back(std::move(Value));
		}
		else
		{
			EFFECT_NAMED_FLOAT_DESC Value;
			Value.strName = Parameter.strName;
			Value.fValue = Neutral_Scalar(Parameter.strName);
			Source.Scalars.push_back(std::move(Value));
		}
	}

	// Static switch는 컴파일된 shader 선택의 일부다. 현재 선택 variant의 고정값을 명시한다.
	for (const auto& Switch : Program->StaticSwitches)
	{
		EFFECT_NAMED_BOOL_DESC Value;
		Value.strName = Switch.strName;
		Value.bValue = Switch.bValue;
		Source.StaticSwitches.push_back(std::move(Value));
	}

	Element.Material = std::move(Material);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Try_EnableManualSimulation
bool_t Client::Try_AddManualParticleModule(
	EFFECT_ELEMENT_DESC& Element, const EFFECT_MANUAL_PARTICLE_MODULE_KIND eKind, string& strOutError)
{
	const auto Type = std::find_if(
		MODULE_TYPES.begin(),
		MODULE_TYPES.end(),
		[&](const auto& Value)
		{
			return Value.eKind == eKind;
		});

	// 판단 1. MODULE_TYPES의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!Is_ManualParticleElement(Element) || Type == MODULE_TYPES.end() ||
		(eKind == EFFECT_MANUAL_PARTICLE_MODULE_KIND::RIBBON_TYPE_DATA && Element.eKind != EFFECT_ELEMENT_KIND::TRAIL))
	{
		strOutError = "This module requires a compatible manual particle simulation.";
		return false;
	}

	if (std::any_of(
			Element.SourceRecipe.Modules.begin(),
			Element.SourceRecipe.Modules.end(),
			[&](const auto& Module)
			{
				return Module.strClassName == Type->pClassName;
			}))
	{
		strOutError = "That module already exists.";
		return false;
	}

	auto Module = Make_Module(*Type);

	// TypeData 연결은 배열 위치가 아니라 새 module의 stable ID를 사용한다.
	if (eKind == EFFECT_MANUAL_PARTICLE_MODULE_KIND::RIBBON_TYPE_DATA)
	{
		Element.RuntimeCarrier.eKind = EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1;
		Element.RuntimeCarrier.eAdmission = EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION::BOUNDED;
		Element.RuntimeCarrier.strTypeDataModuleStableId = Module.strStableId;
	}

	Element.SourceRecipe.Modules.push_back(std::move(Module));
	strOutError.clear();

	return true;
}

// 호출 위치 · Effect_ParticleDomainAuthoring.cpp의 Try_EnableParticleDomainAuthoring
bool_t Client::Try_EnableManualSimulation(EFFECT_ELEMENT_DESC& Element, string& strOutError)
{
	if (Is_ManualParticleElement(Element))
	{
		strOutError.clear();
		return true;
	}

	if (!Is_BlankParticleFamily(Element) || Element.strElementId.empty() || Element.strElementId.size() > 256u ||
		Element.SourceRecipe.bEnabled || !Element.SourceRecipe.Modules.empty() || !Element.RuntimeCarrier.Is_Empty() ||
		Element.Material.SourceMaterial.bEnabled || Element.Renderer.eType != EFFECT_RENDERER_TYPE::END ||
		Element.Renderer.eSourceSpace != EFFECT_SOURCE_SPACE::END || Element.Material.Execution.bEnabled ||
		Element.Material.Execution.bFailClosed)
	{
		strOutError = "Enable manual modules on a Basic Sprite Particle or Ribbon.";
		return false;
	}

	EFFECT_ELEMENT_DESC Staged = Element;
	Staged.SourceRecipe = {};
	Staged.SourceRecipe.bEnabled = true;
	Staged.SourceRecipe.bAuthoredModuleOverrides = true;
	Staged.SourceRecipe.strEmitterName = MANUAL_EMITTER_NAME;
	// 판단 1. Provider 검증의 occurrence/emitter 쌍은 이 새 Element 자신의 identity로 완성한다.
	// 원본 occurrence를 차용하지 않으며 다른 emitter 의존성을 만들지 않는다.
	Staged.SourceRecipe.strParticleSystemOccurrenceId = Element.strElementId;
	Staged.SourceRecipe.strRendererShape = Element.eKind == EFFECT_ELEMENT_KIND::TRAIL ? "ribbon" : "sprite";
	// Duration0은 사용자가 편집한 Timing의 발생 구간을 사용한다. 입자별 수명은 Lifetime 모듈이다.
	Staged.SourceRecipe.fEmitterDurationSeconds = 0.f;
	Staged.SourceRecipe.iEmitterLoopCount = 1u;

	for (const auto Kind :
		 {EFFECT_MANUAL_PARTICLE_MODULE_KIND::REQUIRED,
		  EFFECT_MANUAL_PARTICLE_MODULE_KIND::SPAWN,
		  EFFECT_MANUAL_PARTICLE_MODULE_KIND::LIFETIME,
		  EFFECT_MANUAL_PARTICLE_MODULE_KIND::SIZE,
		  EFFECT_MANUAL_PARTICLE_MODULE_KIND::COLOR})
	{
		if (!Try_AddManualParticleModule(Staged, Kind, strOutError))
		{
			return false;
		}
	}

	if (Staged.eKind == EFFECT_ELEMENT_KIND::TRAIL &&
		!Try_AddManualParticleModule(Staged, EFFECT_MANUAL_PARTICLE_MODULE_KIND::RIBBON_TYPE_DATA, strOutError))
	{
		return false;
	}

	Element = std::move(Staged);
	strOutError.clear();

	return true;
}
