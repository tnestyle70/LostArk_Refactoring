#include "Loading_EffectDocumentCodec_Internal.h"
#include "Client_StdDefines.h"
#include "Effect_MaterialTemplate.h"
#include "RuntimeAssetRoot.h"
#include <cctype>
#include <climits>

using namespace Client::EffectDocumentCodecDetail;

NS_BEGIN(Client::EffectDocumentCodecDetail)

constexpr array<string_view, 54u> PORTABLE_AUTHORED_PARTICLE_MODULE_CLASSES = {
	"particlemodulecollision",
	"particlemoduleattractorpoint",
	"particlemodulekillheight",
	"particlemodulekilllength",
	"particlemoduleacceleration",
	"particlemoduleaccelerationoverlifetime",
	"particlemodulecameraoffset",
	"particlemodulecolor",
	"particlemodulecoloroverlife",
	"particlemodulecolorscaleoverlife",
	"particlemoduleeventgenerator",
	"particlemoduleeventreceiverspawn",
	"particlemodulelifetime",
	"particlemodulelocation",
	"particlemodulelocationcirclesurface",
	"particlemodulelocationdirect",
	"particlemodulelocationemitter",
	"particlemodulelocationemitterdirect",
	"efparticlemodulelocationemitterdirect",
	"particlemodulelocalvectorfield",
	"particlemodulelocationonground",
	"particlemodulelocationprimitivecylinder",
	"particlemodulelocationprimitivecylinderspin",
	"particlemodulelocationprimitivesphere",
	"particlemodulemeshrotation",
	"particlemodulemeshrotationrate",
	"particlemodulemeshrotationratemultiplylife",
	"particlemodulemeshrotationrateoverlife",
	"particlemoduleorientationaxislock",
	"particlemoduleorbit",
	"particlemoduleparameterdynamic",
	"particlemodulerequired",
	"particlemodulerotation",
	"particlemodulerotationrate",
	"particlemodulerotationratemultiplylife",
	"particlemodulesize",
	"particlemodulesizescale",
	"particlemodulesizescalebytime",
	"particlemodulesizemultiplylife",
	"particlemodulesizemultiplyvelocity",
	"particlemodulespawn",
	"particlemodulespawnperunit",
	"particlemodulesubuv",
	"particlemodulesubuvmovie",
	"particlemodulesubuvselect",
	"particlemoduletypedatamesh",
	"particlemodulevectorfieldrotationrate",
	"particlemodulevectorfieldscale",
	"particlemodulevectorfieldscaleoverlife",
	"particlemodulevelocity",
	"particlemodulevelocitycone",
	"particlemodulevelocityinheritparent",
	"particlemodulevelocityoverlifetime",
	"particlemodulevortex"};

constexpr array<pair<string_view, string_view>, 84u> PORTABLE_AUTHORED_PARTICLE_DISTRIBUTION_PROPERTIES = {
	pair{"particlemoduleattractorpoint", "position"},
	pair{"particlemoduleattractorpoint", "range"},
	pair{"particlemoduleattractorpoint", "strength"},
	pair{"particlemodulekillheight", "height"},
	pair{"particlemodulekilllength", "length"},
	pair{"particlemodulecollision", "dampingfactor"},
	pair{"particlemodulecollision", "dampingfactorrotation"},
	pair{"particlemodulecollision", "maxcollisions"},
	pair{"particlemodulecollision", "delayamount"},
	pair{"particlemodulecollision", "particlemass"},
	pair{"efparticlemoduleacceleration", "acceldata"},
	pair{"particlemoduleacceleration", "acceleration"},
	pair{"particlemoduleaccelerationoverlifetime", "acceloverlife"},
	pair{"particlemodulecameraoffset", "cameraoffset"},
	pair{"particlemodulecolor", "startalpha"},
	pair{"particlemodulecolor", "startcolor"},
	pair{"particlemodulecoloroverlife", "alphaoverlife"},
	pair{"particlemodulecoloroverlife", "coloroverlife"},
	pair{"particlemodulecolorscaleoverlife", "alphascaleoverlife"},
	pair{"particlemodulecolorscaleoverlife", "colorscaleoverlife"},
	pair{"particlemoduleeventreceiverspawn", "inheritvelocityscale"},
	pair{"particlemoduleeventreceiverspawn", "spawncount"},
	pair{"particlemodulelifetime", "lifetime"},
	pair{"particlemodulelocation", "startlocation"},
	pair{"particlemodulelocationcirclesurface", "startlocation"},
	pair{"particlemodulelocationcirclesurface", "startradius"},
	pair{"particlemodulelocationcirclesurface", "startrot"},
	pair{"particlemodulelocationcirclesurface", "velocityscale"},
	pair{"particlemodulelocationdirect", "direction"},
	pair{"particlemodulelocationdirect", "location"},
	pair{"particlemodulelocationdirect", "locationoffset"},
	pair{"particlemodulelocationdirect", "scalefactor"},
	pair{"particlemodulelocationonground", "adjustlocation"},
	pair{"particlemodulelocationonground", "skiplocation"},
	pair{"particlemodulelocationprimitivecylinder", "startheight"},
	pair{"particlemodulelocationprimitivecylinder", "startlocation"},
	pair{"particlemodulelocationprimitivecylinder", "startradius"},
	pair{"particlemodulelocationprimitivecylinder", "velocityscale"},
	pair{"particlemodulelocationprimitivecylinderspin", "spinangle"},
	pair{"particlemodulelocationprimitivecylinderspin", "startcylinderrot"},
	pair{"particlemodulelocationprimitivecylinderspin", "startheight"},
	pair{"particlemodulelocationprimitivecylinderspin", "startlocation"},
	pair{"particlemodulelocationprimitivecylinderspin", "startradius"},
	pair{"particlemodulelocationprimitivecylinderspin", "velocityscale"},
	pair{"particlemodulelocationprimitivesphere", "startlocation"},
	pair{"particlemodulelocationprimitivesphere", "startradius"},
	pair{"particlemodulelocationprimitivesphere", "velocityscale"},
	pair{"particlemodulemeshrotation", "startrotation"},
	pair{"particlemodulemeshrotationrate", "startrotationrate"},
	pair{"particlemodulemeshrotationratemultiplylife", "lifemultiplier"},
	pair{"particlemodulemeshrotationrateoverlife", "rotrate"},
	pair{"particlemoduleorbit", "offsetamount"},
	pair{"particlemoduleorbit", "rotationamount"},
	pair{"particlemoduleorbit", "rotationrateamount"},
	pair{"particlemoduleparameterdynamic", "dynamicparams[0].paramvalue"},
	pair{"particlemoduleparameterdynamic", "dynamicparams[1].paramvalue"},
	pair{"particlemoduleparameterdynamic", "dynamicparams[2].paramvalue"},
	pair{"particlemoduleparameterdynamic", "dynamicparams[3].paramvalue"},
	pair{"particlemodulerequired", "spawnrate"},
	pair{"particlemodulerotation", "startrotation"},
	pair{"particlemodulerotationrate", "startrotationrate"},
	pair{"particlemodulerotationratemultiplylife", "lifemultiplier"},
	pair{"particlemodulesize", "startsize"},
	pair{"particlemodulesizescale", "sizescale"},
	pair{"particlemodulesizescalebytime", "sizescalebytime"},
	pair{"particlemodulesizemultiplylife", "lifemultiplier"},
	pair{"particlemodulesizemultiplyvelocity", "velocitymultiplier"},
	pair{"particlemodulespawn", "rate"},
	pair{"particlemodulespawn", "ratescale"},
	pair{"particlemodulespawnperunit", "spawnperunit"},
	pair{"particlemodulesubuv", "subimageindex"},
	pair{"particlemodulesubuvmovie", "subimageindex"},
	pair{"particlemodulesubuvmovie", "framerate"},
	pair{"particlemodulesubuvselect", "subimageselect"},
	pair{"particlemodulevectorfieldscale", "scale"},
	pair{"particlemodulevectorfieldscaleoverlife", "scaleoverlife"},
	pair{"particlemodulevelocity", "startvelocity"},
	pair{"particlemodulevelocity", "startvelocityradial"},
	pair{"particlemodulevelocitycone", "angle"},
	pair{"particlemodulevelocitycone", "velocity"},
	pair{"particlemodulevelocityinheritparent", "scale"},
	pair{"particlemodulevelocityoverlifetime", "veloverlife"},
	pair{"efparticlemodulevortex", "poweracceleration"}};

constexpr array<pair<string_view, size_t>, 24u> PORTABLE_AUTHORED_PARTICLE_MODULE_MAX_COUNTS = {
	pair{"particlemoduleacceleration", 2u},
	pair{"particlemodulecameraoffset", 2u},
	pair{"particlemodulecolor", 4u},
	pair{"particlemodulecoloroverlife", 2u},
	pair{"particlemodulecolorscaleoverlife", 5u},
	pair{"particlemoduleeventgenerator", 2u},
	pair{"particlemodulelifetime", 2u},
	pair{"particlemodulelocation", 3u},
	pair{"particlemodulelocationcirclesurface", 2u},
	pair{"particlemodulelocationprimitivecylinder", 2u},
	pair{"particlemodulelocationprimitivecylinderspin", 2u},
	pair{"particlemodulelocationprimitivesphere", 2u},
	pair{"particlemodulemeshrotation", 5u},
	pair{"particlemodulemeshrotationrate", 2u},
	// Ordered multiply modules already compose in the shared update loop.
	pair{"particlemodulemeshrotationratemultiplylife", 2u},
	pair{"particlemoduleorientationaxislock", 2u},
	pair{"particlemoduleorbit", 2u},
	pair{"particlemodulerotation", 3u},
	pair{"particlemodulerotationrate", 2u},
	pair{"particlemodulerotationratemultiplylife", 4u},
	pair{"particlemodulesize", 2u},
	pair{"particlemodulesizemultiplylife", 5u},
	pair{"particlemodulevelocity", 2u},
	pair{"particlemodulevelocityoverlifetime", 3u}};

