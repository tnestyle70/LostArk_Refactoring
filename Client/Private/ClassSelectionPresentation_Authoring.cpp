// 캐릭터 선택 Movie와 연결된 World 문서의 편집·검증·이력 복원·동시 저장 병합 및 게시를 처리한다.

#include "ClassSelectionPresentation.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "MovieDataParser.h"
#include "ToolProcessRunner.h"
#include "ProjectDataRoot.h"
#include "Loading_MapCatalog.h"
#include "GameInstance.h"
#include "RuntimeAssetRoot.h"
#include <locale>

NS_BEGIN(Client)

using Json = DATA_JSON_VALUE;
using Path = vector<variant<string, size_t>>;

// 대표 호출 위치 · Find
// key로 지정한 JSON 값을 문자열 형식으로 읽는다.
static string Text(const Json& value, const char* key)
{
	const auto* child = value.Find(key);

	return child && child->Is_String() ? child->Get_String() : string{};
}

// 대표 호출 위치 · CClassSelectionPresentation::Capture_AuthoringHistory (value에 m_Authoring->manifest 전달)
// 직업 선택 저작 문서를 고정 로캘의 출력 스트림으로 직렬화해 저장 문자열을 만든다.
static string Serialize(const Json& value)
{
	ostringstream stream;
	stream.imbue(std::locale::classic());
	stream << std::setprecision(17);

	const auto write = [&](const auto& self, const Json& item) -> void
	{
		switch (item.Get_Type())
		{
		case DATA_JSON_TYPE::NULL_VALUE:
			stream << "null";
			break;
		case DATA_JSON_TYPE::BOOLEAN:
			stream << (item.Get_Boolean() ? "true" : "false");
			break;
		case DATA_JSON_TYPE::NUMBER:
			stream << item.Get_Number();
			break;
		case DATA_JSON_TYPE::STRING:
			stream << '"' << CDataJson::Escape(item.Get_String()) << '"';
			break;
		case DATA_JSON_TYPE::ARRAY:
			stream << '[';
			for (size_t i = 0; i < item.Get_Array().size(); ++i)
			{
				if (i)
				{
					stream << ',';
				}

				self(self, item.Get_Array()[i]);
			}
			stream << ']';
			break;
		case DATA_JSON_TYPE::OBJECT:
			stream << '{';
			{
				bool first = true;

				// 판단 1. item.Get_Object()의 각 [key, child]를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
				for (const auto& [key, child] : item.Get_Object())
				{
					if (!first)
					{
						stream << ',';
					}

					first = false;
					stream << '"' << CDataJson::Escape(key) << "\":";
					self(self, child);
				}
			}
			stream << '}';
			break;
		}
	};

	write(write, value);

	return stream.str();
}

// 대표 호출 위치 · CClassSelectionPresentation::Set_RepeatMovie (a에 m_Authoring->manifest 전달)
static bool Equal(const Json& a, const Json& b)
{
	// 판단 1. a.Get_Type() 값이 b.Get_Type()와 다른 경우 false를 반환한다. b에서 key에 대응하는 항목을 찾는다.
	if (a.Get_Type() != b.Get_Type())
	{
		return false;
	}

	switch (a.Get_Type())
	{
	case DATA_JSON_TYPE::NULL_VALUE:
		return true;
	case DATA_JSON_TYPE::BOOLEAN:
		return a.Get_Boolean() == b.Get_Boolean();
	case DATA_JSON_TYPE::NUMBER:
		return a.Get_Number() == b.Get_Number();
	case DATA_JSON_TYPE::STRING:
		return a.Get_String() == b.Get_String();
	case DATA_JSON_TYPE::ARRAY:
		if (a.Get_Array().size() != b.Get_Array().size())
		{
			return false;
		}
		for (size_t i = 0; i < a.Get_Array().size(); ++i)
		{
			if (!Equal(a.Get_Array()[i], b.Get_Array()[i]))
			{
				return false;
			}
		}
		return true;
	case DATA_JSON_TYPE::OBJECT:
		if (a.Get_Object().size() != b.Get_Object().size())
		{
			return false;
		}
		for (const auto& [key, child] : a.Get_Object())
		{
			const auto* other = b.Find(key);

			if (!other || !Equal(child, *other))
			{
				return false;
			}
		}
		return true;
	}

	return false;
}

// 대표 호출 위치 · CClassSelectionPresentation::Set_RepeatMovie (object에 m_Authoring->manifest 전달)
// std::move(fields), object.Get_ObjectInsertionOrder()를 Json::Object에 넘긴다.
static Json Set(const Json& object, const string& key, Json value)
{
	auto fields = object.Get_Object();
	fields[key] = std::move(value);

	return Json::Object(std::move(fields), object.Get_ObjectInsertionOrder());
}

