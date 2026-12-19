#include "Effect_Playback_Internal.h"

// 재생 인스턴스에 속한 난수 상태와 분포를 사용해 반복 재생에도 같은 값을 얻는다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

static bool Is_SeedLiteral(const EFFECT_SOURCE_LITERAL_DESC& Literal)
{
	return Literal.strPropertyPath == "randomseedinfo.hex" && Literal.eKind == EFFECT_SOURCE_LITERAL_KIND::STRING;
}

static int32_t Read_HexDigit(char Value)
{
	if (Value >= '0' && Value <= '9')
	{
		return Value - '0';
	}

	if (Value >= 'a' && Value <= 'f')
	{
		return 10 + Value - 'a';
	}

	if (Value >= 'A' && Value <= 'F')
	{
		return 10 + Value - 'A';
	}

	return -1;
}

// IndexedSeeds 항목을 first 값의 오름차순으로 정렬한다.
void CEffectPlayback::Initialize_ModuleRandomStates(const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State)
{
	State.ModuleRandomStates.clear();

	// 판단 1. IndexedSeeds에 넣을 값은 Element.SourceRecipe.Modules의 각 항목에서 가져온다.
	for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
	{
		if (!Module.strClassName.ends_with("_seeded"))
		{
			continue;
		}

		std::vector<pair<uint32_t, int32_t>> IndexedSeeds;

		// 판단 1-1. IndexedSeeds에 넣을 값은 Module.Literals의 각 항목에서 가져온다.
		for (const EFFECT_SOURCE_LITERAL_DESC& Literal : Module.Literals)
		{
			constexpr string_view CanonicalPrefix = "randomseedinfo.randomseeds[";
			constexpr string_view SourceStructPrefix = "randomseedinfo.properties.randomseeds[";
			const string_view PropertyPath = Literal.strPropertyPath;
			const string_view Prefix = PropertyPath.starts_with(CanonicalPrefix)      ? CanonicalPrefix
									   : PropertyPath.starts_with(SourceStructPrefix) ? SourceStructPrefix
																					  : string_view{};

			if (EFFECT_SOURCE_LITERAL_KIND::NUMBER != Literal.eKind || Prefix.empty())
			{
				continue;
			}

			const size_t iClose = PropertyPath.find(']', Prefix.size());

			if (string::npos == iClose)
			{
				continue;
			}

			try
			{
				IndexedSeeds.emplace_back(
					static_cast<uint32_t>(
						std::stoul(string(PropertyPath.substr(Prefix.size(), iClose - Prefix.size())))),
					static_cast<int32_t>(Literal.fNumber));
			}
			catch (...)
			{
				continue;
			}
		}

		if (IndexedSeeds.empty())
		{
			const auto HexLiteral = ranges::find_if(Module.Literals, Is_SeedLiteral);

			if (HexLiteral != Module.Literals.end() && HexLiteral->strString.size() == 64u)
			{
				array<uint8_t, 32u> Bytes{};

				bool_t bValidHex = true;

				for (size_t i = 0u; i < Bytes.size(); ++i)
				{
					const int32_t High = Read_HexDigit(HexLiteral->strString[i * 2u]);
					const int32_t Low = Read_HexDigit(HexLiteral->strString[i * 2u + 1u]);

					if (High < 0 || Low < 0)
					{
						bValidHex = false;
						break;
					}

					Bytes[i] = static_cast<uint8_t>((High << 4) | Low);
				}

				if (bValidHex)
				{
					const uint32_t Seed =
						static_cast<uint32_t>(Bytes[28u]) | (static_cast<uint32_t>(Bytes[29u]) << 8u) |
						(static_cast<uint32_t>(Bytes[30u]) << 16u) | (static_cast<uint32_t>(Bytes[31u]) << 24u);

					IndexedSeeds.emplace_back(0u, static_cast<int32_t>(Seed));
				}
			}
		}

		if (IndexedSeeds.empty())
		{
			continue;
		}

		ranges::sort(IndexedSeeds, {}, &pair<uint32_t, int32_t>::first);
		size_t iSelected = 0u;

		if (SourceBool(Module, "randomseedinfo.brandomlyselectseedarray", false))
		{
			iSelected = static_cast<size_t>(
				std::floor(UE_RandomFraction(State.iRandomState) * static_cast<f32_t>(IndexedSeeds.size())));
			iSelected = (std::min)(iSelected, IndexedSeeds.size() - 1u);
		}

		MODULE_RANDOM_STATE Random;
		Random.iInitialSeed = static_cast<uint32_t>(IndexedSeeds[iSelected].second);
		Random.iCurrentSeed = Random.iInitialSeed;
		Random.bResetOnEmitterLoop = SourceBool(Module, "randomseedinfo.bresetseedonemitterlooping", true);
		State.ModuleRandomStates.emplace(Module.strStableId, Random);
	}
}

