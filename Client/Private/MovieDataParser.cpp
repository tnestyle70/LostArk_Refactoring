#include "MovieDataParser.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "EffectRecoveryCamera.h"
#include "SourceCharacterMaterialParameters.h"
#include "WorldSequenceDocument.h"

NS_BEGIN(Client)

static constexpr uint32_t MAX_MS = CWorldSequenceDocument::MAX_DURATION_MS;
// 대표 호출 위치 · CMovieDataParser::Parse (out에 scene.classId 전달)
// out.empty()의 참·거짓을 반전해 반환한다.
static bool Text(const DATA_JSON_VALUE& row, const char* key, string& out)
{
	const auto* value = row.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_String())
	{
		return false;
	}

	out = value->Get_String();

	return !out.empty();
}

// 대표 호출 위치 · ParsePhase (out에 parsed.timeMs 전달)
// key로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 out에 기록한다.
static bool Number(const DATA_JSON_VALUE& row, const char* key, double& out)
{
	const auto* value = row.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Number() || !std::isfinite(value->Get_Number()))
	{
		return false;
	}

	out = value->Get_Number();

	return true;
}

// 호출 위치 · ParameterVector
// key로 지정한 JSON 값을 숫자 형식으로 읽는다.
template <size_t N> static bool Vector(const DATA_JSON_VALUE& row, const char* key, array<float, N>& out)
{
	const auto* value = row.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Array() || value->Get_Array().size() != N)
	{
		return false;
	}

	for (size_t i = 0u; i < N; ++i)
	{
		const auto& component = value->Get_Array()[i];

		if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
			std::abs(component.Get_Number()) > 1000000.)
		{
			return false;
		}

		out[i] = static_cast<float>(component.Get_Number());
	}

	return true;
}

// 호출 위치 · ParseMaterialsAndLights (out에 sample.timeMs 전달)
// value에서 "timeMs" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
static bool KeyTime(const DATA_JSON_VALUE& value, uint32_t durationMs, uint32_t& out)
{
	double time = 0.;

	if (!Number(value, "timeMs", time) || time < 0. || time > durationMs || std::floor(time) != time)
	{
		return false;
	}

	out = static_cast<uint32_t>(time);

	return true;
}

// 호출 위치 · ParseParameterTracks (count에 parsed.componentCount 전달)
static bool ParameterVector(const DATA_JSON_VALUE& row, const char* key, const uint32_t count, array<float, 3>& out)
{
	// 판단 1. 요구 성분 수에 맞춰 벡터 또는 스칼라를 읽어 캐릭터 선택 연출의 재질 매개변수에 전달한다.
	if (count == 3u)
	{
		return Vector(row, key, out);
	}

	array<float, 1> scalar;

	if (count != 1u || !Vector(row, key, scalar))
	{
		return false;
	}

	out = {scalar[0], 0.f, 0.f};

	return true;
}