// 호출 위치 · EffectDocumentCodecDetail::HasPortableAuthoredAutonomousEmission
// Result의 접두사를 "efparticlemodule"와 비교해 문자열을 분류한다.
string_view NormalizePortableParticleModuleClass(const string_view Value)
{
	string_view Result = Value;

	if (Result.starts_with("efparticlemodule"))
	{
		Result.remove_prefix(2u);
	}

	if (Result.ends_with("_seeded"))
	{
		Result.remove_suffix(7u);
	}

	return Result;
}

// 호출 위치 · EffectDocumentCodecDetail::ValidatePortableAuthoredParticleRuntimeCarrier
// strNormalizedClass가 "particlemoduleacceleration"인 분기에서는 "efparticlemoduleacceleration" 값을 반환한다.
string_view PortableParticleDistributionCapabilityClass(
	const string_view strSourceClass, const string_view strNormalizedClass)
{
	if (strNormalizedClass == "particlemoduleacceleration" &&
		strSourceClass.starts_with("efparticlemoduleacceleration"))
	{
		return "efparticlemoduleacceleration";
	}

	if (strNormalizedClass == "particlemodulevortex" && strSourceClass.starts_with("efparticlemodulevortex"))
	{
		return "efparticlemodulevortex";
	}

	return strNormalizedClass;
}

// 호출 위치 · EffectDocumentCodecDetail::ValidatePortableAuthoredParticleRuntimeCarrier
// 저작자가 이식할 수 있는 파티클 분포 속성의 고정 목록에 해당 속성이 있는지 조회한다.
bool_t IsPortableAuthoredParticleDistributionProperty(
	const string_view strModuleClass, const string_view strPropertyPath)
{
	return std::ranges::find(
			   PORTABLE_AUTHORED_PARTICLE_DISTRIBUTION_PROPERTIES,
			   pair{strModuleClass, strPropertyPath}) != PORTABLE_AUTHORED_PARTICLE_DISTRIBUTION_PROPERTIES.end();
}

// 대표 호출 위치 · EffectDocumentCodecDetail::HasPortableAuthoredAutonomousEmission
// iComponentCount, iOperation, iRandomLockAxes, iLookupTableChunkSize 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t IsPortableNullCdoDistribution(const EFFECT_DISTRIBUTION_DESC& Distribution)
{
	const auto IsZero4 = [](const float4_t& Value)
	{
		return Value.x == 0.f && Value.y == 0.f && Value.z == 0.f && Value.w == 0.f;
	};

	return Distribution.strSourceClass.empty() && Distribution.strSourceObjectPath.empty() &&
		   Distribution.iComponentCount == 1u && Distribution.iOperation == 1u && Distribution.iRandomLockAxes == 0u &&
		   Distribution.iLookupTableChunkSize == 0u && Distribution.iLookupTableNumElements == 0u &&
		   Distribution.fLookupTableTimeScale == 0.f && Distribution.fLookupTableStartTime == 0.f &&
		   IsZero4(Distribution.vDefaultMinimum) && IsZero4(Distribution.vDefaultMaximum) &&
		   Distribution.LookupTable.empty() && Distribution.Keys.empty();
}

// 호출 위치 · EffectDocumentCodecDetail::HasPortableAuthoredAutonomousEmission
// Distribution.LookupTable가 비어 있는 경우 또는 Distribution.fLookupTableTimeScale 값이 0.f 이하인 경우 이 단계에서 반환한다.
void AppendPortableDistributionProbeTimes(
	const EFFECT_DISTRIBUTION_DESC& Distribution, const f32_t fDurationSeconds, vector<f32_t>& InOutTimes)
{
	const auto Append = [fDurationSeconds, &InOutTimes](const f32_t fTime)
	{
		if (std::isfinite(fTime) && fTime >= 0.f && fTime <= fDurationSeconds)
		{
			InOutTimes.push_back(fTime);
		}
	};

	for (size_t iKey = 0u; iKey < Distribution.Keys.size(); ++iKey)
	{
		Append(Distribution.Keys[iKey].fTime);

		// 판단 1. 1u를 Distribution.Keys의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (iKey + 1u < Distribution.Keys.size())
		{
			Append(0.5f * (Distribution.Keys[iKey].fTime + Distribution.Keys[iKey + 1u].fTime));
		}
	}

	if (Distribution.LookupTable.empty() || Distribution.fLookupTableTimeScale <= 0.f)
	{
		return;
	}

	constexpr size_t CookedLookupRangeValueCount = 2u;
	const size_t iChunkSize =
		0u != Distribution.iLookupTableChunkSize
			? Distribution.iLookupTableChunkSize
			: static_cast<size_t>(Distribution.iComponentCount) * (Distribution.iOperation >= 2u ? 2u : 1u);
	const size_t iPayloadCount = Distribution.LookupTable.size() >= CookedLookupRangeValueCount
									 ? Distribution.LookupTable.size() - CookedLookupRangeValueCount
									 : 0u;
	const size_t iEntryCount = 0u == iChunkSize ? 0u : iPayloadCount / iChunkSize;

	for (size_t iEntry = 0u; iEntry < iEntryCount; ++iEntry)
	{
		const f32_t fTime =
			Distribution.fLookupTableStartTime + static_cast<f32_t>(iEntry) / Distribution.fLookupTableTimeScale;

		Append(fTime);

		if (iEntry + 1u < iEntryCount)
		{
			Append(fTime + 0.5f / Distribution.fLookupTableTimeScale);
		}
	}
}

// 호출 위치 · EffectDocumentCodecDetail::ApplyPortableAuthoredEmitterRuntimeCarrier
// pSpawn가 null인 경우 false를 반환한다. AppendPortableDistributionProbeTimes에 fDurationSeconds, ProbeTimes를 인자로 전달한다.
bool_t HasPortableAuthoredAutonomousEmission(const EFFECT_ELEMENT_DESC& Element)
{
	if (std::ranges::any_of(
			Element.SourceRecipe.Bursts,
			[](const EFFECT_PARTICLE_BURST_DESC& Burst)
			{
				return Burst.iCountMaximum > 0u;
			}))
	{
		return true;
	}

	const EFFECT_SOURCE_MODULE_DESC* pSpawn = nullptr;

	for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
	{
		if (NormalizePortableParticleModuleClass(Module.strClassName) == "particlemodulespawn")
		{
			pSpawn = &Module;
			break;
		}
	}

	// 판단 1. pSpawn의 멤버 Distributions에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pSpawn)
	{
		return false;
	}

	const auto FindDistribution = [pSpawn](const string_view Property) -> const EFFECT_DISTRIBUTION_DESC*
	{
		const auto Iterator = std::ranges::find_if(
			pSpawn->Distributions,
			[Property](const EFFECT_DISTRIBUTION_DESC& Distribution)
			{
				return Distribution.strPropertyPath == Property;
			});

		return Iterator == pSpawn->Distributions.end() ? nullptr : &*Iterator;
	};
	const EFFECT_DISTRIBUTION_DESC* const pRate = FindDistribution("rate");
	const EFFECT_DISTRIBUTION_DESC* const pRateScale = FindDistribution("ratescale");

	if (nullptr == pRate || nullptr == pRateScale)
	{
		return false;
	}

	const f32_t fDurationSeconds =
		(std::max)(0.f,
				   Element.SourceRecipe.fEmitterDurationSeconds > 0.f ? Element.SourceRecipe.fEmitterDurationSeconds
																	  : Element.Detail.Timing.fLifeTimeSeconds);
	vector<f32_t> ProbeTimes = {0.f, 0.5f * fDurationSeconds, fDurationSeconds};

	AppendPortableDistributionProbeTimes(*pRate, fDurationSeconds, ProbeTimes);

	if (!IsPortableNullCdoDistribution(*pRateScale))
	{
		AppendPortableDistributionProbeTimes(*pRateScale, fDurationSeconds, ProbeTimes);
	}

	std::ranges::sort(ProbeTimes);
	ProbeTimes.erase(std::unique(ProbeTimes.begin(), ProbeTimes.end()), ProbeTimes.end());

	constexpr array<f32_t, 3u> RandomUnits = {0.f, 0.5f, 1.f};

	for (const f32_t fTime : ProbeTimes)
	{
		for (const f32_t fRateRandom : RandomUnits)
		{
			const f32_t fRate = CEffectDistribution::Evaluate(*pRate, fTime, fRateRandom).x;

			// 판단 2. fRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(fRate) || fRate <= 0.f)
			{
				continue;
			}

			if (IsPortableNullCdoDistribution(*pRateScale))
			{
				return true;
			}

			for (const f32_t fScaleRandom : RandomUnits)
			{
				const f32_t fRateScale = CEffectDistribution::Evaluate(*pRateScale, fTime, fScaleRandom).x;

				if (std::isfinite(fRateScale) && fRateScale > 0.f)
				{
					return true;
				}
			}
		}
	}

	return false;
}

// 호출 위치 · EffectDocumentCodecDetail::ValidatePortableAuthoredParticleRuntimeCarrier
// CRuntimeAssetRoot::Resolve에 RelativePath를 인자로 전달한다.
bool_t IsPortableVectorFieldAssetId(const string& strAssetId)
{
	if (strAssetId.empty() || strAssetId.size() > MAX_RESOURCE_ID_BYTES || !strAssetId.starts_with("Effect/") ||
		strAssetId.find('\\') != string::npos || strAssetId.find(':') != string::npos)
	{
		return false;
	}

	const std::filesystem::path RelativePath(strAssetId);

	if (RelativePath.is_absolute() || RelativePath.has_root_path() ||
		RelativePath.lexically_normal().generic_string() != strAssetId || RelativePath.extension() != ".wvectorfield")
	{
		return false;
	}

	// 판단 1. 벡터장 자산은 지정 유형의 상대 경로여야 한다. 각 조각에서 상위 이동을 배제하고 실제 파일을 확인해 이식한 입자 레시피가 올바른 데이터를 찾게 한다.
	for (const std::filesystem::path& Component : RelativePath)
	{
		const string Value = Component.generic_string();

		if (Value.empty() || Value == "." || Value == "..")
		{
			return false;
		}
	}

	const std::filesystem::path Resolved = CRuntimeAssetRoot::Resolve(RelativePath);
	error_code Error;

	return !Resolved.empty() && std::filesystem::is_regular_file(Resolved, Error) && !Error;
}