// 루프가 다시 시작할 때 등록된 모듈별 난수 상태를 해당 모듈의 반복 정책에 맞게 재설정한다.
void CEffectPlayback::Reset_LoopingModuleRandomStates(ELEMENT_STATE& State)
{
	for (auto& [StableId, Random] : State.ModuleRandomStates)
	{
		UNREFERENCED_PARAMETER(StableId);

		if (Random.bResetOnEmitterLoop)
		{
			Random.iCurrentSeed = Random.iInitialSeed;
		}
	}
}

// Iterator 값이 State.ModuleRandomStates.end()와 같은 경우 UE_RandomFraction(State.iRandomState)를 반환한다. 그 밖에는 UE_RandomFraction(Iterator->second.iCurrentSeed)를 반환한다.
f32_t CEffectPlayback::Next_ModuleRandom(ELEMENT_STATE& State, const EFFECT_SOURCE_MODULE_DESC& Module)
{
	if (State.ModuleRandomStates.empty())
	{
		return UE_RandomFraction(State.iRandomState);
	}

	const auto Iterator = State.ModuleRandomStates.find(Module.strStableId);

	return Iterator == State.ModuleRandomStates.end() ? UE_RandomFraction(State.iRandomState)
													  : UE_RandomFraction(Iterator->second.iCurrentSeed);
}

// 모듈의 PropertyPath로 원본 분포를 찾아 시간과 대체값을 분포 포인터 기반 실수 평가 함수에 넘긴다.
f32_t CEffectPlayback::Evaluate_ModuleFloat(
	ELEMENT_STATE& State,
	const EFFECT_SOURCE_MODULE_DESC& Module,
	const string_view PropertyPath,
	const f32_t fTime,
	const f32_t fFallback)
{
	return Evaluate_ModuleFloat(State, Module, Find_SourceDistribution(&Module, PropertyPath), fTime, fFallback);
}

// 원본 분포가 없으면 fFallback을 반환한다. 있으면 모듈 상태의 난수·시간으로 평가해 첫 성분을 사용한다.
f32_t CEffectPlayback::Evaluate_ModuleFloat(
	ELEMENT_STATE& State,
	const EFFECT_SOURCE_MODULE_DESC& Module,
	const EFFECT_DISTRIBUTION_DESC* pDistribution,
	const f32_t fTime,
	const f32_t fFallback)
{
	// 판단 1. pDistribution의 멤버 eParameterBinding에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pDistribution)
	{
		return fFallback;
	}

	if (pDistribution->eParameterBinding == EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE)
	{
		const auto value = m_WorldParameterValues.find(pDistribution);

		// 판단 2. m_WorldParameterValues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (value == m_WorldParameterValues.end())
		{
			m_strSourceVisualProgramStatus = "WORLD_SAMPLE was not installed before particle update.";
			return numeric_limits<f32_t>::quiet_NaN();
		}

		return value->second.x;
	}

	if (Uses_ImplicitAlphaIdentity(*pDistribution, pDistribution->strPropertyPath))
	{
		return fFallback;
	}

	float4_t RandomUnits{};

	if (2u == pDistribution->iOperation || 3u == pDistribution->iOperation)
	{
		RandomUnits.x = Next_ModuleRandom(State, Module);
	}

	return CEffectDistribution::Evaluate(*pDistribution, fTime, RandomUnits).x;
}