// 호출 위치 · ParseEffects
// row의 "parameterName" 필드를 parsed.parameterName에 대응시켜 읽는다. 함께 확인하는 필드는 "parameterTracks"이다.
static bool ParseParameterTracks(
	const DATA_JSON_VALUE& row, MovieData::EFFECT_TRACK& track, const uint32_t durationMs, string& error)
{
	const auto* curves = row.Find("parameterTracks");

	// 판단 1. curves의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!curves)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 curves의 JSON 형식을 먼저 확인한다.
	if (!curves->Is_Array() || curves->Get_Array().size() > 64u)
	{
		error = "Invalid class selection particle parameter track count.";
		return false;
	}

	vector<EFFECT_PARAMETER_INPUT> identities;

	// 판단 3. identities에 넣을 값은 curves->Get_Array()의 각 항목에서 가져온다.
	for (const auto& curve : curves->Get_Array())
	{
		MovieData::EFFECT_PARAMETER_TRACK parsed;
		double count = 0.;
		const auto* keys = curve.Find("keys");

		// 판단 3-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 keys의 JSON 형식을 먼저 확인한다.
		if (!Text(curve, "parameterName", parsed.parameterName) || !Number(curve, "componentCount", count) ||
			(count != 1. && count != 3.) || !keys || !keys->Is_Array() || keys->Get_Array().empty() ||
			keys->Get_Array().size() > 65536u)
		{
			error = "Invalid class selection particle parameter name, type or keys.";
			return false;
		}

		parsed.componentCount = static_cast<uint32_t>(count);
		EFFECT_PARAMETER_INPUT identity;
		identity.strName = parsed.parameterName;
		identity.eKind =
			parsed.componentCount == 1u ? EFFECT_PARAMETER_VALUE_KIND::SCALAR : EFFECT_PARAMETER_VALUE_KIND::VECTOR3;
		identities.push_back(std::move(identity));

		if (!CEffectDistribution::Validate_ParameterInputs(identities, error))
		{
			return false;
		}

		// 판단 3-2. parsed.keys에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
		for (const auto& key : keys->Get_Array())
		{
			MovieData::EFFECT_PARAMETER_KEY value;
			string interpolation;

			if (!Number(key, "timeMs", value.timeMs) || value.timeMs < 0. || value.timeMs > durationMs ||
				(!parsed.keys.empty() && value.timeMs <= parsed.keys.back().timeMs) ||
				!ParameterVector(key, "value", parsed.componentCount, value.value) ||
				!ParameterVector(key, "arriveTangent", parsed.componentCount, value.arriveTangent) ||
				!ParameterVector(key, "leaveTangent", parsed.componentCount, value.leaveTangent) ||
				!Text(key, "interpolation", interpolation))
			{
				error = "Class selection particle parameter keys must be finite, typed and increasing.";
				return false;
			}

			if (interpolation == "CONSTANT")
			{
				value.interpolation = EFFECT_DISTRIBUTION_INTERPOLATION::CONSTANT;
			}
			else if (interpolation == "LINEAR")
			{
				value.interpolation = EFFECT_DISTRIBUTION_INTERPOLATION::LINEAR;
			}
			else if (interpolation == "CUBIC")
			{
				value.interpolation = EFFECT_DISTRIBUTION_INTERPOLATION::CUBIC;
			}
			else
			{
				error = "Unsupported class selection particle parameter interpolation.";
				return false;
			}

			parsed.keys.push_back(value);
		}

		track.parameterTracks.push_back(std::move(parsed));
	}

	return true;
}