// 대표 호출 위치 · EffectDocumentCodecDetail::ReadPortableBoolLiteral
// Module.Literals에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const EFFECT_SOURCE_LITERAL_DESC* FindPortableSourceLiteral(
	const EFFECT_SOURCE_MODULE_DESC& Module, const string_view strPropertyPath)
{
	const auto Iterator = std::ranges::find_if(
		Module.Literals,
		[strPropertyPath](const EFFECT_SOURCE_LITERAL_DESC& Literal)
		{
			return Literal.strPropertyPath == strPropertyPath;
		});

	return Iterator == Module.Literals.end() ? nullptr : &*Iterator;
}

// 호출 위치 · EffectDocumentCodecDetail::ValidatePortableParticleModuleSemantics
// pLiteral가 null인 경우 true를 반환한다. 입력 Module와 strPropertyPath를 FindPortableSourceLiteral에 전달한다.
bool_t ReadPortableBoolLiteral(
	const EFFECT_SOURCE_MODULE_DESC& Module,
	const string_view strPropertyPath,
	const bool_t bDefault,
	bool_t& bOutValue)
{
	const EFFECT_SOURCE_LITERAL_DESC* pLiteral = FindPortableSourceLiteral(Module, strPropertyPath);

	// 판단 1. pLiteral의 멤버 eKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pLiteral)
	{
		bOutValue = bDefault;
		return true;
	}

	if (pLiteral->eKind != EFFECT_SOURCE_LITERAL_KIND::BOOLEAN)
	{
		return false;
	}

	bOutValue = pLiteral->bBoolean;

	return true;
}

// 호출 위치 · EffectDocumentCodecDetail::ValidatePortableParticleModuleSemantics
// pLiteral가 null인 경우 true를 반환한다. 입력 Module와 strPropertyPath를 FindPortableSourceLiteral에 전달한다.
bool_t ReadPortableNumberLiteral(
	const EFFECT_SOURCE_MODULE_DESC& Module, const string_view strPropertyPath, const f64_t fDefault, f64_t& fOutValue)
{
	const EFFECT_SOURCE_LITERAL_DESC* pLiteral = FindPortableSourceLiteral(Module, strPropertyPath);

	// 판단 1. pLiteral의 멤버 eKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pLiteral)
	{
		fOutValue = fDefault;
		return true;
	}

	// 판단 2. pLiteral->fNumber가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (pLiteral->eKind != EFFECT_SOURCE_LITERAL_KIND::NUMBER || !std::isfinite(pLiteral->fNumber))
	{
		return false;
	}

	fOutValue = pLiteral->fNumber;

	return true;
}

// 대표 호출 위치 · EffectDocumentCodecDetail::Validate_AuthoredRuntimeExtensions
// pLiteral가 null인 경우 true를 반환한다. 입력 Module와 strPropertyPath를 FindPortableSourceLiteral에 전달한다.
bool_t ReadPortableStringLiteral(
	const EFFECT_SOURCE_MODULE_DESC& Module,
	const string_view strPropertyPath,
	const string_view strDefault,
	string_view& strOutValue)
{
	const EFFECT_SOURCE_LITERAL_DESC* pLiteral = FindPortableSourceLiteral(Module, strPropertyPath);

	// 판단 1. pLiteral의 멤버 eKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pLiteral)
	{
		strOutValue = strDefault;
		return true;
	}

	if (pLiteral->eKind != EFFECT_SOURCE_LITERAL_KIND::STRING)
	{
		return false;
	}

	strOutValue = pLiteral->strString;

	return true;
}