// 모듈 속성 경로에서 분포를 찾고 벡터 평가 함수에 상태·시간·대체 벡터를 전달한다.
float3_t CEffectPlayback::Evaluate_ModuleVector(
	ELEMENT_STATE& State,
	const EFFECT_SOURCE_MODULE_DESC& Module,
	const string_view PropertyPath,
	const f32_t fTime,
	const float3_t& Fallback)
{
	return Evaluate_ModuleVector(State, Module, Find_SourceDistribution(&Module, PropertyPath), fTime, Fallback);
}

// 분포가 없으면 Fallback을 유지한다. 유효한 분포에서는 모듈 난수를 사용해 세 성분의 벡터를 얻는다.
float3_t CEffectPlayback::Evaluate_ModuleVector(
	ELEMENT_STATE& State,
	const EFFECT_SOURCE_MODULE_DESC& Module,
	const EFFECT_DISTRIBUTION_DESC* pDistribution,
	const f32_t fTime,
	const float3_t& Fallback)
{
	// 판단 1. pDistribution의 멤버 eParameterBinding에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pDistribution)
	{
		return Fallback;
	}

	if (pDistribution->eParameterBinding == EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE)
	{
		const auto value = m_WorldParameterValues.find(pDistribution);

		// 판단 2. m_WorldParameterValues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (value == m_WorldParameterValues.end())
		{
			m_strSourceVisualProgramStatus = "WORLD_SAMPLE was not installed before particle update.";

			const auto invalid = numeric_limits<f32_t>::quiet_NaN();

			return {invalid, invalid, invalid};
		}

		return {value->second.x, value->second.y, value->second.z};
	}

	float4_t RandomUnits{};

	if (4u == pDistribution->iOperation)
	{
		// The source draws its Max/Min selector before the three axis values.
		RandomUnits.w = Next_ModuleRandom(State, Module);
		RandomUnits.x = Next_ModuleRandom(State, Module);
		RandomUnits.y = Next_ModuleRandom(State, Module);
		RandomUnits.z = Next_ModuleRandom(State, Module);
	}
	else if (2u == pDistribution->iOperation)
	{
		RandomUnits.x = Next_ModuleRandom(State, Module);
		RandomUnits.y = Next_ModuleRandom(State, Module);
		RandomUnits.z = Next_ModuleRandom(State, Module);

		if (pDistribution->iComponentCount > 3u)
		{
			RandomUnits.w = Next_ModuleRandom(State, Module);
		}

		switch (pDistribution->iRandomLockAxes)
		{
		case 1u:
			RandomUnits.y = RandomUnits.x;
			break;
		case 2u:
			RandomUnits.z = RandomUnits.x;
			break;
		case 3u:
			RandomUnits.z = RandomUnits.y;
			break;
		case 4u:
			RandomUnits.y = RandomUnits.x;
			RandomUnits.z = RandomUnits.x;
			break;
		default:
			break;
		}
	}
	else if (3u == pDistribution->iOperation)
	{
		RandomUnits.x = Next_ModuleRandom(State, Module);
	}

	const float4_t Value = CEffectDistribution::Evaluate(*pDistribution, fTime, RandomUnits);

	return {Value.x, Value.y, Value.z};
}
// 요소·속성 경로의 원본 분포를 먼저 찾은 뒤 시간과 난수를 실수 평가 함수에 전달한다.
// 직접 호출 위치 · CEffectPlayback::Rebuild_Frame(Effect_Playback.cpp), CEffectPlayback::Sample_Trail(Effect_Playback.cpp).
f32_t CEffectPlayback::Evaluate_SourceFloat(
	const EFFECT_ELEMENT_DESC& Element,
	const char_t* pModuleClass,
	const char_t* pPropertyPath,
	const f32_t fTime,
	const f32_t fRandomUnit,
	const f32_t fFallback) const
{
	return Evaluate_SourceFloat(
		Resolve_SourceDistribution(Element, pModuleClass, pPropertyPath),
		pPropertyPath,
		fTime,
		fRandomUnit,
		fFallback);
}

