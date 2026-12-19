#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

enum class EFFECT_DISTRIBUTION_INTERPOLATION : uint8_t
{
	CONSTANT,
	LINEAR,
	CUBIC,
	END
};

enum class EFFECT_DISTRIBUTION_PARAMETER_BINDING : uint8_t
{
	NONE,
	ACTION_CUE,
	WORLD_SAMPLE,
	END
};

enum class EFFECT_PARAMETER_VALUE_KIND : uint8_t
{
	SCALAR,
	VECTOR3,
	END
};

// ClassSelectionPresentation.cpp의 ParseParameterTracks에서 지역 선언에 쓰는 형식이다.
struct EFFECT_PARAMETER_INPUT final
{
	string strName;
	EFFECT_PARAMETER_VALUE_KIND eKind = EFFECT_PARAMETER_VALUE_KIND::END;
	f32_t fScalarValue = 0.f;
	float3_t vVectorValue = {0.f, 0.f, 0.f};
};

enum class EFFECT_PARAMETER_MODE : uint8_t
{
	DIRECT,
	NORMAL,
	END
};

// EFFECT_DISTRIBUTION_DESC가 ParameterMapping에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_PARAMETER_MAPPING_DESC final
{
	vector<EFFECT_PARAMETER_MODE> Modes;
	float4_t vMinInput = {0.f, 0.f, 0.f, 0.f};
	float4_t vMaxInput = {0.f, 0.f, 0.f, 0.f};
	float4_t vMinOutput = {0.f, 0.f, 0.f, 0.f};
	float4_t vMaxOutput = {0.f, 0.f, 0.f, 0.f};
};

// Effect_Distribution.cpp의 CEffectDistribution::Evaluate에서 지역 선언에 쓰고, Effect_Playback.cpp의 Evaluate_SourceQuaternionRotation에서 매개변수로 받는다.
struct EFFECT_DISTRIBUTION_KEY_DESC final
{
	f32_t fTime = 0.f;
	float4_t vMinimum = {0.f, 0.f, 0.f, 0.f};
	float4_t vMaximum = {0.f, 0.f, 0.f, 0.f};
	float4_t vArriveTangentMinimum = {0.f, 0.f, 0.f, 0.f};
	float4_t vLeaveTangentMinimum = {0.f, 0.f, 0.f, 0.f};
	float4_t vArriveTangentMaximum = {0.f, 0.f, 0.f, 0.f};
	float4_t vLeaveTangentMaximum = {0.f, 0.f, 0.f, 0.f};
	EFFECT_DISTRIBUTION_INTERPOLATION eInterpolation = EFFECT_DISTRIBUTION_INTERPOLATION::LINEAR;
};

// EFFECT_DISTRIBUTION_DESC가 ExecutionAdmission 멤버로 함께 보관하는 상태다. bAllowed, Blockers 값은 이 멤버에 속한다.
struct EFFECT_SOURCE_ADMISSION_DESC final
{
	bool_t bAllowed = false;
	vector<string> Blockers;
};

// Effect_Playback.cpp의 CEffectPlayback::Step에서 지역 선언에 쓰고, Effect_Distribution.cpp의 CEffectDistribution::Evaluate에서 매개변수로 받는다.
struct EFFECT_DISTRIBUTION_DESC final
{
	string strPropertyPath;
	string strReferenceId;
	string strOccurrenceId;
	string strPayloadStatus;
	string strFidelity;
	EFFECT_SOURCE_ADMISSION_DESC ExecutionAdmission;
	string strSourceClass;
	string strSourceObjectPath;
	string strParameterName;
	EFFECT_DISTRIBUTION_PARAMETER_BINDING eParameterBinding = EFFECT_DISTRIBUTION_PARAMETER_BINDING::NONE;
	optional<EFFECT_PARAMETER_MAPPING_DESC> ParameterMapping;
	uint32_t iComponentCount = 1u;
	uint32_t iOperation = 1u;
	uint32_t iRandomLockAxes = 0u;
	uint32_t iLookupTableChunkSize = 0u;
	uint32_t iLookupTableNumElements = 0u;
	f32_t fLookupTableTimeScale = 0.f;
	f32_t fLookupTableStartTime = 0.f;
	float4_t vDefaultMinimum = {0.f, 0.f, 0.f, 0.f};
	float4_t vDefaultMaximum = {0.f, 0.f, 0.f, 0.f};
	// Operation 4 preserves unbaked DistributionVectorUniformRange:
	// two range scalars, then MaxHigh/MaxLow/MinHigh/MinLow XYZ vectors.
	vector<f32_t> LookupTable;
	vector<EFFECT_DISTRIBUTION_KEY_DESC> Keys;
};

class CEffectDistribution final
{
public:
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Seek_WorldRoot
	static bool_t Validate_ParameterInputs(span<const EFFECT_PARAMETER_INPUT> Inputs, string& strOutError);
	// Inputs are raw values already sampled at the owning WORLD occurrence time.
	// Missing or mismatched input fails without changing OutValue.
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Validate_ParticleParameters
	static bool_t Resolve_WorldParameter(
		const EFFECT_DISTRIBUTION_DESC& Distribution,
		span<const EFFECT_PARAMETER_INPUT> Inputs,
		float4_t& OutValue,
		string& strOutError);
	// 대표 호출 위치 · Effect_ArtistMaterial.h의 Apply_ArtistMaterialTrackSamples (Distribution에 Curve.Values 전달)
	static float4_t Evaluate(const EFFECT_DISTRIBUTION_DESC& Distribution, f32_t fTime, f32_t fRandomUnit);
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Evaluate_ModuleFloat
	static float4_t Evaluate(const EFFECT_DISTRIBUTION_DESC& Distribution, f32_t fTime, const float4_t& vRandomUnits);
	// 대표 호출 위치 · Effect_ArtistMaterial.h의 Build_ArtistMaterialTrackBindings (Distribution에 Track.Values 전달)
	static bool_t Validate(const EFFECT_DISTRIBUTION_DESC& Distribution, string& strOutError);
};

NS_END