// 호출 위치 · EffectDocumentCodecDetail::ValidatePortableAuthoredParticleRuntimeCarrier
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
bool_t ValidatePortableParticleModuleSemantics(
	const EFFECT_ELEMENT_DESC& Element,
	const EFFECT_SOURCE_MODULE_DESC& Module,
	const string_view strNormalizedClass,
	string& strOutError)
{
	constexpr array<string_view, 6u> ExactClasses = {
		"particlemoduleeventgenerator",
		"particlemoduleeventreceiverspawn",
		"particlemoduleorbit",
		"particlemodulesizescale",
		"particlemodulevectorfieldscale",
		"particlemodulevelocityinheritparent"};

	if (std::ranges::find(ExactClasses, strNormalizedClass) != ExactClasses.end() &&
		Module.strClassName != strNormalizedClass)
	{
		strOutError =
			"Portable authored particle module requires an exact Playback class identity: " + Module.strClassName + ".";
		return false;
	}

	if (strNormalizedClass == "particlemodulevelocitycone")
	{
		f64_t x = 0.0, y = 0.0, z = 1.0;
		bool_t worldSpace = false, ownerScale = false;

		// The current portable consumer admits the measured emitter-space cone.
		// Other velocity-base modes must not become an implicit fallback.
		// 판단 1. ReadPortableBoolLiteral도 false를 사용하므로 먼저 ReadPortableBoolLiteral의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (Module.strClassName != strNormalizedClass || !ReadPortableNumberLiteral(Module, "direction.x", 0.0, x) ||
			!ReadPortableNumberLiteral(Module, "direction.y", 0.0, y) ||
			!ReadPortableNumberLiteral(Module, "direction.z", 1.0, z) || !std::isfinite(x * x + y * y + z * z) ||
			x * x + y * y + z * z < 1.e-12 || x * x + y * y + z * z > (numeric_limits<f32_t>::max)() ||
			!ReadPortableBoolLiteral(Module, "binworldspace", false, worldSpace) || worldSpace ||
			!ReadPortableBoolLiteral(Module, "bapplyownerscale", false, ownerScale) || ownerScale)
		{
			strOutError =
				"Source VelocityCone requires a finite nonzero direction and emitter-space velocity without owner scaling.";
			return false;
		}

		for (const auto& Distribution : Module.Distributions)
		{
			if (Distribution.iComponentCount != 1u)
			{
				strOutError = "Source VelocityCone angle and velocity distributions must be scalar.";
				return false;
			}
		}
	}
	else if (strNormalizedClass == "particlemodulecollision")
	{
		bool World = false, ApplyPhysics = false, VerticalOnly = false;
		string_view Completion;
		f64_t Scalar = 1.0, Distance = 1000.0;

		if (Module.strClassName != strNormalizedClass ||
			!ReadPortableBoolLiteral(Module, "bcollidewithworld", false, World) || !World ||
			!ReadPortableBoolLiteral(Module, "bapplyphysics", false, ApplyPhysics) || ApplyPhysics ||
			!ReadPortableBoolLiteral(Module, "bonlyverticalnormalsdecrementcount", false, VerticalOnly) ||
			VerticalOnly || !ReadPortableStringLiteral(Module, "collisioncompletionoption", "epcc_kill", Completion) ||
			(Completion != "epcc_kill" && Completion != "epcc_freezemovement" && Completion != "epcc_freezerotation") ||
			!ReadPortableNumberLiteral(Module, "dirscalar", 1.0, Scalar) || Scalar < 0.0 ||
			!ReadPortableNumberLiteral(Module, "maxcollisiondistance", 1000.0, Distance) || Distance < 0.0)
		{
			strOutError =
				"Source Collision requires static-world bounce followed by Kill, FreezeMovement or FreezeRotation.";
			return false;
		}
	}
	else if (strNormalizedClass == "particlemodulekillheight" || strNormalizedClass == "particlemoduleattractorpoint")
	{
		if (Module.strClassName != strNormalizedClass)
		{
			strOutError = "Source force module requires its exact class identity.";
			return false;
		}

		for (const auto& Literal : Module.Literals)
		{
			const auto& P = Literal.strPropertyPath;

			if ((P == "babsolute" || P == "bfloor" || P == "bapplypsysscale" || P == "baffectbasevelocity" ||
				 P == "strengthbydistance" || P == "buseworldspaceposition" || P == "boverridevelocity") &&
				Literal.eKind != EFFECT_SOURCE_LITERAL_KIND::BOOLEAN)
			{
				strOutError = "Source force module option must be a boolean.";
				return false;
			}
		}
	}
	else if (strNormalizedClass == "particlemodulelocationcirclesurface")
	{
		string_view strAxis;
		f64_t fSplit = 0.0;
		bool_t bHalf = false;
		bool_t bNegative = false;
		bool_t bVelocity = false;
		bool_t bEnabled = true;

		// 판단 1-1. CircleSurface는 지원하는 축·분할 수와 반원·방향·활성 등의 리터럴 조합에서만 원본과 같은 분포를 만든다.
		// 다른 옵션을 단순 원으로 대체하지 않는다.
		if (Module.strClassName != "efparticlemodulelocationcirclesurface" ||
			!ReadPortableStringLiteral(Module, "surfaceaxis", "pmlcs_circle_axis_xy", strAxis) ||
			(strAxis != "pmlcs_circle_axis_xy" && strAxis != "pmlcs_circle_axis_yz" &&
			 strAxis != "pmlcs_circle_axis_zx") ||
			!ReadPortableNumberLiteral(Module, "splitcirclecount", 0.0, fSplit) || fSplit < 0.0 ||
			fSplit != std::floor(fSplit) || !ReadPortableBoolLiteral(Module, "bhalfmode", false, bHalf) ||
			!ReadPortableBoolLiteral(Module, "bnegativeaxis", false, bNegative) ||
			!ReadPortableBoolLiteral(Module, "velocity", false, bVelocity) ||
			!ReadPortableBoolLiteral(Module, "benabled", true, bEnabled))
		{
			strOutError =
				"Portable authored particle CircleSurface semantics are unsupported: " + Module.strClassName + ".";
			return false;
		}
	}
	else if (strNormalizedClass == "particlemoduleeventgenerator")
	{
		constexpr array<string_view, 9u> EventProperties = {
			"events[0].buseorbitoffset",
			"events[0].customname",
			"events[0].firsttimeonly",
			"events[0].frequency",
			"events[0].lasttimeonly",
			"events[0].lowfreq",
			"events[0].particlefrequency",
			"events[0].type",
			"events[0].usereflectedimpactvector"};

		for (const EFFECT_SOURCE_LITERAL_DESC& Literal : Module.Literals)
		{
			if (Literal.strPropertyPath.starts_with("events[") &&
				std::ranges::find(EventProperties, Literal.strPropertyPath) == EventProperties.end())
			{
				strOutError = "Portable authored particle event generator payload is unsupported.";
				return false;
			}
		}

		string_view strType;
		string_view strName;
		f64_t fFrequency = 0.0;
		f64_t fParticleFrequency = 0.0;
		f64_t fLowFrequency = -1.0;
		bool_t bFirst = false;
		bool_t bLast = false;
		bool_t bReflected = false;
		bool_t bOrbit = false;

		// 판단 1-2. 생성/사망/충돌 이벤트는 종류와 사용자 이름, 발생 빈도·처음/마지막 조건·충돌 벡터와 공전 옵션에 따라 달라진다.
		// 지원하는 리터럴 조합만 생성기로 수용한다.
		if (!ReadPortableStringLiteral(Module, "events[0].type", "", strType) ||
			(strType != "epet_spawn" && strType != "epet_death" && strType != "epet_collision") ||
			!ReadPortableStringLiteral(Module, "events[0].customname", "", strName) || strName.empty() ||
			!ReadPortableNumberLiteral(Module, "events[0].frequency", 0.0, fFrequency) || fFrequency < 0.0 ||
			fFrequency != std::floor(fFrequency) ||
			!ReadPortableNumberLiteral(Module, "events[0].particlefrequency", 0.0, fParticleFrequency) ||
			fParticleFrequency != 0.0 || !ReadPortableNumberLiteral(Module, "events[0].lowfreq", -1.0, fLowFrequency) ||
			fLowFrequency != -1.0 || !ReadPortableBoolLiteral(Module, "events[0].firsttimeonly", false, bFirst) ||
			bFirst || !ReadPortableBoolLiteral(Module, "events[0].lasttimeonly", false, bLast) || bLast ||
			!ReadPortableBoolLiteral(Module, "events[0].usereflectedimpactvector", false, bReflected) || bReflected ||
			!ReadPortableBoolLiteral(Module, "events[0].buseorbitoffset", false, bOrbit))
		{
			strOutError = "Portable authored particle Spawn/Death/Collision-event generator semantics are unsupported.";
			return false;
		}
	}
	else if (strNormalizedClass == "particlemoduleeventreceiverspawn")
	{
		string_view strType;
		string_view strName;
		bool_t bUseParticleTime = false;
		bool_t bInheritVelocity = false;
		bool_t bUseSystemLocation = false;

		// 판단 1-3. 수신기는 이벤트 종류·이름으로 생성기와 연결하고 입자 시각·속도 상속·시스템 위치 설정에 따라 동작한다.
		// 지원하지 않는 조합은 다른 위치에서 생성하지 않도록 거절한다.
		if (!ReadPortableStringLiteral(Module, "eventgeneratortype", "", strType) ||
			(strType != "epet_spawn" && strType != "epet_death" && strType != "epet_collision") ||
			!ReadPortableStringLiteral(Module, "eventname", "", strName) || strName.empty() ||
			!ReadPortableBoolLiteral(Module, "buseparticletime", false, bUseParticleTime) || bUseParticleTime ||
			!ReadPortableBoolLiteral(Module, "binheritvelocity", false, bInheritVelocity) ||
			(strType == "epet_collision" && bInheritVelocity) ||
			!ReadPortableBoolLiteral(Module, "busepsyslocation", false, bUseSystemLocation) || bUseSystemLocation)
		{
			strOutError = "Portable authored particle Spawn/Death/Collision-event receiver semantics are unsupported.";
			return false;
		}
	}
	else if (strNormalizedClass == "particlemoduleorbit")
	{
		string_view strChainMode;

		// 판단 1-4. Orbit은 지원되는 누적 모드와 오프셋·회전 옵션만 처리한다.
		// spawn/update 중 어느 시점에 처리하는지까지 확인해 지원 밖 계산을 일부만 재생하지 않는다.
		if (!ReadPortableStringLiteral(Module, "chainmode", "eochainmode_add", strChainMode) ||
			(strChainMode != "eochainmode_add" && strChainMode != "eochainmode_link") ||
			std::ranges::any_of(
				Module.Literals,
				[](const EFFECT_SOURCE_LITERAL_DESC& Literal)
				{
					const string_view Path = Literal.strPropertyPath;

					if (!Path.starts_with("offsetoptions.") && !Path.starts_with("rotationoptions.") &&
						!Path.starts_with("rotationrateoptions."))
					{
						return false;
					}

					// Offset has a per-tick base reset and can sample over life.
					// Single-chain rate updates integrate into the particle phase below.
					// Rotation updates and multiple mutable chains remain rejected.
					if (Literal.eKind != EFFECT_SOURCE_LITERAL_KIND::BOOLEAN)
					{
						return true;
					}

					const string_view Option = Path.substr(Path.find('.') + 1u);

					if (Option == "bprocessduringspawn" || Option == "buseemittertime")
					{
						return false;
					}

					if (Option == "bprocessduringupdate")
					{
						return Literal.bBoolean && !Path.starts_with("offsetoptions.") &&
							   !Path.starts_with("rotationrateoptions.");
					}

					return true;
				}))
		{
			strOutError = "Portable authored particle Orbit chain/options are unsupported.";
			return false;
		}
	}
	else if (strNormalizedClass == "particlemoduletypedatadecal")
	{
		for (const EFFECT_SOURCE_LITERAL_DESC& Literal : Module.Literals)
		{
			const bool_t bNumber = Literal.eKind == EFFECT_SOURCE_LITERAL_KIND::NUMBER;
			const bool_t bBoolean = Literal.eKind == EFFECT_SOURCE_LITERAL_KIND::BOOLEAN;
			const bool_t bSupported =
				((Literal.strPropertyPath == "lodvalidity" || Literal.strPropertyPath == "nearplane" ||
				  Literal.strPropertyPath == "farplane") &&
				 bNumber) ||
				(Literal.strPropertyPath == "balwaysdecalupdate" && bBoolean) ||
				(Literal.strPropertyPath == "rotation.degrees.roll" && bNumber &&
				 Module.strClassName == "efparticlemoduletypedatadecal" &&
				 Element.Material.SourceMaterial.strRuntimeShaderProfileId.starts_with("effect.ue3.kouku-") &&
				 std::isfinite(Literal.fNumber) && std::abs(Literal.fNumber) <= 3600.0);

			if (!bSupported)
			{
				strOutError =
					"Portable authored decal TypeData has an unsupported literal: " + Literal.strPropertyPath + ".";
				return false;
			}
		}
	}
	else if (strNormalizedClass == "particlemodulevortex")
	{
		f64_t fPower = 1.0;

		if (Module.strClassName != "efparticlemodulevortex" || !ReadPortableNumberLiteral(Module, "power", 1.0, fPower))
		{
			strOutError = "Portable authored particle Vortex semantics are unsupported.";
			return false;
		}
	}

	if (strNormalizedClass == "particlemodulerequired")
	{
		string_view Mode;

		if (!ReadPortableStringLiteral(Module, "interpolationmethod", "", Mode))
		{
			return false;
		}

		if (Mode == "psuvim_random")
		{
			double Columns, Rows, Changes, Interval;
			bool_t ScaleUV;

			if (!ReadPortableNumberLiteral(Module, "subimages_horizontal", 1.0, Columns) ||
				!ReadPortableNumberLiteral(Module, "subimages_vertical", 1.0, Rows) ||
				!ReadPortableNumberLiteral(Module, "randomimagechanges", 0.0, Changes) ||
				!ReadPortableNumberLiteral(Module, "randomimagetime", 1.0, Interval) ||
				!ReadPortableBoolLiteral(Module, "bscaleuv", false, ScaleUV) || Columns < 1.0 || Rows < 1.0 ||
				Columns > 256.0 || Rows > 256.0 || std::floor(Columns) != Columns || std::floor(Rows) != Rows ||
				Changes < 0.0 || Changes > 65535.0 || std::floor(Changes) != Changes || Interval < 0.0 ||
				Interval > 1.0)
			{
				strOutError = "Source random SubUV layout or relative-age interval is invalid.";
				return false;
			}
		}
	}

	if (strNormalizedClass == "particlemodulesubuvselect")
	{
		for (const auto& Distribution : Module.Distributions)
		{
			if (Distribution.iComponentCount != 3u)
			{
				strOutError = "Source SubUVSelect requires a three-component tile selection.";
				return false;
			}
		}
	}

	if (strNormalizedClass == "particlemodulesubuvmovie")
	{
		double StartingFrame = 1.0;
		bool_t UseEmitterTime = false, UseRealTime = false;

		if (!ReadPortableNumberLiteral(Module, "startingframe", 1.0, StartingFrame) ||
			!ReadPortableBoolLiteral(Module, "buseemittertime", false, UseEmitterTime) ||
			!ReadPortableBoolLiteral(Module, "brealtime", false, UseRealTime) || UseRealTime || StartingFrame < 0.0 ||
			StartingFrame > 65536.0 || std::floor(StartingFrame) != StartingFrame)
		{
			strOutError = "Source SubUV Movie requires a valid starting frame and simulation time.";
			return false;
		}
	}

	if (strNormalizedClass == "particlemodulesizemultiplyvelocity")
	{
		bool_t Value = false;
		double Number = 0.0;

		for (const auto Path : {"multiplyx", "multiplyy", "multiplyz", "bspawnmodule", "bupdatemodule"})
		{
			if (!ReadPortableBoolLiteral(Module, Path, true, Value))
			{
				strOutError = "SizeMultiplyVelocity has an invalid axis or execution flag.";
				return false;
			}
		}

		for (const auto Path :
			 {"capminsize.x", "capminsize.y", "capminsize.z", "capmaxsize.x", "capmaxsize.y", "capmaxsize.z"})
		{
			if (!ReadPortableNumberLiteral(Module, Path, 0.0, Number))
			{
				strOutError = "SizeMultiplyVelocity has an invalid size cap.";
				return false;
			}
		}

		if (Module.Distributions.size() != 1u || Module.Distributions.front().iComponentCount != 3u)
		{
			strOutError = "SizeMultiplyVelocity requires one vector3 multiplier.";
			return false;
		}
	}

	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// bParticleCardinalityValid 조건이 꺼진 경우 그리고 bDecalCardinalityValid 조건이 꺼진 경우 false를 반환한다. 입력 Element와 Module, NormalizedClass를 ValidatePortableParticleModuleSemantics에 전달한다.