// live 편집은 기존 TRS 채널만 바꾼다. 시간·표시·행 구조 편집은 전체 admission 경로에 남긴다.
// 호출 위치 · CClassSelectionPresentation::Apply_AuthoringBox (before에 before.value 전달)
static bool Is_ModelTransformOnlyEdit(const Json& before, const Json& after)
{
	const auto* previous = before.Find("keys");
	const auto* candidate = after.Find("keys");

	if (!before.Is_Object() || !after.Is_Object() || !previous || !candidate || !previous->Is_Array() ||
		!candidate->Is_Array() || previous->Get_Array().size() != candidate->Get_Array().size() ||
		!Equal(before, Set(after, "keys", *previous)))
	{
		return false;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0; i < previous->Get_Array().size(); ++i)
	{
		const auto& oldKey = previous->Get_Array()[i];
		auto newKey = candidate->Get_Array()[i];

		if (!oldKey.Is_Object() || !newKey.Is_Object())
		{
			return false;
		}

		for (const char* channel : {"positionOffset", "rotationQuaternion", "scaleMultiplier"})
		{
			const auto* value = oldKey.Find(channel);

			// 판단 1-1. Set도 channel를 사용하므로 먼저 Find의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!value || !newKey.Find(channel))
			{
				return false;
			}

			newKey = Set(newKey, channel, *value);
		}

		if (!Equal(oldKey, newKey))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CClassSelectionPresentation::Apply_AuthoringBox 내부 람다
static bool Same_ModelTransformTrack(const WORLD_SEQUENCE_TRACK& left, const WORLD_SEQUENCE_TRACK& right)
{
	// 판단 1. 저작 snapshot과 실행 사본이 같은 track을 소비할 때만 live 교체를 허용한다.
	if (left.slotId != right.slotId || left.keys.size() != right.keys.size())
	{
		return false;
	}

	for (size_t i = 0; i < left.keys.size(); ++i)
	{
		const auto& a = left.keys[i];
		const auto& b = right.keys[i];

		if (a.timeMs != b.timeMs || a.visible != b.visible ||
			!XMVector3Equal(XMLoadFloat3(&a.positionOffset), XMLoadFloat3(&b.positionOffset)) ||
			!XMVector4Equal(XMLoadFloat4(&a.rotationQuaternion), XMLoadFloat4(&b.rotationQuaternion)) ||
			!XMVector3Equal(XMLoadFloat3(&a.scaleMultiplier), XMLoadFloat3(&b.scaleMultiplier)))
		{
			return false;
		}
	}

	return true;
}

// 표시 구간을 옮기기 전에 원곡선을 나눈다. 에르미트 곡선의 값과
// 도함수를 삽입해 나눈 양쪽 구간이 기존 모양을 유지하게 한다.
// 호출 위치 · RetimeEffectCurve
static Json EffectCurveSample(const vector<Json>& keys, const double time)
{
	const auto at = [](const Json& key)
	{
		return key.Find("timeMs")->Get_Number();
	};
	const auto right = std::lower_bound(
		keys.begin(),
		keys.end(),
		time,
		[&](const Json& key, double value)
		{
			return at(key) < value;
		});

	// 판단 1. keys의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (right != keys.end() && at(*right) == time)
	{
		return *right;
	}

	const auto& a = right == keys.begin() ? keys.front() : *(right - 1);
	const auto& b = right == keys.end() ? keys.back() : *right;
	const double seconds = (at(b) - at(a)) * .001;
	const double u = seconds > 0. ? (time - at(a)) * .001 / seconds : 0.;
	Json result = Json::Object({{"timeMs", Json::Number(time)}});

	if (a.Find("sourceMs"))
	{
		return Set(
			result,
			"sourceMs",
			Json::Number(
				a.Find("sourceMs")->Get_Number() +
				u * (b.Find("sourceMs")->Get_Number() - a.Find("sourceMs")->Get_Number())));
	}

	if (a.Find("position"))
	{
		for (const auto* field : {"position", "scale"})
		{
			auto values = a.Find(field)->Get_Array();
			const auto& other = b.Find(field)->Get_Array();

			for (size_t i = 0; i < values.size(); ++i)
			{
				values[i] = Json::Number(values[i].Get_Number() + u * (other[i].Get_Number() - values[i].Get_Number()));
			}

			result = Set(result, field, Json::Array(std::move(values)));
		}

		const auto quaternion = [](const Json& key)
		{
			const auto& values = key.Find("rotationQuaternion")->Get_Array();

			return XMQuaternionNormalize(XMVectorSet(
				static_cast<float>(values[0].Get_Number()),
				static_cast<float>(values[1].Get_Number()),
				static_cast<float>(values[2].Get_Number()),
				static_cast<float>(values[3].Get_Number())));
		};
		XMFLOAT4 rotation;

		XMStoreFloat4(
			&rotation,
			XMQuaternionNormalize(XMQuaternionSlerp(quaternion(a), quaternion(b), static_cast<float>(u))));
		return Set(
			result,
			"rotationQuaternion",
			Json::Array(
				{Json::Number(rotation.x),
				 Json::Number(rotation.y),
				 Json::Number(rotation.z),
				 Json::Number(rotation.w)}));
	}

	const string mode = seconds > 0. ? Text(a, "interpolation") : "CONSTANT";
	auto values = a.Find("value")->Get_Array(), tangents = values;

	for (size_t i = 0; i < values.size(); ++i)
	{
		const double p = values[i].Get_Number(), q = b.Find("value")->Get_Array()[i].Get_Number();
		double value = p, derivative = 0.;

		if (mode == "LINEAR")
		{
			value += u * (q - p);
			derivative = (q - p) / seconds;
		}
		else if (mode == "CUBIC")
		{
			const double leave = a.Find("leaveTangent")->Get_Array()[i].Get_Number();
			const double arrive = b.Find("arriveTangent")->Get_Array()[i].Get_Number();
			const double u2 = u * u, u3 = u2 * u;
			value = (2. * u3 - 3. * u2 + 1.) * p + (u3 - 2. * u2 + u) * seconds * leave + (-2. * u3 + 3. * u2) * q +
					(u3 - u2) * seconds * arrive;
			derivative = ((6. * u2 - 6. * u) * p + (-6. * u2 + 6. * u) * q) / seconds +
						 (3. * u2 - 4. * u + 1.) * leave + (3. * u2 - 2. * u) * arrive;
		}

		values[i] = Json::Number(value);
		tangents[i] = Json::Number(derivative);
	}

	result = Set(Set(result, "value", Json::Array(std::move(values))), "interpolation", Json::String(mode));
	result = Set(result, "arriveTangent", Json::Array(tangents));

	return Set(result, "leaveTangent", Json::Array(std::move(tangents)));
}

// 호출 위치 · CClassSelectionPresentation::Edit_AuthoringTiming 내부 람다
static bool RetimeEffectCurve(
	const Json& curve,
	const double oldStart,
	const double oldEnd,
	const double start,
	const double end,
	const double duration,
	Json& result)
{
	const auto& original = curve.Get_Array();
	auto keys = original;
	const auto at = [](const Json& key)
	{
		return key.Find("timeMs")->Get_Number();
	};
	const bool parameter = original.front().Find("value") != nullptr;

	for (const double time : {0., oldStart, oldEnd, duration})
	{
		const auto insertion = std::lower_bound(
			keys.begin(),
			keys.end(),
			time,
			[&](const Json& key, double value)
			{
				return at(key) < value;
			});

		if (insertion == keys.end() || at(*insertion) != time)
		{
			keys.insert(insertion, EffectCurveSample(original, time));
		}
	}

	// 판단 1. 저작 키 범위를 벗어난 시간에는 런타임이 매개변수의 마지막 값을 유지한다.
	if (parameter && at(original.back()) < duration)
	{
		for (auto& key : keys)
		{
			if (at(key) == at(original.back()))
			{
				key = Set(key, "interpolation", Json::String("CONSTANT"));
			}
		}
	}

	keys.erase(
		std::remove_if(
			keys.begin(),
			keys.end(),
			[&](const Json& key)
			{
				return (start == 0. && at(key) < oldStart) || (end == duration && at(key) > oldEnd);
			}),
		keys.end());

	const auto map = [&](double time)
	{
		if (time == oldStart)
		{
			return start;
		}

		if (time == oldEnd)
		{
			return end;
		}

		if (time == 0.)
		{
			return 0.;
		}

		if (time == duration)
		{
			return duration;
		}

		if (time < oldStart)
		{
			return time * start / oldStart;
		}

		if (time <= oldEnd)
		{
			return start + (time - oldStart) * (end - start) / (oldEnd - oldStart);
		}

		return end + (time - oldEnd) * (duration - end) / (duration - oldEnd);
	};
	const auto scaleTangent = [](Json& key, const char* field, const double scale)
	{
		auto values = key.Find(field)->Get_Array();

		for (auto& value : values)
		{
			value = Json::Number(value.Get_Number() * scale);
		}

		key = Set(key, field, Json::Array(std::move(values)));
	};
	auto moved = keys;

	for (size_t i = 0; i < keys.size(); ++i)
	{
		const double time = map(at(keys[i]));

		// 판단 2. time가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(time) || time < 0. || time > duration || (i && time <= at(moved[i - 1])))
		{
			return false;
		}

		moved[i] = Set(moved[i], "timeMs", Json::Number(time));

		if (parameter)
		{
			scaleTangent(
				moved[i],
				"arriveTangent",
				i ? (at(keys[i]) - at(keys[i - 1])) / (time - map(at(keys[i - 1]))) : 0.);
			scaleTangent(
				moved[i],
				"leaveTangent",
				i + 1 < keys.size() ? (at(keys[i + 1]) - at(keys[i])) / (map(at(keys[i + 1])) - time) : 0.);
		}
	}

	const auto plateau = [&](const Json& key, double time)
	{
		// 새 끝점에는 보간한 값을 쓰고 기존 키의 고정 ID를 복제하지 않는다.
		auto value = EffectCurveSample(vector<Json>{key}, time);

		return parameter ? Set(value, "interpolation", Json::String("CONSTANT")) : value;
	};

	if (at(moved.front()) > 0.)
	{
		moved.insert(moved.begin(), plateau(moved.front(), 0.));
	}

	if (at(moved.back()) < duration)
	{
		auto final = plateau(moved.back(), duration);

		if (parameter)
		{
			moved.back() = Set(moved.back(), "interpolation", Json::String("CONSTANT"));
		}

		moved.push_back(std::move(final));
	}

	result = Json::Array(std::move(moved));

	return true;
}

// 대표 호출 위치 · CClassSelectionPresentation::Apply_AuthoringBox (root에 m_Authoring->world 전달)
// step에 std::string 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다.
static const Json* At(const Json& root, const Path& path)
{
	// 판단 1. 다른 형식에는 result를 반환한다.
	const Json* result = &root;

	for (const auto& step : path)
	{
		if (const auto* name = std::get_if<string>(&step))
		{
			result = result->Find(*name);
		}
		else
		{
			const size_t index = std::get<size_t>(step);
			result = result->Is_Array() && index < result->Get_Array().size() ? &result->Get_Array()[index] : nullptr;
		}

		if (!result)
		{
			return nullptr;
		}
	}

	return result;
}

// 대표 호출 위치 · CClassSelectionPresentation::Apply_AuthoringBox (value에 m_Authoring->manifest 전달)
// 입력 value를 Set에 전달한다.
static Json Replace(const Json& value, const Path& path, size_t depth, const Json& replacement)
{
	if (depth == path.size())
	{
		return replacement;
	}

	// 판단 1. Get_Array 호출에 필요한 path의 조건을 먼저 확인한다. const auto* name = std::get_if<string>(&path[depth])인
	// 경우에는 이 호출을 끝낸다.
	if (const auto* name = std::get_if<string>(&path[depth]))
	{
		return Set(
			value,
			*name,
			depth + 1u == path.size() ? replacement : Replace(*value.Find(*name), path, depth + 1u, replacement));
	}

	auto items = value.Get_Array();
	const size_t index = std::get<size_t>(path[depth]);
	items[index] = Replace(items[index], path, depth + 1u, replacement);

	return Json::Array(std::move(items));
}

// 호출 위치 · Resolve (value에 box.classId 전달)
// 입력 JSON 값을 배열 형식으로 읽는다.
static size_t Find(const Json* array, const char* key, const string& value)
{
	// 판단 1. array의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
	if (array && array->Is_Array())
	{
		// 판단 1-1. 조건을 만족한 시점의 반환값은 i이다. 끝까지 순회한 뒤의 반환값은 SIZE_MAX이다.
		for (size_t i = 0; i < array->Get_Array().size(); ++i)
		{
			if (Text(array->Get_Array()[i], key) == value)
			{
				return i;
			}
		}
	}

	return SIZE_MAX;
}

// 대표 호출 위치 · CClassSelectionPresentation::Get_AuthoringBox
// manifest에서 "scenes" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
static bool Resolve(
	const Json& manifest,
	const Json& world,
	const CWorldSequenceDocument& document,
	const CLASS_MOVIE_AUTHORING_BOX& box,
	bool& worldSource,
	Path& path)
{
	const size_t scene = Find(manifest.Find("scenes"), "classId", box.classId);

	if (scene == SIZE_MAX)
	{
		return false;
	}

	Path phasePath{string("scenes"), scene, string(box.loop ? "loop" : "intro")};
	const auto* phase = At(manifest, phasePath);

	// 판단 1. phase의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!phase)
	{
		return false;
	}

	worldSource = false;

	const char* collection = box.kind == "Camera"   ? "cameras"
							 : box.kind == "Effect" ? "effects"
							 : box.kind == "Light"  ? "lights"
													: nullptr;
	const char* identity = box.kind == "Camera" ? "cameraId" : box.kind == "Effect" ? "effectId" : "lightId";

	if (collection)
	{
		const size_t index = Find(phase->Find(collection), identity, box.boxId);

		if (index == SIZE_MAX)
		{
			return false;
		}

		path = phasePath;
		path.emplace_back(string(collection));
		path.emplace_back(index);
		return true;
	}

	if (box.kind == "Time Control")
	{
		path = std::move(phasePath);
		return box.boxId == "movie-clock";
	}

	if (box.kind == "Material")
	{
		const auto* tracks = phase->Find("materialTracks");

		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 tracks의 JSON 형식을 먼저 확인한다.
		if (!tracks || !tracks->Is_Array())
		{
			return false;
		}

		for (size_t i = 0; i < tracks->Get_Array().size(); ++i)
		{
			const auto& track = tracks->Get_Array()[i];
			const auto* curves = track.Find("curves");

			if (!curves || !curves->Is_Array())
			{
				continue;
			}

			// 판단 3. path에 넣을 값은 curves->Get_Array()의 각 항목에서 가져온다.
			for (const auto& curve : curves->Get_Array())
			{
				if (Text(track, "instanceId") + "." + Text(track, "slotId") + "." + Text(curve, "parameter") ==
					box.boxId)
				{
					path = phasePath;
					path.emplace_back(string("materialTracks"));
					path.emplace_back(i);
					return true;
				}
			}
		}

		return false;
	}

	const auto* instances = phase->Find("instanceIds");

	if (!instances || !instances->Is_Array())
	{
		return false;
	}

	for (const auto& id : instances->Get_Array())
	{
		if (!id.Is_String())
		{
			continue;
		}

		const auto* instance = document.Find_Instance(id.Get_String());
		const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

		if (!sequence)
		{
			continue;
		}

		const size_t templateIndex = Find(world.Find("templates"), "sequenceId", instance->templateId);

		if (templateIndex == SIZE_MAX)
		{
			continue;
		}

		Path templatePath{string("templates"), templateIndex};
		const auto* raw = At(world, templatePath);
		auto accept = [&](const char* field, size_t index)
		{
			path = templatePath;
			path.emplace_back(string(field));
			path.emplace_back(index);
			worldSource = true;
			return At(world, path) != nullptr;
		};

		if (box.kind == "World Model")
		{
			for (const auto& track : sequence->tracks)
			{
				if (CLASS_MOVIE_TIMELINE::Make_ModelBoxId(id.Get_String(), track.slotId) == box.boxId)
				{
					return accept("tracks", Find(raw->Find("tracks"), "slotId", track.slotId));
				}
			}
		}

		if (box.kind == "Animation")
		{
			for (size_t i = 0; i < sequence->animationTracks.size(); ++i)
			{
				if (id.Get_String() + ".animation." + std::to_string(i) == box.boxId)
				{
					return accept("animationTracks", i);
				}
			}
		}

		if (box.kind == "Sound")
		{
			for (const auto& track : sequence->soundTracks)
			{
				if (id.Get_String() + "." + track.soundTrackId == box.boxId)
				{
					return accept("soundTracks", Find(raw->Find("soundTracks"), "soundTrackId", track.soundTrackId));
				}
			}
		}
	}

	return false;
}

// Get_AuthoringBox와 Apply가 같은 원본 행을 읽는다. movie-clock의 생략된 키는 편집기에서만 양 끝 키로 보여 준다.
static Json Read_Row(const Json& root, const Path& path, const string& kind)
{
	const auto* value = At(root, path);

	// 판단 1. value의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!value)
	{
		return Json::Null();
	}

	if (kind != "Time Control")
	{
		return *value;
	}

	if (const auto* keys = value->Find("clockKeys"))
	{
		return *keys;
	}

	const auto key = [](const double timeMs)
	{
		return Json::Object({{"timeMs", Json::Number(timeMs)}, {"sourceMs", Json::Number(timeMs)}});
	};

	return Json::Array({key(0.), key(value->Find("durationMs")->Get_Number())});
}

// 대표 호출 위치 · Merge
// value가 JSON 객체가 아닌 경우 빈 값을 반환한다.
static string Identity(const Json& value)
{
	if (!value.Is_Object())
	{
		return {};
	}

	string result;

	// 판단 1. 캐릭터·시퀀스·객체 리소스는 식별자의 필드명이 다르다. 문서 종류가 제공하는 비어 있지 않은 ID를 찾아 비교에 사용한다.
	for (const auto* name :
		 {"classId",
		  "sequenceId",
		  "objectId",
		  "cameraId",
		  "effectId",
		  "lightId",
		  "soundTrackId",
		  "keyId",
		  "instanceId",
		  "slotId",
		  "materialName",
		  "parameter"})
	{
		const auto text = Text(value, name);

		if (!text.empty())
		{
			result += string(name) + "=" + text + "\n";
		}
	}

	return result;
}

// 저작 고정 ID를 기준으로 병합한다. 키마다 ID가 없는 배열은 한
// 필드로 취급해 동시 변경 시 배열 위치를 추측하지 않고 충돌로 처리한다.
// 대표 호출 위치 · CClassSelectionPresentation::Save_Authoring (baseline에 m_Authoring->manifestBase 전달)
static bool Merge(
	const Json& baseline, const Json& draft, const Json& latest, Json& out, string& status, const string& path)
{
	if (Equal(baseline, draft))
	{
		out = latest;
		return true;
	}

	if (Equal(baseline, latest) || Equal(draft, latest))
	{
		out = draft;
		return true;
	}

	// 판단 1. baseline의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
	if (baseline.Is_Object() && draft.Is_Object() && latest.Is_Object())
	{
		auto fields = latest.Get_Object();
		set<string> names;

		for (const auto& [name, unused] : baseline.Get_Object())
		{
			names.insert(name);
		}

		for (const auto& [name, unused] : draft.Get_Object())
		{
			names.insert(name);
		}

		for (const auto& name : names)
		{
			const auto* a = baseline.Find(name);
			const auto* b = draft.Find(name);
			const auto* c = latest.Find(name);

			if (a && b && Equal(*a, *b))
			{
				continue;
			}

			if (!a)
			{
				if (!c || (b && Equal(*b, *c)))
				{
					if (b)
					{
						fields[name] = *b;
					}

					continue;
				}

				status = "Movie source field was added concurrently: " + path + "/" + name;
				return false;
			}

			if (!b)
			{
				if (!c || Equal(*a, *c))
				{
					fields.erase(name);
					continue;
				}

				status = "Movie source field changed before deletion: " + path + "/" + name;
				return false;
			}

			if (!c)
			{
				status = "Edited movie source field was removed concurrently: " + path + "/" + name;
				return false;
			}

			Json merged;

			if (!Merge(*a, *b, *c, merged, status, path + "/" + name))
			{
				return false;
			}

			fields[name] = std::move(merged);
		}

		out = Json::Object(std::move(fields), latest.Get_ObjectInsertionOrder());
		return true;
	}

	if (baseline.Is_Array() && draft.Is_Array() && latest.Is_Array())
	{
		map<string, const Json*> a, b;
		set<string> live;
		bool stable = true;

		for (const auto& item : baseline.Get_Array())
		{
			const auto id = Identity(item);
			stable &= !id.empty() && a.emplace(id, &item).second;
		}

		for (const auto& item : draft.Get_Array())
		{
			const auto id = Identity(item);
			stable &= !id.empty() && b.emplace(id, &item).second;
		}

		for (const auto& item : latest.Get_Array())
		{
			const auto id = Identity(item);
			stable &= !id.empty() && live.insert(id).second;
		}

		if (stable && a.size() == b.size() &&
			std::all_of(
				a.begin(),
				a.end(),
				[&](const auto& item)
				{
					return b.contains(item.first);
				}))
		{
			auto items = latest.Get_Array();

			for (auto& item : items)
			{
				const auto id = Identity(item);

				if (a.contains(id) && !Merge(*a[id], *b[id], item, item, status, path + "/" + id))
				{
					return false;
				}
			}

			for (const auto& [id, old] : a)
			{
				if (!live.contains(id) && !Equal(*old, *b[id]))
				{
					status = "Edited movie row was removed concurrently: " + path + "/" + id;
					return false;
				}
			}

			out = Json::Array(std::move(items));
			return true;
		}
	}

	status = "Movie source field changed concurrently: " + path;

	return false;
}

// 대표 호출 위치 · CClassSelectionPresentation::Begin_Authoring (json에 staged->manifest 전달)
// path 경로를 바이너리 스트림 file으로 열어 읽는다.
static bool Read(const std::filesystem::path& path, string& bytes, Json& json, string& status)
{
	error_code error;
	const auto size = std::filesystem::file_size(path, error);

	if (error || !size || size > 16u * 1024u * 1024u)
	{
		status = "Movie authoring source is unavailable or exceeds 16 MiB: " + path.generic_string();
		return false;
	}

	ifstream file(path, std::ios::binary);
	bytes.assign(std::istreambuf_iterator<char>(file), {});

	if (!file || bytes.size() != size)
	{
		status = "Movie authoring source changed while reading.";
		return false;
	}

	return CDataJson::Parse(bytes, json, status);
}

// 대표 호출 위치 · CClassSelectionPresentation::Save_Authoring (반환값을 paths에 저장)
// CProjectDataRoot::Resolve에 L"Camera/ClassSelection.cinematics.json"를 인자로 전달한다.
static array<std::filesystem::path, 2> SourcePaths(const string& area)
{
	return {
		CProjectDataRoot::Resolve(L"Camera/ClassSelection.cinematics.json"),
		CProjectDataRoot::Resolve(std::filesystem::path("Maps/Authoring") / area / (area + ".worldsequences.json"))};
}

// 대표 호출 위치 · CClassSelectionPresentation::Save_Authoring (manifest에 m_Authoring->manifestBase 전달)
// 기준 manifest·world 문서와 실제 원본 두 개를 각각 비교해 같은 저장본인지 확인한다.
static bool SourcesMatch(
	const array<std::filesystem::path, 2>& paths, const Json& manifest, const Json& world, string& status)
{
	const Json* expected[]{&manifest, &world};

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t i = 0; i < 2; ++i)
	{
		string bytes;
		Json current;

		// 판단 1-1. Equal도 current를 사용하므로 먼저 Read의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Read(paths[i], bytes, current, status))
		{
			return false;
		}

		if (!Equal(current, *expected[i]))
		{
			status =
				"Movie sources changed on disk. Save to reconcile the source before publishing; the draft is preserved.";
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CClassSelectionPresentation::Save_Authoring (source에 m_Authoring->document 전달)
// path, source.Get_AreaId(), placements를 published.Load에 전달하고 이 단계의 결과를 호출자에게 반환한다.
static bool MatchesPublishedWorld(const CWorldSequenceDocument& source, const CWorldSequencePlayer::TARGET_SET& targets)
{
	const auto path = CMapAssetCatalog::Get_MapDataRoot() / (source.Get_AreaId() + ".worldsequences.json");
	WORLD_SEQUENCE_PLACEMENT_MAP placements;
	WORLD_SEQUENCE_DEPLOY_MAP deploy;
	CWorldSequencePlayer::Collect_ValidationTargets(targets, placements, deploy);
	CWorldSequenceDocument published;
	string status;

	return published.Load_Runtime(path, source.Get_AreaId(), placements, deploy, status) &&
		   source.Is_Equivalent(published);
}

// CClassSelectionPresentation::Save_Authoring에서 지역 선언에 쓰는 형식이다.
struct WriterLock final
{
	// 호출 위치 · CClassSelectionPresentation::Save_Authoring
	// 저작 문서 경로에 .writer.lock을 붙여 배타적 잠금 파일을 새로 연다. 다른 작성자가 이미 잠갔거나 파일 생성에 실패하면 false를 반환한다.
	bool Open(const std::filesystem::path& path)
	{
		handle = CreateFileW(
			(path.wstring() + L".writer.lock").c_str(),
			GENERIC_READ | GENERIC_WRITE,
			0,
			nullptr,
			CREATE_NEW,
			FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
			nullptr);
		return handle != INVALID_HANDLE_VALUE;
	}
	HANDLE handle = INVALID_HANDLE_VALUE;

public:
	// 객체의 수명이 끝날 때 handle에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~WriterLock()
	{
		if (handle != INVALID_HANDLE_VALUE)
		{
			CloseHandle(handle);
		}
	}
};

// 호출 위치 · CClassSelectionPresentation::Save_Authoring
// file 값을 static_cast<bool>에 전달해 호출자가 사용할 결과 형식으로 변환한다.
static bool Write(const std::filesystem::path& path, const string& bytes)
{
	ofstream file(path, std::ios::binary | std::ios::trunc);
	file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
	file.flush();

	return static_cast<bool>(file);
}

// staged의 내용을 m_Authoring로 이동해 보관한다. 입력 status를 Validate_Authoring에 전달한다.
bool CClassSelectionPresentation::Begin_Authoring(string& status)
{
	if (m_Authoring)
	{
		return true;
	}

	const auto paths = SourcePaths(m_Resources.Get_Document().Get_AreaId());
	auto staged = std::make_unique<AUTHORING_STATE>();
	string bytes;

	// 판단 1. CClassSelectionPresentation::Get_AuthoringBox에서 이 반환값을 받으면 staged.value 단계에 들어가기 전에 반환한다.
	if (!Read(paths[0], bytes, staged->manifest, status) || !Read(paths[1], bytes, staged->world, status) ||
		!Validate_Authoring(staged->manifest, staged->world, staged->scenes, staged->document, status))
	{
		return false;
	}

	staged->manifestBase = staged->manifest;
	staged->worldBase = staged->world;
	staged->needsPublish = !MatchesPublishedWorld(staged->document, m_Targets);
	staged->status = "Movie source draft ready. Apply edits to preview them; opening a row preserves playback.";
	m_Authoring = std::move(staged);
	m_Timelines.clear();

	return true;
}

// 저작 상태에 진입한 뒤 직업·박스 종류와 ID에 맞는 내용을 임시로 읽어 완성된 박스만 out에 넘긴다.
bool CClassSelectionPresentation::Get_AuthoringBox(
	const string& classId,
	const bool loop,
	const string& kind,
	const string& boxId,
	CLASS_MOVIE_AUTHORING_BOX& out,
	string& status)
{
	if (!Begin_Authoring(status))
	{
		return false;
	}

	CLASS_MOVIE_AUTHORING_BOX staged{classId, kind, boxId, loop, m_Authoring->generation};
	bool world = false;
	Path path;

	// 판단 1. ReadRow도 path를 사용하므로 먼저 Resolve의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve(m_Authoring->manifest, m_Authoring->world, m_Authoring->document, staged, world, path))
	{
		status =
			"This background belongs to the Map editor. Select a movie actor, camera, effect, material, light, sound or clock row.";
		return false;
	}

	staged.value = Read_Row(world ? m_Authoring->world : m_Authoring->manifest, path, kind);
	out = std::move(staged);
	status.clear();

	return true;
}

// 호출 위치 · CClassSelectionPresentation::Edit_AuthoringTiming
bool CClassSelectionPresentation::Apply_AuthoringBox(
	const CLASS_MOVIE_AUTHORING_BOX& before, const Json& replacement, string& status)
{
	// 판단 1. m_Authoring의 멤버 manifest에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Authoring || before.generation != m_Authoring->generation)
	{
		status = "The movie changed after this row was opened. Reopen the row before applying.";
		return false;
	}

	bool world = false;
	Path path;

	if (!Resolve(m_Authoring->manifest, m_Authoring->world, m_Authoring->document, before, world, path) ||
		!Equal(before.value, Read_Row(world ? m_Authoring->world : m_Authoring->manifest, path, before.kind)) ||
		Identity(before.value) != Identity(replacement))
	{
		status = "Movie row identity changed; the existing draft was preserved.";
		return false;
	}

	// 판단 2. 수치 드래그는 현재 재생 시계·클론을 유지한 채 같은 TRS track만 교체한다.
	// renderer가 읽는 active subset도 갱신해야 정지 상태에서 즉시 바뀐 pose가 보인다.
	if (before.kind == "World Model" && world && Is_ModelTransformOnlyEdit(before.value, replacement))
	{
		Path templatePath = path;
		templatePath.resize(2u);

		const auto* rawTemplate = At(m_Authoring->world, templatePath);
		const string sequenceId = rawTemplate ? Text(*rawTemplate, "sequenceId") : string{};
		auto* sequence = m_Authoring->document.Find_Template(sequenceId);

		// 판단 2-1. sequence의 멤버 durationMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!sequence)
		{
			status = "Movie model track changed; reopen this model.";
			return false;
		}

		WORLD_SEQUENCE_TRACK candidate;

		if (!CWorldSequenceDocument::Parse_TransformTrack(replacement, sequence->durationMs, candidate, status))
		{
			return false;
		}

		auto authored = std::find_if(
			sequence->tracks.begin(),
			sequence->tracks.end(),
			[&](const auto& track)
			{
				return track.slotId == candidate.slotId;
			});

		// 판단 2-2. sequence->tracks의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (authored == sequence->tracks.end())
		{
			status = "Movie model slot changed; reopen this model.";
			return false;
		}

		const WORLD_SEQUENCE_TRACK previous = *authored;
		const auto matches = [&](const CWorldSequencePlayer& player)
		{
			const auto* current = player.Get_Document().Find_Template(sequenceId);

			// 판단 2-3. current의 멤버 tracks에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!current || current->durationMs != sequence->durationMs)
			{
				return false;
			}

			const auto track = std::find_if(
				current->tracks.begin(),
				current->tracks.end(),
				[&](const auto& value)
				{
					return value.slotId == previous.slotId;
				});

			return track != current->tracks.end() && Same_ModelTransformTrack(*track, previous);
		};
		const bool activeTrack = m_Active && m_Active->Get_Document().Find_Template(sequenceId);

		if (!matches(m_Resources) || (activeTrack && !matches(*m_Active)) ||
			(m_Active && m_Scene && m_Scene->classId == before.classId && !activeTrack))
		{
			status = "Movie model preview changed; the existing draft was preserved.";
			return false;
		}

		// 선택 행만 복사한다. 전체 World JSON 복사는 연속 드래그마다 큰 할당을 발생시킨다.
		Json stagedRow = replacement;

		if (!m_Resources.Patch_TransformTrack(sequenceId, candidate, status))
		{
			return false;
		}

		// 변경된 template을 사용하는 현재 phase만 같은 source 시각에 다시 평가한다.
		// 다른 모델·카메라·사운드 시계를 진행하거나 전체 Movie 자원을 다시 준비하지 않는다.
		const auto resample = [&]()
		{
			if (!activeTrack || !m_Scene)
			{
				return true;
			}

			const auto& phase = m_Looping ? m_Scene->loop : m_Scene->intro;
			const float sampleMs = (std::min)(static_cast<float>(phase.SourceTimeMs(m_ElapsedMs)),
											  std::nextafter(static_cast<float>(phase.durationMs), 0.f));

			for (const auto& id : phase.instanceIds)
			{
				const auto* instance = m_Active->Get_Document().Find_Instance(id);

				if (instance && instance->templateId == sequenceId &&
					!m_Active->Seek_InstanceToMs(id, sampleMs, m_Targets, false))
				{
					status = m_Active->Get_Status();
					return false;
				}
			}

			Apply_WorldInspection();
			return true;
		};
		const auto restore = [&]()
		{
			string rollbackStatus;
			bool restored = m_Resources.Patch_TransformTrack(sequenceId, previous, rollbackStatus);

			if (activeTrack)
			{
				restored = m_Active->Patch_TransformTrack(sequenceId, previous, rollbackStatus) && restored;

				const string failure = status;
				restored = resample() && restored;
				status = failure;
			}

			if (!restored)
			{
				status += " Previous preview could not be resampled: " + rollbackStatus;
			}
		};

		if (activeTrack && !m_Active->Patch_TransformTrack(sequenceId, candidate, status))
		{
			restore();
			return false;
		}

		if (!resample())
		{
			restore();
			return false;
		}

		// runtime 적용이 성공한 뒤에만 Undo와 저장 draft를 확정한다. 재평가는 시계를 진행하지 않는다.
		Begin_AuthoringHistory();

		if (!m_Authoring->world.Replace_ExistingPath(path, std::move(stagedRow)))
		{
			status = "Movie model source changed; the previous preview was restored.";
			restore();
			return false;
		}

		authored->keys.swap(candidate.keys);
		// 정확한 저장본 동등성은 gesture 종료 시 한 번 판정한다. 전체 문서가 적용됐다는
		// appliedToPreview는 여기서 승격하지 않아 다른 미게시 저작 행을 누락하지 않는다.
		m_Authoring->dirty = true;
		++m_Authoring->generation;
		// TRS만 바뀌어 timeline 구간·표시 행은 동일하다. 기존 layout snapshot을 유지한다.
		status.clear();
		m_Authoring->status.clear();
		return true;
	}

	// 판단 3. 카메라 키만 바꾸면 모델·이펙트 리소스는 같다. 구간 길이가
	// 같을 때는 해당 행만 검증해 이미 승인된 단계 범위를 유지한다.
	if (before.kind == "Camera" && !world)
	{
		vector<EFFECT_CAMERA_ROW> rows;

		if (!CEffectRecoveryCamera::Parse(Json::Object({{"cameras", Json::Array({replacement})}}), true, rows, status))
		{
			return false;
		}

		const auto scene = std::find_if(
			m_Authoring->scenes.begin(),
			m_Authoring->scenes.end(),
			[&](const SCENE& value)
			{
				return value.classId == before.classId;
			});
		const auto current = std::find_if(
			m_Scenes.begin(),
			m_Scenes.end(),
			[&](const SCENE& value)
			{
				return value.classId == before.classId;
			});

		if (scene == m_Authoring->scenes.end() || current == m_Scenes.end())
		{
			status = "The camera movie is no longer available; the existing draft and playback were preserved.";
			return false;
		}

		auto& phase = before.loop ? scene->loop : scene->intro;
		auto& currentPhase = before.loop ? current->loop : current->intro;
		const auto row = std::find_if(
			phase.cameras.begin(),
			phase.cameras.end(),
			[&](const EFFECT_CAMERA_ROW& value)
			{
				return value.id == before.boxId;
			});
		const auto currentRow = std::find_if(
			currentPhase.cameras.begin(),
			currentPhase.cameras.end(),
			[&](const EFFECT_CAMERA_ROW& value)
			{
				return value.id == before.boxId;
			});
		const auto& candidate = rows.front();

		// 판단 3-1. phase.cameras의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (row == phase.cameras.end() || currentRow == currentPhase.cameras.end())
		{
			status = "The camera row is no longer available; the existing draft and playback were preserved.";
			return false;
		}

		if (!candidate.muted && !candidate.modelRelative && candidate.startMs == row->startMs &&
			candidate.cue.iDurationMs == row->cue.iDurationMs && candidate.startMs == currentRow->startMs &&
			candidate.cue.iDurationMs == currentRow->cue.iDurationMs)
		{
			auto manifest = Replace(m_Authoring->manifest, path, 0u, replacement);
			auto previous = *currentRow;
			*currentRow = candidate;

			if (m_Active && m_Scene == &*current && m_Looping == before.loop)
			{
				const float sampleMs = (std::min)(static_cast<float>(currentPhase.SourceTimeMs(m_ElapsedMs)),
												  std::nextafter(static_cast<float>(currentPhase.durationMs), 0.f));

				if (!Sample_Camera(currentPhase, sampleMs))
				{
					*currentRow = std::move(previous);
					status = m_Status;
					return false;
				}
			}

			Begin_AuthoringHistory();
			*row = candidate;
			m_Authoring->manifest = std::move(manifest);
			m_Authoring->dirty = !Equal(m_Authoring->manifest, m_Authoring->manifestBase) ||
								 !Equal(m_Authoring->world, m_Authoring->worldBase);
			++m_Authoring->generation;
			m_Timelines.clear();
			status = "Camera keys applied. Playback time and pause state were preserved. Save movie keeps these keys.";
			m_Authoring->status = status;
			return true;
		}
		// 카메라 구간 길이를 고치면 단계 범위가 바뀔 수 있다. 전체
		// 무비를 다시 검증한 뒤 기존 중지·적용 경로를 사용한다.
	}

	Json manifest = m_Authoring->manifest, worldJson = m_Authoring->world;
	auto& target = world ? worldJson : manifest;

	if (before.kind == "Time Control")
	{
		// 이전 호출자가 키 배열만 보내면 현재 활성 상태를 보존한다. 새 박스의 두 필드는 함께 검증하고
		// 실제 바뀐 필드만 원본 단계에 기록해, 스위치만 눌러도 생략했던 기본 키가 생성되는 일을 막는다.
		const auto& phase = *At(manifest, path);
		const auto* previousEnabled = phase.Find("timeControlEnabled");
		const auto* enabled = replacement.Find("timeControlEnabled");
		const auto* keys = replacement.Is_Array() ? &replacement : replacement.Find("clockKeys");

		if (!keys || !keys->Is_Array() || (!replacement.Is_Array() && (!enabled || !enabled->Is_Boolean())))
		{
			status = "Movie Time Control needs a boolean timeControlEnabled and a clockKeys array.";
			return false;
		}

		auto fields = phase.Get_Object();

		if (enabled && enabled->Get_Boolean() != (!previousEnabled || previousEnabled->Get_Boolean()))
		{
			fields["timeControlEnabled"] = *enabled;
		}

		if (!Equal(before.value, *keys))
		{
			fields["clockKeys"] = *keys;
		}

		target = Replace(target, path, 0u, Json::Object(std::move(fields), phase.Get_ObjectInsertionOrder()));
	}
	else
	{
		target = Replace(target, path, 0u, replacement);
	}

	vector<SCENE> scenes;
	CWorldSequenceDocument document;

	// 판단 4. Prepare_Authoring도 document를 사용하므로 먼저 Validate_Authoring의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Authoring(manifest, worldJson, scenes, document, status))
	{
		return false;
	}

	if (before.kind == "Sound")
	{
		const auto* source = replacement.Find("sourceStartMs");

		if (source && source->Get_Number() > 0.)
		{
			uint32_t nativeDurationMs = 0u;
			const auto asset = CRuntimeAssetRoot::Resolve(Text(replacement, "assetId"));

			if (asset.empty() || !CGameInstance::Get().Get_SoundDurationMs(asset.wstring(), nativeDurationMs) ||
				source->Get_Number() >= nativeDurationMs)
			{
				status = "Audio source in must be inside the WAV; the current draft is preserved.";
				return false;
			}
		}
	}

	if (!Prepare_Authoring(scenes, document, status) || !Commit_Authoring(std::move(scenes), document, status))
	{
		return false;
	}

	Begin_AuthoringHistory();
	m_Authoring->scenes = m_Scenes;
	m_Authoring->document = m_Resources.Get_Document();
	m_Authoring->manifest = std::move(manifest);
	m_Authoring->world = std::move(worldJson);
	m_Authoring->dirty =
		!Equal(m_Authoring->manifest, m_Authoring->manifestBase) || !Equal(m_Authoring->world, m_Authoring->worldBase);
	++m_Authoring->generation;
	status = "Movie row applied. Save keeps the edited sources.";

	return true;
}

// scenes에서 classId 값이 classId와 일치하는 항목을 찾는다.
bool CClassSelectionPresentation::Get_RepeatMovie(const string& classId) const
{
	const auto& scenes = m_Authoring ? m_Authoring->scenes : m_Scenes;
	const auto scene = std::find_if(
		scenes.begin(),
		scenes.end(),
		[&](const SCENE& value)
		{
			return value.classId == classId;
		});

	return scene != scenes.end() && scene->repeatMovie;
}

bool CClassSelectionPresentation::Set_RepeatMovie(const string& classId, const bool repeat, string& status)
{
	if (!Begin_Authoring(status))
	{
		return false;
	}

	if (Is_AuthoringPublishPending())
	{
		status = "Wait for the current Movie publish before changing repeat.";
		return false;
	}

	const auto* scenesValue = m_Authoring->manifest.Find("scenes");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 scenesValue의 JSON 형식을 먼저 확인한다.
	if (!scenesValue || !scenesValue->Is_Array())
	{
		status = "Movie scene source is unavailable.";
		return false;
	}

	auto rows = scenesValue->Get_Array();
	const auto row = std::find_if(
		rows.begin(),
		rows.end(),
		[&](const Json& value)
		{
			return Text(value, "classId") == classId;
		});
	const auto live = std::find_if(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&](const SCENE& value)
		{
			return value.classId == classId;
		});
	const auto authored = std::find_if(
		m_Authoring->scenes.begin(),
		m_Authoring->scenes.end(),
		[&](const SCENE& value)
		{
			return value.classId == classId;
		});

	// 판단 2. rows의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (row == rows.end() || live == m_Scenes.end() || authored == m_Authoring->scenes.end())
	{
		status = "The Movie scene changed; its previous draft was preserved.";
		return false;
	}

	*row = Set(*row, "repeatMovie", Json::Boolean(repeat));

	auto manifest = Set(m_Authoring->manifest, "scenes", Json::Array(std::move(rows)));
	vector<SCENE> validated;

	if (!CMovieDataParser::Parse(manifest, m_Resources.Get_Document().Get_AreaId(), validated, status))
	{
		return false;
	}

	// 이 규칙은 승인 결과와 준비 리소스, 현재 재생 자세를 바꾸지 않는다.
	Begin_AuthoringHistory();
	live->repeatMovie = authored->repeatMovie = repeat;
	m_Authoring->manifest = std::move(manifest);
	m_Authoring->dirty =
		!Equal(m_Authoring->manifest, m_Authoring->manifestBase) || !Equal(m_Authoring->world, m_Authoring->worldBase);
	++m_Authoring->generation;
	status = repeat ? "Movie repeat enabled. Save movie keeps this setting."
					: "Movie plays once and holds its last frame. Save movie keeps this setting.";
	m_Authoring->status = status;

	return true;
}

// 직접 호출 · CClassSelectionPresentation::Inspect_World(ClassSelectionPresentation_Inspection.cpp)
bool CClassSelectionPresentation::Save_Authoring(string& status, const bool publish)
{
	Finish_AuthoringHistory();

	if (!Begin_Authoring(status))
	{
		return false;
	}

	if (Is_AuthoringPublishPending())
	{
		status = "Movie runtime publishing is still running.";
		return false;
	}

	const auto paths = SourcePaths(m_Resources.Get_Document().Get_AreaId());

	if (!m_Authoring->dirty && SourcesMatch(paths, m_Authoring->manifestBase, m_Authoring->worldBase, status))
	{
		m_Authoring->needsPublish = !MatchesPublishedWorld(m_Authoring->document, m_Targets);

		if (publish)
		{
			return Publish_Authoring(status);
		}
		else
		{
			status = "Movie sources have no unsaved changes.";
		}

		return true;
	}

	WriterLock locks[2];

	if (!locks[0].Open(paths[0]) || !locks[1].Open(paths[1]))
	{
		status = "Another movie source writer is active. The draft is preserved.";
		return false;
	}

	array<string, 2> baseline, output;
	array<Json, 2> latest, merged;

	for (size_t i = 0; i < 2; ++i)
	{
		if (!Read(paths[i], baseline[i], latest[i], status))
		{
			return false;
		}
	}

	if (!Merge(m_Authoring->manifestBase, m_Authoring->manifest, latest[0], merged[0], status, "Movie") ||
		!Merge(m_Authoring->worldBase, m_Authoring->world, latest[1], merged[1], status, "World"))
	{
		return false;
	}

	if (!Equal(merged[1], latest[1]))
	{
		const auto* revision = latest[1].Find("revision");

		// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 revision의 JSON 형식을 먼저 확인한다.
		if (!revision || !revision->Is_Number() || revision->Get_Number() >= UINT32_MAX)
		{
			status = "World revision cannot advance.";
			return false;
		}

		merged[1] = Set(merged[1], "revision", Json::Number(revision->Get_Number() + 1.));
	}

	// 판단 2. 저장할 바이트 자체를 검증해 같은 숫자라도 정수·실수 표기가 바뀐 경우까지 확인한다.
	for (size_t i = 0; i < 2; ++i)
	{
		output[i] = Serialize(merged[i]) + "\n";
		Json parsed;

		if (!CDataJson::Parse(output[i], parsed, status) || !Equal(parsed, merged[i]))
		{
			status = "Serialized movie source did not round-trip: " + status;
			return false;
		}

		merged[i] = std::move(parsed);
	}

	vector<SCENE> scenes;
	CWorldSequenceDocument document;

	if (!Validate_Authoring(merged[0], merged[1], scenes, document, status) ||
		!Prepare_Authoring(scenes, document, status))
	{
		return false;
	}

	const auto suffix = L".movie-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
	array<std::filesystem::path, 2> temporary, backup;
	array<bool, 2> changed{}, committed{};
	auto cleanup = [&]
	{
		for (const auto& path : temporary)
		{
			if (!path.empty())
			{
				error_code ec;
				std::filesystem::remove(path, ec);
			}
		}
	};

	for (size_t i = 0; i < 2; ++i)
	{
		changed[i] = !Equal(merged[i], latest[i]);

		if (!changed[i])
		{
			continue;
		}

		output[i] = Serialize(merged[i]) + "\n";
		temporary[i] = paths[i].wstring() + suffix + L".tmp";
		backup[i] = paths[i].wstring() + suffix + L".bak";

		if (!Write(temporary[i], output[i]))
		{
			cleanup();
			status = "Cannot stage movie source save. The draft is preserved.";
			return false;
		}
	}

	bool success = true;

	for (size_t i = 0; i < 2 && success; ++i)
	{
		string fresh;
		Json parsed;
		success = Read(paths[i], fresh, parsed, status) && fresh == baseline[i];
	}

	for (size_t i = 0; i < 2 && success; ++i)
	{
		if (!changed[i])
		{
			continue;
		}

		string fresh;
		Json parsed;
		success = Read(paths[i], fresh, parsed, status) && fresh == baseline[i];

		if (success)
		{
			success =
				ReplaceFileW(paths[i].c_str(), temporary[i].c_str(), backup[i].c_str(), 0u, nullptr, nullptr) != FALSE;
		}

		committed[i] = success;

		// 판단 3. ReplaceFile이 실제 교체된 바이트를 백업한다. 직전 최신 상태 확인과 실제
		// 교체 사이에 다른 프로세스가 저장할 수 있으므로 실패 시 그 최신 백업을 복원한다.
		if (success)
		{
			success = Read(backup[i], fresh, parsed, status) && fresh == baseline[i];
		}
	}

	if (success)
	{
		success = Commit_Authoring(std::move(scenes), document, status);
	}

	if (!success)
	{
		bool restored = true;

		for (size_t i = 2; i-- > 0;)
		{
			if (committed[i])
			{
				string fresh;
				Json parsed;
				const bool own = Read(paths[i], fresh, parsed, status) && fresh == output[i];
				restored &=
					own && ReplaceFileW(paths[i].c_str(), backup[i].c_str(), nullptr, 0u, nullptr, nullptr) != FALSE;
			}
		}

		cleanup();
		status =
			restored
				? "Movie save conflicted or failed; original sources and draft were preserved."
				: "Movie save failed; a concurrent writer prevented rollback. Backups remain beside the source files.";
		return false;
	}

	cleanup();
	m_Authoring->scenes = m_Scenes;
	m_Authoring->document = m_Resources.Get_Document();
	m_Authoring->manifest = merged[0];
	m_Authoring->world = merged[1];
	m_Authoring->manifestBase = std::move(merged[0]);
	m_Authoring->worldBase = std::move(merged[1]);
	m_Authoring->dirty = false;
	++m_Authoring->generation;
	m_Authoring->needsPublish = !MatchesPublishedWorld(m_Authoring->document, m_Targets);

	if (m_Authoring->needsPublish && publish)
	{
		Start_AuthoringPublish();
	}
	else if (m_Authoring->needsPublish)
	{
		m_Authoring->status = "Movie sources saved. Publish applies saved World data for the next entry.";
	}
	else
	{
		m_Authoring->status =
			"Movie sources saved and applied. Camera, Effect, light and clock edits also persist on the next entry.";
	}

	status = m_Authoring->status;

	return true;
}

// 입력 status를 Begin_Authoring에 전달한다.
bool CClassSelectionPresentation::Publish_Authoring(string& status)
{
	// 판단 1. Get_AreaId 호출은 Begin_Authoring 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Begin_Authoring(status))
	{
		return false;
	}

	if (m_Authoring->dirty)
	{
		status = "Save the movie before publishing. The unsaved draft is preserved.";
		return false;
	}

	if (m_Authoring->publishProcess)
	{
		status = "Movie runtime publishing is still running.";
		return false;
	}

	const auto paths = SourcePaths(m_Resources.Get_Document().Get_AreaId());

	if (!SourcesMatch(paths, m_Authoring->manifestBase, m_Authoring->worldBase, status))
	{
		m_Authoring->status = status;
		return false;
	}

	m_Authoring->needsPublish = !MatchesPublishedWorld(m_Authoring->document, m_Targets);

	if (m_Authoring->needsPublish)
	{
		Start_AuthoringPublish();
		status = m_Authoring->status;
		return m_Authoring->publishProcess != nullptr;
	}

	status = "Saved camera data is applied to Client playback. No World runtime changes are pending.";
	m_Authoring->status = status;

	return true;
}

bool CClassSelectionPresentation::Edit_AuthoringTiming(
	const CLASS_MOVIE_AUTHORING_BOX& before,
	double start,
	double end,
	const CLASS_MOVIE_TIMING_EDIT gesture,
	string& status)
{
	// 판단 1. m_Authoring의 멤버 manifest에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Authoring || before.generation != m_Authoring->generation)
	{
		status = "The movie changed during this gesture. Select the box again.";
		return false;
	}

	bool world = false;
	Path path;

	// 판단 2. Get_Timeline도 before를 사용하므로 먼저 Resolve의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve(m_Authoring->manifest, m_Authoring->world, m_Authoring->document, before, world, path) ||
		!Equal(before.value, Read_Row(world ? m_Authoring->world : m_Authoring->manifest, path, before.kind)))
	{
		status = "The selected source changed. Its current draft was preserved.";
		return false;
	}

	const auto timeline = Get_Timeline(before.classId, before.loop);
	const CLASS_MOVIE_TIMELINE_BOX* selected = nullptr;
	const CLASS_MOVIE_TIMELINE_ROW* selectedRow = nullptr;

	if (timeline)
	{
		for (const auto& row : timeline->rows)
		{
			if (row.kind == before.kind)
			{
				for (const auto& box : row.boxes)
				{
					if (box.id == before.boxId)
					{
						selected = &box;
						selectedRow = &row;
					}
				}
			}
		}
	}

	// 판단 3. start가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!selected || !std::isfinite(start) || !std::isfinite(end) || start < 0. || end <= start ||
		end > timeline->sourceDurationMs)
	{
		status = "Box time must stay inside the movie phase with a positive duration.";
		return false;
	}

	Json replacement = before.value;

	if (before.kind == "Effect")
	{
		replacement = Set(Set(replacement, "startMs", Json::Number(start)), "endMs", Json::Number(end));

		if (gesture == CLASS_MOVIE_TIMING_EDIT::MOVE)
		{
			// 표시 구간 안의 경과 시간·루트 자세·매개변수 샘플은
			// 보존한다. 잘라낸 숨은 끝부분은 폐기하고 끝을 늘리면
			// 경계 샘플을 유지한다. 트리밍은 표시 구간만 바꾼다.
			const double oldStart = selected->sourceStartMs, oldEnd = selected->sourceEndMs;
			const double duration = timeline->sourceDurationMs;
			const auto retime = [&](Json& owner, const char* field)
			{
				Json keys;

				if (!RetimeEffectCurve(*owner.Find(field), oldStart, oldEnd, start, end, duration, keys))
				{
					status = "Effect move would collapse curve keys. The current draft is preserved.";
					return false;
				}

				owner = Set(owner, field, std::move(keys));
				return true;
			};

			for (const auto* field : {"clockKeys", "rootKeys"})
			{
				if (replacement.Find(field) && !retime(replacement, field))
				{
					return false;
				}
			}

			if (const auto* tracks = replacement.Find("parameterTracks"))
			{
				auto curves = tracks->Get_Array();

				for (auto& curve : curves)
				{
					if (!retime(curve, "keys"))
					{
						return false;
					}
				}

				replacement = Set(replacement, "parameterTracks", Json::Array(std::move(curves)));
			}

			if (const auto* delta = replacement.Find("loopAgeDeltaMs"); delta && delta->Get_Number() > 0.)
			{
				const auto& keys = replacement.Find("clockKeys")->Get_Array();
				replacement =
					Set(replacement,
						"loopAgeDeltaMs",
						Json::Number(
							keys.back().Find("sourceMs")->Get_Number() - keys.front().Find("sourceMs")->Get_Number()));
			}
		}

		return Apply_AuthoringBox(before, replacement, status);
	}

	if (before.kind == "Sound")
	{
		// 사용자 조작은 시각 트랙의 원본 시간 단위로 들어온다. 큐 생성 시각은 그 단위를
		// 유지하고 잘라내는 소리 길이는 인스턴스 속도를 반영한 실제 WAV 밀리초로 계산한다.
		const double rate = selected->playbackRate;
		const double oldStart = replacement.Find("startMs")->Get_Number();
		const double storedStart = std::round(oldStart + (start - selected->sourceStartMs) * rate);
		const double actualStart = selected->sourceStartMs + (storedStart - oldStart) / rate;
		const double movieStart = Map_TimelineTime(before.classId, before.loop, actualStart, false);
		const double movieEnd = Map_TimelineTime(before.classId, before.loop, end, false);
		double sourceIn = selected->sourceOffsetMs;
		double duration = replacement.Find("durationMs")->Get_Number();

		if (gesture == CLASS_MOVIE_TIMING_EDIT::TRIM_START)
		{
			const double trimMs = std::round((movieStart - selected->movieStartMs) * rate);
			sourceIn += trimMs;
			duration -= trimMs;
		}
		else if (gesture == CLASS_MOVIE_TIMING_EDIT::TRIM_END)
		{
			duration = std::round((movieEnd - selected->movieStartMs) * rate);
		}

		if (storedStart < 0. || sourceIn < 0. || duration < 1. ||
			sourceIn + duration > CWorldSequenceDocument::MAX_DURATION_MS)
		{
			status = "Sound trim is outside its source window; the current draft is preserved.";
			return false;
		}

		replacement =
			Set(Set(Set(replacement, "startMs", Json::Number(storedStart)), "durationMs", Json::Number(duration)),
				"sourceStartMs",
				Json::Number(sourceIn));
		return Apply_AuthoringBox(before, replacement, status);
	}

	// 판단 4. 재정렬은 커서 위치를 삽입 지점으로만 사용하고 소수 위치를 저장하지
	// 않는다. 반올림하면 단계 끝 근처의 유효한 드롭 구간이 비어 버릴 수 있다.
	if (before.kind != "Camera" || gesture != CLASS_MOVIE_TIMING_EDIT::MOVE)
	{
		start = std::round(start);
		end = std::round(end);
	}

	if (end <= start)
	{
		status = "This box requires at least one source millisecond.";
		return false;
	}

	if (before.kind == "Animation")
	{
		if (selected->loopAnimation || selected->nativeDurationMs <= 0.)
		{
			status = "Use Box Detail for looping clips. Timeline trim requires a finite native clip.";
			return false;
		}

		double sourceIn = selected->sourceOffsetMs, sourceOut = selected->sourceClipEndMs;

		if (gesture == CLASS_MOVIE_TIMING_EDIT::TRIM_START)
		{
			sourceIn += (start - selected->sourceStartMs) * selected->playbackRate;
		}

		if (gesture == CLASS_MOVIE_TIMING_EDIT::TRIM_END)
		{
			sourceOut = sourceIn + (end - start) * selected->playbackRate;
		}

		sourceIn = std::round(sourceIn);
		sourceOut = std::round(sourceOut);

		const double actualEnd = start + (sourceOut - sourceIn) / selected->playbackRate;

		if (sourceIn < 0. || sourceOut <= sourceIn || sourceOut > selected->nativeDurationMs + 1. ||
			actualEnd > timeline->sourceDurationMs + .001)
		{
			status = "Source In/Out must remain within the native animation.";
			return false;
		}

		for (const auto& other : selectedRow->boxes)
		{
			if (other.id != selected->id && start < other.sourceEndMs - .001 && actualEnd > other.sourceStartMs + .001)
			{
				status = "This edit overlaps another clip of the same actor and slot.";
				return false;
			}
		}

		replacement =
			Set(Set(Set(replacement, "startMs", Json::Number(start)), "sourceStartMs", Json::Number(sourceIn)),
				"sourceEndMs",
				Json::Number(sourceOut));
		return Apply_AuthoringBox(before, replacement, status);
	}

	if (before.kind != "Camera")
	{
		status = "This track spans the phase. Edit its keys in Box Detail.";
		return false;
	}

	// 카메라 컷은 단계 전체를 빈틈없이 채운다. 이동으로 컷 전체의 순서를 바꾸고
	// 가장자리 트리밍으로 공유 경계를 옮기며 영향을 받은 각 컷의 로컬 키를 조정한다.
	Path collection = path;
	collection.pop_back();

	const auto* cameras = At(m_Authoring->manifest, collection);
	auto rows = cameras->Get_Array();
	std::sort(
		rows.begin(),
		rows.end(),
		[](const auto& a, const auto& b)
		{
			return a.Find("startMs")->Get_Number() < b.Find("startMs")->Get_Number();
		});

	const auto found = std::find_if(
		rows.begin(),
		rows.end(),
		[&](const auto& row)
		{
			return Text(row, "cameraId") == before.boxId;
		});
	const size_t index = static_cast<size_t>(found - rows.begin());

	// 판단 5. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
	if (index == rows.size())
	{
		status = "The camera cut is no longer available.";
		return false;
	}

	const auto resize = [&](Json& row, double nextStart, double nextDuration)
	{
		if (nextDuration < 1.)
		{
			return false;
		}

		const double previousDuration = row.Find("durationMs")->Get_Number();
		auto keys = row.Find("keys")->Get_Array();
		double previous = -1.;

		for (auto& key : keys)
		{
			const double next = std::round(key.Find("timeMs")->Get_Number() * nextDuration / previousDuration);

			if (next <= previous)
			{
				return false;
			}

			key = Set(key, "timeMs", Json::Number(next));
			previous = next;
		}

		row =
			Set(Set(Set(row, "startMs", Json::Number(nextStart)), "durationMs", Json::Number(nextDuration)),
				"keys",
				Json::Array(std::move(keys)));
		row = Set(row, "source", Json::String("PROJECT_TUNED"));
		return true;
	};

	// 판단 6. CLASS_MOVIE_TIMING_EDIT::MOVE 상태에 들어온 경우의 동작은 erase 호출로 처리한다.
	if (gesture == CLASS_MOVIE_TIMING_EDIT::MOVE)
	{
		size_t destination = 0;

		for (size_t i = 0; i < rows.size(); ++i)
		{
			if (i != index && start >= rows[i].Find("startMs")->Get_Number())
			{
				++destination;
			}
		}

		auto moved = rows[index];
		rows.erase(rows.begin() + index);
		rows.insert(rows.begin() + (std::min)(destination, rows.size()), std::move(moved));
		double cursor = 0.;

		for (auto& row : rows)
		{
			row = Set(row, "startMs", Json::Number(cursor));
			cursor += row.Find("durationMs")->Get_Number();
		}
	}
	else
	{
		const bool left = gesture == CLASS_MOVIE_TIMING_EDIT::TRIM_START;

		// 판단 6-1. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
		if ((left && index == 0u) || (!left && index + 1u == rows.size()))
		{
			status = "The first and last camera boundaries stay at the phase endpoints.";
			return false;
		}

		const size_t a = left ? index - 1u : index, b = a + 1u;
		const double boundary = left ? start : end;
		const double begin = rows[a].Find("startMs")->Get_Number();
		const double finish = rows[b].Find("startMs")->Get_Number() + rows[b].Find("durationMs")->Get_Number();

		if (!resize(rows[a], begin, boundary - begin) || !resize(rows[b], boundary, finish - boundary))
		{
			status = "The cut is too short for its existing keys or crosses the neighboring cut.";
			return false;
		}
	}

	Json manifest = Replace(m_Authoring->manifest, collection, 0u, Json::Array(std::move(rows)));
	vector<SCENE> scenes;
	CWorldSequenceDocument document;

	if (!Validate_Authoring(manifest, m_Authoring->world, scenes, document, status) ||
		!Prepare_Authoring(scenes, document, status) || !Commit_Authoring(std::move(scenes), document, status))
	{
		return false;
	}

	Begin_AuthoringHistory();
	m_Authoring->manifest = std::move(manifest);
	m_Authoring->scenes = m_Scenes;
	m_Authoring->dirty =
		!Equal(m_Authoring->manifest, m_Authoring->manifestBase) || !Equal(m_Authoring->world, m_Authoring->worldBase);
	++m_Authoring->generation;
	status = "Camera cut timing applied with complete phase coverage. Save keeps these changes.";

	return true;
}

// selection 값을 m_AuthoringHistorySelection에 기록한다. 0. 값을 m_AuthoringHistorySelection.cursorMs에 대응시켜 기록한다.
void CClassSelectionPresentation::Set_AuthoringHistorySelection(const CLASS_MOVIE_HISTORY_SELECTION& selection)
{
	m_AuthoringHistorySelection = selection;

	// 판단 1. m_AuthoringHistorySelection.cursorMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(m_AuthoringHistorySelection.cursorMs) || m_AuthoringHistorySelection.cursorMs < 0.)
	{
		m_AuthoringHistorySelection.cursorMs = 0.;
	}
}

void CClassSelectionPresentation::Finish_AuthoringHistory()
{
	if (!m_Authoring || !m_Authoring->history.Is_Pending())
	{
		return;
	}

	// live Transform은 drag 중 전체 JSON 비교를 하지 않는다. gesture가 끝나면 Revert까지
	// 포함한 실제 저장본 동등성을 한 번 확인해 Saved/Unsaved 표시를 정확히 복원한다.
	m_Authoring->dirty =
		!Equal(m_Authoring->manifest, m_Authoring->manifestBase) || !Equal(m_Authoring->world, m_Authoring->worldBase);
	m_Authoring->history.Commit(
		Capture_AuthoringHistory(),
		[](const auto& before, const auto& after)
		{
			return before.document == after.document || (before.document->manifest == after.document->manifest &&
														 before.document->world == after.document->world);
		});
}

// 저작 상태가 있고 게시 작업이 진행 중이지 않을 때 과거 이력으로 되돌릴 수 있는지 확인한다.
bool CClassSelectionPresentation::Can_UndoAuthoring() const
{
	return m_Authoring && !Is_AuthoringPublishPending() && m_Authoring->history.Can_Undo();
}

// 저작 상태가 있고 게시 작업이 진행 중이지 않을 때 다시 실행할 이력이 있는지 확인한다.
bool CClassSelectionPresentation::Can_RedoAuthoring() const
{
	return m_Authoring && !Is_AuthoringPublishPending() && m_Authoring->history.Can_Redo();
}

// 현재 편집 이력을 먼저 확정한 뒤 이전 저작 상태를 적용하고 실제 변경 여부를 반환한다.
bool CClassSelectionPresentation::Undo_Authoring(CLASS_MOVIE_HISTORY_SELECTION& restored, string& status)
{
	Finish_AuthoringHistory();

	// 판단 1. m_Authoring의 멤버 history에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Authoring)
	{
		status = "Open a Movie before Undo.";
		return false;
	}

	const bool changed = m_Authoring->history.Undo(
		[&](const auto& target, const auto& expected)
		{
			return Restore_AuthoringHistory(target, expected, restored, status);
		});

	if (!changed && !m_Authoring->history.Can_Undo())
	{
		status = "No Movie edit to undo.";
	}

	m_Authoring->status = status;

	return changed;
}

// 현재 편집 이력을 확정하고 되돌린 변경을 다시 적용해 결과를 상태로 전달한다.
bool CClassSelectionPresentation::Redo_Authoring(CLASS_MOVIE_HISTORY_SELECTION& restored, string& status)
{
	Finish_AuthoringHistory();

	// 판단 1. m_Authoring의 멤버 history에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Authoring)
	{
		status = "Open a Movie before Redo.";
		return false;
	}

	const bool changed = m_Authoring->history.Redo(
		[&](const auto& target, const auto& expected)
		{
			return Restore_AuthoringHistory(target, expected, restored, status);
		});

	if (!changed && !m_Authoring->history.Can_Redo())
	{
		status = "No Movie edit to redo.";
	}

	m_Authoring->status = status;

	return changed;
}

// Is_AuthoringPublishPending 검사를 통과한 경우 false를 반환한다. staged의 내용을 m_Authoring로 이동해 보관한다. 입력 status와 scenes, document를 Prepare_Authoring에 전달한다.
bool CClassSelectionPresentation::Reload_Authoring(string& status)
{
	if (Is_AuthoringPublishPending())
	{
		status = "Wait for the movie runtime publish to finish before reloading.";
		return false;
	}

	const auto paths = SourcePaths(m_Resources.Get_Document().Get_AreaId());
	auto staged = std::make_unique<AUTHORING_STATE>();
	string bytes;

	if (!Read(paths[0], bytes, staged->manifest, status) || !Read(paths[1], bytes, staged->world, status))
	{
		return false;
	}

	vector<SCENE> scenes;
	CWorldSequenceDocument document;

	// 판단 1. MatchesPublishedWorld도 document를 사용하므로 먼저 Validate_Authoring의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Authoring(staged->manifest, staged->world, scenes, document, status))
	{
		return false;
	}

	staged->manifestBase = staged->manifest;
	staged->worldBase = staged->world;
	staged->scenes = scenes;
	staged->document = document;
	staged->needsPublish = (m_Authoring && m_Authoring->needsPublish) || !MatchesPublishedWorld(document, m_Targets);
	staged->generation = m_Authoring ? m_Authoring->generation + 1u : 1u;

	if (!Prepare_Authoring(scenes, document, status) || !Commit_Authoring(std::move(scenes), document, status))
	{
		return false;
	}

	staged->appliedToPreview = true;
	m_Authoring = std::move(staged);
	status = "Movie sources loaded. Unsaved changes were replaced only after validation.";

	return true;
}

// 직접 호출 · CClassSelectionPresentation::Inspect_World(ClassSelectionPresentation_Inspection.cpp)
bool CClassSelectionPresentation::Set_WorldExcluded(
	const string& classId, const string& objectId, const bool excluded, string& status)
{
	if (!Begin_Authoring(status))
	{
		return false;
	}

	if (Is_AuthoringPublishPending())
	{
		status = "Wait for the current Movie publish before editing its sources.";
		return false;
	}

	auto* scenesValue = m_Authoring->manifest.Find("scenes");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 scenesValue의 JSON 형식을 먼저 확인한다.
	if (!scenesValue || !scenesValue->Is_Array())
	{
		status = "Movie scene source is unavailable.";
		return false;
	}

	auto rows = scenesValue->Get_Array();
	const auto row = std::find_if(
		rows.begin(),
		rows.end(),
		[&](const Json& value)
		{
			return Text(value, "classId") == classId;
		});
	const auto live = std::find_if(
		m_Scenes.begin(),
		m_Scenes.end(),
		[&](const SCENE& value)
		{
			return value.classId == classId;
		});
	const auto authored = std::find_if(
		m_Authoring->scenes.begin(),
		m_Authoring->scenes.end(),
		[&](const SCENE& value)
		{
			return value.classId == classId;
		});

	// 판단 2. rows의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (row == rows.end() || live == m_Scenes.end() || authored == m_Authoring->scenes.end())
	{
		status = "The Movie scene changed; its previous draft was preserved.";
		return false;
	}

	bool belongs = false;

	for (const auto* phase : {&authored->intro, &authored->loop})
	{
		for (const auto& id : phase->instanceIds)
		{
			if (const auto* instance = m_Authoring->document.Find_Instance(id))
			{
				for (const auto& binding : instance->bindings)
				{
					belongs |= binding.targetId == objectId;
				}
			}
		}
	}

	// 판단 3. ids.insert도 objectId를 사용하므로 먼저 Find_ObjectResource의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!belongs || !m_Authoring->document.Find_ObjectResource(objectId))
	{
		status = "The selected WORLD object does not belong to this Movie.";
		return false;
	}

	set<string> ids(authored->excludedWorldObjectIds.begin(), authored->excludedWorldObjectIds.end());

	if (excluded)
	{
		ids.insert(objectId);
	}
	else
	{
		ids.erase(objectId);
	}

	vector<Json> values;

	// 판단 4. values에 넣을 값은 ids의 각 항목에서 가져온다.
	for (const auto& id : ids)
	{
		values.push_back(Json::String(id));
	}

	*row = Set(*row, "excludedWorldObjectIds", Json::Array(std::move(values)));

	const auto manifest = Set(m_Authoring->manifest, "scenes", Json::Array(std::move(rows)));
	vector<SCENE> scenes;
	CWorldSequenceDocument document;

	if (!Validate_Authoring(manifest, m_Authoring->world, scenes, document, status))
	{
		return false;
	}

	// 이 편집은 화면 표시만 바꾼다. 배우를 중지·재생성하거나 이펙트 본
	// 제공자, 현재 카메라, 일시정지 상태, 무비 시계를 무효화하지 않는다.
	Begin_AuthoringHistory();
	live->excludedWorldObjectIds.assign(ids.begin(), ids.end());
	authored->excludedWorldObjectIds = live->excludedWorldObjectIds;
	m_Authoring->manifest = manifest;
	m_Authoring->dirty =
		!Equal(m_Authoring->manifest, m_Authoring->manifestBase) || !Equal(m_Authoring->world, m_Authoring->worldBase);
	++m_Authoring->generation;
	Apply_WorldInspection();
	status =
		excluded
			? "Deleted from this Movie preview (Intro and Loop). Save Movie persists this change; Restore brings it back."
			: "WORLD item restored to this Movie preview. Save Movie persists this change.";
	m_Authoring->status = status;

	return true;
}

// 저작 문서나 세대가 바뀌었는지 확인해 현재 상태에 대응하는 되돌리기 기록을 확보한다.
CClassSelectionPresentation::AUTHORING_HISTORY_STATE CClassSelectionPresentation::Capture_AuthoringHistory()
{
	if (!m_Authoring->historyDocument || m_Authoring->historyGeneration != m_Authoring->generation)
	{
		m_Authoring->historyDocument = std::make_shared<const AUTHORING_HISTORY_DOCUMENT>(
			AUTHORING_HISTORY_DOCUMENT{Serialize(m_Authoring->manifest), Serialize(m_Authoring->world)});
		m_Authoring->historyGeneration = m_Authoring->generation;
	}

	return {m_Authoring->historyDocument, m_AuthoringHistorySelection};
}

void CClassSelectionPresentation::Begin_AuthoringHistory()
{
	// 승인 성공 뒤 저작 JSON 교체 직전에 호출한다. 같은 UI
	// 제스처 중 여러 번 카메라를 갱신해도 첫 변경 전의 값을 보관한다.
	if (m_Authoring && !m_Authoring->history.Is_Pending())
	{
		m_Authoring->history.Begin(Capture_AuthoringHistory());
	}
}

bool CClassSelectionPresentation::Restore_AuthoringHistory(
	const AUTHORING_HISTORY_STATE& target,
	const AUTHORING_HISTORY_STATE& expected,
	CLASS_MOVIE_HISTORY_SELECTION& restored,
	string& status)
{
	// 판단 1. m_Authoring의 멤버 manifest에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Authoring || !target.document || !expected.document || Is_AuthoringPublishPending())
	{
		status = "Wait for Movie publishing to finish before Undo / Redo.";
		return false;
	}

	Json manifest, world;
	// 저장 시 다른 독립 편집이 초안에 병합될 수 있다. 이후 되돌리기는
	// 기록한 변경분만 적용해 최신 필드를 과거 스냅샷으로 지우지 않는다.
	{
		Json before, after;

		// 판단 2. CDataJson::Parse도 before를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CDataJson::Parse(expected.document->manifest, before, status) ||
			!CDataJson::Parse(target.document->manifest, after, status) ||
			!Merge(before, after, m_Authoring->manifest, manifest, status, "Movie history"))
		{
			return false;
		}
	}
	{
		Json before, after;

		if (!CDataJson::Parse(expected.document->world, before, status) ||
			!CDataJson::Parse(target.document->world, after, status) ||
			!Merge(before, after, m_Authoring->world, world, status, "World history"))
		{
			return false;
		}
	}

	if (const auto* revision = m_Authoring->world.Find("revision"))
	{
		world = Set(world, "revision", *revision);
	}

	vector<SCENE> scenes;
	CWorldSequenceDocument document;
	auto selection = target.selection;

	if (!Validate_Authoring(manifest, world, scenes, document, status) ||
		!Prepare_Authoring(scenes, document, status) || !Commit_Authoring(std::move(scenes), document, status))
	{
		return false;
	}

	m_Authoring->scenes = m_Scenes;
	m_Authoring->document = m_Resources.Get_Document();
	m_Authoring->manifest = std::move(manifest);
	m_Authoring->world = std::move(world);
	// 저장 기준값과 게시 결과, 외부 파일 변경 확인은 Save가 담당한다. 편집 이력은 이 값을 되돌리지 않는다.
	m_Authoring->dirty =
		!Equal(m_Authoring->manifest, m_Authoring->manifestBase) || !Equal(m_Authoring->world, m_Authoring->worldBase);
	++m_Authoring->generation;
	m_AuthoringHistorySelection = selection;
	restored = std::move(selection);
	status = "Movie draft and selection restored. Save movie keeps this state.";
	m_Authoring->status = status;

	return true;
}

