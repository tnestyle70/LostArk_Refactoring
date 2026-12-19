#include "Effect_ParticleDomainAuthoring.h"
#include "Client_StdDefines.h"
#include "Effect_ManualParticleAuthoring.h"
#include "Effect_MaterialDomainAuthoring.h"

NS_BEGIN(EffectParticleDomainAuthoringPrivate)
using Field = EFFECT_PARTICLE_DOMAIN_FIELD;
using ModuleKind = EFFECT_MANUAL_PARTICLE_MODULE_KIND;

// Get_Binding이 편집 대상 모듈과 원본 속성 경로를 연결한다. 저장할 구성요소 수와 화면 표시 배율을 함께 전달한다.
struct FIELD_BINDING final
{
	const char* pModule = "";
	string strProperty;
	ModuleKind eModuleKind = ModuleKind::END;
	uint32_t iStoredComponents = 1u;
	f32_t fDisplayScale = 1.f;
};

// 대표 호출 위치 · Is_SupportedShape
// Element.eKind, SourceRecipe.strRendererShape 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool Is_Ribbon(const EFFECT_ELEMENT_DESC& Element)
{
	return Element.eKind == EFFECT_ELEMENT_KIND::TRAIL && Element.SourceRecipe.strRendererShape == "ribbon";
}

// 대표 호출 위치 · Owns_PortableValues
// Element.eKind, SourceRecipe.strRendererShape 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool Is_SupportedShape(const EFFECT_ELEMENT_DESC& Element)
{
	return Element.SourceRecipe.bEnabled &&
		   ((Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && Element.SourceRecipe.strRendererShape == "sprite") ||
			Is_Ribbon(Element));
}

// 호출 위치 · Read_Control
// Element를 Is_SupportedShape에 넘긴다.
bool Owns_PortableValues(const EFFECT_ELEMENT_DESC& Element)
{
	const auto& Recipe = Element.SourceRecipe;

	return Is_SupportedShape(Element) && Recipe.bAuthoredModuleOverrides && Recipe.strSourceContractProfileId.empty() &&
		   Recipe.strSourceContractSha256.empty() && Recipe.strSourceGraphSha256.empty();
}

// 이미 ordinary codec이 받는 독립 복원 occurrence는 첫 명시적 편집에서만 저작
// 소유권을 얻을 수 있다. sealed compiler/renderer와 외부 emitter 의존성은 해제하지
// 않는다. 읽기나 같은 값 적용은 원본 flag와 cooked lookup을 그대로 보존한다.
// 호출 위치 · Read_Control
bool Can_AuthorRestoredValues(const EFFECT_ELEMENT_DESC& Element)
{
	const auto& Recipe = Element.SourceRecipe;

	return Is_SupportedShape(Element) && Element.bVisible && !Recipe.bSimulationOnly &&
		   Recipe.strParticleSystemOccurrenceId.empty() && Recipe.strSourceContractProfileId.empty() &&
		   Recipe.strSourceContractSha256.empty() && Recipe.strSourceGraphSha256.empty() &&
		   Element.ActionCueAttachment.bEnabled && Element.ActionCueAttachment.bFollow &&
		   !Element.ActionCueAttachment.strRuntimeBoneName.empty() &&
		   Element.ActionCueAttachment.strModelCueId.empty() && !Element.TransformInheritance.bEnabled &&
		   !Element.SourceTransformTrack && !Element.SourcePresentation.bEnabled &&
		   Element.Renderer.eType == EFFECT_RENDERER_TYPE::END &&
		   Element.Renderer.eSourceSpace == EFFECT_SOURCE_SPACE::END &&
		   (!Is_Ribbon(Element) ||
			Element.RuntimeCarrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1);
}

// 대표 호출 위치 · Get_Binding
// 필드 열거값이 DYNAMIC_X부터 DYNAMIC_W까지의 동적 성분 범위에 있는지 확인한다.
bool Is_Dynamic(const Field eField)
{
	return eField >= Field::DYNAMIC_X && eField <= Field::DYNAMIC_W;
}

// 대표 호출 위치 · Read_Control
// 파티클 편집 필드별로 연결할 원본 모듈과 속성 경로·저장 형식을 선택한다.
FIELD_BINDING Get_Binding(const Field eField)
{
	switch (eField)
	{
	case Field::EMISSION_RATE:
		return {"particlemodulespawn", "rate", ModuleKind::SPAWN};
	case Field::DISTANCE_SPACING:
		return {"particlemodulespawnperunit", "spawnperunit", ModuleKind::SPAWN_PER_UNIT};
	case Field::LIFETIME:
		return {"particlemodulelifetime", "lifetime", ModuleKind::LIFETIME};
	case Field::START_SIZE:
		return {"particlemodulesize", "startsize", ModuleKind::SIZE, 3u, .01f};
	case Field::INITIAL_VELOCITY:
		return {"particlemodulevelocity", "startvelocity", ModuleKind::VELOCITY, 3u, .01f};
	case Field::INITIAL_COLOR:
		return {"particlemodulecolor", "startcolor", ModuleKind::COLOR, 3u};
	case Field::INITIAL_OPACITY:
		return {"particlemodulecolor", "startalpha", ModuleKind::COLOR};
	case Field::SPAWN_OFFSET:
		return {"particlemodulelocation", "startlocation", ModuleKind::LOCATION, 3u, .01f};
	case Field::SPAWN_RADIUS:
		return {"particlemodulelocationprimitivesphere", "startradius", ModuleKind::SPHERE_LOCATION, 1u, .01f};
	case Field::SIZE_OVER_LIFE:
		return {"particlemodulesizemultiplylife", "lifemultiplier", ModuleKind::SIZE_OVER_LIFE, 3u};
	case Field::ALPHA_OVER_LIFE:
		return {"particlemodulecolorscaleoverlife", "alphascaleoverlife", ModuleKind::COLOR_SCALE_OVER_LIFE};
	case Field::SIZE_OVER_TIME:
		return {"particlemodulesizescalebytime", "sizescalebytime", ModuleKind::SIZE_BY_TIME, 3u};
	default:
		if (Is_Dynamic(eField))
		{
			return {
				"particlemoduleparameterdynamic",
				"dynamicparams[" +
					std::to_string(static_cast<uint32_t>(eField) - static_cast<uint32_t>(Field::DYNAMIC_X)) +
					"].paramvalue",
				ModuleKind::DYNAMIC_PARAMETER};
		}
		return {};
	}
}