// 원본 분포가 없으면 fFallback으로 대체한다. 분포 평가 결과의 x 성분이 실수 속성값이다.
// 직접 호출 위치 · CEffectPlayback::Build_BakedAnimationTrail(Effect_Playback.cpp).
f32_t CEffectPlayback::Evaluate_SourceFloat(
	const EFFECT_DISTRIBUTION_DESC* pDistribution,
	const string_view PropertyPath,
	const f32_t fTime,
	const f32_t fRandomUnit,
	const f32_t fFallback) const
{
	// 판단 1. pDistribution의 멤버 eParameterBinding에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pDistribution)
	{
		return fFallback;
	}

	if (pDistribution->eParameterBinding == EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE)
	{
		const auto value = m_WorldParameterValues.find(pDistribution);

		return value == m_WorldParameterValues.end() ? numeric_limits<f32_t>::quiet_NaN() : value->second.x;
	}

	if (Uses_ImplicitAlphaIdentity(*pDistribution, PropertyPath))
	{
		return fFallback;
	}

	return CEffectDistribution::Evaluate(*pDistribution, fTime, fRandomUnit).x;
}

// 요소·속성 경로를 분포 포인터로 해석해 시간·난수·대체 벡터와 함께 실제 평가 함수에 넘긴다.
// 직접 호출 위치 · CEffectPlayback::Rebuild_Frame(Effect_Playback.cpp), CEffectPlayback::Sample_Trail(Effect_Playback.cpp).
float3_t CEffectPlayback::Evaluate_SourceVector(
	const EFFECT_ELEMENT_DESC& Element,
	const char_t* pModuleClass,
	const char_t* pPropertyPath,
	const f32_t fTime,
	const f32_t fRandomUnit,
	const float3_t& Fallback) const
{
	return Evaluate_SourceVector(
		Resolve_SourceDistribution(Element, pModuleClass, pPropertyPath),
		fTime,
		fRandomUnit,
		Fallback);
}

// 분포 포인터가 없으면 기본 벡터를 반환한다. 존재하면 해당 시각·난수에서 평가한 x·y·z로 결과를 구성한다.
// 직접 호출 위치 · CEffectPlayback::Build_BakedAnimationTrail(Effect_Playback.cpp).
float3_t CEffectPlayback::Evaluate_SourceVector(
	const EFFECT_DISTRIBUTION_DESC* pDistribution,
	const f32_t fTime,
	const f32_t fRandomUnit,
	const float3_t& Fallback) const
{
	// 판단 1. pDistribution의 멤버 eParameterBinding에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pDistribution)
	{
		return Fallback;
	}

	if (pDistribution->eParameterBinding == EFFECT_DISTRIBUTION_PARAMETER_BINDING::WORLD_SAMPLE)
	{
		const auto value = m_WorldParameterValues.find(pDistribution);

		// 판단 2. m_WorldParameterValues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (value == m_WorldParameterValues.end())
		{
			const auto invalid = numeric_limits<f32_t>::quiet_NaN();

			return {invalid, invalid, invalid};
		}

		return {value->second.x, value->second.y, value->second.z};
	}

	const float4_t Value = CEffectDistribution::Evaluate(*pDistribution, fTime, fRandomUnit);

	return {Value.x, Value.y, Value.z};
}

NS_END