// 호출 위치 · ParsePhase
static bool ParseEffects(const DATA_JSON_VALUE& value, MovieData::PHASE& phase, string& error)
{
	const auto* effects = value.Find("effects");

	// 판단 1. effects의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!effects)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 effects의 JSON 형식을 먼저 확인한다.
	if (!effects->Is_Array() || effects->Get_Array().size() > 128u)
	{
		error = "Invalid class selection Effect count.";
		return false;
	}

	set<string> ids;

	// 판단 3. effects->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& row : effects->Get_Array())
	{
		MovieData::EFFECT_TRACK track;
		array<float, 16> matrix;
		double start = 0., end = 0.;
		const auto* keys = row.Find("clockKeys");

		// 판단 3-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 keys의 JSON 형식을 먼저 확인한다.
		// 실패 조건 1. 직업 선택 장면의 효과 트랙에는 안정적인 ID와 변환·수명 계약이 필요하다.
		// 실패 조건 2. 키 목록의 형식과 개수 상한도 통과해야 재생 시간축에 등록한다.
		if (!Text(row, "effectId", track.effectId) || !Text(row, "assetId", track.assetId) ||
			!CWorldSequenceDocument::Is_ValidStableId(track.effectId) || !ids.insert(track.effectId).second ||
			track.assetId.size() > 512u || track.assetId.find("..") != string::npos ||
			track.assetId.find(':') != string::npos || track.assetId.front() == '/' ||
			track.assetId.find('\\') != string::npos || !Vector(row, "rootWorld", matrix) ||
			!Number(row, "startMs", start) || !Number(row, "endMs", end) || start < 0. || end <= start ||
			end > phase.durationMs || !Number(row, "sourceLoopEndMs", track.sourceLoopEndMs) ||
			track.sourceLoopEndMs < 0. || track.sourceLoopEndMs > MAX_MS || !keys || !keys->Is_Array() ||
			keys->Get_Array().size() < 2u || keys->Get_Array().size() > 4096u)
		{
			error = "Invalid class selection Effect identity, transform or lifetime.";
			return false;
		}

		std::copy(matrix.begin(), matrix.end(), &track.rootWorld.m[0][0]);

		const float determinant = XMVectorGetX(XMMatrixDeterminant(XMLoadFloat4x4(&track.rootWorld)));

		// 판단 3-2. determinant가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(determinant) || std::abs(determinant) < 1.e-12f || std::abs(matrix[3]) > 1.e-6f ||
			std::abs(matrix[7]) > 1.e-6f || std::abs(matrix[11]) > 1.e-6f || std::abs(matrix[15] - 1.f) > 1.e-6f)
		{
			error = "Class selection Effect root must be a non-degenerate affine WORLD transform.";
			return false;
		}

		track.startMs = start;
		track.endMs = end;

		// 판단 3-3. track.clockKeys에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
		for (const auto& key : keys->Get_Array())
		{
			MovieData::CLOCK_KEY parsed;

			// 판단 3-3-1. track.clockKeys에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
			if (!Number(key, "timeMs", parsed.timeMs) || !Number(key, "sourceMs", parsed.sourceMs) ||
				parsed.timeMs < 0. || parsed.timeMs > phase.durationMs || parsed.sourceMs < 0. ||
				parsed.sourceMs > MAX_MS ||
				(!track.clockKeys.empty() &&
				 (parsed.timeMs <= track.clockKeys.back().timeMs || parsed.sourceMs < track.clockKeys.back().sourceMs)))
			{
				error = "Class selection Effect clock must be finite, bounded and monotonic.";
				return false;
			}

			track.clockKeys.push_back(parsed);
		}

		if (track.clockKeys.front().timeMs != 0. || track.clockKeys.back().timeMs != phase.durationMs ||
			(track.sourceLoopEndMs > 0. && track.sourceLoopEndMs < track.clockKeys.back().sourceMs))
		{
			error = "Class selection Effect clock does not cover its phase or source loop.";
			return false;
		}

		const double ageSpan = track.clockKeys.back().sourceMs - track.clockKeys.front().sourceMs;
		track.loopAgeDeltaMs = ageSpan;

		if (row.Find("loopAgeDeltaMs") &&
			(!Number(row, "loopAgeDeltaMs", track.loopAgeDeltaMs) || track.loopAgeDeltaMs < 0. ||
			 track.loopAgeDeltaMs > MAX_MS ||
			 (track.loopAgeDeltaMs > 0. && std::abs(track.loopAgeDeltaMs - ageSpan) > 0.001)))
		{
			error = "Class selection Effect loop age delta must be zero or match its clock span.";
			return false;
		}

		// 연속 경과량을 같은 기준으로 정규화해 허용한 반올림 오차가 누적되어 공백이 생기지 않게 한다.
		if (track.loopAgeDeltaMs > 0.)
		{
			track.loopAgeDeltaMs = ageSpan;
		}

		if (const auto* roots = row.Find("rootKeys"))
		{
			if (!roots->Is_Array() || roots->Get_Array().size() < 2u || roots->Get_Array().size() > 65536u)
			{
				error = "Invalid class selection Effect root key count.";
				return false;
			}

			for (const auto& root : roots->Get_Array())
			{
				MovieData::EFFECT_ROOT_KEY parsed;
				array<float, 3> position, scale;
				array<float, 4> quaternion;

				// 판단 3-4. track.rootKeys에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
				if (!Number(root, "timeMs", parsed.timeMs) || parsed.timeMs < 0. || parsed.timeMs > phase.durationMs ||
					(!track.rootKeys.empty() && parsed.timeMs <= track.rootKeys.back().timeMs) ||
					!Vector(root, "position", position) || !Vector(root, "scale", scale) ||
					!Vector(root, "rotationQuaternion", quaternion))
				{
					error = "Class selection Effect root keys must be finite and strictly monotonic.";
					return false;
				}

				parsed.position = {position[0], position[1], position[2]};
				parsed.scale = {scale[0], scale[1], scale[2]};
				parsed.rotationQuaternion = {quaternion[0], quaternion[1], quaternion[2], quaternion[3]};

				const auto rotation = XMLoadFloat4(&parsed.rotationQuaternion);
				const float lengthSquared = XMVectorGetX(XMQuaternionLengthSq(rotation));
				const double determinant = static_cast<double>(scale[0]) * scale[1] * scale[2];

				if (!std::isfinite(lengthSquared) || lengthSquared < 1.e-12f || std::abs(determinant) < 1.e-12 ||
					(!track.rootKeys.empty() && (scale[0] * track.rootKeys.back().scale.x <= 0.f ||
												 scale[1] * track.rootKeys.back().scale.y <= 0.f ||
												 scale[2] * track.rootKeys.back().scale.z <= 0.f)))
				{
					error = "Class selection Effect root interpolation must stay non-degenerate.";
					return false;
				}

				XMStoreFloat4(&parsed.rotationQuaternion, XMQuaternionNormalize(rotation));
				track.rootKeys.push_back(parsed);
			}

			if (track.rootKeys.front().timeMs != 0. || track.rootKeys.back().timeMs != phase.durationMs)
			{
				error = "Class selection Effect roots must cover the whole phase.";
				return false;
			}
		}

		if (!ParseParameterTracks(row, track, phase.durationMs, error))
		{
			return false;
		}

		phase.effects.push_back(std::move(track));
	}

	return true;
}