// 호출 위치 · CClassSelectionPresentation::Begin_Authoring
// 입력 status와 area, placements를 document.Load_Text에 전달한다. document가 해당 처리를 맡는다.
bool CClassSelectionPresentation::Validate_Authoring(
	const Json& manifest,
	const Json& world,
	vector<SCENE>& scenes,
	CWorldSequenceDocument& document,
	string& status) const
{
	const auto& area = m_Resources.Get_Document().Get_AreaId();

	// 판단 1. CClassSelectionPresentation::Apply_AuthoringBox에서 이 반환값을 받으면 Begin_AuthoringHistory 단계에 들어가기 전에 반환한다.
	if (area.empty() || !m_Targets.Is_Complete())
	{
		status = "Enter Character Select before editing the movie.";
		return false;
	}

	WORLD_SEQUENCE_PLACEMENT_MAP placements;
	WORLD_SEQUENCE_DEPLOY_MAP deploy;
	CWorldSequencePlayer::Collect_ValidationTargets(m_Targets, placements, deploy);

	if (!CMovieDataParser::Parse(manifest, area, scenes, status) ||
		!document.Load_Text(Serialize(world), area, placements, deploy, status) ||
		!Validate_WorldExclusions(scenes, document, status))
	{
		return false;
	}

	for (const auto& scene : scenes)
	{
		for (const auto* phase : {&scene.intro, &scene.loop})
		{
			for (const auto& id : phase->instanceIds)
			{
				const auto* instance = document.Find_Instance(id);
				const auto* sequence = instance ? document.Find_Template(instance->templateId) : nullptr;

				if (!instance || !instance->enabled || !sequence || instance->startDelayMs ||
					instance->playbackSpeed != 1.f || sequence->durationMs != phase->durationMs ||
					instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
				{
					status = "Movie phase and World sequence disagree: " + id;
					return false;
				}
			}
		}
	}

	return true;
}

// 입력 document와 m_Targets, status를 staged.Set_Document에 전달한다.
bool CClassSelectionPresentation::Prepare_Authoring(
	const vector<SCENE>& scenes, const CWorldSequenceDocument& document, string& status)
{
	CWorldSequencePlayer staged;

	if (!staged.Set_Document(document, m_Targets, status))
	{
		return false;
	}

	for (const auto& scene : scenes)
	{
		for (const auto* phase : {&scene.intro, &scene.loop})
		{
			for (const auto& id : phase->instanceIds)
			{
				// 판단 1. 인트로와 반복 구간이 참조하는 모든 인스턴스가 준비되어야 새 편집 장면을 사용할 수 있다. 한 항목의 실패도 임시 준비 상태에서 처리한다.
				if (!staged.Prepare_InstanceResources(id, m_Targets))
				{
					status = "Movie model/clip admission failed: " + staged.Get_Status();
					return false;
				}
			}

			for (const auto& effect : phase->effects)
			{
				float seconds = 0.f;

				if (!CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(effect.assetId, seconds))
				{
					status = "Movie Effect is not prepared. Open and Save the Effect first: " + effect.assetId;
					return false;
				}
			}
		}
	}

	return true;
}

bool CClassSelectionPresentation::Commit_Authoring(
	vector<SCENE> scenes, const CWorldSequenceDocument& document, string& status)
{
	// 판단 1. 승인 실패 시 현재 무비와 초안을 유지한다. 기존 리소스의
	// 시계·키만 고치므로 재생 중인 월드 소유자는 유지한다.
	if (!m_Resources.Replace_DocumentKeepingModels(document, m_Targets, status))
	{
		return false;
	}

	Stop();
	m_Scenes = std::move(scenes);
	m_Timelines.clear();

	if (m_Authoring)
	{
		m_Authoring->appliedToPreview = true;
	}

	m_Status = "Movie draft applied. Play or seek to preview the edited movie.";

	return true;
}

// runner.Open_Log에 draft.publishLog.c_str(), FILE_SHARE_READ, CREATE_ALWAYS를 인자로 전달한다.
void CClassSelectionPresentation::Start_AuthoringPublish()
{
	if (!m_Authoring || !m_Authoring->needsPublish || m_Authoring->publishProcess)
	{
		return;
	}

	auto& draft = *m_Authoring;
	const auto root = CProjectDataRoot::Get().parent_path();

	const auto script = root / L"Tools/MapPipeline/Publish-MapAuthoring.ps1";
	const auto paths = SourcePaths(m_Resources.Get_Document().Get_AreaId());

	if (!SourcesMatch(paths, draft.manifestBase, draft.worldBase, draft.status))
	{
		return;
	}

	draft.needsPublish = !MatchesPublishedWorld(draft.document, m_Targets);

	if (!draft.needsPublish)
	{
		draft.status = "Saved Movie sources already match the published World.";
		return;
	}

	// 판단 1. draft.publishLog 갱신에 필요한 filesystem의 조건을 먼저 확인한다. !std::filesystem::is_regular_file(script)인
	// 경우에는 이 호출을 끝낸다.
	if (!std::filesystem::is_regular_file(script))
	{
		draft.status = "Movie sources saved; runtime publisher is missing. Save to retry.";
		return;
	}

	wchar_t temporary[MAX_PATH]{};

	if (!GetTempPathW(MAX_PATH, temporary))
	{
		draft.status = "Movie sources saved; publish log folder is unavailable. Save to retry.";
		return;
	}

	draft.publishLog =
		std::filesystem::path(temporary) / (L"LostArk-ClassMovie-" + std::to_wstring(GetCurrentProcessId()) + L".log");
	Client::CToolProcessRunner runner;
	const auto logStatus = runner.Open_Log(draft.publishLog.c_str(), FILE_SHARE_READ, CREATE_ALWAYS);

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::OUTPUT_FAILED)
	{
		draft.status = "Movie sources saved; cannot create publisher log. Save to retry.";
		return;
	}

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::INPUT_FAILED)
	{
		draft.status = "Movie sources saved; cannot prepare publisher input. Save to retry.";
		return;
	}

	const auto area = m_Resources.Get_Document().Get_AreaId();
	wstring command = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script.wstring() +
					  L"\" -ProjectRoot \"" + root.wstring() + L"\" -AreaId \"" + wstring(area.begin(), area.end()) +
					  L"\" -Scope WorldSequences -Mode Publish";
	const auto process = runner.Start(command, root.c_str());

	if (!process.hProcess)
	{
		draft.status = "Movie sources saved; cannot start publisher. Save to retry.";
		return;
	}

	draft.publishProcess = process.hProcess;
	draft.status = "Movie sources saved and current preview applied; publishing World data for the next entry. Log: " +
				   draft.publishLog.string();
}

