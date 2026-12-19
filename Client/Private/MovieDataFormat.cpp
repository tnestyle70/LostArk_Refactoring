#include "MovieDataFormat.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client::MovieData)
// 대표 호출 위치 · PHASE::SourceTimeMs
// right 값이 keys.begin()와 같은 경우 right->sourceMs를 반환한다.
static double SampleClock(const vector<CLOCK_KEY>& keys, double timeMs)
{
	const auto right = std::upper_bound(
		keys.begin(),
		keys.end(),
		timeMs,
		[](double time, const auto& key)
		{
			return time < key.timeMs;
		});

	if (right == keys.begin())
	{
		return right->sourceMs;
	}

	if (right == keys.end())
	{
		return keys.back().sourceMs;
	}

	const auto& left = *(right - 1);
	const double fraction = (timeMs - left.timeMs) / (right->timeMs - left.timeMs);

	return left.sourceMs + (right->sourceMs - left.sourceMs) * fraction;
}

// Update가 Intro 종료와 Loop 반복 경계를 계산할 때 쓰는 무비 시간(ms)이다.
double PHASE::WallDurationMs() const
{
	return Uses_ClockCurve() ? clockKeys.back().timeMs : durationMs;
}

// 직접 호출 · CClassSelectionPresentation::Get_SourceClockMs
// 카메라·모델·이펙트는 같은 무비 시각에서 계산한 원본 시각(ms)을 받는다.
double PHASE::SourceTimeMs(const double wallMs) const
{
	if (!Uses_ClockCurve())
	{
		return (std::clamp)(wallMs, 0., static_cast<double>(durationMs));
	}

	return SampleClock(clockKeys, wallMs);
}

// 직접 호출 · CClassSelectionPresentation::Get_Timeline
// 원본 키를 무비 시간축 위에 놓는다. 곡선 사용 시 같은 원본 시각의 첫 무비 키를 취한다.
double PHASE::MovieTimeMs(const double sourceMs) const
{
	const double source = (std::clamp)(sourceMs, 0., static_cast<double>(durationMs));

	if (!Uses_ClockCurve())
	{
		return source;
	}

	const auto right = std::lower_bound(
		clockKeys.begin(),
		clockKeys.end(),
		source,
		[](const auto& key, double time)
		{
			return key.sourceMs < time;
		});

	// 판단 1. 시계 곡선의 첫 키보다 앞에서는 왼쪽 보간 표본이 없다. 양 끝의 범위 밖을 따로 처리한 뒤 두 키 사이의 시각만 보간한다.
	if (right == clockKeys.begin())
	{
		return right->timeMs;
	}

	if (right == clockKeys.end())
	{
		return clockKeys.back().timeMs;
	}

	const auto& left = *(right - 1);

	return left.timeMs + (right->timeMs - left.timeMs) * (source - left.sourceMs) / (right->sourceMs - left.sourceMs);
}

// 직접 호출 · CClassSelectionPresentation::Update
// intro.cameras에서 id 값이 holdAfterCameraId와 일치하는 항목을 찾는다.
uint32_t SCENE::HoldSourceEndMs(const bool looping) const
{
	const auto& phase = looping ? loop : intro;

	if (!looping && !holdAfterCameraId.empty())
	{
		const auto camera = std::find_if(
			intro.cameras.begin(),
			intro.cameras.end(),
			[&](const EFFECT_CAMERA_ROW& row)
			{
				return row.id == holdAfterCameraId;
			});

		// 판단 1. camera가 intro.cameras의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (camera != intro.cameras.end())
		{
			return camera->startMs + camera->cue.iDurationMs;
		}
	}

	return phase.durationMs;
}

// 직접 호출 · CClassSelectionPresentation::Sample_Effects
// clockKeys, timeMs를 SampleClock에 전달해 얻은 결과를 반환한다.
double EFFECT_TRACK::SourceTimeMs(const double timeMs) const
{
	return SampleClock(clockKeys, timeMs);
}