// 호출 위치 · ParsePhase
// value의 "materialTracks", "lights" 필드를 읽는다.
static bool ParseMaterialsAndLights(const DATA_JSON_VALUE& value, MovieData::PHASE& phase, string& error)
{
	if (const auto* materials = value.Find("materialTracks"))
	{
		// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 materials의 JSON 형식을 먼저 확인한다.
		if (!materials->Is_Array() || materials->Get_Array().size() > 128u)
		{
			error = "Invalid class selection material track count.";
			return false;
		}

		set<tuple<string, string, string>> targets;

		// 판단 2. materials->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const auto& row : materials->Get_Array())
		{
			MovieData::MATERIAL_TRACK track;
			const auto* parameters = row.Find("parameters");
			const auto* curves = row.Find("curves");
			Engine::MODEL_SOURCE_CHARACTER_PARAMETERS native;

			// 판단 2-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 curves의 JSON 형식을 먼저 확인한다.
			if (!Text(row, "instanceId", track.instanceId) || !Text(row, "slotId", track.slotId) ||
				!Text(row, "materialName", track.materialName) || !Text(row, "family", track.family) ||
				std::find(phase.instanceIds.begin(), phase.instanceIds.end(), track.instanceId) ==
					phase.instanceIds.end() ||
				!targets.emplace(track.instanceId, track.slotId, track.materialName).second || !parameters ||
				!SourceCharacterMaterial::Read(*parameters, track.parameters) ||
				!SourceCharacterMaterial::Configure(track.family, track.parameters, native) || !curves ||
				!curves->Is_Array() || curves->Get_Array().empty() || curves->Get_Array().size() > 64u)
			{
				error = "Class selection material native profile or target is invalid.";
				return false;
			}

			set<string> names;

			// 판단 2-2. parsed.keys에 넣을 값은 curves->Get_Array()의 각 항목에서 가져온다.
			for (const auto& curve : curves->Get_Array())
			{
				MovieData::MATERIAL_CURVE parsed;
				const auto* keys = curve.Find("keys");

				// 판단 2-2-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 keys의 JSON 형식을 먼저 확인한다.
				if (!Text(curve, "parameter", parsed.parameter) || !names.insert(parsed.parameter).second ||
					!track.parameters.contains(parsed.parameter) || !keys || !keys->Is_Array() ||
					keys->Get_Array().empty() || keys->Get_Array().size() > 4096u)
				{
					error = "Invalid class selection native material curve.";
					return false;
				}

				// 판단 2-2-2. parsed.keys에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
				for (const auto& key : keys->Get_Array())
				{
					MovieData::MATERIAL_KEY sample;

					// 판단 2-2-2-1. parsed.keys에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
					if (!KeyTime(key, phase.durationMs, sample.timeMs) || !Vector(key, "value", sample.value) ||
						(!parsed.keys.empty() && sample.timeMs <= parsed.keys.back().timeMs))
					{
						error = "Invalid class selection material key.";
						return false;
					}

					parsed.keys.push_back(sample);
				}

				if (parsed.keys.front().timeMs != 0u || parsed.keys.back().timeMs != phase.durationMs)
				{
					error = "Class selection material curve does not cover its phase.";
					return false;
				}

				track.curves.push_back(std::move(parsed));
			}

			phase.materialTracks.push_back(std::move(track));
		}
	}

	if (const auto* lights = value.Find("lights"))
	{
		if (!lights->Is_Array() || lights->Get_Array().size() > 32u)
		{
			error = "Invalid class selection point light count.";
			return false;
		}

		set<string> ids;

		for (const auto& row : lights->Get_Array())
		{
			MovieData::LIGHT_TRACK track;
			double radius = 0., falloff = 0.;
			const auto* keys = row.Find("keys");

			if (!Text(row, "lightId", track.lightId) || !ids.insert(track.lightId).second ||
				!Number(row, "radiusMeters", radius) || radius <= 0. || radius > 100000. ||
				!Number(row, "falloffExponent", falloff) || falloff <= 0. || falloff > 1000. || !keys ||
				!keys->Is_Array() || keys->Get_Array().empty() || keys->Get_Array().size() > 4096u)
			{
				error = "Invalid class selection point light definition.";
				return false;
			}

			track.radiusMeters = static_cast<float>(radius);
			track.falloffExponent = static_cast<float>(falloff);

			// 판단 3. track.keys에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
			for (const auto& key : keys->Get_Array())
			{
				MovieData::LIGHT_KEY sample;
				array<float, 3> position, color;
				double brightness = 0., keyRadius = track.radiusMeters;
				const auto* enabled = key.Find("enabled");

				// 판단 3-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 enabled의 JSON 형식을 먼저 확인한다.
				if (!KeyTime(key, phase.durationMs, sample.timeMs) || !Vector(key, "position", position) ||
					!Vector(key, "color", color) || !Number(key, "brightness", brightness) || brightness < 0. ||
					brightness > 100000. || !enabled || !enabled->Is_Boolean() ||
					(key.Find("radiusMeters") &&
					 (!Number(key, "radiusMeters", keyRadius) || keyRadius <= 0. || keyRadius > 100000.)) ||
					std::any_of(
						color.begin(),
						color.end(),
						[](float c)
						{
							return c < 0.f;
						}) ||
					(!track.keys.empty() && sample.timeMs <= track.keys.back().timeMs))
				{
					error = "Invalid class selection point light key.";
					return false;
				}

				sample.position = {position[0], position[1], position[2]};
				sample.color = {color[0], color[1], color[2]};
				sample.brightness = static_cast<float>(brightness);
				sample.radiusMeters = static_cast<float>(keyRadius);
				sample.enabled = enabled->Get_Boolean();
				track.keys.push_back(sample);
			}

			if (track.keys.front().timeMs != 0u || track.keys.back().timeMs != phase.durationMs)
			{
				error = "Class selection point light keys do not cover their phase.";
				return false;
			}

			phase.lights.push_back(std::move(track));
		}
	}

	return true;
}