bool_t ValidatePortableAuthoredParticleRuntimeCarrier(const EFFECT_ELEMENT_DESC& Element, string& strOutError)
{
	const size_t iMeshBindingCount = static_cast<size_t>(std::count_if(
		Element.ResourceBindings.begin(),
		Element.ResourceBindings.end(),
		[](const EFFECT_RESOURCE_BINDING_DESC& Binding)
		{
			return Binding.strSlotId == EFFECT_MESH_SHAPE_SLOT_ID;
		}));
	const bool_t bMesh = Element.SourceRecipe.strRendererShape == "mesh";
	const bool_t bSprite = Element.SourceRecipe.strRendererShape == "sprite";
	const bool_t bDecal = Element.SourceRecipe.strRendererShape == "decal";
	const bool_t bRibbon = Element.eKind == EFFECT_ELEMENT_KIND::TRAIL &&
						   Element.SourceRecipe.strRendererShape == "ribbon" &&
						   Element.RuntimeCarrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1;
	const bool_t bFamilyValid = (Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && (bMesh || bSprite)) ||
								(Element.eKind == EFFECT_ELEMENT_KIND::DECAL && bDecal) || bRibbon;

	// 판단 1. Element.SourceRecipe.fEmitterDelaySeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지
	// 않는다.
	if (!bFamilyValid || Element.Renderer.eType != EFFECT_RENDERER_TYPE::END ||
		Element.Renderer.eSourceSpace != EFFECT_SOURCE_SPACE::END || !Element.SourceRecipe.bEnabled ||
		(bMesh ? iMeshBindingCount != 1u : iMeshBindingCount != 0u) ||
		!std::isfinite(Element.SourceRecipe.fEmitterDelaySeconds) || Element.SourceRecipe.fEmitterDelaySeconds < 0.f ||
		Element.SourceRecipe.fEmitterDelaySeconds > 300.f || Element.SourceRecipe.Modules.empty())
	{
		strOutError = "Portable authored emitter carrier identity, Family, or schedule is invalid.";
		return false;
	}

	unordered_set<string> ModuleIds;
	unordered_map<string, size_t> ModuleClassCounts;
	size_t iRequiredCount = 0u;
	size_t iMeshTypeDataCount = 0u;
	size_t iDecalTypeDataCount = 0u;

	for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
	{
		const string_view NormalizedClass = NormalizePortableParticleModuleClass(Module.strClassName);
		const bool_t bAdmittedDecalTypeData = bDecal && NormalizedClass == "particlemoduletypedatadecal";

		// Its static slot array is consumed by the existing CModel material
		// stage; on a sprite the same source module has no mesh consumer.
		// It contributes no simulation or distribution state.
		const bool_t bAdmittedMeshMaterial = (bSprite || (bMesh && !Element.Detail.Mesh.SourceMaterialSlots.empty())) &&
											 Module.strClassName == "particlemodulemeshmaterial";
		const bool_t bAdmittedRibbonTypeData = bRibbon && NormalizedClass == "particlemoduletypedataribbon";

		// 판단 2. ModuleIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 판단 2-1. 전용 데칼·메시·리본 TypeData 또는 허용 목록의 모듈 클래스인지 확인한다.
		// 모듈 ID도 고유해야 이벤트·분포 참조가 방출기 안에서 대상을 하나로 고를 수 있다.
		if ((!bAdmittedDecalTypeData && !bAdmittedMeshMaterial && !bAdmittedRibbonTypeData &&
			 std::ranges::find(PORTABLE_AUTHORED_PARTICLE_MODULE_CLASSES, NormalizedClass) ==
				 PORTABLE_AUTHORED_PARTICLE_MODULE_CLASSES.end()) ||
			Module.strStableId.empty() || !ModuleIds.insert(Module.strStableId).second ||
			(NormalizedClass == "particlemodulerequired" && Module.strClassName != "particlemodulerequired") ||
			(NormalizedClass == "particlemodulespawn" && Module.strClassName != "particlemodulespawn") ||
			(NormalizedClass == "particlemoduletypedatamesh" && Module.strClassName != "particlemoduletypedatamesh") ||
			(NormalizedClass == "particlemoduletypedatadecal" &&
			 Module.strClassName != "efparticlemoduletypedatadecal"))
		{
			strOutError =
				"Portable authored particle carrier has an unsupported or duplicate module: " + Module.strClassName +
				".";
			return false;
		}

		// 판단 3. ReadPortableBoolLiteral도 Module를 사용하므로 먼저 ValidatePortableParticleModuleSemantics의 결과를
		// 확인한다. 이 경우에는 false를 반환한다.
		if (!ValidatePortableParticleModuleSemantics(Element, Module, NormalizedClass, strOutError))
		{
			return false;
		}

		iRequiredCount += NormalizedClass == "particlemodulerequired" ? 1u : 0u;
		iMeshTypeDataCount += NormalizedClass == "particlemoduletypedatamesh" ? 1u : 0u;
		iDecalTypeDataCount += NormalizedClass == "particlemoduletypedatadecal" ? 1u : 0u;
		bool_t MissingSourceProvider = false;
		const bool_t IsLocationEmitter = NormalizedClass == "particlemodulelocationemitter" ||
										 NormalizedClass == "particlemodulelocationemitterdirect";

		if (IsLocationEmitter &&
			!ReadPortableBoolLiteral(Module, "runtime.sourceprovidermissing", false, MissingSourceProvider))
		{
			strOutError = "Missing source-provider marker must be boolean.";
			return false;
		}

		// Spawn과 Update는 benabled가 false인 LocationDirect를 실행 목록에서 제외한다.
		// 위치 기여도를 저장하는 칸은 하나이므로 활성 모듈의 상한은 여전히 하나다.
		bool_t bDirectEnabled = true;

		if (NormalizedClass == "particlemodulelocationdirect" &&
			!ReadPortableBoolLiteral(Module, "benabled", true, bDirectEnabled))
		{
			strOutError = "LocationDirect benabled must be boolean.";
			return false;
		}

		if (!MissingSourceProvider && bDirectEnabled)
		{
			++ModuleClassCounts[string(NormalizedClass)];
		}

		unordered_set<string> PropertyPaths;

		for (const EFFECT_SOURCE_LITERAL_DESC& Literal : Module.Literals)
		{
			if (!PropertyPaths.insert(Literal.strPropertyPath).second)
			{
				strOutError =
					"Portable authored particle carrier has a duplicate module property: " + Module.strClassName + "/" +
					Literal.strPropertyPath + ".";
				return false;
			}
		}

		if (NormalizedClass == "particlemodulelocalvectorfield")
		{
			const auto AssetLiteral = std::find_if(
				Module.Literals.begin(),
				Module.Literals.end(),
				[](const EFFECT_SOURCE_LITERAL_DESC& Literal)
				{
					return Literal.strPropertyPath == "vectorfield.assetid";
				});

			if (AssetLiteral == Module.Literals.end() || AssetLiteral->eKind != EFFECT_SOURCE_LITERAL_KIND::STRING ||
				!IsPortableVectorFieldAssetId(AssetLiteral->strString))
			{
				strOutError = "Portable authored particle local vector field asset is missing or unsafe.";
				return false;
			}
		}

		const string_view DistributionCapabilityClass =
			PortableParticleDistributionCapabilityClass(Module.strClassName, NormalizedClass);

		for (const EFFECT_DISTRIBUTION_DESC& Distribution : Module.Distributions)
		{
			const bool_t bWorldParameter =
				Distribution.eParameterBinding == EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE;

			if (bWorldParameter)
			{
				const bool_t bColor = (NormalizedClass == "particlemodulecoloroverlife" &&
									   Distribution.strPropertyPath == "coloroverlife") ||
									  (NormalizedClass == "particlemodulecolorscaleoverlife" &&
									   Distribution.strPropertyPath == "colorscaleoverlife");
				const bool_t bAlpha = (NormalizedClass == "particlemodulecoloroverlife" &&
									   Distribution.strPropertyPath == "alphaoverlife") ||
									  (NormalizedClass == "particlemodulecolorscaleoverlife" &&
									   Distribution.strPropertyPath == "alphascaleoverlife");

				if (!Element.SourceRecipe.bEnabled || Element.eKind != EFFECT_ELEMENT_KIND::PARTICLE ||
					(!bMesh && !bSprite) || (!bColor && !bAlpha) ||
					Distribution.iComponentCount != (bColor ? 3u : 1u) ||
					!CEffectDistribution::Validate(Distribution, strOutError))
				{
					if (strOutError.empty())
					{
						strOutError =
							"Portable WORLD particle parameters require a validated sprite/mesh color update binding.";
					}

					return false;
				}
			}

			const bool_t bNativeEvidence =
				!Distribution.strReferenceId.empty() || !Distribution.strOccurrenceId.empty() ||
				!Distribution.strPayloadStatus.empty() || !Distribution.strFidelity.empty() ||
				Distribution.ExecutionAdmission.bAllowed || !Distribution.ExecutionAdmission.Blockers.empty() ||
				(!bWorldParameter &&
				 (Distribution.eParameterBinding != EFFECT_DISTRIBUTION_PARAMETER_BINDING::NONE ||
				  !Distribution.strParameterName.empty() || Distribution.ParameterMapping.has_value()));
			const bool_t bIgnoredNullCdo =
				NormalizedClass == "particlemodulerequired" && Distribution.strPropertyPath == "spawnrate";

			if (bNativeEvidence ||
				!IsPortableAuthoredParticleDistributionProperty(
					DistributionCapabilityClass,
					Distribution.strPropertyPath) ||
				(bIgnoredNullCdo && !IsPortableNullCdoDistribution(Distribution)) ||
				!PropertyPaths.insert(Distribution.strPropertyPath).second)
			{
				strOutError = "Portable authored particle carrier has native evidence or a duplicate distribution: " +
							  Module.strClassName + "/" + Distribution.strPropertyPath + ".";
				return false;
			}
		}

		const size_t iExpectedDistributionCount = static_cast<size_t>(std::count_if(
			PORTABLE_AUTHORED_PARTICLE_DISTRIBUTION_PROPERTIES.begin(),
			PORTABLE_AUTHORED_PARTICLE_DISTRIBUTION_PROPERTIES.end(),
			[DistributionCapabilityClass](const auto& Capability)
			{
				return Capability.first == DistributionCapabilityClass;
			}));

		if (Module.Distributions.size() != iExpectedDistributionCount)
		{
			strOutError =
				"Portable authored particle carrier distribution capability is incomplete: " + Module.strClassName +
				".";
			return false;
		}
	}

	const auto CountClass = [&ModuleClassCounts](const string_view ClassName)
	{
		const auto Iterator = ModuleClassCounts.find(string(ClassName));

		return Iterator == ModuleClassCounts.end() ? 0u : Iterator->second;
	};

	if (CountClass("particlemoduleorbit") > 1u)
	{
		for (const auto& Module : Element.SourceRecipe.Modules)
		{
			// 판단 4. 이번 순회가 찾는 이름은 "particlemoduleorbit"다. Module.strClassName가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (Module.strClassName != "particlemoduleorbit")
			{
				continue;
			}

			for (const auto& Literal : Module.Literals)
			{
				if (Literal.strPropertyPath.ends_with(".bprocessduringupdate") && Literal.bBoolean)
				{
					strOutError = "Multiple source Orbit chains require spawn-owned phases.";
					return false;
				}
			}
		}
	}

	for (const auto& [ClassName, Count] : ModuleClassCounts)
	{
		/* UE3 can retain renderer-irrelevant modules in an emitter.  The
			   portable runtime keeps their source order, but Sprite drawing never
			   consumes MeshRotation state and Mesh drawing never consumes
			   OrientationAxisLock presentation.  TypeDataMesh remains the actual
			   renderer-Family discriminator. */
		const bool_t bMeshOnly = ClassName == "particlemoduletypedatamesh";
		const bool_t bDecalOnly = ClassName == "particlemoduletypedatadecal";
		const bool_t bSpriteOnly =
			((ClassName == "particlemodulesubuv" || ClassName == "particlemodulesubuvmovie" ||
			  ClassName == "particlemodulesubuvselect") &&
			 !(bMesh && (Has_ArtistMaterialContract(Element) || Has_WarlordNativeMaterialContract(Element) ||
						 Has_LanceMasterVAMaterialContract(Element))));
		const auto Maximum = std::ranges::find_if(
			PORTABLE_AUTHORED_PARTICLE_MODULE_MAX_COUNTS,
			[&ClassName](const auto& Capability)
			{
				return Capability.first == ClassName;
			});
		const size_t iMaximum = Maximum == PORTABLE_AUTHORED_PARTICLE_MODULE_MAX_COUNTS.end() ? 1u : Maximum->second;

		if ((bMeshOnly && !bMesh) || (bDecalOnly && !bDecal) || (bSpriteOnly && !bSprite) || Count > iMaximum)
		{
			strOutError =
				"Portable authored particle carrier module Family/cardinality is unsupported: " + ClassName + ".";
			return false;
		}
	}

	if (CountClass("particlemodulesubuvselect") != 0u)
	{
		const auto Required = std::ranges::find_if(
			Element.SourceRecipe.Modules,
			[](const auto& Module)
			{
				return Module.strClassName == "particlemodulerequired";
			});
		double Columns = 1., Rows = 1.;

		if (Required == Element.SourceRecipe.Modules.end() ||
			!ReadPortableNumberLiteral(*Required, "subimages_horizontal", 1., Columns) ||
			!ReadPortableNumberLiteral(*Required, "subimages_vertical", 1., Rows) || Columns < 1. || Rows < 1. ||
			Columns > 256. || Rows > 256. || std::floor(Columns) != Columns || std::floor(Rows) != Rows)
		{
			strOutError = "Source SubUVSelect requires positive integer atlas dimensions.";
			return false;
		}
	}

	const bool_t bParticleCardinalityValid =
		(Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE || bRibbon) && iRequiredCount == 1u &&
		CountClass("particlemodulelifetime") != 0u && CountClass("particlemodulespawn") == 1u &&
		(bMesh ? iMeshTypeDataCount == 1u : iMeshTypeDataCount == 0u) && iDecalTypeDataCount == 0u &&
		(!bRibbon || CountClass("particlemoduletypedataribbon") == 1u);
	const bool_t bDecalCardinalityValid =
		bDecal && iRequiredCount == 1u && CountClass("particlemodulelifetime") <= 1u &&
		CountClass("particlemodulespawn") <= 1u && iMeshTypeDataCount == 0u && iDecalTypeDataCount == 1u;

	if (!bParticleCardinalityValid && !bDecalCardinalityValid)
	{
		strOutError = "Portable authored emitter carrier Required/Lifetime/Spawn/TypeData cardinality is invalid.";
		return false;
	}

	const size_t iLocalVectorFieldCount = CountClass("particlemodulelocalvectorfield");

	if ((CountClass("particlemodulevectorfieldrotationrate") != 0u ||
		 CountClass("particlemodulevectorfieldscale") != 0u ||
		 CountClass("particlemodulevectorfieldscaleoverlife") != 0u) &&
		iLocalVectorFieldCount != 1u)
	{
		strOutError = "Portable authored particle vector field companion has no unique local field.";
		return false;
	}

	strOutError.clear();

	return true;
}

