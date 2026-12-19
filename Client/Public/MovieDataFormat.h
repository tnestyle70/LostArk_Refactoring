#pragma once

#include "Client_StdDefines.h"
#include "EffectCameraRow.h"
#include "Effect_Distribution.h"

// ClassSelection.cinematics.json의 한 장면은 intro와 loop를 각각 원본 밀리초로 기록한다.
// 편집기의 JSON과 런타임 재생기는 같은 검증을 거친 이 값만 교환한다.
NS_BEGIN(Client::MovieData)
// MovieDataFormat.cpp의 SampleClock에서 sourceMs·timeMs 값을 읽는다.
struct CLOCK_KEY final
{
	double timeMs = 0., sourceMs = 0.;
};
// MovieDataParser.cpp의 ParseMaterialsAndLights에서 지역 선언에 쓰는 형식이다.
struct MATERIAL_KEY final
{
	uint32_t timeMs = 0u;
	array<float, 4> value{};
};
// MovieDataParser.cpp의 ParseMaterialsAndLights에서 지역 선언에 쓰는 형식이다.
struct MATERIAL_CURVE final
{
	string parameter;
	vector<MATERIAL_KEY> keys;
};
// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Get_Timeline에서 instanceId·slotId 값을 읽는다.
struct MATERIAL_TRACK final
{
	string instanceId, slotId, materialName, family;
	map<string, array<float, 4>> parameters;
	vector<MATERIAL_CURVE> curves;
};
// MovieDataParser.cpp의 ParseMaterialsAndLights에서 brightness·color 필드에 값을 기록한다.
// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_MaterialsAndLights에서 color·position 값을 읽는다.
struct LIGHT_KEY final
{
	uint32_t timeMs = 0u;
	float3_t position{}, color{1.f, 1.f, 1.f};
	float brightness = 1.f, radiusMeters = 1.f;
	bool enabled = true;
};
// MovieDataParser.cpp의 ParseMaterialsAndLights에서 falloffExponent·radiusMeters 필드에 값을 기록한다.
// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_MaterialsAndLights에서 falloffExponent·lightId 값을 읽는다.
struct LIGHT_TRACK final
{
	string lightId;
	float radiusMeters = 1.f, falloffExponent = 1.f;
	vector<LIGHT_KEY> keys;
};
// MovieDataParser.cpp의 ParseEffects에서 position·rotationQuaternion 필드에 값을 기록한다.
struct EFFECT_ROOT_KEY final
{
	double timeMs = 0.;
	float3_t position{}, scale{1.f, 1.f, 1.f};
	float4_t rotationQuaternion{0.f, 0.f, 0.f, 1.f};
};
// MovieDataParser.cpp의 ParseParameterTracks에서 interpolation 필드에 값을 기록한다.
// MovieDataFormat.cpp의 EFFECT_TRACK::ParametersAt에서 timeMs·value 값을 읽는다.
struct EFFECT_PARAMETER_KEY final
{
	double timeMs = 0.;
	array<float, 3> value{}, arriveTangent{}, leaveTangent{};
	EFFECT_DISTRIBUTION_INTERPOLATION interpolation = EFFECT_DISTRIBUTION_INTERPOLATION::LINEAR;
};
// MovieDataParser.cpp의 ParseParameterTracks에서 componentCount 필드에 값을 기록한다.
// MovieDataFormat.cpp의 EFFECT_TRACK::ParametersAt에서 componentCount·keys 값을 읽는다.
struct EFFECT_PARAMETER_TRACK final
{
	string parameterName;
	uint32_t componentCount = 1u;
	vector<EFFECT_PARAMETER_KEY> keys;
};
// MovieDataParser.cpp의 ParseEffects에서 endMs·loopAgeDeltaMs 필드에 값을 기록한다.
// ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Effects에서 assetId·effectId 값을 읽는다.
struct EFFECT_TRACK final
{
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Effects
	// SampleClock에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	double SourceTimeMs(double timeMs) const;
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Play_EffectSelection
	double PhaseTimeMs(double ageMs) const;
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Effects (반환값을 currentRoot에 저장)
	float4x4_t RootWorldAt(double timeMs) const;
	const EFFECT_TRACK& HistoryTrackAt(
		double ageMs, const EFFECT_TRACK* intro, uint64_t loopCycle, double& phaseMs) const;
	float4x4_t HistoryRootWorld(double ageMs, const EFFECT_TRACK* intro, uint64_t loopCycle) const;
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Effects (반환값을 currentParameters에 저장)
	vector<EFFECT_PARAMETER_INPUT> ParametersAt(double phaseMs) const;
	string effectId, assetId;
	float4x4_t rootWorld{};
	double startMs = 0., endMs = 0.;
	double sourceLoopEndMs = 0., loopAgeDeltaMs = 0.;
	vector<CLOCK_KEY> clockKeys;
	vector<EFFECT_ROOT_KEY> rootKeys;
	vector<EFFECT_PARAMETER_TRACK> parameterTracks;
};
// MovieDataParser.cpp의 ParsePhase에서 durationMs 필드에 값을 기록한다.
// MovieDataFormat.cpp의 SCENE::HoldSourceEndMs에서 cameras·durationMs 값을 읽는다.
struct PHASE final
{
	// duration, 정방향·역방향 변환, 속도 표시가 같은 판단을 사용한다. 생략된 곡선은 1배속이다.
	bool Uses_ClockCurve() const noexcept
	{
		return timeControlEnabled && !clockKeys.empty();
	}
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Seek
	double WallDurationMs() const;
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Get_Timeline (wallMs에 value.movieEndMs 전달)
	double SourceTimeMs(double wallMs) const;
	// 대표 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Get_Timeline (sourceMs에 frame.timeMs 전달)
	double MovieTimeMs(double sourceMs) const;
	uint32_t durationMs = 0u;
	vector<string> instanceIds;
	vector<EFFECT_CAMERA_ROW> cameras;
	// Intro와 Loop는 각자 시계를 갖는다. 곡선을 꺼도 키는 보관해 같은 단계에서 다시 켤 수 있다.
	bool timeControlEnabled = true;
	vector<CLOCK_KEY> clockKeys;
	vector<MATERIAL_TRACK> materialTracks;
	vector<LIGHT_TRACK> lights;
	vector<EFFECT_TRACK> effects;
};
// MovieDataParser.cpp의 CMovieDataParser::Parse에서 backgroundAreaId·holdAfterCameraId 필드에 값을 기록한다.
// MovieDataParser.cpp의 CMovieDataParser::Parse에서 classId·holdAfterCameraId 값을 읽는다.
struct SCENE final
{
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Update (반환값을 holdSourceEndMs에 저장)
	uint32_t HoldSourceEndMs(bool looping) const;
	string classId, sceneId, backgroundAreaId;
	vector<string> excludedWorldObjectIds;
	PHASE intro, loop;
	bool repeatMovie = true;
	string holdAfterCameraId;
};
NS_END