// ParsePhase가 새로 만든 단계에만 기록한다. 키가 잘못되면 호출자가 그 단계를 버리고 기존 장면을 유지한다.
static bool Parse_PhaseClock(const DATA_JSON_VALUE& value, MovieData::PHASE& phase, string& error)
{
	// 판단 1. 구버전은 clockKeys가 있을 때 곡선을 적용했다. 꺼 둔 키도 다시 활성화할 수 있도록 여기서 검증한다.
	if (const auto* enabled = value.Find("timeControlEnabled"))
	{
		// 판단 1-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 enabled의 JSON 형식을 먼저 확인한다.
		if (!enabled->Is_Boolean())
		{
			error = "Class selection timeControlEnabled must be boolean.";
			return false;
		}

		phase.timeControlEnabled = enabled->Get_Boolean();
	}

	if (const auto* clock = value.Find("clockKeys"))
	{
		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 clock의 JSON 형식을 먼저 확인한다.
		if (!clock->Is_Array() || clock->Get_Array().size() < 2u || clock->Get_Array().size() > 4096u)
		{
			error = "Class selection clockKeys must contain 2..4096 samples.";
			return false;
		}

		phase.clockKeys.reserve(clock->Get_Array().size());

		// 판단 3. phase.clockKeys에 넣을 값은 clock->Get_Array()의 각 항목에서 가져온다.
		for (const auto& key : clock->Get_Array())
		{
			MovieData::CLOCK_KEY parsed;

			// 판단 3-1. phase.clockKeys에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
			if (!key.Is_Object() || !Number(key, "timeMs", parsed.timeMs) ||
				!Number(key, "sourceMs", parsed.sourceMs) || parsed.timeMs < 0. || parsed.timeMs > MAX_MS ||
				parsed.sourceMs < 0. || parsed.sourceMs > phase.durationMs ||
				(!phase.clockKeys.empty() &&
				 (parsed.timeMs <= phase.clockKeys.back().timeMs || parsed.sourceMs < phase.clockKeys.back().sourceMs)))
			{
				error = "Class selection clock must be finite, bounded and monotonic.";
				return false;
			}

			phase.clockKeys.push_back(parsed);
		}

		if (phase.clockKeys.front().timeMs != 0. || phase.clockKeys.front().sourceMs != 0. ||
			phase.clockKeys.back().sourceMs != phase.durationMs)
		{
			error = "Class selection clock must cover zero through the phase duration.";
			return false;
		}
	}

	return true;
}