double EFFECT_TRACK::PhaseTimeMs(double ageMs) const
{
	// 파티클 시간을 float 초로 나타내면 정확한 경계 시각도 앞이나 뒤로 반올림될 수 있다.
	const double tolerance = (std::max)(0.001, std::abs(ageMs) * 2.4e-7);
	auto right = std::lower_bound(
		clockKeys.begin(),
		clockKeys.end(),
		ageMs,
		[](const auto& key, double age)
		{
			return key.sourceMs < age;
		});

	if (right != clockKeys.end() && std::abs(right->sourceMs - ageMs) <= tolerance)
	{
		ageMs = right->sourceMs;
	}
	else if (right != clockKeys.begin() && std::abs((right - 1)->sourceMs - ageMs) <= tolerance)
	{
		ageMs = (right - 1)->sourceMs;
	}

	right = std::lower_bound(
		clockKeys.begin(),
		clockKeys.end(),
		ageMs,
		[](const auto& key, double age)
		{
			return key.sourceMs < age;
		});

	if (right == clockKeys.begin())
	{
		return right->timeMs;
	}

	if (right == clockKeys.end())
	{
		return clockKeys.back().timeMs;
	}

	// 판단 1. 원본 시각이 키의 시각과 정확히 맞으면 그 키의 값이 결과다. 두 키 사이에서만 보간해 경계의 단계가 흔들리지 않게 한다.
	if (right->sourceMs == ageMs)
	{
		return right->timeMs; // 시각이 같은 값으로 이어지는 구간에서는 처음 도달한 시점을 선택한다.
	}

	const auto& left = *(right - 1);

	return left.timeMs + (right->timeMs - left.timeMs) * (ageMs - left.sourceMs) / (right->sourceMs - left.sourceMs);
}

// 직접 호출 · EFFECT_TRACK::HistoryRootWorld
// rootKeys가 비어 있는 경우 rootWorld를 반환한다.
float4x4_t EFFECT_TRACK::RootWorldAt(const double timeMs) const
{
	if (rootKeys.empty())
	{
		return rootWorld;
	}

	auto right = std::upper_bound(
		rootKeys.begin(),
		rootKeys.end(),
		timeMs,
		[](double time, const auto& key)
		{
			return time < key.timeMs;
		});

	// 판단 1. rootKeys의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 right에 rootKeys.end() - 1 값을 저장한다.
	if (right == rootKeys.end())
	{
		right = rootKeys.end() - 1;
	}

	const auto left = right == rootKeys.begin() ? right : right - 1;
	const float fraction =
		right == left
			? 0.f
			: static_cast<float>(std::clamp((timeMs - left->timeMs) / (right->timeMs - left->timeMs), 0., 1.));
	const auto position = XMVectorLerp(XMLoadFloat3(&left->position), XMLoadFloat3(&right->position), fraction);
	const auto scale = XMVectorLerp(XMLoadFloat3(&left->scale), XMLoadFloat3(&right->scale), fraction);
	const auto rotation = XMQuaternionNormalize(
		XMQuaternionSlerp(XMLoadFloat4(&left->rotationQuaternion), XMLoadFloat4(&right->rotationQuaternion), fraction));
	float4x4_t result;

	XMStoreFloat4x4(&result, XMMatrixAffineTransformation(scale, XMVectorZero(), rotation, position));

	return result;
}