// 같은 class가 두 번 적용되면 둘을 합치는 UI 값 하나로는 원래 실행 순서를
// 표현할 수 없다. 모호한 모듈을 임의로 첫 행에 연결하지 않는다.
// 대표 호출 위치 · Read_Control
const EFFECT_SOURCE_MODULE_DESC* Find_Module(const EFFECT_ELEMENT_DESC& Element, const char* pClass, bool& bAmbiguous)
{
	const EFFECT_SOURCE_MODULE_DESC* pResult = nullptr;
	bAmbiguous = false;

	// 판단 1. 조건을 만족한 시점의 반환값은 nullptr이다. 끝까지 순회한 뒤의 반환값은 pResult이다.
	for (const auto& Module : Element.SourceRecipe.Modules)
	{
		// 판단 1-1. 이번 순회가 찾는 이름은 pClass다. Module.strClassName가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Module.strClassName != pClass)
		{
			continue;
		}

		if (pResult)
		{
			bAmbiguous = true;
			return nullptr;
		}

		pResult = &Module;
	}

	return pResult;
}

// 대표 호출 위치 · Read_Bool
// 원본 모듈에서 지정한 속성의 리터럴을 찾아 해당 설명의 주소를 반환한다.
const EFFECT_SOURCE_LITERAL_DESC* Find_Literal(const EFFECT_SOURCE_MODULE_DESC& Module, const string_view Path)
{
	const EFFECT_SOURCE_LITERAL_DESC* pResult = nullptr;

	// 판단 1. 조건을 만족한 시점의 반환값은 nullptr이다. 끝까지 순회한 뒤의 반환값은 pResult이다.
	for (const auto& Literal : Module.Literals)
	{
		// 판단 1-1. 이번 순회의 경로 기준은 Path이다. Literal.strPropertyPath 값이 다르면 이 항목을 건너뛴다.
		if (Literal.strPropertyPath != Path)
		{
			continue;
		}

		if (pResult)
		{
			return nullptr;
		}

		pResult = &Literal;
	}

	return pResult;
}

// 호출 위치 · Can_UpdateModule
// Literal->eKind 값이 EFFECT_SOURCE_LITERAL_KIND::BOOLEAN와 다른 경우 false를 반환한다. 입력 Module와 Path를 Find_Literal에 전달한다.
bool Read_Bool(const EFFECT_SOURCE_MODULE_DESC& Module, const string_view Path, const bool Default, bool& Result)
{
	const auto* Literal = Find_Literal(Module, Path);

	// 판단 1. Literal의 멤버 eKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!Literal)
	{
		Result = Default;
		return true;
	}

	if (Literal->eKind != EFFECT_SOURCE_LITERAL_KIND::BOOLEAN)
	{
		return false;
	}

	Result = Literal->bBoolean;

	return true;
}

// 대표 호출 위치 · Read_Control
// 파티클 원본에서 지정 경로에 대응하는 분포 설명을 찾아 넘긴다.
const EFFECT_DISTRIBUTION_DESC* Find_Distribution(const EFFECT_SOURCE_MODULE_DESC& Module, const string_view Path)
{
	const EFFECT_DISTRIBUTION_DESC* pResult = nullptr;

	// 판단 1. 조건을 만족한 시점의 반환값은 nullptr이다. 끝까지 순회한 뒤의 반환값은 pResult이다.
	for (const auto& Distribution : Module.Distributions)
	{
		// 판단 1-1. 이번 순회의 경로 기준은 Path이다. Distribution.strPropertyPath 값이 다르면 이 항목을 건너뛴다.
		if (Distribution.strPropertyPath != Path)
		{
			continue;
		}

		if (pResult)
		{
			return nullptr;
		}

		pResult = &Distribution;
	}

	return pResult;
}