// 호출 위치 · CMovieDataParser::Parse (out에 scene.intro 전달)
// phase의 값을 출력 참조 out로 옮긴다.
static bool ParsePhase(const DATA_JSON_VALUE* value, MovieData::PHASE& out, string& error)
{
	double duration = 0.;

	// 판단 1. value의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!value || !value->Is_Object() || !Number(*value, "durationMs", duration) || duration < 1. ||
		duration > MAX_MS || std::floor(duration) != duration)
	{
		error = "A class selection phase needs a bounded integer durationMs.";
		return false;
	}

	MovieData::PHASE phase;
	phase.durationMs = static_cast<uint32_t>(duration);

	const auto* ids = value->Find("instanceIds");

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 ids의 JSON 형식을 먼저 확인한다.
	if (!ids || !ids->Is_Array() || ids->Get_Array().empty() || ids->Get_Array().size() > 128u)
	{
		error = "A class selection phase needs 1..128 world sequence instances.";
		return false;
	}

	set<string> unique;

	// 판단 3. phase.instanceIds에 넣을 값은 ids->Get_Array()의 각 항목에서 가져온다.
	for (const auto& id : ids->Get_Array())
	{
		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 id의 JSON 형식을 먼저 확인한다.
		if (!id.Is_String() || !CWorldSequenceDocument::Is_ValidStableId(id.Get_String()) ||
			!unique.insert(id.Get_String()).second)
		{
			error = "Invalid or duplicated class selection instance ID.";
			return false;
		}

		phase.instanceIds.push_back(id.Get_String());
	}

	if (!CEffectRecoveryCamera::Parse(*value, true, phase.cameras, error))
	{
		return false;
	}

	uint32_t end = 0u;
	std::sort(
		phase.cameras.begin(),
		phase.cameras.end(),
		[](const auto& a, const auto& b)
		{
			return a.startMs < b.startMs;
		});

	for (const auto& camera : phase.cameras)
	{
		if (camera.muted || camera.modelRelative || camera.startMs != end ||
			camera.cue.iDurationMs > phase.durationMs - end)
		{
			error = "Class selection WORLD cameras must cover their phase without gaps or overlap.";
			return false;
		}

		end += camera.cue.iDurationMs;
	}

	if (end != phase.durationMs)
	{
		error = "Class selection cameras do not cover the complete phase.";
		return false;
	}

	// 판단 4. ParseMaterialsAndLights도 phase를 사용하므로 먼저 ParsePhaseClock의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Parse_PhaseClock(*value, phase, error))
	{
		return false;
	}

	if (!ParseMaterialsAndLights(*value, phase, error) || !ParseEffects(*value, phase, error))
	{
		return false;
	}

	out = std::move(phase);

	return true;
}

// 대표 호출 위치 · CClassSelectionPresentation::Initialize
// path 경로를 바이너리 스트림 file으로 열어 읽는다.
bool CMovieDataParser::Load(
	const std::filesystem::path& path, const string& areaId, vector<MovieData::SCENE>& scenes, string& error)
{
	error_code ec;
	const auto size = std::filesystem::file_size(path, ec);

	if (ec || size == 0u || size > 16u * 1024u * 1024u)
	{
		error = "Class selection cinematics are missing or exceed 16 MiB.";
		return false;
	}

	ifstream file(path, std::ios::binary);

	// 판단 1. limits.iMaximumBytes 갱신에 필요한 file의 조건을 먼저 확인한다. !file인 경우에는 false를 반환한다.
	if (!file)
	{
		error = "Cannot read class selection cinematics.";
		return false;
	}

	const string text(std::istreambuf_iterator<char>(file), {});
	DATA_JSON_VALUE root;
	DATA_JSON_PARSE_LIMITS limits;
	limits.iMaximumBytes = 16u * 1024u * 1024u;
	limits.iMaximumValues = 1000000u;

	return !file.bad() && CDataJson::Parse(text, root, error, limits) &&
		   CMovieDataParser::Parse(root, areaId, scenes, error);
}