// 호출 위치 · EFFECT_TRACK::HistoryRootWorld
const EFFECT_TRACK& EFFECT_TRACK::HistoryTrackAt(
	const double ageMs, const EFFECT_TRACK* intro, const uint64_t loopCycle, double& phaseMs) const
{
	const double firstAge = clockKeys.front().sourceMs;
	const double span = clockKeys.back().sourceMs - firstAge;
	const double tolerance = (std::max)(0.001, std::abs(ageMs) * 2.4e-7);
	const bool resetEpoch = loopAgeDeltaMs == 0. && span > 0.;

	if (intro && (!resetEpoch || loopCycle == 0u) && std::abs(intro->clockKeys.back().sourceMs - firstAge) <= 0.001 &&
		ageMs <= firstAge + tolerance)
	{
		phaseMs = intro->PhaseTimeMs(ageMs);
		return *intro;
	}

	double historyCycle = 0.;

	if (loopAgeDeltaMs > 0. && ageMs > firstAge + tolerance)
	{
		// 경계 시각의 파티클은 방금 끝난 구간에 포함한다.
		historyCycle = std::clamp(
			std::ceil((ageMs - firstAge - tolerance) / loopAgeDeltaMs) - 1.,
			0.,
			static_cast<double>(loopCycle));
	}

	phaseMs = PhaseTimeMs(ageMs - historyCycle * loopAgeDeltaMs);

	return *this;
}

// ageMs와 도입·반복 구간에서 사용할 이력 트랙과 위상 시각을 찾고 해당 시각 루트의 월드 변환을 반환한다.
float4x4_t EFFECT_TRACK::HistoryRootWorld(const double ageMs, const EFFECT_TRACK* intro, const uint64_t loopCycle) const
{
	double phaseMs = 0.;
	const auto& history = HistoryTrackAt(ageMs, intro, loopCycle, phaseMs);

	return history.RootWorldAt(phaseMs);
}

// 직접 호출 · CClassSelectionPresentation::Sample_Effects
vector<EFFECT_PARAMETER_INPUT> EFFECT_TRACK::ParametersAt(const double phaseMs) const
{
	vector<EFFECT_PARAMETER_INPUT> result;
	result.reserve(parameterTracks.size());

	for (const auto& track : parameterTracks)
	{
		auto right = std::upper_bound(
			track.keys.begin(),
			track.keys.end(),
			phaseMs,
			[](double time, const auto& key)
			{
				return time < key.timeMs;
			});

		// 판단 1. track.keys의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 right에 track.keys.end() - 1 값을 저장한다.
		if (right == track.keys.end())
		{
			right = track.keys.end() - 1;
		}

		const auto left = right == track.keys.begin() ? right : right - 1;
		const double fraction =
			right == left ? 0. : std::clamp((phaseMs - left->timeMs) / (right->timeMs - left->timeMs), 0., 1.);
		auto sampled = left->value;

		for (uint32_t lane = 0u; lane < track.componentCount; ++lane)
		{
			// 판단 2. 정확한 키 시각과 그 이후에는 자세를 유지하는 구간이라도 해당 키를 사용한다.
			if (phaseMs >= right->timeMs)
			{
				sampled[lane] = right->value[lane];
			}
			else if (left->interpolation == EFFECT_DISTRIBUTION_INTERPOLATION::LINEAR)
			{
				sampled[lane] =
					static_cast<float>(left->value[lane] + fraction * (right->value[lane] - left->value[lane]));
			}
			else if (left->interpolation == EFFECT_DISTRIBUTION_INTERPOLATION::CUBIC)
			{
				const double squared = fraction * fraction, cubed = squared * fraction;
				const double seconds = (right->timeMs - left->timeMs) * .001;
				sampled[lane] = static_cast<float>(
					(2. * cubed - 3. * squared + 1.) * left->value[lane] +
					(cubed - 2. * squared + fraction) * seconds * left->leaveTangent[lane] +
					(-2. * cubed + 3. * squared) * right->value[lane] +
					(cubed - squared) * seconds * right->arriveTangent[lane]);
			}
		}

		EFFECT_PARAMETER_INPUT input;
		input.strName = track.parameterName;
		input.eKind =
			track.componentCount == 1u ? EFFECT_PARAMETER_VALUE_KIND::SCALAR : EFFECT_PARAMETER_VALUE_KIND::VECTOR3;

		if (track.componentCount == 1u)
		{
			input.fScalarValue = sampled[0];
		}
		else
		{
			input.vVectorValue = {sampled[0], sampled[1], sampled[2]};
		}

		result.push_back(std::move(input));
	}

	return result;
}
NS_END