// 대표 호출 위치 · Same_Value
// 편집기에 실제 표시하는 Count개 성분을 동일한 순서로 비교한다.
bool Equal_Visible(const float4_t& Left, const float4_t& Right, const uint32_t Count)
{
	for (uint32_t Index = 0u; Index < Count; ++Index)
	{
		if ((&Left.x)[Index] != (&Right.x)[Index])
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · Try_SetParticleDomainValue
// 표시 중인 성분 수만큼 최소·최대 벡터와 추가 키를 대조해 편집값이 달라졌는지 판정한다.
bool Same_Value(
	const EFFECT_PARTICLE_DOMAIN_VALUE& Left, const EFFECT_PARTICLE_DOMAIN_VALUE& Right, const uint32_t Count)
{
	if (!Equal_Visible(Left.vMinimum, Right.vMinimum, Count) || !Equal_Visible(Left.vMaximum, Right.vMaximum, Count) ||
		Left.Keys.size() != Right.Keys.size())
	{
		return false;
	}

	for (size_t Index = 0u; Index < Left.Keys.size(); ++Index)
	{
		const auto& A = Left.Keys[Index];
		const auto& B = Right.Keys[Index];

		if (A.fTime != B.fTime || !Equal_Visible(A.vMinimum, B.vMinimum, Count) ||
			!Equal_Visible(A.vMaximum, B.vMaximum, Count))
		{
			return false;
		}
	}

	return true;
}

// 원본 lookup의 range header는 편집 항목이 아니다. 선형 sample 위치를 실제
// evaluator와 같은 시간축으로 복원한다. 읽기만 할 때 원본 payload는 그대로 둔다.
// 대표 호출 위치 · Read_Control
bool Decode_Distribution(
	const EFFECT_DISTRIBUTION_DESC& Distribution, EFFECT_PARTICLE_DOMAIN_VALUE& Value, string& Error)
{
	if (!CEffectDistribution::Validate(Distribution, Error))
	{
		return false;
	}

	if (Distribution.iOperation < 1u || Distribution.iOperation > 2u || Distribution.iRandomLockAxes != 0u ||
		Distribution.eParameterBinding != EFFECT_DISTRIBUTION_PARAMETER_BINDING::NONE ||
		!Distribution.strParameterName.empty() || Distribution.ParameterMapping)
	{
		Error = "This input has a source parameter, random-axis or sealed evidence contract.";
		return false;
	}

	Value = {};

	const auto Sample = [&](const float Time, const bool Upper)
	{
		return CEffectDistribution::Evaluate(Distribution, Time, Upper ? float4_t(1.f, 1.f, 1.f, 1.f) : float4_t{});
	};

	Value.vMinimum = Sample(0.f, false);
	Value.vMaximum = Sample(0.f, true);

	if (!Distribution.LookupTable.empty())
	{
		const uint32_t Chunk = Distribution.iLookupTableChunkSize
								   ? Distribution.iLookupTableChunkSize
								   : Distribution.iComponentCount * Distribution.iOperation;
		const size_t Count = (Distribution.LookupTable.size() - 2u) / Chunk;

		if (Count > 128u)
		{
			Error = "This source curve has more than 128 exact samples.";
			return false;
		}

		if (Count > 1u && Distribution.fLookupTableTimeScale > 0.f)
		{
			for (size_t Index = 0u; Index < Count; ++Index)
			{
				const float Time =
					Distribution.fLookupTableStartTime + static_cast<float>(Index) / Distribution.fLookupTableTimeScale;

				Value.Keys.push_back({Time, Sample(Time, false), Sample(Time, true)});
			}
		}
	}
	else
	{
		// 판단 1. Value.Keys에 넣을 값은 Distribution.Keys의 각 항목에서 가져온다.
		for (const auto& Key : Distribution.Keys)
		{
			if (Key.eInterpolation != EFFECT_DISTRIBUTION_INTERPOLATION::LINEAR)
			{
				Error = "This source curve uses step or cubic interpolation and is preserved.";
				return false;
			}

			Value.Keys.push_back(
				{Key.fTime, Key.vMinimum, Distribution.iOperation == 2u ? Key.vMaximum : Key.vMinimum});
		}
	}

	// 판단 2. Uniform의 두 끝점은 source에서 역순일 수도 있다. 일정한 역순은 읽기 때
	// min/max로 정리하고 저장 때 원래 난수 방향을 복원한다. 시간 중간에 교차하는
	// 두 경계는 단순 min/max 선형 key로 같은 분포를 표현할 수 없으므로 보존한다.
	if (Distribution.iOperation == 2u && Value.Keys.size() > 1u)
	{
		for (uint32_t Axis = 0u; Axis < Distribution.iComponentCount; ++Axis)
		{
			bool Ascending = false;
			bool Descending = false;

			for (const auto& Key : Value.Keys)
			{
				Ascending |= (&Key.vMinimum.x)[Axis] < (&Key.vMaximum.x)[Axis];
				Descending |= (&Key.vMinimum.x)[Axis] > (&Key.vMaximum.x)[Axis];
			}

			if (Ascending && Descending)
			{
				Error = "The source random-range boundaries cross over time and are preserved.";
				return false;
			}
		}
	}

	// 시간에 따른 실제 값이 일정하면 두 개의 동일 sample을 raw 표로 노출하지 않는다.
	if (!Value.Keys.empty() &&
		std::all_of(
			Value.Keys.begin(),
			Value.Keys.end(),
			[&](const auto& Key)
			{
				return Equal_Visible(Key.vMinimum, Value.Keys.front().vMinimum, Distribution.iComponentCount) &&
					   Equal_Visible(Key.vMaximum, Value.Keys.front().vMaximum, Distribution.iComponentCount);
			}))
	{
		Value.vMinimum = Value.Keys.front().vMinimum;
		Value.vMaximum = Value.Keys.front().vMaximum;
		Value.Keys.clear();
	}

	return true;
}

// 호출 위치 · Read_Control
void Convert_ToDisplay(EFFECT_PARTICLE_DOMAIN_VALUE& Value, const Field eField, const float Scale)
{
	const auto Convert = [&](float4_t& Minimum, float4_t& Maximum)
	{
		// 판단 1. 파티클 속성의 저장 단위에 표시 배율을 적용해 최소·최대값을 편집 화면의 단위로 바꾼다.
		if (eField == Field::INITIAL_VELOCITY || eField == Field::SPAWN_OFFSET)
		{
			const auto A = Minimum;
			const auto B = Maximum;
			Minimum = {A.x * Scale, A.z * Scale, -B.y * Scale, A.w};
			Maximum = {B.x * Scale, B.z * Scale, -A.y * Scale, B.w};
		}
		else
		{
			for (uint32_t Index = 0u; Index < 3u; ++Index)
			{
				(&Minimum.x)[Index] *= Scale;
				(&Maximum.x)[Index] *= Scale;
			}
		}

		for (uint32_t Axis = 0u; Axis < 3u; ++Axis)
		{
			if ((&Minimum.x)[Axis] > (&Maximum.x)[Axis])
			{
				std::swap((&Minimum.x)[Axis], (&Maximum.x)[Axis]);
			}
		}
	};

	Convert(Value.vMinimum, Value.vMaximum);

	for (auto& Key : Value.Keys)
	{
		Convert(Key.vMinimum, Key.vMaximum);
	}
}

// 호출 위치 · Get_ParticleDomainControls
// 반환할 Control의 eField에 eField를 기록한다. bAllowRange에는 true를 대응시킨다.
EFFECT_PARTICLE_DOMAIN_CONTROL Make_Control(const Field eField, const bool Ribbon)
{
	EFFECT_PARTICLE_DOMAIN_CONTROL Control;
	Control.eField = eField;
	Control.bAllowRange = true;
	Control.bAllowCurve = true;
	Control.pDescription = "Module input before the separate Playback Multipliers; other source modules remain active.";

	switch (eField)
	{
	case Field::EMISSION_RATE:
		Control.pLabel = "Emission Rate";
		Control.pUnit = "particles/s";
		break;
	case Field::DISTANCE_SPACING:
		Control.pLabel = "Distance Between Births";
		Control.pUnit = "m";
		Control.bAllowRange = Control.bAllowCurve = false;
		Control.pDescription = "Distance emission is additional to Emission Rate. Zero disables distance emission.";
		break;
	case Field::LIFETIME:
		Control.pLabel = "Particle Lifetime";
		Control.pUnit = "s";
		Control.fMinimumAllowed = .001f;
		Control.fMaximumAllowed = 120.f;
		Control.Value.vMinimum.x = Control.Value.vMaximum.x = 1.f;
		break;
	case Field::START_SIZE:
		Control.pLabel = Ribbon ? "Ribbon Birth Width" : "Particle Birth Size";
		Control.pUnit = "m";
		Control.iComponentCount = Ribbon ? 1u : 2u;
		Control.Value.vMinimum = Control.Value.vMaximum = {.1f, .1f, .1f, 0.f};
		break;
	case Field::INITIAL_VELOCITY:
		Control.pLabel = "Initial Velocity XYZ";
		Control.pUnit = "m/s";
		Control.iComponentCount = 3u;
		Control.fMinimumAllowed = -10000.f;
		Control.pDescription = "Project XYZ in the emitter basis; owner transform is applied by existing playback.";
		break;
	case Field::INITIAL_COLOR:
		Control.pLabel = "Particle Birth Color";
		Control.pUnit = "linear RGB";
		Control.iComponentCount = 3u;
		Control.Value.vMinimum = Control.Value.vMaximum = {1.f, 1.f, 1.f, 0.f};
		break;
	case Field::INITIAL_OPACITY:
		Control.pLabel = "Particle Birth Opacity";
		Control.pUnit = "alpha";
		Control.fMaximumAllowed = 16.f;
		Control.Value.vMinimum.x = Control.Value.vMaximum.x = 1.f;
		break;
	case Field::SPAWN_OFFSET:
		Control.pLabel = "Birth Offset XYZ";
		Control.pUnit = "m";
		Control.iComponentCount = 3u;
		Control.fMinimumAllowed = -10000.f;
		Control.pDescription = "Project XYZ in the emitter basis, added by the existing location module.";
		break;
	case Field::SPAWN_RADIUS:
		Control.pLabel = "Birth Sphere Radius";
		Control.pUnit = "m";
		Control.pDescription = "Radius range of the existing volume sphere sampler around the birth offset.";
		break;
	case Field::MAX_PARTICLES:
		Control.pLabel = "Maximum Live Particles";
		Control.pUnit = "particles";
		Control.bInteger = true;
		Control.fMinimumAllowed = 1.f;
		Control.fMaximumAllowed = 2048.f;
		break;
	case Field::RIBBON_MAX_POINTS:
		Control.pLabel = "Maximum Ribbon Points";
		Control.pUnit = "points";
		Control.bInteger = true;
		Control.fMinimumAllowed = 2.f;
		Control.fMaximumAllowed = 512.f;
		break;
	case Field::RIBBON_TILING_DISTANCE:
		Control.pLabel = "Ribbon Texture Repeat Distance";
		Control.pUnit = "m";
		break;
	case Field::RIBBON_TESSELLATION_DISTANCE:
		Control.pLabel = "Ribbon Curve Step";
		Control.pUnit = "m";
		break;
	case Field::SIZE_OVER_LIFE:
	case Field::SIZE_OVER_TIME:
		Control.pLabel = eField == Field::SIZE_OVER_LIFE ? "Size Through Lifetime" : "Size After Birth";
		Control.pUnit = "multiplier";
		Control.iComponentCount = Ribbon ? 1u : 2u;
		Control.bNormalizedLife = eField == Field::SIZE_OVER_LIFE;
		Control.Value.vMinimum = Control.Value.vMaximum = {1.f, 1.f, 1.f, 0.f};
		break;
	case Field::ALPHA_OVER_LIFE:
		Control.pLabel = "Opacity Through Lifetime";
		Control.pUnit = "multiplier";
		Control.bNormalizedLife = true;
		Control.fMaximumAllowed = 16.f;
		Control.Value.vMinimum.x = Control.Value.vMaximum.x = 1.f;
		break;
	default:
		Control.pUnit = "value";
		Control.bNormalizedLife = true;
		Control.fMinimumAllowed = -10000.f;
		Control.Value.vMinimum.x = Control.Value.vMaximum.x = 1.f;
		break;
	}

	if (eField >= Field::MAX_PARTICLES && eField <= Field::RIBBON_TESSELLATION_DISTANCE)
	{
		Control.bAllowRange = Control.bAllowCurve = false;
	}

	return Control;
}

// 대표 호출 위치 · Read_Control
bool Read_RateScale(const EFFECT_SOURCE_MODULE_DESC& Module, float& Scale)
{
	Scale = 1.f;

	const auto* Distribution = Find_Distribution(Module, "ratescale");

	// 판단 1. Distribution의 멤버 strSourceClass에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!Distribution)
	{
		return true;
	}

	// Required/Spawn의 null CDO는 실제 playback에서도 곱셈 항등값이다.
	if (Distribution->strSourceClass.empty() && Distribution->strSourceObjectPath.empty() &&
		Distribution->LookupTable.empty() && Distribution->Keys.empty() && Distribution->vDefaultMinimum.x == 0.f &&
		Distribution->vDefaultMaximum.x == 0.f)
	{
		return true;
	}

	EFFECT_PARTICLE_DOMAIN_VALUE Value;
	string Error;

	if (!Decode_Distribution(*Distribution, Value, Error) || !Value.Keys.empty() ||
		Value.vMinimum.x != Value.vMaximum.x || Value.vMinimum.x <= 0.f)
	{
		return false;
	}

	Scale = Value.vMinimum.x;

	return true;
}

// 호출 위치 · Read_Control
// 입력 Module와 "benabled", true를 Read_Bool에 전달한다.
bool Can_UpdateModule(
	const EFFECT_SOURCE_MODULE_DESC& Module, const Field eField, const uint32_t Components, string& Error)
{
	bool Enabled = true;

	// 판단 1. Read_Bool도 Enabled를 사용하므로 먼저 Read_Bool의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Bool(Module, "benabled", true, Enabled) || !Enabled)
	{
		Error = "The original module is disabled; its activation is preserved.";
		return false;
	}

	if ((eField == Field::SIZE_OVER_LIFE || eField == Field::SIZE_OVER_TIME || eField == Field::ALPHA_OVER_LIFE ||
		 Is_Dynamic(eField)) &&
		(!Read_Bool(Module, "bupdatemodule", true, Enabled) || !Enabled))
	{
		Error = "This module has no over-time update consumer.";
		return false;
	}

	if (eField == Field::LIFETIME || eField == Field::START_SIZE || eField == Field::INITIAL_VELOCITY ||
		eField == Field::INITIAL_COLOR || eField == Field::INITIAL_OPACITY || eField == Field::SPAWN_OFFSET ||
		eField == Field::SPAWN_RADIUS)
	{
		if (!Read_Bool(Module, "bspawnmodule", true, Enabled) || !Enabled)
		{
			Error = "This module has no particle birth consumer.";
			return false;
		}
	}

	if (eField == Field::SIZE_OVER_LIFE || eField == Field::SIZE_OVER_TIME)
	{
		constexpr const char* LifeAxes[]{"multiplyx", "multiplyy", "multiplyz"};
		constexpr const char* TimeAxes[]{"benablex", "benabley", "benablez"};

		for (uint32_t Axis = 0u; Axis < Components; ++Axis)
		{
			const auto Path = eField == Field::SIZE_OVER_LIFE ? LifeAxes[Axis] : TimeAxes[Axis];

			if (!Read_Bool(Module, Path, true, Enabled) || !Enabled)
			{
				Error = "A displayed size axis is disabled by the original source policy.";
				return false;
			}
		}
	}

	if (eField == Field::ALPHA_OVER_LIFE)
	{
		bool EmitterTime = false;

		if (!Read_Bool(Module, "bemittertime", false, EmitterTime) || EmitterTime)
		{
			Error = "This opacity curve uses emitter time instead of particle lifetime.";
			return false;
		}
	}

	if (eField == Field::INITIAL_VELOCITY)
	{
		for (const auto Path : {"binworldspace", "bapplyownerscale"})
		{
			bool Flag = false;

			if (!Read_Bool(Module, Path, false, Flag) || Flag)
			{
				Error = "This source velocity uses a world-space or owner-scale policy and is preserved.";
				return false;
			}
		}
	}

	if (eField == Field::SPAWN_RADIUS)
	{
		for (const auto Path : {"positive_x", "positive_y", "positive_z", "negative_x", "negative_y", "negative_z"})
		{
			if (!Read_Bool(Module, Path, true, Enabled) || !Enabled)
			{
				Error = "This source sphere restricts its sampled axes and is preserved.";
				return false;
			}
		}

		for (const auto Path : {"surfaceonly", "velocity"})
		{
			bool Flag = false;

			if (!Read_Bool(Module, Path, false, Flag) || Flag)
			{
				Error = "This source sphere uses a surface-only or radial-velocity policy and is preserved.";
				return false;
			}
		}
	}

	if (Is_Dynamic(eField))
	{
		const auto Index = static_cast<uint32_t>(eField) - static_cast<uint32_t>(Field::DYNAMIC_X);
		const string Prefix = "dynamicparams[" + std::to_string(Index) + "].";
		const auto* Method = Find_Literal(Module, Prefix + "valuemethod");

		if (!Method || Method->eKind != EFFECT_SOURCE_LITERAL_KIND::STRING || Method->strString != "edpv_userset")
		{
			Error = "This material input is computed from velocity instead of an authored value.";
			return false;
		}

		for (const auto Suffix : {"bspawntimeonly", "buseemittertime", "bscalevelocitybyparamvalue"})
		{
			bool Flag = false;

			if (!Read_Bool(Module, Prefix + Suffix, false, Flag) || Flag)
			{
				Error = "This material input uses an alternative source clock or velocity policy.";
				return false;
			}
		}

		const auto* Flags = Find_Literal(Module, "updateflags");

		// 판단 2. Flags->fNumber가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!Flags || Flags->eKind != EFFECT_SOURCE_LITERAL_KIND::NUMBER || !std::isfinite(Flags->fNumber) ||
			Flags->fNumber < 0.0 || Flags->fNumber > 15.0 || std::floor(Flags->fNumber) != Flags->fNumber ||
			(static_cast<uint32_t>(Flags->fNumber) & (1u << Index)) == 0u)
		{
			Error = "This material lane is not updated over particle lifetime.";
			return false;
		}
	}

	return true;
}

// 호출 위치 · Get_ParticleDomainControls
void Read_Control(const EFFECT_ELEMENT_DESC& Element, EFFECT_PARTICLE_DOMAIN_CONTROL& Control)
{
	const auto eField = Control.eField;
	Control.bEditable = Owns_PortableValues(Element) || Can_AuthorRestoredValues(Element);

	if (!Control.bEditable)
	{
		Control.strReadOnlyReason = "Source-owned simulation is preserved; use its existing Playback Multipliers.";
	}

	if (eField >= Field::MAX_PARTICLES && eField <= Field::RIBBON_TESSELLATION_DISTANCE)
	{
		switch (eField)
		{
		case Field::MAX_PARTICLES:
			Control.Value.vMinimum.x = static_cast<float>(Element.Detail.Particle.iMaxParticles);
			break;
		case Field::RIBBON_MAX_POINTS:
			Control.Value.vMinimum.x = static_cast<float>(Element.Detail.Trail.iMaxPoints);
			break;
		case Field::RIBBON_TILING_DISTANCE:
			Control.Value.vMinimum.x = Element.Detail.Trail.fTilingDistanceWorldUnits;
			break;
		default:
			Control.Value.vMinimum.x = Element.Detail.Trail.fDistanceTessellationStepWorldUnits;
			break;
		}

		Control.Value.vMaximum = Control.Value.vMinimum;
		return;
	}

	const auto Binding = Get_Binding(eField);
	bool Ambiguous = false;
	const auto* Module = Find_Module(Element, Binding.pModule, Ambiguous);

	if (!Module)
	{
		if (Ambiguous || !Is_ManualParticleElement(Element))
		{
			Control.bEditable = false;
			Control.strReadOnlyReason = Ambiguous ? "Several ordered source modules contribute to this value."
												  : "This source input is absent and is preserved.";
		}

		return;
	}

	string Error;
	const auto* Distribution = Find_Distribution(*Module, Binding.strProperty);

	if (!Distribution || Distribution->iComponentCount != Binding.iStoredComponents ||
		!Decode_Distribution(*Distribution, Control.Value, Error))
	{
		Control.bEditable = false;
		Control.strReadOnlyReason = Error.empty() ? "The source input is missing or has an incompatible shape." : Error;
		return;
	}

	if (!Can_UpdateModule(*Module, eField, Control.iComponentCount, Error))
	{
		Control.bEditable = false;
		Control.strReadOnlyReason = Error;
	}

	if (!Distribution->strReferenceId.empty() || !Distribution->strOccurrenceId.empty() ||
		!Distribution->strPayloadStatus.empty() || !Distribution->strFidelity.empty() ||
		Distribution->ExecutionAdmission.bAllowed || !Distribution->ExecutionAdmission.Blockers.empty())
	{
		Control.bEditable = false;
		Control.strReadOnlyReason = "This distribution retains sealed source evidence and is preserved.";
	}

	// 판단 1. Playback의 빈 alpha CDO는 0을 곱하지 않고 항등값 1을 사용한다. UI도 실제
	// 소비값을 읽되 원본 빈 payload를 상수 1로 덮어쓰지는 않는다.
	if ((eField == Field::INITIAL_OPACITY || eField == Field::ALPHA_OVER_LIFE) && Distribution->LookupTable.empty() &&
		Distribution->Keys.empty() && Distribution->vDefaultMinimum.x == 0.f && Distribution->vDefaultMaximum.x == 0.f)
	{
		Control.Value.vMinimum.x = Control.Value.vMaximum.x = 1.f;
	}

	float DisplayScale = Binding.fDisplayScale;

	if (eField == Field::EMISSION_RATE && !Read_RateScale(*Module, DisplayScale))
	{
		Control.bEditable = false;
		Control.strReadOnlyReason = "Emission Rate has a varying source Rate Scale.";
		return;
	}

	if (eField == Field::DISTANCE_SPACING)
	{
		const auto* Unit = Find_Literal(*Module, "unitscalar");

		// 판단 2. Unit->fNumber가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!Unit || Unit->eKind != EFFECT_SOURCE_LITERAL_KIND::NUMBER || !std::isfinite(Unit->fNumber) ||
			Unit->fNumber <= 0.0 || !Control.Value.Keys.empty() ||
			Control.Value.vMinimum.x != Control.Value.vMaximum.x || Control.Value.vMinimum.x < 0.f)
		{
			Control.bEditable = false;
			Control.strReadOnlyReason = "Distance emission has a variable or invalid source rate.";
			return;
		}

		const float Rate = Control.Value.vMinimum.x;
		Control.Value.vMinimum.x = Control.Value.vMaximum.x =
			Rate > 0.f ? static_cast<float>(Unit->fNumber * .01 / Rate) : 0.f;
		return;
	}

	Convert_ToDisplay(Control.Value, eField, DisplayScale);

	const float MaximumTime = Control.bNormalizedLife ? 1.f : 120.f;

	if (std::any_of(
			Control.Value.Keys.begin(),
			Control.Value.Keys.end(),
			[MaximumTime](const auto& Key)
			{
				return Key.fTime < 0.f || Key.fTime > MaximumTime;
			}))
	{
		Control.bEditable = false;
		Control.strReadOnlyReason = "The source curve extends outside the supported authoring clock and is preserved.";
	}
}