// 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// iMaximumQueuedEvents 값이 MAX_PORTABLE_SOURCE_EVENTS_PER_STEP 초과인 경우 false를 반환한다. ReadPortableBoolLiteral에 Module, "benabled", true를 인자로 전달한다.
bool_t ValidatePortableAuthoredParticleEventRoutes(const EFFECT_DOCUMENT_DESC& Document, string& strOutError)
{
	unordered_map<string, vector<string>> Generators;
	unordered_map<string, vector<string>> Receivers;
	uint64_t iMaximumQueuedEvents = 0u;
	const auto RouteKey = [](const string_view strType, const string_view strName)
	{
		string Result(strType);
		Result.push_back('\0');
		Result.append(strName);
		return Result;
	};

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		// 판단 1-1. 보이고 저작 재생 대상인 일반 입자/데칼만 이벤트 경로를 분석한다.
		// 소스 렌더러·공간이나 레시피 형태가 이 경로의 것이 아니면 다른 요소로 계속한다.
		if (!Element.bVisible || !Is_EffectElementAuthoringExecutionTarget(Element) ||
			(Element.eKind != EFFECT_ELEMENT_KIND::PARTICLE && Element.eKind != EFFECT_ELEMENT_KIND::DECAL) ||
			Element.Renderer.eType != EFFECT_RENDERER_TYPE::END ||
			Element.Renderer.eSourceSpace != EFFECT_SOURCE_SPACE::END || !Element.SourceRecipe.bEnabled ||
			((Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE && Element.SourceRecipe.strRendererShape != "mesh" &&
			  Element.SourceRecipe.strRendererShape != "sprite") ||
			 (Element.eKind == EFFECT_ELEMENT_KIND::DECAL && Element.SourceRecipe.strRendererShape != "decal")))
		{
			continue;
		}

		uint32_t iGeneratorCount = 0u;

		for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
		{
			bool_t bEnabled = true;

			// 판단 1. NormalizePortableParticleModuleClass도 Module를 사용하므로 먼저 ReadPortableBoolLiteral의 결과를 확인한다. 이
			// 경우에는 false를 반환한다.
			if (!ReadPortableBoolLiteral(Module, "benabled", true, bEnabled))
			{
				strOutError = "Portable authored particle event module enabled state is invalid.";
				return false;
			}

			if (!bEnabled)
			{
				continue;
			}

			const string_view strClass = NormalizePortableParticleModuleClass(Module.strClassName);

			if (strClass == "particlemoduleeventgenerator")
			{
				string_view strType;
				string_view strName;

				if (!ReadPortableStringLiteral(Module, "events[0].type", "", strType) ||
					(strType != "epet_spawn" && strType != "epet_death" && strType != "epet_collision") ||
					!ReadPortableStringLiteral(Module, "events[0].customname", "", strName) || strName.empty())
				{
					strOutError = "Portable authored particle event generator route identity is invalid.";
					return false;
				}

				Generators[RouteKey(strType, strName)].push_back(Element.strElementId);
				++iGeneratorCount;
			}
			else if (strClass == "particlemoduleeventreceiverspawn")
			{
				string_view strType;
				string_view strName;

				if (!ReadPortableStringLiteral(Module, "eventgeneratortype", "", strType) ||
					(strType != "epet_spawn" && strType != "epet_death" && strType != "epet_collision") ||
					!ReadPortableStringLiteral(Module, "eventname", "", strName) || strName.empty())
				{
					strOutError = "Portable authored particle event receiver route identity is invalid.";
					return false;
				}

				Receivers[RouteKey(strType, strName)].push_back(Element.strElementId);
			}
		}

		iMaximumQueuedEvents += SourceScaledParticleCeiling(Element) * static_cast<uint64_t>(iGeneratorCount);
	}

	if (iMaximumQueuedEvents > MAX_PORTABLE_SOURCE_EVENTS_PER_STEP)
	{
		strOutError = "Portable authored particle event queue has an unbounded per-step upper limit.";
		return false;
	}

	// An original Cascade generator may have no local listener. Its bounded event
	// is inert here; only connected routes participate in cycle validation.
	unordered_map<string, vector<string>> Adjacency;

	for (const auto& [strRoute, SourceElements] : Generators)
	{
		const auto Receiver = Receivers.find(strRoute);

		// 판단 2. Receivers의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (Receiver == Receivers.end())
		{
			continue;
		}

		const vector<string>& TargetElements = Receiver->second;

		for (const string& strSourceElement : SourceElements)
		{
			auto& Targets = Adjacency[strSourceElement];
			Targets.insert(Targets.end(), TargetElements.begin(), TargetElements.end());
		}
	}

	unordered_map<string, uint8_t> VisitStates;
	const auto Visit = [&](const auto& Self, const string& strElementId) -> bool_t
	{
		uint8_t& iState = VisitStates[strElementId];

		if (1u == iState)
		{
			strOutError = "Portable authored particle event route cycle is not allowed.";
			return false;
		}

		if (2u == iState)
		{
			return true;
		}

		iState = 1u;

		const auto Iterator = Adjacency.find(strElementId);

		if (Iterator != Adjacency.end())
		{
			for (const string& strTarget : Iterator->second)
			{
				if (!Self(Self, strTarget))
				{
					return false;
				}
			}
		}

		iState = 2u;
		return true;
	};

	for (const auto& [strElementId, Targets] : Adjacency)
	{
		(void)Targets;

		if (!Visit(Visit, strElementId))
		{
			return false;
		}
	}

	strOutError.clear();

	return true;
}