bool CMovieDataParser::Parse(
	const DATA_JSON_VALUE& root, const string& areaId, vector<MovieData::SCENE>& out, string& error)
{
	string schema, area;
	double version = 0.;
	const auto* scenes = root.Find("scenes");

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!root.Is_Object() || !Text(root, "schema", schema) || schema != "lostark.class-selection-cinematics" ||
		!Number(root, "formatVersion", version) || version != 1. || !Text(root, "areaId", area) || area != areaId ||
		!scenes || !scenes->Is_Array() || scenes->Get_Array().size() > 32u)
	{
		error = "Invalid class selection cinematics header.";
		return false;
	}

	vector<MovieData::SCENE> staged;
	set<string> ids, classes;

	// 판단 2. scenes->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& value : scenes->Get_Array())
	{
		MovieData::SCENE scene;

		// 판단 2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!value.Is_Object() || !Text(value, "classId", scene.classId) || !Text(value, "sceneId", scene.sceneId) ||
			!CWorldSequenceDocument::Is_ValidStableId(scene.sceneId) || scene.classId.size() > 64u ||
			!classes.insert(scene.classId).second || !ids.insert(scene.sceneId).second ||
			!std::all_of(
				scene.classId.begin(),
				scene.classId.end(),
				[](unsigned char c)
				{
					return (c >= 'A' && c <= 'Z') || c == '_';
				}))
		{
			error = "Invalid or duplicated class selection scene identity.";
			return false;
		}

		if (const auto* repeat = value.Find("repeatMovie"))
		{
			// 판단 2-2. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 repeat의 JSON 형식을 먼저 확인한다.
			if (!repeat->Is_Boolean())
			{
				error = "Class selection repeatMovie must be boolean.";
				return false;
			}

			scene.repeatMovie = repeat->Get_Boolean();
		}

		if (const auto* background = value.Find("backgroundAreaId"))
		{
			if (!background->Is_String() || !Is_ValidBackgroundArea(background->Get_String()))
			{
				error = "Invalid class selection background Area for " + scene.classId + ".";
				return false;
			}

			scene.backgroundAreaId = background->Get_String();
		}

		if (!ParsePhase(value.Find("intro"), scene.intro, error) || !ParsePhase(value.Find("loop"), scene.loop, error))
		{
			return false;
		}

		if (const auto* hold = value.Find("holdAfterCameraId"))
		{
			if (!hold->Is_String() || !CWorldSequenceDocument::Is_ValidStableId(hold->Get_String()))
			{
				error = "Class selection holdAfterCameraId must be a stable intro camera ID.";
				return false;
			}

			scene.holdAfterCameraId = hold->Get_String();

			if (std::none_of(
					scene.intro.cameras.begin(),
					scene.intro.cameras.end(),
					[&](const EFFECT_CAMERA_ROW& row)
					{
						return row.id == scene.holdAfterCameraId;
					}))
			{
				error = "Class selection holdAfterCameraId does not reference an intro camera.";
				return false;
			}
		}

		if (const auto* excluded = value.Find("excludedWorldObjectIds"))
		{
			if (!excluded->Is_Array() || excluded->Get_Array().size() > 4096u)
			{
				error = "Movie WORLD exclusions must be a bounded array of stable object IDs.";
				return false;
			}

			set<string> unique;

			// 판단 2-3. scene.excludedWorldObjectIds에 넣을 값은 excluded->Get_Array()의 각 항목에서 가져온다.
			for (const auto& id : excluded->Get_Array())
			{
				// 판단 2-3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 id의 JSON 형식을 먼저 확인한다.
				if (!id.Is_String() || !CWorldSequenceDocument::Is_ValidStableId(id.Get_String()) ||
					!unique.insert(id.Get_String()).second)
				{
					error = "Invalid or duplicate Movie WORLD exclusion.";
					return false;
				}

				scene.excludedWorldObjectIds.push_back(id.Get_String());
			}
		}

		staged.push_back(std::move(scene));
	}

	out = std::move(staged);
	error.clear();

	return true;
}

// 장면과 기본 배경 모두 같은 Area ID 규칙으로 확인한 뒤 레벨에 전달한다.
bool CMovieDataParser::Is_ValidBackgroundArea(const string& value)
{
	return value.size() <= 64u && value != "." && value != ".." && CWorldSequenceDocument::Is_ValidStableId(value);
}

NS_END