// 호출 위치 · Try_SetParticleDomainValue
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
bool Validate_Value(
	const EFFECT_PARTICLE_DOMAIN_CONTROL& Control, const EFFECT_PARTICLE_DOMAIN_VALUE& Value, string& Error)
{
	const auto CheckRange = [&](const float4_t& Minimum, const float4_t& Maximum)
	{
		for (uint32_t Index = 0u; Index < Control.iComponentCount; ++Index)
		{
			const float A = (&Minimum.x)[Index], B = (&Maximum.x)[Index];

			// 판단 1. A가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(A) || !std::isfinite(B) || A > B || A < Control.fMinimumAllowed ||
				B > Control.fMaximumAllowed || (!Control.bAllowRange && A != B) ||
				(Control.bInteger && (std::floor(A) != A || std::floor(B) != B)))
			{
				return false;
			}
		}

		return true;
	};

	if (!CheckRange(Value.vMinimum, Value.vMaximum) || Value.Keys.size() > 128u ||
		(!Control.bAllowCurve && !Value.Keys.empty()) || Value.Keys.size() == 1u)
	{
		Error = "Domain value/range is invalid, or the curve requires 2 to 128 keys.";
		return false;
	}

	float Previous = -1.f;

	for (const auto& Key : Value.Keys)
	{
		if (!std::isfinite(Key.fTime) || Key.fTime <= Previous || Key.fTime < 0.f ||
			Key.fTime > (Control.bNormalizedLife ? 1.f : 120.f) || !CheckRange(Key.vMinimum, Key.vMaximum))
		{
			Error = "Curve keys must have increasing times, valid ranges and the displayed time unit.";
			return false;
		}

		Previous = Key.fTime;
	}

	return true;
}

