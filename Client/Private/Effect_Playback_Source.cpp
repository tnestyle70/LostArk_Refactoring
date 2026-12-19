#include "Effect_Playback_Internal.h"
#include <cfloat>

// 복원 문서의 모듈과 매개변수 계약을 검사하고 실행할 문서를 구성한다.

using namespace Client;

NS_BEGIN(Client::EffectPlaybackDetail)

// 대표 호출 위치 · Try_ResolveReconstructedParameter
// 복원형 원본 런타임 거절에 원인을 붙여 strOutError에 기록하고 false를 반환한다.
static bool_t Reject_ReconstructedSourceRuntime(string& strOutError, const string& strReason)
{
	strOutError = "Reconstructed source runtime rejected: " + strReason;
	return false;
}

static char_t Lower_Ascii(char_t Value)
{
	return Value >= 'A' && Value <= 'Z' ? static_cast<char_t>(Value - 'A' + 'a') : Value;
}

// 호출 위치 · Try_ResolveReconstructedParameter (Left에 Binding.strName 전달)
// Left.size() 값이 Right.size()와 다른 경우 false를 반환한다. Left에 size를 전달한다.
static bool_t Equals_NoCaseAscii(const string_view Left, const string_view Right)
{
	if (Left.size() != Right.size())
	{
		return false;
	}

	for (size_t Index = 0u; Index < Left.size(); ++Index)
	{
		if (Lower_Ascii(Left[Index]) != Lower_Ascii(Right[Index]))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Validate_ReconstructedVortex (ExpectedKind에 EFFECT_SOURCE_LITERAL_KIND::BOOLEAN 전달)
// Count 값이 1u 초과인 경우 false를 반환한다. 입력 Module와 PropertyPath를 Find_SourceLiteral에 전달한다.
static bool_t Validate_ReconstructedSourceLiteral(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module,
	const string_view PropertyPath,
	const Client::EFFECT_SOURCE_LITERAL_KIND ExpectedKind,
	string& strOutError)
{
	const auto Count = ranges::count(Module.Literals, PropertyPath, &EFFECT_SOURCE_LITERAL_DESC::strPropertyPath);

	if (Count > 1u)
	{
		strOutError = "duplicate source literal: " + string(PropertyPath);
		return false;
	}

	const Client::EFFECT_SOURCE_LITERAL_DESC* pLiteral = Find_SourceLiteral(Module, PropertyPath);

	// 판단 1. pLiteral의 멤버 eKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pLiteral)
	{
		return true;
	}

	if (pLiteral->eKind != ExpectedKind)
	{
		strOutError = "source literal kind mismatches: " + string(PropertyPath);
		return false;
	}

	// 판단 2. pLiteral->fNumber가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (ExpectedKind == Client::EFFECT_SOURCE_LITERAL_KIND::NUMBER && !std::isfinite(pLiteral->fNumber))
	{
		strOutError = "source numeric literal is non-finite: " + string(PropertyPath);
		return false;
	}

	return true;
}

// 대표 호출 위치 · Validate_ReconstructedVortex
// pDistribution가 null인 경우 또는 pDistribution->iComponentCount 값이 iExpectedComponentCount와 다른 경우 false를 반환한다. 입력 PropertyPath와 &Module를 Find_SourceDistribution에 전달한다.
static bool_t Validate_ReconstructedSourceDistribution(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module,
	const string_view PropertyPath,
	const uint32_t iExpectedComponentCount,
	string& strOutError)
{
	// 판단 1. 원본 속성 경로 하나가 정확히 한 분포에 대응하는지 먼저 확인한다. 성분 개수뿐 아니라 그 분포 자체의 유효성까지 맞아야 복원 모듈이 사용할 수 있다.
	if (1u != ranges::count(Module.Distributions, PropertyPath, &EFFECT_DISTRIBUTION_DESC::strPropertyPath))
	{
		strOutError = "source distribution is missing or duplicate: " + string(PropertyPath);
		return false;
	}

	const Client::EFFECT_DISTRIBUTION_DESC* pDistribution = Find_SourceDistribution(&Module, PropertyPath);

	if (nullptr == pDistribution || pDistribution->iComponentCount != iExpectedComponentCount)
	{
		strOutError = "source distribution component count mismatches: " + string(PropertyPath);
		return false;
	}

	string DistributionError;

	if (!Client::CEffectDistribution::Validate(*pDistribution, DistributionError))
	{
		strOutError = "source distribution is malformed: " + string(PropertyPath) + ": " + DistributionError;
		return false;
	}

	return true;
}

// 호출 위치 · Validate_ReconstructedSourceModuleExecutionContract
// Module.Distributions.size() 값이 4u와 다른 경우 false를 반환한다. Module, "startlocation", 3u를 Validate_ReconstructedSourceDistribution에 전달하고 이 단계의 결과를 호출자에게 반환한다.
static bool_t Validate_ReconstructedCircleSurface(const Client::EFFECT_SOURCE_MODULE_DESC& Module, string& strOutError)
{
	if (Module.Distributions.size() != 4u)
	{
		strOutError = "CircleSurface has an unconsumed or missing distribution.";
		return false;
	}

	for (const string_view BooleanPath :
		 {string_view("benabled"), string_view("bhalfmode"), string_view("bnegativeaxis"), string_view("velocity")})
	{
		// 판단 1. Validate_ReconstructedSourceLiteral도 Module를 사용하므로 먼저 Validate_ReconstructedSourceLiteral의
		// 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Validate_ReconstructedSourceLiteral(Module, BooleanPath, EFFECT_SOURCE_LITERAL_KIND::BOOLEAN, strOutError))
		{
			return false;
		}
	}

	if (!Validate_ReconstructedSourceLiteral(
			Module,
			"splitcirclecount",
			EFFECT_SOURCE_LITERAL_KIND::NUMBER,
			strOutError) ||
		!Validate_ReconstructedSourceLiteral(Module, "surfaceaxis", EFFECT_SOURCE_LITERAL_KIND::STRING, strOutError))
	{
		return false;
	}

	const EFFECT_SOURCE_LITERAL_DESC* pSplit = Find_SourceLiteral(Module, "splitcirclecount");

	if (nullptr != pSplit &&
		(pSplit->fNumber < 0.0 || pSplit->fNumber > 4096.0 || std::floor(pSplit->fNumber) != pSplit->fNumber))
	{
		strOutError = "CircleSurface splitCircleCount must be an integer in [0,4096].";
		return false;
	}

	const string_view SurfaceAxis = SourceString(Module, "surfaceaxis");

	if (!SurfaceAxis.empty() && SurfaceAxis != "pmlcs_circle_axis_xy" && SurfaceAxis != "pmlcs_circle_axis_yz" &&
		SurfaceAxis != "pmlcs_circle_axis_zx")
	{
		strOutError = "CircleSurface surfaceAxis is unsupported.";
		return false;
	}

	return Validate_ReconstructedSourceDistribution(Module, "startlocation", 3u, strOutError) &&
		   Validate_ReconstructedSourceDistribution(Module, "startradius", 1u, strOutError) &&
		   Validate_ReconstructedSourceDistribution(Module, "startrot", 1u, strOutError) &&
		   Validate_ReconstructedSourceDistribution(Module, "velocityscale", 1u, strOutError);
}

// 호출 위치 · Validate_ReconstructedSourceModuleExecutionContract
// Module.Distributions.size() 값이 1u와 다른 경우 false를 반환한다. Module, "benabled", EFFECT_SOURCE_LITERAL_KIND::BOOLEAN를 Validate_ReconstructedSourceLiteral에 전달하고 이 단계의 결과를 호출자에게 반환한다.
static bool_t Validate_ReconstructedVortex(const Client::EFFECT_SOURCE_MODULE_DESC& Module, string& strOutError)
{
	if (Module.Distributions.size() != 1u)
	{
		strOutError = "Vortex has an unconsumed or missing distribution.";
		return false;
	}

	return Validate_ReconstructedSourceLiteral(Module, "benabled", EFFECT_SOURCE_LITERAL_KIND::BOOLEAN, strOutError) &&
		   Validate_ReconstructedSourceLiteral(Module, "power", EFFECT_SOURCE_LITERAL_KIND::NUMBER, strOutError) &&
		   Validate_ReconstructedSourceDistribution(Module, "poweracceleration", 1u, strOutError);
}

// 대표 호출 위치 · CEffectPlayback::Validate_SourceParticleProviders
// bSupported 조건이 꺼진 경우 false를 반환한다. 입력 Module와 strOutError를 Validate_ReconstructedCircleSurface에 전달한다.
bool_t Validate_ReconstructedSourceModuleExecutionContract(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module, string& strOutError)
{
	strOutError.clear();
	static constexpr array<string_view, 42u> Supported = {
		"particlemoduleacceleration",
		"particlemoduleaccelerationoverlifetime",
		"particlemodulecameraoffset",
		"particlemodulecolor",
		"particlemodulecoloroverlife",
		"particlemodulecolorscaleoverlife",
		"particlemodulelifetime",
		"particlemodulelocation",
		"particlemodulelocationcirclesurface",
		"particlemodulelocationdirect",
		"particlemodulelocationemitter",
		"efparticlemodulelocationemitter",
		"particlemodulelocationemitterdirect",
		"efparticlemodulelocationemitterdirect",
		"particlemodulelocationonground",
		"particlemodulelocationprimitivecylinder",
		"particlemodulelocationprimitivecylinderspin",
		"particlemodulelocationprimitivesphere",
		"particlemodulemeshrotation",
		"particlemodulemeshrotationrate",
		"particlemodulemeshrotationratemultiplylife",
		"particlemodulemeshrotationrateoverlife",
		"particlemoduleorientationaxislock",
		"particlemoduleparameterdynamic",
		"particlemodulerequired",
		"particlemodulerotation",
		"particlemodulerotationrate",
		"particlemodulesize",
		"particlemodulesizemultiplylife",
		"particlemodulesizemultiplyvelocity",
		"particlemodulespawn",
		"particlemodulespawnperunit",
		"particlemodulesubuv",
		"particlemodulesubuvmovie",
		"particlemodulesubuvselect",
		"particlemoduletypedatadecal",
		"particlemoduletypedatalight",
		"particlemoduletypedatamesh",
		"particlemoduletypedataribbon",
		"particlemodulevelocity",
		"particlemodulevelocityoverlifetime",
		"particlemodulevortex"};
	bool_t bSupported = false;

	for (const string_view ClassName : Supported)
	{
		if (SourceClass_Matches(Module, ClassName))
		{
			bSupported = true;
			break;
		}
	}

	if (!bSupported)
	{
		strOutError = "source module class is not in the strict executor allowlist";
		return false;
	}

	if (SourceClass_Matches(Module, "particlemodulerequired"))
	{
		constexpr string_view MacroPaths[] = {
			"runtime.macrouv.radiuscm",
			"runtime.macrouv.position.x",
			"runtime.macrouv.position.y",
			"runtime.macrouv.position.z"};

		// 4개 중 하나라도 있으면 반경과 위치 세 축을 모두 검증한다.
		bool_t bHasMacroUV = false;

		for (const auto Path : MacroPaths)
		{
			if (nullptr != Find_SourceLiteral(Module, Path))
			{
				bHasMacroUV = true;
				break;
			}
		}

		if (bHasMacroUV)
		{
			for (const auto path : MacroPaths)
			{
				// 판단 1. SourceNumber도 Module를 사용하므로 먼저 Find_SourceLiteral의 결과를 확인한다. 이 경우에는 false를 반환한다.
				if (!Find_SourceLiteral(Module, path) || !std::isfinite(SourceNumber(Module, path, 0.f)) ||
					!Validate_ReconstructedSourceLiteral(
						Module,
						path,
						Client::EFFECT_SOURCE_LITERAL_KIND::NUMBER,
						strOutError))
				{
					strOutError = "Source MacroUV requires its recovered radius and three local-position numbers.";
					return false;
				}
			}

			if (SourceNumber(Module, MacroPaths[0], 0.f) <= 0.f)
			{
				strOutError = "Source MacroUV requires a positive world-space radius.";
				return false;
			}
		}
	}

	if (Is_SourceEmitterDirect(Module))
	{
		for (const auto Path : {"benabled", "bspawnmodule", "bupdatemodule", "runtime.sourceprovidermissing"})
		{
			if (!Validate_ReconstructedSourceLiteral(
					Module,
					Path,
					Client::EFFECT_SOURCE_LITERAL_KIND::BOOLEAN,
					strOutError))
			{
				return false;
			}
		}

		for (const auto Path : {"emittername", "runtime.providerelementid"})
		{
			if (!Validate_ReconstructedSourceLiteral(
					Module,
					Path,
					Client::EFFECT_SOURCE_LITERAL_KIND::STRING,
					strOutError))
			{
				return false;
			}
		}

		if (!Module.Distributions.empty() || SourceString(Module, "emittername").empty() ||
			(SourceString(Module, "runtime.providerelementid").empty() &&
			 !SourceBool(Module, "runtime.sourceprovidermissing", false)) ||
			!SourceBool(Module, "bspawnmodule", true) || !SourceBool(Module, "bupdatemodule", true))
		{
			strOutError = "Emitter DirectLoc requires its named live provider and spawn/update location binding.";
			return false;
		}

		return true;
	}

	if (Module.strClassName == "particlemodulelocationemitter" ||
		Module.strClassName == "efparticlemodulelocationemitter")
	{
		for (const auto Path :
			 {"benabled",
			  "bspawnmodule",
			  "bupdatemodule",
			  "inheritsourcevelocity",
			  "binheritsourcerotation",
			  "runtime.sourceprovidermissing"})
		{
			if (!Validate_ReconstructedSourceLiteral(
					Module,
					Path,
					Client::EFFECT_SOURCE_LITERAL_KIND::BOOLEAN,
					strOutError))
			{
				return false;
			}
		}

		for (const auto Path : {"emittername", "selectionmethod", "runtime.providerelementid"})
		{
			if (!Validate_ReconstructedSourceLiteral(
					Module,
					Path,
					Client::EFFECT_SOURCE_LITERAL_KIND::STRING,
					strOutError))
			{
				return false;
			}
		}

		for (const auto Path : {"inheritsourcevelocityscale", "inheritsourcerotationscale"})
		{
			if (!Validate_ReconstructedSourceLiteral(
					Module,
					Path,
					Client::EFFECT_SOURCE_LITERAL_KIND::NUMBER,
					strOutError))
			{
				return false;
			}
		}

		if (!Module.Distributions.empty() || SourceString(Module, "emittername").empty() ||
			(SourceString(Module, "runtime.providerelementid").empty() &&
			 !SourceBool(Module, "runtime.sourceprovidermissing", false)) ||
			(SourceString(Module, "selectionmethod") != "elesm_sequential" &&
			 SourceString(Module, "selectionmethod") != "elesm_random") ||
			!SourceBool(Module, "bspawnmodule", true) || SourceBool(Module, "bupdatemodule", false) ||
			SourceBool(Module, "binheritsourcerotation", false))
		{
			strOutError =
				"LocationEmitter requires a random/sequential live provider with spawn-only inheritance; rotation inheritance is unsupported.";
			return false;
		}

		return true;
	}

	if (SourceClass_Matches(Module, "particlemodulelocationcirclesurface"))
	{
		return Validate_ReconstructedCircleSurface(Module, strOutError);
	}

	if (SourceClass_Matches(Module, "particlemodulevortex"))
	{
		return Validate_ReconstructedVortex(Module, strOutError);
	}

	if (SourceClass_Matches(Module, "particlemodulesizemultiplyvelocity"))
	{
		for (const auto Path : {"multiplyx", "multiplyy", "multiplyz", "bspawnmodule", "bupdatemodule"})
		{
			if (!Validate_ReconstructedSourceLiteral(
					Module,
					Path,
					Client::EFFECT_SOURCE_LITERAL_KIND::BOOLEAN,
					strOutError))
			{
				return false;
			}
		}

		for (const auto Path :
			 {"capminsize.x", "capminsize.y", "capminsize.z", "capmaxsize.x", "capmaxsize.y", "capmaxsize.z"})
		{
			if (!Validate_ReconstructedSourceLiteral(
					Module,
					Path,
					Client::EFFECT_SOURCE_LITERAL_KIND::NUMBER,
					strOutError))
			{
				return false;
			}
		}

		return Module.Distributions.size() == 1u &&
			   Validate_ReconstructedSourceDistribution(Module, "velocitymultiplier", 3u, strOutError);
	}

	strOutError.clear();

	return true;
}

// 호출 위치 · Overlay_ReconstructedParameterDistribution
static bool_t Try_ResolveReconstructedParameter(
	const Client::EFFECT_RECONSTRUCTED_EXECUTION_DISTRIBUTION& Source, array<double, 4u>& OutValue, string& strOutError)
{
	const uint32_t ComponentCount = Source.iComponentCount;

	// 판단 1. 복원 매개변수의 성분 수와 각 원본 값을 확인해 실제 실행 측에서 사용할 값을 채운다.
	if (0u == ComponentCount || ComponentCount > OutValue.size() || Source.ParamModes.size() != ComponentCount ||
		Source.MinimumInput.size() != ComponentCount || Source.MaximumInput.size() != ComponentCount ||
		Source.MinimumOutput.size() != ComponentCount || Source.MaximumOutput.size() != ComponentCount ||
		Source.ConstantValues.size() != ComponentCount)
	{
		return Reject_ReconstructedSourceRuntime(strOutError, "parameter distribution shape is not exhaustive");
	}

	optional<std::vector<double>> BoundInput;

	for (const Client::EFFECT_RUNTIME_PROGRAM_ACTION_CUE_VALUE& Binding : Source.ActionCueBindings)
	{
		if (!Equals_NoCaseAscii(Binding.strName, Source.strParameterName))
		{
			continue;
		}

		if (1u == ComponentCount && Client::EFFECT_RUNTIME_ACTION_CUE_VALUE_KIND::SCALAR == Binding.eKind &&
			Binding.fScalarValue.has_value())
		{
			BoundInput = std::vector<double>{*Binding.fScalarValue};
			break;
		}

		if (ComponentCount > 1u && Client::EFFECT_RUNTIME_ACTION_CUE_VALUE_KIND::VECTOR == Binding.eKind &&
			Binding.VectorValue.size() >= ComponentCount)
		{
			BoundInput = std::vector<double>(Binding.VectorValue.begin(), Binding.VectorValue.begin() + ComponentCount);
			break;
		}

		/* A typed cue with the same name but the wrong scalar/vector kind is
           not an executable binding.  The approved Artist F source contract
           classifies this branch as CONSTANT_FALLBACK. */
		continue;
	}

	OutValue.fill(0.0);

	for (uint32_t Index = 0u; Index < ComponentCount; ++Index)
	{
		if (!BoundInput.has_value())
		{
			OutValue[Index] = Source.ConstantValues[Index];
		}
		else if ("dpm_direct" == Source.ParamModes[Index])
		{
			OutValue[Index] = (*BoundInput)[Index];
		}
		else if ("dpm_normal" == Source.ParamModes[Index])
		{
			const double InputRange = Source.MaximumInput[Index] - Source.MinimumInput[Index];
			const double Ratio =
				0.0 == InputRange
					? 0.0
					: std::clamp(((*BoundInput)[Index] - Source.MinimumInput[Index]) / InputRange, 0.0, 1.0);

			OutValue[Index] = std::lerp(Source.MinimumOutput[Index], Source.MaximumOutput[Index], Ratio);
		}
		else
		{
			return Reject_ReconstructedSourceRuntime(strOutError, "parameter mode is unsupported");
		}

		if (!std::isfinite(OutValue[Index]) || std::abs(OutValue[Index]) > FLT_MAX)
		{
			return Reject_ReconstructedSourceRuntime(strOutError, "parameter result is not a finite f32 value");
		}
	}

	return true;
}

// 호출 위치 · Build_ReconstructedSourceRuntimeDocument
// Try_ResolveReconstructedParameter(Source, Resolved, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. Destination.iOperation에 1u 값을 기록한다. 0.f 값을 Destination.fLookupTableTimeScale에 대응시켜 기록한다.
static bool_t Overlay_ReconstructedParameterDistribution(
	const Client::EFFECT_RECONSTRUCTED_EXECUTION_DISTRIBUTION& Source,
	Client::EFFECT_DISTRIBUTION_DESC& Destination,
	string& strOutError)
{
	if (Destination.eParameterBinding == Client::EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE)
	{
		return Reject_ReconstructedSourceRuntime(
			strOutError,
			"the frozen Artist parameter overlay cannot consume WORLD_SAMPLE inputs");
	}

	array<double, 4u> Resolved{};

	// 판단 1. 행동 큐에서 실제로 연결된 매개변수를 확인한 뒤 원본 성분 수만큼만 덮어쓴다. 이름만 비슷한 다른 입력을 기본 분포에 조용히 섞지 않는다.
	if (!Try_ResolveReconstructedParameter(Source, Resolved, strOutError))
	{
		return false;
	}

	float4_t Value{};

	for (uint32_t Index = 0u; Index < Source.iComponentCount; ++Index)
	{
		(&Value.x)[Index] = static_cast<f32_t>(Resolved[Index]);
	}

	Destination.iOperation = 1u;
	Destination.iRandomLockAxes = 0u;
	Destination.iLookupTableChunkSize = 0u;
	Destination.iLookupTableNumElements = 0u;
	Destination.fLookupTableTimeScale = 0.f;
	Destination.fLookupTableStartTime = 0.f;
	Destination.vDefaultMinimum = Value;
	Destination.vDefaultMaximum = Value;
	Destination.LookupTable.clear();
	Destination.Keys.clear();

	return true;
}

// 호출 위치 · CEffectPlayback::Stage_ReconstructedSourceRuntime
// SourceDocument 값을 인자 OutDocument에 기록한다. Validate_ReconstructedSourceModuleExecutionContract에 SourceModule, ModuleExecutionError를 인자로 전달한다.
bool_t Build_ReconstructedSourceRuntimeDocument(
	const Client::EFFECT_DOCUMENT_DESC& SourceDocument,
	const Client::EFFECT_RECONSTRUCTED_EXECUTION_PLAN& Plan,
	Client::EFFECT_DOCUMENT_DESC& OutDocument,
	string& strOutError)
{
	constexpr uint32_t EXPECTED_SCHEDULES = 7u;
	constexpr uint32_t EXPECTED_EMITTERS = 35u;
	constexpr uint32_t EXPECTED_MODULES = 399u;
	constexpr uint32_t EXPECTED_DISTRIBUTIONS = 629u;
	const auto Program = Plan.Get_Program();
	const auto& Summary = Plan.Get_Summary();

	// 판단 1. 이 복원 경로는 도화가 31470의 원본 프로그램을 전제로 한다. 직업·스킬·원본 자료가 다르면 같은 배치 수를 가졌더라도 이 경로의 모듈로 연결하지 않는다.
	if (nullptr == Program || Program->strCharacterClass != "ARTIST" || Program->iSkillId != 31470u ||
		Program->strInputSlot != "F" || Program->Admission.bRuntimeExecution || Program->Admission.bProduct ||
		Summary.iScheduleCount != EXPECTED_SCHEDULES || Summary.iEmitterCount != EXPECTED_EMITTERS ||
		Summary.iModuleCount != EXPECTED_MODULES || Summary.iDistributionCount != EXPECTED_DISTRIBUTIONS ||
		SourceDocument.Elements.size() != EXPECTED_EMITTERS)
	{
		return Reject_ReconstructedSourceRuntime(
			strOutError,
			"only the frozen non-Product Artist 31470 F program is supported");
	}

	unordered_map<string, const Client::EFFECT_RUNTIME_PROGRAM_EMITTER*> ProgramEmitters;

	for (const Client::EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter : Program->Emitters)
	{
		if (Emitter.strSourceElementId.empty() || !ProgramEmitters.emplace(Emitter.strSourceElementId, &Emitter).second)
		{
			return Reject_ReconstructedSourceRuntime(
				strOutError,
				"program source element identity is duplicate or empty");
		}
	}

	unordered_map<string, const Client::EFFECT_RUNTIME_PROGRAM_DISTRIBUTION*> ProgramDistributions;
	ProgramDistributions.reserve(Program->Distributions.size());

	for (const Client::EFFECT_RUNTIME_PROGRAM_DISTRIBUTION& Distribution : Program->Distributions)
	{
		if (Distribution.Row.strId.empty() ||
			!ProgramDistributions.emplace(Distribution.Row.strId, &Distribution).second)
		{
			return Reject_ReconstructedSourceRuntime(
				strOutError,
				"program distribution identity is duplicate or empty");
		}
	}

	OutDocument = SourceDocument;
	uint32_t ModuleCount = 0u;
	uint32_t DistributionCount = 0u;
	uint32_t GroundModuleCount = 0u;
	uint32_t SpawnPerUnitModuleCount = 0u;
	uint32_t ParameterDistributionCount = 0u;
	uint32_t FloatCurveCount = 0u;
	unordered_set<string> ConsumedEmitterIds;

	for (Client::EFFECT_ELEMENT_DESC& Element : OutDocument.Elements)
	{
		const auto ProgramEmitterIt = ProgramEmitters.find(Element.strElementId);

		if (ProgramEmitterIt == ProgramEmitters.end() || !Element.SourceRecipe.bEnabled)
		{
			return Reject_ReconstructedSourceRuntime(
				strOutError,
				"document element is not an aligned source-recipe emitter");
		}

		const Client::EFFECT_RUNTIME_PROGRAM_EMITTER& ProgramEmitter = *ProgramEmitterIt->second;
		const auto PlanEmitterIt = Plan.Get_Emitters().find(ProgramEmitter.Row.strId);

		if (PlanEmitterIt == Plan.Get_Emitters().end() ||
			!ConsumedEmitterIds.emplace(ProgramEmitter.Row.strId).second ||
			PlanEmitterIt->second.ModuleIds.size() != Element.SourceRecipe.Modules.size())
		{
			return Reject_ReconstructedSourceRuntime(
				strOutError,
				"document/program emitter module order is not closed");
		}

		for (size_t ModuleIndex = 0u; ModuleIndex < Element.SourceRecipe.Modules.size(); ++ModuleIndex)
		{
			Client::EFFECT_SOURCE_MODULE_DESC& SourceModule = Element.SourceRecipe.Modules[ModuleIndex];
			const string& ModuleId = PlanEmitterIt->second.ModuleIds[ModuleIndex];
			const auto PlanModuleIt = Plan.Get_Modules().find(ModuleId);

			if (PlanModuleIt == Plan.Get_Modules().end() ||
				PlanModuleIt->second.strExactSourceClass != SourceModule.strClassName ||
				PlanModuleIt->second.DistributionIds.size() != SourceModule.Distributions.size())
			{
				return Reject_ReconstructedSourceRuntime(
					strOutError,
					"source module class or distribution order is unsupported");
			}

			string ModuleExecutionError;

			if (!Validate_ReconstructedSourceModuleExecutionContract(SourceModule, ModuleExecutionError))
			{
				return Reject_ReconstructedSourceRuntime(
					strOutError,
					"source module execution contract is unsupported: " + ModuleExecutionError);
			}

			++ModuleCount;

			if (SourceClass_Matches(SourceModule, "particlemodulelocationonground"))
			{
				++GroundModuleCount;
			}

			if (SourceClass_Matches(SourceModule, "particlemodulespawnperunit"))
			{
				const f32_t fUnitScalar = SourceNumber(SourceModule, "unitscalar", 0.f);

				if (!std::isfinite(fUnitScalar) || fUnitScalar <= 0.f)
				{
					return Reject_ReconstructedSourceRuntime(
						strOutError,
						"SpawnPerUnit unitScalar must be finite and positive");
				}

				++SpawnPerUnitModuleCount;
			}

			unordered_map<string, const Client::EFFECT_RECONSTRUCTED_EXECUTION_DISTRIBUTION*>
				PlanDistributionsByPropertyPath;

			PlanDistributionsByPropertyPath.reserve(PlanModuleIt->second.DistributionIds.size());

			for (const string& DistributionId : PlanModuleIt->second.DistributionIds)
			{
				const auto PlanDistributionIt = Plan.Get_Distributions().find(DistributionId);
				const auto ProgramDistributionIt = ProgramDistributions.find(DistributionId);

				if (PlanDistributionIt == Plan.Get_Distributions().end() ||
					ProgramDistributionIt == ProgramDistributions.end() ||
					ProgramDistributionIt->second->strModuleId != ModuleId ||
					ProgramDistributionIt->second->strPropertyPath.empty() ||
					PlanDistributionIt->second.strPropertyId.empty() ||
					PlanDistributionIt->second.strPropertyId != ProgramDistributionIt->second->strPropertyId ||
					!PlanDistributionsByPropertyPath
						 .emplace(ProgramDistributionIt->second->strPropertyPath, &PlanDistributionIt->second)
						 .second)
				{
					return Reject_ReconstructedSourceRuntime(
						strOutError,
						"compiled module distribution property path is missing or duplicate");
				}
			}

			unordered_set<string> CoveredDistributionPropertyPaths;

			for (Client::EFFECT_DISTRIBUTION_DESC& SourceDistribution : SourceModule.Distributions)
			{
				const auto PlanDistributionIt =
					PlanDistributionsByPropertyPath.find(SourceDistribution.strPropertyPath);

				if (PlanDistributionIt == PlanDistributionsByPropertyPath.end() ||
					!CoveredDistributionPropertyPaths.emplace(SourceDistribution.strPropertyPath).second)
				{
					return Reject_ReconstructedSourceRuntime(
						strOutError,
						"source distribution property path is missing or duplicate");
				}

				const auto& PlanDistribution = *PlanDistributionIt->second;
				const auto Variant = PlanDistribution.eVariant;

				if (Client::EFFECT_RUNTIME_DISTRIBUTION_VARIANT::FLOAT_PARAMETER == Variant ||
					Client::EFFECT_RUNTIME_DISTRIBUTION_VARIANT::VECTOR_PARAMETER == Variant ||
					Client::EFFECT_RUNTIME_DISTRIBUTION_VARIANT::EF_MULTIPLY == Variant)
				{
					if (!Overlay_ReconstructedParameterDistribution(PlanDistribution, SourceDistribution, strOutError))
					{
						return false;
					}

					++ParameterDistributionCount;
				}
				else if (Client::EFFECT_RUNTIME_DISTRIBUTION_VARIANT::FLOAT_CURVE == Variant)
				{
					++FloatCurveCount;
				}

				++DistributionCount;
			}

			if (CoveredDistributionPropertyPaths.size() != PlanDistributionsByPropertyPath.size())
			{
				return Reject_ReconstructedSourceRuntime(
					strOutError,
					"source distribution property membership is not exhaustive");
			}
		}
	}

	// 판단 2. 처리한 이미터와 모듈·분포 개수를 원본의 확정 범위와 대조한다. 일부 모듈만 적용된 문서를 복원 성공으로 넘기지 않는다.
	if (ConsumedEmitterIds.size() != EXPECTED_EMITTERS || ModuleCount != EXPECTED_MODULES ||
		DistributionCount != EXPECTED_DISTRIBUTIONS || GroundModuleCount != 2u || SpawnPerUnitModuleCount != 2u ||
		ParameterDistributionCount != 16u || FloatCurveCount != 1u)
	{
		return Reject_ReconstructedSourceRuntime(
			strOutError,
			"35/399/629 source coverage or special handler counts changed");
	}

	strOutError.clear();

	return true;
}

NS_END

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

bool_t CEffectPlayback::Validate_ReconstructedSourceModuleExecution(
	const EFFECT_SOURCE_MODULE_DESC& Module, string& strOutError)
{
	return Validate_ReconstructedSourceModuleExecutionContract(Module, strOutError);
}

NS_END