// 저작 게시 프로세스가 종료됐는지 확인해 종료 코드와 게시 결과를 검사하고 원본 변경 여부까지 비교한 뒤 상태를 갱신한다.
void CClassSelectionPresentation::Poll_AuthoringPublish()
{
	if (!m_Authoring || !m_Authoring->publishProcess ||
		WaitForSingleObject(m_Authoring->publishProcess, 0) == WAIT_TIMEOUT)
	{
		return;
	}

	DWORD code = 1;

	GetExitCodeProcess(m_Authoring->publishProcess, &code);
	CloseHandle(m_Authoring->publishProcess);
	m_Authoring->publishProcess = nullptr;

	if (code != 0)
	{
		m_Authoring->status =
			"Movie sources saved and current preview applied; runtime publish failed (" + std::to_string(code) +
			"). The previous published World remains. Save to retry. Log: " + m_Authoring->publishLog.string();
		return;
	}

	m_Authoring->needsPublish = !MatchesPublishedWorld(m_Authoring->document, m_Targets);
	string freshness;

	// 판단 1. 게시 프로세스가 성공해도 실행 중 원본 문서가 바뀔 수 있다. 시작 시점의 원본과 대조해 추가 게시가 필요한지 정한다.
	if (!SourcesMatch(
			SourcePaths(m_Resources.Get_Document().Get_AreaId()),
			m_Authoring->manifestBase,
			m_Authoring->worldBase,
			freshness))
	{
		m_Authoring->needsPublish = true;
		m_Authoring->status = "Publisher finished, but " + freshness + " Log: " + m_Authoring->publishLog.string();
		return;
	}

	if (m_Authoring->needsPublish)
	{
		m_Authoring->status =
			"Publisher finished, but the published World does not match the saved movie. Publish to retry. Log: " +
			m_Authoring->publishLog.string();
		return;
	}

	m_Authoring->status =
		"Movie saved, applied and published for Play and the next entry. Log: " + m_Authoring->publishLog.string();
}
NS_END