// 표시되지 않는 source Z와 다른 모듈의 값은 원본 표본을 유지한다. 값이 바뀐
// distribution만 선형 key로 저장하므로 열기/무편집 적용은 원본 lookup을 재작성하지 않는다.
// 호출 위치 · Try_SetParticleDomainValue
bool Store_Distribution(
	EFFECT_DISTRIBUTION_DESC& Distribution,
	const EFFECT_PARTICLE_DOMAIN_CONTROL& Control,
	const EFFECT_PARTICLE_DOMAIN_VALUE& Value,
	const float DisplayScale,
	string& Error)
{
	const auto Original = Distribution;
	vector<float> Times;

	// 판단 1. Times에 넣을 값은 Value.Keys의 각 항목에서 가져온다.
	for (const auto& Key : Value.Keys)
	{
		Times.push_back(Key.fTime);
	}

	// 판단 2. 표시하지 않는 축도 같은 vector distribution에 들어 있다. 두 시간 격자의
	// 합집합에서 각각 선형 보간하면 숨은 원본 축과 편집한 축을 동시에 보존한다.
	if (Control.iComponentCount < Distribution.iComponentCount)
	{
		EFFECT_PARTICLE_DOMAIN_VALUE OriginalValue;

		if (!Decode_Distribution(Original, OriginalValue, Error))
		{
			return false;
		}

		// 판단 2-1. Times에 넣을 값은 OriginalValue.Keys의 각 항목에서 가져온다.
		for (const auto& Key : OriginalValue.Keys)
		{
			Times.push_back(Key.fTime);
		}
	}

	std::sort(Times.begin(), Times.end());
	Times.erase(std::unique(Times.begin(), Times.end()), Times.end());

	if (Times.size() > 128u)
	{
		Error = "The edited curve and preserved source axes together exceed 128 keys.";
		return false;
	}

	const auto SampleEdited = [&](const float Time, const bool Maximum)
	{
		// 판단 3. Value.Keys에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (Value.Keys.empty())
		{
			return Maximum ? Value.vMaximum : Value.vMinimum;
		}

		const auto Upper = std::upper_bound(
			Value.Keys.begin(),
			Value.Keys.end(),
			Time,
			[](const float T, const auto& Key)
			{
				return T < Key.fTime;
			});

		if (Upper == Value.Keys.begin())
		{
			return Maximum ? Upper->vMaximum : Upper->vMinimum;
		}

		if (Upper == Value.Keys.end())
		{
			return Maximum ? Value.Keys.back().vMaximum : Value.Keys.back().vMinimum;
		}

		const auto& Lower = *std::prev(Upper);
		const auto& A = Maximum ? Lower.vMaximum : Lower.vMinimum;
		const auto& B = Maximum ? Upper->vMaximum : Upper->vMinimum;
		const float Ratio = (Time - Lower.fTime) / (Upper->fTime - Lower.fTime);

		return float4_t(
			std::lerp(A.x, B.x, Ratio),
			std::lerp(A.y, B.y, Ratio),
			std::lerp(A.z, B.z, Ratio),
			std::lerp(A.w, B.w, Ratio));
	};
	const auto StorePair = [&](const float Time,
							   const float4_t& Minimum,
							   const float4_t& Maximum,
							   float4_t& OutMinimum,
							   float4_t& OutMaximum)
	{
		OutMinimum = CEffectDistribution::Evaluate(Original, Time, float4_t{});
		OutMaximum = CEffectDistribution::Evaluate(Original, Time, float4_t(1.f, 1.f, 1.f, 1.f));

		const auto OriginalMinimum = OutMinimum;
		const auto OriginalMaximum = OutMaximum;

		if (Control.eField == Field::INITIAL_VELOCITY || Control.eField == Field::SPAWN_OFFSET)
		{
			OutMinimum = {Minimum.x / DisplayScale, -Maximum.z / DisplayScale, Minimum.y / DisplayScale, 0.f};
			OutMaximum = {Maximum.x / DisplayScale, -Minimum.z / DisplayScale, Maximum.y / DisplayScale, 0.f};
		}
		else
		{
			for (uint32_t Index = 0u; Index < Control.iComponentCount; ++Index)
			{
				(&OutMinimum.x)[Index] = (&Minimum.x)[Index] / DisplayScale;
				(&OutMaximum.x)[Index] = (&Maximum.x)[Index] / DisplayScale;
			}
		}

		for (uint32_t Axis = 0u; Axis < Control.iComponentCount; ++Axis)
		{
			if ((&OriginalMinimum.x)[Axis] > (&OriginalMaximum.x)[Axis])
			{
				std::swap((&OutMinimum.x)[Axis], (&OutMaximum.x)[Axis]);
			}
		}
	};

	Distribution.Keys.clear();
	Distribution.LookupTable.clear();
	Distribution.iLookupTableChunkSize = Distribution.iLookupTableNumElements = 0u;
	Distribution.fLookupTableTimeScale = Distribution.fLookupTableStartTime = 0.f;
	StorePair(0.f, Value.vMinimum, Value.vMaximum, Distribution.vDefaultMinimum, Distribution.vDefaultMaximum);

	for (const auto Time : Times)
	{
		EFFECT_DISTRIBUTION_KEY_DESC Stored;
		Stored.fTime = Time;
		StorePair(Time, SampleEdited(Time, false), SampleEdited(Time, true), Stored.vMinimum, Stored.vMaximum);
		Distribution.Keys.push_back(Stored);
	}

	// 빈 0 alpha는 기존 evaluator의 implicit 1 계약이다. 명시적으로 입력한 0은
	// 두 개의 같은 key로 표현하여 runtime을 바꾸지 않고 그 계약과 구분한다.
	if ((Control.eField == Field::INITIAL_OPACITY || Control.eField == Field::ALPHA_OVER_LIFE) &&
		Distribution.Keys.empty() && Distribution.vDefaultMinimum.x == 0.f && Distribution.vDefaultMaximum.x == 0.f)
	{
		EFFECT_DISTRIBUTION_KEY_DESC Zero;
		Distribution.Keys.push_back(Zero);
		Zero.fTime = 1.f;
		Distribution.Keys.push_back(Zero);
	}

	bool RandomRange =
		!Equal_Visible(Distribution.vDefaultMinimum, Distribution.vDefaultMaximum, Distribution.iComponentCount);

	for (const auto& Key : Distribution.Keys)
	{
		RandomRange |= !Equal_Visible(Key.vMinimum, Key.vMaximum, Distribution.iComponentCount);
	}

	Distribution.iOperation = RandomRange ? 2u : 1u;

	const bool Scalar = Distribution.iComponentCount == 1u;
	Distribution.strSourceClass = Scalar ? "distributionfloat" : "distributionvector";
	Distribution.strSourceClass += RandomRange ? "uniform" : "constant";

	if (!Distribution.Keys.empty())
	{
		Distribution.strSourceClass += "curve";
	}

	return true;
}
NS_END