// 대표 호출 위치 · CEffectDocumentCodec::Apply_PortableAuthoredDecalRuntimeCarrier
// ValidatePortableAuthoredParticleRuntimeCarrier( Staged, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. 입력 strOutError와 Staged를 ValidatePortableAuthoredParticleRuntimeCarrier에 전달한다.
bool_t ApplyPortableAuthoredEmitterRuntimeCarrier(
	const Client::EFFECT_ELEMENT_DESC& SourceElement,
	Client::EFFECT_ELEMENT_DESC& InOutElement,
	const Client::EFFECT_ELEMENT_KIND eExpectedKind,
	const string_view strExpectedShape,
	string& strOutError)
{
	if (SourceElement.eKind != eExpectedKind || InOutElement.eKind != eExpectedKind ||
		!SourceElement.SourceRecipe.bEnabled || SourceElement.SourceRecipe.strRendererShape != strExpectedShape)
	{
		strOutError = "Portable authored emitter carrier source/target Family does not match.";
		return false;
	}

	/* Legacy v13 sourceRecipe is the portable, already-interpreted runtime
		   carrier. Constructing a fresh descriptor guarantees that native-v14
		   contract hashes, compiler evidence, authority receipts, geometry
		   admission, and local-reference closure cannot cross this seam. */
	EFFECT_CASCADE_RECIPE_DESC Portable;
	Portable.bEnabled = true;
	Portable.strRendererShape = SourceElement.SourceRecipe.strRendererShape;
	/* Generic occurrence import samples/bakes its starting state before this
		   helper and therefore needs a flattened zero delay. Saved Element reuse
		   restores the source delay explicitly after this carrier is admitted. */
	Portable.fEmitterDelaySeconds = 0.f;
	Portable.fEmitterDurationSeconds = SourceElement.SourceRecipe.fEmitterDurationSeconds;
	Portable.iEmitterLoopCount = SourceElement.SourceRecipe.iEmitterLoopCount;
	Portable.Bursts = SourceElement.SourceRecipe.Bursts;
	Portable.Modules = SourceElement.SourceRecipe.Modules;

	for (EFFECT_SOURCE_MODULE_DESC& Module : Portable.Modules)
	{
		const string_view NormalizedClass = NormalizePortableParticleModuleClass(Module.strClassName);
		const bool_t bAdmittedDecalTypeData = eExpectedKind == EFFECT_ELEMENT_KIND::DECAL &&
											  strExpectedShape == "decal" &&
											  NormalizedClass == "particlemoduletypedatadecal";
		const bool_t bAdmittedMeshMaterial =
			eExpectedKind == EFFECT_ELEMENT_KIND::PARTICLE &&
			(strExpectedShape == "sprite" ||
			 (strExpectedShape == "mesh" && !SourceElement.Detail.Mesh.SourceMaterialSlots.empty())) &&
			Module.strClassName == "particlemodulemeshmaterial";

		if ((!bAdmittedDecalTypeData && !bAdmittedMeshMaterial &&
			 std::ranges::find(PORTABLE_AUTHORED_PARTICLE_MODULE_CLASSES, NormalizedClass) ==
				 PORTABLE_AUTHORED_PARTICLE_MODULE_CLASSES.end()) ||
			(NormalizedClass == "particlemodulespawn" && Module.strClassName != "particlemodulespawn"))
		{
			strOutError =
				"Portable authored emitter carrier has an unsupported module class: " + Module.strClassName + ".";
			return false;
		}

		for (EFFECT_DISTRIBUTION_DESC& Distribution : Module.Distributions)
		{
			if (Distribution.eParameterBinding != EFFECT_DISTRIBUTION_PARAMETER_BINDING::NONE ||
				!Distribution.strParameterName.empty())
			{
				strOutError = "Portable authored emitter carrier cannot erase an ActionCue parameter binding: " +
							  Module.strClassName + "/" + Distribution.strPropertyPath + ".";
				return false;
			}

			Distribution.strReferenceId.clear();
			Distribution.strOccurrenceId.clear();
			Distribution.strPayloadStatus.clear();
			Distribution.strFidelity.clear();
			Distribution.ExecutionAdmission = {};
			Distribution.strParameterName.clear();
			Distribution.eParameterBinding = EFFECT_DISTRIBUTION_PARAMETER_BINDING::NONE;
		}
	}

	EFFECT_ELEMENT_DESC Staged = InOutElement;
	Staged.SourceRecipe = std::move(Portable);

	// 판단 1. HasPortableAuthoredAutonomousEmission도 Staged를 사용하므로 먼저
	// ValidatePortableAuthoredParticleRuntimeCarrier의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ValidatePortableAuthoredParticleRuntimeCarrier(Staged, strOutError))
	{
		return false;
	}

	if (!HasPortableAuthoredAutonomousEmission(Staged))
	{
		/* SpawnPerUnit and source events are multi-occurrence/history
			   contracts.  A single copied Element must own a positive burst or a
			   concretely evaluable positive Rate; otherwise a valid document can
			   stage successfully while emitting no drawable at a static preview
			   root. */
		strOutError =
			"Portable authored emitter carrier has no autonomous positive Burst or Rate; SpawnPerUnit/event/history-only emitters require the complete Effect.";
		return false;
	}

	InOutElement.SourceRecipe = std::move(Staged.SourceRecipe);
	strOutError.clear();

	return true;
}

// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
// ReferencedHistoryIds.size() 값이 HistoriesById.size()와 다른 경우 false를 반환한다. cls가 "particlemodulebeamtarget"인 분기에서는 absolute에 false를 기록한다.
bool_t Validate_AuthoredRuntimeExtensions(const Client::EFFECT_DOCUMENT_DESC& Document, string& strOutError)
{
	const bool_t bRuntimeExtensionDocument =
		Document.iLoadedFormatVersion == EFFECT_AUTHORED_RUNTIME_EXTENSION_FORMAT_VERSION;

	if (!bRuntimeExtensionDocument)
	{
		// 판단 1-1. 런타임 확장·요소 carrier는 저작 v15에서 정의된다.
		// 다른 문서 버전에 이 데이터가 한 군데라도 있으면 이전 reader가 일부만 소비하는 일을 막기 위해 거절한다.
		if (Document.RuntimeExtensions.iFormatVersion != EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION ||
			!Document.RuntimeExtensions.Is_Empty() ||
			std::any_of(
				Document.Elements.begin(),
				Document.Elements.end(),
				[](const EFFECT_ELEMENT_DESC& Element)
				{
					return Element.RuntimeCarrier.iFormatVersion != EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION ||
						   !Element.RuntimeCarrier.Is_Empty();
				}))
		{
			strOutError = "Only authored-v15 Effect documents may carry runtimeExtensions/runtimeCarrier data.";
			return false;
		}

		return true;
	}

	if (Document.RuntimeExtensions.iFormatVersion != EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION ||
		Document.RuntimeExtensions.BakedEdgeHistories.size() > MAX_AUTHORED_RUNTIME_EDGE_HISTORIES)
	{
		strOutError = "Authored runtimeExtensions version/size is invalid.";
		return false;
	}

	unordered_map<string, const EFFECT_AUTHORED_RUNTIME_EDGE_HISTORY_DESC*> HistoriesById;
	string strPreviousHistoryId;
	size_t iTotalSampleCount = 0u;

	for (const EFFECT_AUTHORED_RUNTIME_EDGE_HISTORY_DESC& History : Document.RuntimeExtensions.BakedEdgeHistories)
	{
		// 판단 1. History.fSourceEndTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		// 판단 1-2. 구운 이력은 고유한 정렬 ID와 지정 좌표계로 찾는다.
		// 원본 길이·재생 한계·표본 개수가 상한 안이고 같은 키가 아직 없을 때만 조회 표에 넣는다.
		if (!Is_StableId(History.strHistoryId) ||
			(!strPreviousHistoryId.empty() && History.strHistoryId <= strPreviousHistoryId) ||
			History.eCoordinateBasis != EFFECT_AUTHORED_RUNTIME_COORDINATE_BASIS::UE3_CM_X_Z_NEG_Y_TO_RUNTIME_METERS ||
			!std::isfinite(History.fSourceEndTimeSeconds) || History.fSourceEndTimeSeconds <= 0.f ||
			History.fSourceEndTimeSeconds > MAX_AUTHORED_RUNTIME_EDGE_TIME_SECONDS ||
			!std::isfinite(History.fPlaybackClampSeconds) || History.fPlaybackClampSeconds <= 0.f ||
			History.fPlaybackClampSeconds > History.fSourceEndTimeSeconds || History.Samples.size() < 2u ||
			History.Samples.size() > MAX_AUTHORED_RUNTIME_EDGE_SAMPLES_PER_HISTORY ||
			!HistoriesById.emplace(History.strHistoryId, &History).second)
		{
			strOutError = "Authored baked-edge history identity/timing is invalid.";
			return false;
		}

		strPreviousHistoryId = History.strHistoryId;
		iTotalSampleCount += History.Samples.size();

		if (iTotalSampleCount > MAX_AUTHORED_RUNTIME_EDGE_SAMPLES_TOTAL)
		{
			strOutError = "Authored baked-edge history sample budget is exceeded.";
			return false;
		}

		f32_t fPreviousTime = -1.f;

		for (const EFFECT_AUTHORED_RUNTIME_EDGE_SAMPLE_DESC& Sample : History.Samples)
		{
			const auto CoordinatesBounded = [](const float3_t& Coordinates)
			{
				return Is_Finite(Coordinates) &&
					   std::abs(Coordinates.x) <= MAX_AUTHORED_RUNTIME_EDGE_COORDINATE_UE3_CM &&
					   std::abs(Coordinates.y) <= MAX_AUTHORED_RUNTIME_EDGE_COORDINATE_UE3_CM &&
					   std::abs(Coordinates.z) <= MAX_AUTHORED_RUNTIME_EDGE_COORDINATE_UE3_CM;
			};

			if (!std::isfinite(Sample.fRelativeTimeSeconds) || Sample.fRelativeTimeSeconds <= fPreviousTime ||
				Sample.fRelativeTimeSeconds < 0.f ||
				Sample.fRelativeTimeSeconds > History.fSourceEndTimeSeconds + 5.0e-5f ||
				!CoordinatesBounded(Sample.vFirstEdgeUE3Cm) || !CoordinatesBounded(Sample.vControlPointUE3Cm) ||
				!CoordinatesBounded(Sample.vSecondEdgeUE3Cm))
			{
				strOutError = "Authored baked-edge sample is invalid.";
				return false;
			}

			fPreviousTime = Sample.fRelativeTimeSeconds;
		}

		if (std::abs(History.Samples.front().fRelativeTimeSeconds) > 1.0e-6f ||
			std::abs(History.Samples.back().fRelativeTimeSeconds - History.fSourceEndTimeSeconds) > 5.0e-5f)
		{
			strOutError = "Authored baked-edge history does not close at its declared source interval.";
			return false;
		}
	}

	unordered_set<string> ReferencedHistoryIds;

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		const EFFECT_AUTHORED_RUNTIME_CARRIER_DESC& Carrier = Element.RuntimeCarrier;

		if (Carrier.Is_Empty())
		{
			continue;
		}

		if (Carrier.iFormatVersion != EFFECT_AUTHORED_RUNTIME_EXTENSION_PAYLOAD_VERSION ||
			Carrier.eKind >= EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::END ||
			Carrier.eAdmission != EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION::BOUNDED || !Element.bVisible ||
			(!Is_EffectAuthoringExecutionTarget(Element.Material.Execution) &&
			 !Is_EffectPresentationExecutionTarget(Element)))
		{
			strOutError = "Authored runtimeCarrier target is not a visible bounded drawable.";
			return false;
		}

		switch (Carrier.eKind)
		{
		case EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1:
		case EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1:
		{
			// 판단 1-3. Cascade carrier의 실제 대상은 Trail이어야 하며 이력·edge lane과 원본 TypeData 모듈의 식별이 가능해야 한다.
			// beam/ribbon 종류와 원본 렌더 형태가 어긋나면 거절한다.
			if (Element.eKind != EFFECT_ELEMENT_KIND::TRAIL || !Carrier.strHistoryId.empty() ||
				Carrier.eEdgeLane != EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE::END ||
				Carrier.strTypeDataModuleStableId.empty() || Carrier.strTypeDataModuleStableId.size() > 256u ||
				!Has_VisibleCharacter(Carrier.strTypeDataModuleStableId) || !Element.SourceRecipe.bEnabled ||
				Element.SourceRecipe.strRendererShape !=
					(Carrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1 ? "beam" : "ribbon"))
			{
				strOutError = "Authored Cascade runtimeCarrier target/shape is invalid.";
				return false;
			}

			size_t iTypeDataMatchCount = 0u;

			for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
			{
				// 판단 2. 이번 순회의 ID 기준은 Carrier이다. Module.strStableId 값이 다르면 이 항목을 건너뛴다.
				if (Module.strStableId != Carrier.strTypeDataModuleStableId)
				{
					continue;
				}

				++iTypeDataMatchCount;

				if (Carrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1)
				{
					double sheets;

					// 판단 3. Normalize_SourceModuleClass도 Module를 사용하므로 먼저 ReadPortableNumberLiteral의 결과를 확인한다. 이 경우에는
					// false를 반환한다.
					if (!ReadPortableNumberLiteral(Module, "sheetspertrail", 1, sheets) || sheets < 1 || sheets > 8 ||
						std::floor(sheets) != sheets)
					{
						strOutError = "Cascade Ribbon requires an integer source sheet count in [1,8].";
						return false;
					}
				}

				if (Normalize_SourceModuleClass(Module.strClassName) !=
					(Carrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1
						 ? "particlemoduletypedatabeam2"
						 : "particlemoduletypedataribbon"))
				{
					strOutError = "Authored Cascade runtimeCarrier joins a non-Ribbon TypeData module.";
					return false;
				}
			}

			if (Carrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1)
			{
				size_t targets = 0u;

				for (const auto& module : Element.SourceRecipe.Modules)
				{
					const auto cls = Normalize_SourceModuleClass(module.strClassName);

					if (cls == "particlemodulebeamtarget")
					{
						++targets;

						const auto target = std::ranges::find_if(
							module.Distributions,
							[](const auto& d)
							{
								return d.strPropertyPath == "target" && d.iComponentCount == 3u;
							});

						// 판단 4. module.Distributions의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
						if (target == module.Distributions.end())
						{
							strOutError = "Target Beam2 requires the original target distribution.";
							return false;
						}

						bool_t absolute = false;
						string_view method;

						if (!ReadPortableBoolLiteral(module, "btargetabsolute", false, absolute) || absolute ||
							!ReadPortableStringLiteral(module, "targetmethod", "peb2stm_default", method) ||
							method != "peb2stm_default")
						{
							strOutError = "Target Beam2 requires emitter-local distribution targets.";
							return false;
						}
					}
					else if (cls == "particlemoduletypedatabeam2")
					{
						double count, sheets, points, speed, textureTile;
						string_view method;

						if (!ReadPortableStringLiteral(module, "beammethod", "", method) || method != "peb2m_target" ||
							!ReadPortableNumberLiteral(module, "maxbeamcount", 1, count) || count != 1 ||
							!ReadPortableNumberLiteral(module, "sheets", 1, sheets) || sheets != 1 ||
							!ReadPortableNumberLiteral(module, "interpolationpoints", 0, points) || points != 0 ||
							!ReadPortableNumberLiteral(module, "speed", 0, speed) || speed < 0 ||
							!ReadPortableNumberLiteral(module, "texturetile", 1, textureTile) || textureTile != 1)
						{
							strOutError = "Target Beam2 source count/sheets/interpolation/speed is unsupported.";
							return false;
						}
					}
					else if (
						cls == "particlemodulebeamnoise" || cls == "particlemodulebeamsource" ||
						cls == "particlemodulebeammodifier")
					{
						strOutError = "Target Beam2 source/noise/modifier needs its own source consumer.";
						return false;
					}
				}

				if (targets != 1u)
				{
					strOutError = "Target Beam2 requires one unambiguous target module.";
					return false;
				}
			}

			if (1u != iTypeDataMatchCount)
			{
				strOutError = "Authored Cascade runtimeCarrier TypeData stable join is missing or ambiguous.";
				return false;
			}

			break;
		}
		case EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::ANIMATION_TRAIL_BAKED_EDGE_V1:
			// 판단 5. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
			if (Element.eKind != EFFECT_ELEMENT_KIND::TRAIL || !Carrier.strTypeDataModuleStableId.empty() ||
				Carrier.eEdgeLane != EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE::END ||
				!Is_StableId(Carrier.strHistoryId) || !HistoriesById.contains(Carrier.strHistoryId))
			{
				strOutError = "Authored Animation Trail runtimeCarrier history join is invalid.";
				return false;
			}
			ReferencedHistoryIds.insert(Carrier.strHistoryId);
			break;
		case EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::LIGHT_BAKED_EDGE_ATTACHMENT_V1:
			if (Element.eKind != EFFECT_ELEMENT_KIND::LIGHT || !Carrier.strTypeDataModuleStableId.empty() ||
				Carrier.eEdgeLane != EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE::FIRST_EDGE ||
				!Is_StableId(Carrier.strHistoryId) || !HistoriesById.contains(Carrier.strHistoryId) ||
				!Element.Detail.Light.bEnabled)
			{
				strOutError = "Authored Light runtimeCarrier history/lane target is invalid.";
				return false;
			}
			ReferencedHistoryIds.insert(Carrier.strHistoryId);
			break;
		default:
			strOutError = "Authored runtimeCarrier kind is invalid.";
			return false;
		}
	}

	if (ReferencedHistoryIds.size() != HistoriesById.size())
	{
		strOutError = "Authored runtimeExtensions contain an unreferenced baked-edge history.";
		return false;
	}

	return true;
}

NS_END

NS_BEGIN(Client)

// 대표 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Refresh_DetailDraftAdmission
// SourceElement, InOutElement, EFFECT_ELEMENT_KIND::PARTICLE를 ApplyPortableAuthoredEmitterRuntimeCarrier에 넘긴다.  InOutElement.ResourceBindings의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
bool_t CEffectDocumentCodec::Apply_PortableAuthoredParticleRuntimeCarrier(
	const EFFECT_ELEMENT_DESC& SourceElement, EFFECT_ELEMENT_DESC& InOutElement, string& strOutError)
{
	const bool_t bTargetMeshParticle = std::any_of(
		InOutElement.ResourceBindings.begin(),
		InOutElement.ResourceBindings.end(),
		[](const EFFECT_RESOURCE_BINDING_DESC& Binding)
		{
			return Binding.strSlotId == EFFECT_MESH_SHAPE_SLOT_ID;
		});

	return ApplyPortableAuthoredEmitterRuntimeCarrier(
		SourceElement,
		InOutElement,
		EFFECT_ELEMENT_KIND::PARTICLE,
		bTargetMeshParticle ? "mesh" : "sprite",
		strOutError);
}

// 호출 위치 · Loading_EffectDocumentCodec_AuthoredElements.cpp의 CEffectDocumentCodec::Build_PortableAuthoredElementStartingCopy
// ApplyPortableAuthoredEmitterRuntimeCarrier에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CEffectDocumentCodec::Apply_PortableAuthoredDecalRuntimeCarrier(
	const EFFECT_ELEMENT_DESC& SourceElement, EFFECT_ELEMENT_DESC& InOutElement, string& strOutError)
{
	return ApplyPortableAuthoredEmitterRuntimeCarrier(
		SourceElement,
		InOutElement,
		EFFECT_ELEMENT_KIND::DECAL,
		"decal",
		strOutError);
}

NS_END