using namespace EffectParticleDomainAuthoringPrivate;

// 대표 호출 위치 · Try_SetParticleDomainCurve
vector<Client::EFFECT_PARTICLE_DOMAIN_CONTROL> Client::Get_ParticleDomainControls(const EFFECT_ELEMENT_DESC& Element)
{
	vector<EFFECT_PARTICLE_DOMAIN_CONTROL> Controls;

	if (!Is_SupportedShape(Element))
	{
		return Controls;
	}

	const bool Ribbon = Is_Ribbon(Element);

	for (uint32_t Index = 0u; Index < static_cast<uint32_t>(Field::END); ++Index)
	{
		const auto eField = static_cast<Field>(Index);

		// 판단 1. 리본의 점 수와 테셀레이션 설정은 일반 입자 편집기에 노출하지 않는다. 동적 속성도 실제 표시할 수 있는 이름이 있을 때만 컨트롤을 만든다.
		if (!Ribbon && eField >= Field::RIBBON_MAX_POINTS && eField <= Field::RIBBON_TESSELLATION_DISTANCE)
		{
			continue;
		}

		auto Control = Make_Control(eField, Ribbon);

		if (Is_Dynamic(eField))
		{
			const auto Label =
				Get_EffectMaterialDomainDynamicLabel(Element, Index - static_cast<uint32_t>(Field::DYNAMIC_X));

			if (Label.empty())
			{
				continue;
			}

			Control.pLabel = Label.data();
			Control.pDescription =
				"Material response over normalized particle lifetime; values feed the named shader operation.";
		}

		Read_Control(Element, Control);
		Controls.push_back(std::move(Control));
	}

	return Controls;
}

// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateElementDraft
bool_t Client::Try_EnableParticleDomainAuthoring(EFFECT_ELEMENT_DESC& Element, string& strOutError)
{
	if (Is_ManualParticleElement(Element))
	{
		strOutError.clear();
		return true;
	}

	EFFECT_ELEMENT_DESC Candidate = Element;

	if (!Try_EnableManualSimulation(Candidate, strOutError))
	{
		return false;
	}

	// 판단 1. 새 UI의 예전 단일 입자 기본 cap은 rate 기반 simulation에서 대부분의 발생을
	// 막는다. 새로 활성화하는 빈 요소에만 정상 수동 기본값을 주며 복원본은 건드리지 않는다.
	if (Candidate.Detail.Particle.iMaxParticles <= 1u)
	{
		Candidate.Detail.Particle.iMaxParticles = 256u;
	}

	Element = std::move(Candidate);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Try_SetParticleDomainCurve
// Validate_Value(*Found, Value, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. Candidate의 내용을 Element로 이동해 보관한다. 입력 Element를 Get_ParticleDomainControls에 전달한다.
bool_t Client::Try_SetParticleDomainValue(
	EFFECT_ELEMENT_DESC& Element,
	const EFFECT_PARTICLE_DOMAIN_FIELD eField,
	const EFFECT_PARTICLE_DOMAIN_VALUE& Value,
	string& strOutError)
{
	const auto Controls = Get_ParticleDomainControls(Element);
	const auto Found = std::find_if(
		Controls.begin(),
		Controls.end(),
		[&](const auto& Control)
		{
			return Control.eField == eField;
		});

	// 판단 1. Controls의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Found == Controls.end() || !Found->bEditable)
	{
		strOutError = Found == Controls.end() ? "This particle input is unsupported." : Found->strReadOnlyReason;
		return false;
	}

	if (Same_Value(Found->Value, Value, Found->iComponentCount))
	{
		strOutError.clear();
		return true;
	}

	if (!Validate_Value(*Found, Value, strOutError))
	{
		return false;
	}

	EFFECT_ELEMENT_DESC Candidate = Element;

	if (eField >= Field::MAX_PARTICLES && eField <= Field::RIBBON_TESSELLATION_DISTANCE)
	{
		switch (eField)
		{
		case Field::MAX_PARTICLES:
			Candidate.Detail.Particle.iMaxParticles = static_cast<uint32_t>(Value.vMinimum.x);
			break;
		case Field::RIBBON_MAX_POINTS:
			Candidate.Detail.Trail.iMaxPoints = static_cast<uint32_t>(Value.vMinimum.x);
			break;
		case Field::RIBBON_TILING_DISTANCE:
			Candidate.Detail.Trail.fTilingDistanceWorldUnits = Value.vMinimum.x;
			break;
		default:
			Candidate.Detail.Trail.fDistanceTessellationStepWorldUnits = Value.vMinimum.x;
			break;
		}
	}
	else
	{
		const auto Binding = Get_Binding(eField);
		bool Ambiguous = false;

		// 판단 2. Find_Module도 Ambiguous를 사용하므로 먼저 Find_Module의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Find_Module(Candidate, Binding.pModule, Ambiguous) &&
			!Try_AddManualParticleModule(Candidate, Binding.eModuleKind, strOutError))
		{
			return false;
		}

		auto* Module = const_cast<EFFECT_SOURCE_MODULE_DESC*>(Find_Module(Candidate, Binding.pModule, Ambiguous));

		if (!Module)
		{
			strOutError = "The particle input module is ambiguous.";
			return false;
		}

		auto* Distribution = const_cast<EFFECT_DISTRIBUTION_DESC*>(Find_Distribution(*Module, Binding.strProperty));

		if (!Distribution)
		{
			strOutError = "The particle input distribution is missing.";
			return false;
		}

		float DisplayScale = Binding.fDisplayScale;

		if (eField == Field::EMISSION_RATE && !Read_RateScale(*Module, DisplayScale))
		{
			strOutError = "The source rate multiplier cannot be represented.";
			return false;
		}

		auto Stored = Value;

		if (eField == Field::DISTANCE_SPACING)
		{
			const auto* Unit = Find_Literal(*Module, "unitscalar");

			// 판단 3. Unit->fNumber가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!Unit || Unit->eKind != EFFECT_SOURCE_LITERAL_KIND::NUMBER || !std::isfinite(Unit->fNumber) ||
				Unit->fNumber <= 0.0)
			{
				strOutError = "Distance emission requires a positive source distance unit.";
				return false;
			}

			Stored.vMinimum.x = Stored.vMaximum.x =
				Value.vMinimum.x > 0.f ? static_cast<float>(Unit->fNumber * .01 / Value.vMinimum.x) : 0.f;
		}

		if (!Store_Distribution(*Distribution, *Found, Stored, DisplayScale, strOutError))
		{
			return false;
		}

		if (!CEffectDistribution::Validate(*Distribution, strOutError))
		{
			return false;
		}
	}

	Candidate.SourceRecipe.bAuthoredModuleOverrides = true;
	Element = std::move(Candidate);
	strOutError.clear();

	return true;
}

// 선택 요소의 파티클 편집 컨트롤을 확인한 뒤 해당 필드의 곡선 값을 도메인 값 설정 경로로 넘긴다.
bool_t Client::Try_SetParticleDomainCurve(
	EFFECT_ELEMENT_DESC& Element,
	const EFFECT_PARTICLE_DOMAIN_FIELD eField,
	const span<const EFFECT_PARTICLE_DOMAIN_KEY> Keys,
	string& strOutError)
{
	const auto Controls = Get_ParticleDomainControls(Element);
	const auto Found = std::find_if(
		Controls.begin(),
		Controls.end(),
		[&](const auto& Control)
		{
			return Control.eField == eField;
		});

	// 판단 1. Controls의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (Found == Controls.end())
	{
		strOutError = "This curve has no particle consumer.";
		return false;
	}

	auto Value = Found->Value;
	Value.Keys.assign(Keys.begin(), Keys.end());

	// 판단 2. Value.Keys에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!Value.Keys.empty())
	{
		Value.vMinimum = Value.Keys.front().vMinimum;
		Value.vMaximum = Value.Keys.front().vMaximum;
	}

	return Try_SetParticleDomainValue(Element, eField, Value, strOutError);
}
