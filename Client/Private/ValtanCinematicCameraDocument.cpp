// 발탄 카메라 cue의 시간·keyframe·추적 정책을 검증해 로드하고 편집 후보와 저장 문자열을 만든다.

#include "ValtanCinematicCameraDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "EncounterPatternReference.h"

static constexpr const char_t* SCHEMA = "lostark.encounter-cinematic-camera";
static constexpr uint32_t FORMAT_VERSION = 6u;
static constexpr f32_t MAX_SHAKE_AMPLITUDE = 2.f;
static constexpr uint32_t MAX_SHAKE_DURATION_MS = 1000u;
static constexpr uint32_t MAX_CUE_COUNT = 32u;
static constexpr uint32_t MAX_KEYFRAME_COUNT = 4096u;
static constexpr f32_t MAX_WORLD_COORDINATE = 100000.f;
static constexpr size_t MAX_SKY_ASSET_ID_LENGTH = 128u;

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// 카메라 연출 에셋 ID가 저장·조회에 사용할 수 있는 허용 문자와 구조인지 검사한다.
static bool_t Is_StablePresentationAssetId(const string_view value)
{
	return !value.empty() && value.size() <= MAX_SKY_ASSET_ID_LENGTH &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const char_t character)
			   {
				   return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
						  (character >= '0' && character <= '9') || '_' == character || '-' == character ||
						  '.' == character;
			   });
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// 카메라 JSON 객체의 실제 키가 요구 스키마와 정확히 일치하는지 검사한다.
static bool_t Is_ExactObject(const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	if (!value.Is_Object() || value.Get_Object().size() != keys.size())
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&value](const char_t* key)
		{
			return nullptr != value.Find(key);
		});
}

// JSON 객체에 필수 키가 있는지와 선택 추적 필드의 존재 여부를 대조해 허용된 모양인지 검사한다.
static bool_t Is_ExactObjectWithOptionalTracking(
	const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Object())
	{
		return false;
	}

	const bool_t hasMode = nullptr != value.Find("trackingMode");
	const bool_t hasOrigin = nullptr != value.Find("trackingOrigin");

	if (hasMode != hasOrigin || value.Get_Object().size() != keys.size() + (hasMode ? 2u : 0u))
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&value](const char_t* key)
		{
			return nullptr != value.Find(key);
		});
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// 카메라 큐 객체가 지원 필수·선택 항목 조합인지 확인한다.
static bool_t Is_ExactCameraCueObject(const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Object())
	{
		return false;
	}

	const bool_t hasMode = nullptr != value.Find("trackingMode");
	const bool_t hasOrigin = nullptr != value.Find("trackingOrigin");
	const bool_t hasTransitionIn = nullptr != value.Find("transitionInMs");
	const bool_t hasTransitionOut = nullptr != value.Find("transitionOutMs");

	if (hasMode != hasOrigin || value.Get_Object().size() != keys.size() + (hasMode ? 2u : 0u) +
																 (hasTransitionIn ? 1u : 0u) +
																 (hasTransitionOut ? 1u : 0u))
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&value](const char_t* key)
		{
			return nullptr != value.Find(key);
		});
}

// 대표 호출 위치 · Read_Easing
// 카메라 문서의 지정 필드가 문자열일 때 결과에 저장한다.
static bool_t Read_String(const DATA_JSON_VALUE& parent, const char_t* key, string& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || value->Get_String().empty())
	{
		return false;
	}

	outValue = value->Get_String();

	return true;
}

// 대표 호출 위치 · Read_Shake
// 카메라 문서의 정수 필드가 부호 없는 범위 안인지 확인해 읽는다.
static bool_t Read_Unsigned(
	const DATA_JSON_VALUE& parent, const char_t* key, const uint32_t maximum, uint32_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || value->Was_FloatingPointToken())
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > static_cast<double>(maximum) || std::floor(number) != number)
	{
		return false;
	}

	outValue = static_cast<uint32_t>(number);

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// 저장된 이징 이름을 카메라 키 구간에서 사용할 속도 곡선 종류로 해석한다.
static bool_t Read_Easing(const DATA_JSON_VALUE& parent, VALTAN_CINEMATIC_CAMERA_EASING& outValue)
{
	string text;

	if (!Read_String(parent, "easing", text))
	{
		return false;
	}

	// 판단 1. 카메라 키의 시간 진행은 LINEAR·SMOOTHSTEP·HOLD 중 하나다. 모르는 이름을 기본 선형으로
	// 바꾸면 같은 샷의 움직임이 달라져 읽기를 거절한다.
	if ("LINEAR" == text)
	{
		outValue = VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
	}
	else if ("SMOOTHSTEP" == text)
	{
		outValue = VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
	}
	else if ("HOLD" == text)
	{
		outValue = VALTAN_CINEMATIC_CAMERA_EASING::HOLD;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// 키프레임 사이의 보간 방식 이름을 지원되는 카메라 보간 종류로 해석한다.
static bool_t Read_Interpolation(const DATA_JSON_VALUE& parent, VALTAN_CINEMATIC_CAMERA_INTERPOLATION& outValue)
{
	string text;

	if (!Read_String(parent, "interpolation", text))
	{
		return false;
	}

	// 판단 1. 카메라 경로는 LINEAR와 CATMULL_ROM을 별도 방식으로 재생한다. 해석할 수 없는 이름은 다른
	// 경로로 근사하지 않고 입력 오류로 처리한다.
	if ("LINEAR" == text)
	{
		outValue = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR;
	}
	else if ("CATMULL_ROM" == text)
	{
		outValue = VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM;
	}
	else
	{
		return false;
	}

	return true;
}

/* Amplitude and duration are read together because a shake with only one
	   of them authored is an authoring mistake, not a silent no-op. */
// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// parent의 "shakeAmplitude" 필드를 읽는다. 해석된 값은 outCue에 기록한다.
static bool_t Read_Shake(const DATA_JSON_VALUE& parent, VALTAN_CINEMATIC_CAMERA_CUE& outCue)
{
	const DATA_JSON_VALUE* amplitude = parent.Find("shakeAmplitude");

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 amplitude의 JSON 형식을 먼저 확인한다.
	if (nullptr == amplitude || !amplitude->Is_Number())
	{
		return false;
	}

	const double value = amplitude->Get_Number();

	// 판단 2. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(value) || value < 0.0 || value > static_cast<double>(MAX_SHAKE_AMPLITUDE))
	{
		return false;
	}

	outCue.fShakeAmplitude = static_cast<f32_t>(value);

	if (!Read_Unsigned(parent, "shakeDurationMs", MAX_SHAKE_DURATION_MS, outCue.iShakeDurationMs))
	{
		return false;
	}

	const bool_t hasAmplitude = outCue.fShakeAmplitude > 0.f;
	const bool_t hasDuration = 0u != outCue.iShakeDurationMs;

	return hasAmplitude == hasDuration && outCue.iShakeDurationMs <= outCue.iDurationMs;
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// parent의 "transitionInMs", "transitionOutMs" 필드를 읽는다. 해석된 값은 outCue에 기록한다.
static bool_t Read_Transitions(const DATA_JSON_VALUE& parent, VALTAN_CINEMATIC_CAMERA_CUE& outCue)
{
	// 판단 1. 카메라 전환의 진입·이탈 시간은 각각 선택 필드다. 빠졌을 때의 기본값과 명시했는데 ms 값이 잘못된 경우를
	// 구분한다.
	if (nullptr == parent.Find("transitionInMs"))
	{
		outCue.iTransitionInMs = 0u;
	}
	else if (
		!Read_Unsigned(
			parent,
			"transitionInMs",
			VALTAN_CINEMATIC_CAMERA_CUE::MAX_TRANSITION_IN_MS,
			outCue.iTransitionInMs) ||
		outCue.iTransitionInMs > outCue.iDurationMs)
	{
		return false;
	}

	if (nullptr == parent.Find("transitionOutMs"))
	{
		outCue.iTransitionOutMs = 0u;
	}
	else if (!Read_Unsigned(
				 parent,
				 "transitionOutMs",
				 VALTAN_CINEMATIC_CAMERA_CUE::MAX_TRANSITION_IN_MS,
				 outCue.iTransitionOutMs))
	{
		return false;
	}

	return true;
}

// 대표 호출 위치 · Read_Tracking
// JSON의 세 수치 성분을 검증해 카메라 위치·방향용 벡터로 읽는다.
static bool_t Read_Float3(const DATA_JSON_VALUE& parent, const char_t* key, float3_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 3u != value->Get_Array().size())
	{
		return false;
	}

	f32_t components[3]{};

	for (size_t index = 0u; index < 3u; ++index)
	{
		const DATA_JSON_VALUE& component = value->Get_Array()[index];

		if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
			std::abs(component.Get_Number()) > MAX_WORLD_COORDINATE)
		{
			return false;
		}

		components[index] = static_cast<f32_t>(component.Get_Number());
	}

	outValue = float3_t(components[0], components[1], components[2]);

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// 카메라 키프레임 객체의 필드 구성이 허용된 문서 형태인지 검사한다.
static bool_t Is_KeyframeObject(const DATA_JSON_VALUE& value)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Object())
	{
		return false;
	}

	const size_t optional = (value.Find("up") ? 1u : 0u) + (value.Find("cutBefore") ? 1u : 0u);

	if (value.Get_Object().size() != 5u + optional)
	{
		return false;
	}

	// 판단 2. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (const char* key : {"sceneId", "timeMs", "eye", "lookAt", "fovYDegrees"})
	{
		if (!value.Find(key))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// value의 "cutBefore", "up" 필드를 읽는다.
static bool_t Read_KeyframeExtras(const DATA_JSON_VALUE& value, VALTAN_CINEMATIC_CAMERA_KEYFRAME& keyframe)
{
	if (const auto* cut = value.Find("cutBefore"))
	{
		// 판단 1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 cut의 JSON 형식을 먼저 확인한다.
		if (!cut->Is_Boolean())
		{
			return false;
		}

		keyframe.cutBefore = cut->Get_Boolean();
	}

	if (value.Find("up"))
	{
		if (!Read_Float3(value, "up", keyframe.vUp))
		{
			return false;
		}

		const auto cross =
			XMVector3Cross(XMLoadFloat3(&keyframe.vUp), XMLoadFloat3(&keyframe.vLookAt) - XMLoadFloat3(&keyframe.vEye));
		const auto length = XMVectorGetX(XMVector3LengthSq(cross));

		// 판단 2. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(length) || length <= 0.000001f)
		{
			return false;
		}

		keyframe.hasUp = true;
	}

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// parent의 "trackingMode", "trackingOrigin" 필드를 읽는다. 해석된 값은 outMode에 기록한다.
static bool_t Read_Tracking(const DATA_JSON_VALUE& parent, VALTAN_CINEMATIC_TRACKING_MODE& outMode, float3_t& outOrigin)
{
	const DATA_JSON_VALUE* mode = parent.Find("trackingMode");
	const DATA_JSON_VALUE* origin = parent.Find("trackingOrigin");

	// 판단 1. 추적 방식과 기준 원점은 한 쌍이다. 둘 다 없으면 기본 동작으로 읽되 하나만 있으면 재생 좌표계를 결정할
	// 수 없어 거절한다.
	if (nullptr == mode && nullptr == origin)
	{
		outMode = VALTAN_CINEMATIC_TRACKING_MODE::WORLD;
		outOrigin = {};
		return true;
	}

	string text;

	if (nullptr == mode || nullptr == origin || !Read_String(parent, "trackingMode", text) ||
		!Read_Float3(parent, "trackingOrigin", outOrigin))
	{
		return false;
	}

	if ("BOSS_XZ" == text)
	{
		outMode = VALTAN_CINEMATIC_TRACKING_MODE::BOSS_XZ;
	}
	else if ("BOSS_FACING" == text)
	{
		outMode = VALTAN_CINEMATIC_TRACKING_MODE::BOSS_FACING;
	}
	else if ("PLAYER_BOSS_FRAME" == text)
	{
		outMode = VALTAN_CINEMATIC_TRACKING_MODE::PLAYER_BOSS_FRAME;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Parse_Text
// parent의 "fovYDegrees" 필드를 읽는다. 해석된 값은 outValue에 기록한다.
static bool_t Read_Fov(const DATA_JSON_VALUE& parent, f32_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find("fovYDegrees");

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || !std::isfinite(value->Get_Number()) || value->Get_Number() <= 1.0 ||
		value->Get_Number() >= 179.0)
	{
		return false;
	}

	outValue = static_cast<f32_t>(value->Get_Number());

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Serialize_Text
// easing의 VALTAN_CINEMATIC_CAMERA_EASING::LINEAR 분기는 "LINEAR"로 대응한다. 별도 분기가 없는 값은 nullptr를 반환한다.
static const char_t* Easing_Text(const VALTAN_CINEMATIC_CAMERA_EASING easing)
{
	switch (easing)
	{
	case VALTAN_CINEMATIC_CAMERA_EASING::LINEAR:
		return "LINEAR";
	case VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP:
		return "SMOOTHSTEP";
	case VALTAN_CINEMATIC_CAMERA_EASING::HOLD:
		return "HOLD";
	default:
		return nullptr;
	}
}

// 호출 위치 · CValtanCinematicCameraDocument::Serialize_Text
// interpolation의 VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR 분기는 "LINEAR"로 대응한다. 별도 분기가 없는 값은 nullptr를 반환한다.
static const char_t* Interpolation_Text(const VALTAN_CINEMATIC_CAMERA_INTERPOLATION interpolation)
{
	switch (interpolation)
	{
	case VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR:
		return "LINEAR";
	case VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM:
		return "CATMULL_ROM";
	default:
		return nullptr;
	}
}

// 대표 호출 위치 · Write_Tracking
// 카메라 벡터의 세 성분을 저장 문서의 JSON 배열로 기록한다.
static void Write_Float3(ostringstream& output, const float3_t& value)
{
	output << '[' << value.x << ", " << value.y << ", " << value.z << ']';
}

// 호출 위치 · CValtanCinematicCameraDocument::Serialize_Text
// 카메라의 추적 대상과 보정 설정을 저작 문서에 기록한다.
static bool_t Write_Tracking(ostringstream& output, const VALTAN_CINEMATIC_TRACKING_MODE mode, const float3_t& origin)
{
	// 판단 1. 월드 좌표의 기본 추적 방식은 별도 원점 필드를 쓰지 않는다. 상대 추적이라면 어떤 기준에서 복원할지까지
	// 함께 직렬화한다.
	if (VALTAN_CINEMATIC_TRACKING_MODE::WORLD == mode)
	{
		return true;
	}

	const char_t* modeText = nullptr;

	switch (mode)
	{
	case VALTAN_CINEMATIC_TRACKING_MODE::BOSS_XZ:
		modeText = "BOSS_XZ";
		break;
	case VALTAN_CINEMATIC_TRACKING_MODE::BOSS_FACING:
		modeText = "BOSS_FACING";
		break;
	case VALTAN_CINEMATIC_TRACKING_MODE::PLAYER_BOSS_FRAME:
		modeText = "PLAYER_BOSS_FRAME";
		break;
	default:
		return false;
	}

	output << ",\n      \"trackingMode\": \"" << modeText
		   << "\",\n"
			  "      \"trackingOrigin\": ";
	Write_Float3(output, origin);

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Serialize_Text
static void Write_Keyframes(
	ostringstream& output, const vector<VALTAN_CINEMATIC_CAMERA_KEYFRAME>& keyframes, const char_t* indent)
{
	// 판단 1. 카메라 키프레임들의 시간·포즈·보간 설정을 순서대로 직렬화한다.
	output << '[';

	for (size_t index = 0u; index < keyframes.size(); ++index)
	{
		const auto& keyframe = keyframes[index];
		output << (0u == index ? "\n" : ",\n") << indent << "  {\n"
			   << indent << "    \"sceneId\": \"" << CDataJson::Escape(keyframe.strSceneId) << "\",\n"
			   << indent << "    \"timeMs\": " << keyframe.iTimeMs << ",\n"
			   << indent << "    \"eye\": ";
		Write_Float3(output, keyframe.vEye);
		output << ",\n" << indent << "    \"lookAt\": ";
		Write_Float3(output, keyframe.vLookAt);
		output << ",\n" << indent << "    \"fovYDegrees\": " << keyframe.fFovYDegrees;

		if (keyframe.hasUp)
		{
			output << ",\n" << indent << "    \"up\": ";
			Write_Float3(output, keyframe.vUp);
		}

		if (keyframe.cutBefore)
		{
			output << ",\n" << indent << "    \"cutBefore\": true";
		}

		output << "\n" << indent << "  }";
	}

	if (!keyframes.empty())
	{
		output << '\n' << indent;
	}

	output << ']';
}

NS_BEGIN(Client)
// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
// 발탄 시네마틱 카메라 문서를 파일에서 읽어 런타임 큐 목록으로 해석한다.
bool_t CValtanCinematicCameraDocument::Load(
	const std::filesystem::path& path, const CEncounterPatternReference& encounter, string& outStatus)
{
	ifstream input(path, std::ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (path.empty() || !input.is_open())
	{
		outStatus = "Cinematic camera document is unreadable: " + path.string();
		return false;
	}

	ostringstream buffer;
	buffer << input.rdbuf();

	if (input.bad())
	{
		outStatus = "Cinematic camera document read failed: " + path.string();
		return false;
	}

	return Parse_Text(buffer.str(), encounter, *this, outStatus);
}

// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Save
// 카메라 JSON 문자열을 구문·필드 검증을 거쳐 편집·재생용 문서로 해석한다.
bool_t CValtanCinematicCameraDocument::Parse_Text(
	const string_view text,
	const CEncounterPatternReference& encounter,
	CValtanCinematicCameraDocument& outDocument,
	string& outStatus)
{
	if (!encounter.Is_Ready())
	{
		outStatus = "Cinematic camera requires a validated encounter reference";
		return false;
	}

	DATA_JSON_VALUE root;
	string parseError;
	DATA_JSON_PARSE_LIMITS limits{};
	limits.iMaximumBytes = 1024u * 1024u;
	limits.iMaximumDepth = 16u;
	limits.iMaximumValues = 65536u;

	// 판단 1. Is_ExactObject도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError, limits))
	{
		outStatus = "Cinematic camera parse failed: " + parseError;
		return false;
	}

	if (!Is_ExactObject(root, {"schema", "formatVersion", "encounterId", "provenance", "cues", "deathCue"}))
	{
		outStatus = "Cinematic camera root has unexpected properties";
		return false;
	}

	string schema;
	string encounterId;
	string provenance;
	uint32_t formatVersion = 0u;

	if (!Read_String(root, "schema", schema) || SCHEMA != schema ||
		!Read_Unsigned(root, "formatVersion", FORMAT_VERSION, formatVersion) || FORMAT_VERSION != formatVersion ||
		!Read_String(root, "encounterId", encounterId) || encounterId != encounter.Get_EncounterId() ||
		!Read_String(root, "provenance", provenance) || "PROJECT_AUTHORED" != provenance)
	{
		outStatus = "Cinematic camera header is invalid";
		return false;
	}

	const DATA_JSON_VALUE* cues = root.Find("cues");

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 cues의 JSON 형식을 먼저 확인한다.
	if (nullptr == cues || !cues->Is_Array() || cues->Get_Array().empty() || cues->Get_Array().size() > MAX_CUE_COUNT)
	{
		outStatus = "Cinematic camera cue array is invalid";
		return false;
	}

	vector<VALTAN_CINEMATIC_CAMERA_CUE> staged;
	unordered_set<string> cueIds;
	unordered_set<string> sceneIds;
	unordered_set<string> tuples;

	// 판단 3. cues->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& cueValue : cues->Get_Array())
	{
		if (!Is_ExactCameraCueObject(
				cueValue,
				{"cueId",
				 "patternId",
				 "stageId",
				 "durationMs",
				 "interpolation",
				 "easing",
				 "shakeAmplitude",
				 "shakeDurationMs",
				 "keyframes"}))
		{
			outStatus = "Cinematic camera cue has unexpected properties";
			return false;
		}

		VALTAN_CINEMATIC_CAMERA_CUE cue;

		// 예외 1. 카메라 큐는 실제 패턴·단계에 연결할 문자열과 고유한 큐 ID, 단계 상한 이내의 양의 지속 ms가 필요하다.
		// 예외 2. 전환·공간 보간·시간 곡선·흔들림·추적 설정을 차례대로 읽어 한 항목이라도 실패하면 해당 큐를 승인하지 않는다.
		if (!Read_String(cueValue, "cueId", cue.strCueId) || !Read_String(cueValue, "patternId", cue.strPatternId) ||
			!Read_String(cueValue, "stageId", cue.strStageId) || !Is_StablePresentationAssetId(cue.strCueId) ||
			!Read_Unsigned(
				cueValue,
				"durationMs",
				CEncounterPatternReference::MAX_STAGE_DURATION_MS,
				cue.iDurationMs) ||
			0u == cue.iDurationMs || !cueIds.insert(cue.strCueId).second || !Read_Transitions(cueValue, cue) ||
			!Read_Interpolation(cueValue, cue.eInterpolation) || !Read_Easing(cueValue, cue.eEasing) ||
			!Read_Shake(cueValue, cue) || !Read_Tracking(cueValue, cue.eTrackingMode, cue.vTrackingOrigin))
		{
			outStatus = "Cinematic camera cue identity is invalid";
			return false;
		}

		const ENCOUNTER_PATTERN_REFERENCE* pattern = encounter.Find_Pattern(cue.strPatternId);

		// 판단 3-2. pattern의 멤버 stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pattern)
		{
			outStatus = "Cinematic camera pattern is unknown: " + cue.strPatternId;
			return false;
		}

		const auto stage = std::find_if(
			pattern->stages.begin(),
			pattern->stages.end(),
			[&cue](const ENCOUNTER_STAGE_REFERENCE& value)
			{
				return value.stageId == cue.strStageId;
			});

		if (pattern->stages.end() == stage || cue.iDurationMs > stage->iDurationMs)
		{
			outStatus = "Cinematic camera stage is invalid: " + cue.strCueId;
			return false;
		}

		cue.iStageIndex = static_cast<uint32_t>(stage - pattern->stages.begin());
		cue.strStageActionId = stage->actionId;

		const string tuple = cue.strPatternId + "\n" + std::to_string(cue.iStageIndex) + "\n" + cue.strStageActionId;

		if (!tuples.insert(tuple).second)
		{
			outStatus = "Duplicate cinematic camera encounter tuple";
			return false;
		}

		const DATA_JSON_VALUE* keyframes = cueValue.Find("keyframes");

		// 판단 3-3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 keyframes의 JSON 형식을 먼저 확인한다.
		if (nullptr == keyframes || !keyframes->Is_Array() || keyframes->Get_Array().size() < 2u ||
			keyframes->Get_Array().size() > MAX_KEYFRAME_COUNT)
		{
			outStatus = "Cinematic camera keyframe array is invalid: " + cue.strCueId;
			return false;
		}

		uint32_t previousTime = 0u;

		for (size_t index = 0u; index < keyframes->Get_Array().size(); ++index)
		{
			const DATA_JSON_VALUE& keyframeValue = keyframes->Get_Array()[index];

			if (!Is_KeyframeObject(keyframeValue))
			{
				outStatus = "Cinematic camera keyframe has unexpected properties";
				return false;
			}

			VALTAN_CINEMATIC_CAMERA_KEYFRAME keyframe;

			// 예외 1. 키의 장면 ID는 유효하고 유일해야 하며 시각은 큐 길이를 넘지 않아야 한다. 시점·주시점·시야각과 추가 자세
			// 입력도 읽을 수 있어야 한다.
			// 예외 2. 첫 키는 0 ms이며 이후 시각은 직전보다 커야 한다. 같은 시각에 두 자세가 겹치거나 역행하면 해당 카메라 키를
			// 거절한다.
			if (!Read_String(keyframeValue, "sceneId", keyframe.strSceneId) ||
				!Is_StablePresentationAssetId(keyframe.strSceneId) || !sceneIds.insert(keyframe.strSceneId).second ||
				!Read_Unsigned(keyframeValue, "timeMs", cue.iDurationMs, keyframe.iTimeMs) ||
				!Read_Float3(keyframeValue, "eye", keyframe.vEye) ||
				!Read_Float3(keyframeValue, "lookAt", keyframe.vLookAt) ||
				!Read_Fov(keyframeValue, keyframe.fFovYDegrees) || !Read_KeyframeExtras(keyframeValue, keyframe) ||
				(index == 0u && 0u != keyframe.iTimeMs) || (index > 0u && keyframe.iTimeMs <= previousTime))
			{
				outStatus = "Cinematic camera keyframe is invalid: " + cue.strCueId;
				return false;
			}

			const vector_t eye = XMLoadFloat3(&keyframe.vEye);
			const vector_t lookAt = XMLoadFloat3(&keyframe.vLookAt);

			// 판단 3-4. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
			if (XMVectorGetX(XMVector3LengthSq(lookAt - eye)) <= 0.000001f)
			{
				outStatus = "Cinematic camera eye and lookAt must differ";
				return false;
			}

			previousTime = keyframe.iTimeMs;
			cue.Keyframes.push_back(keyframe);
		}

		if (previousTime != cue.iDurationMs)
		{
			outStatus = "Cinematic camera final keyframe must match cue duration";
			return false;
		}

		staged.push_back(std::move(cue));
	}

	/* The clear shot is optional: an empty object means the encounter authors no
	   death camera and the ordinary follow view simply stays. */
	VALTAN_CINEMATIC_CAMERA_CUE deathCue;
	bool_t hasDeathCue = false;
	const DATA_JSON_VALUE* deathCueValue = root.Find("deathCue");

	if (nullptr == deathCueValue || !deathCueValue->Is_Object())
	{
		outStatus = "Cinematic death cue must be an object";
		return false;
	}

	if (!deathCueValue->Get_Object().empty())
	{
		if (!Is_ExactObject(
				*deathCueValue,
				{"cueId", "durationMs", "interpolation", "easing", "shakeAmplitude", "shakeDurationMs", "keyframes"}))
		{
			outStatus = "Cinematic death cue has unexpected properties";
			return false;
		}

		// 예외 1. 사망 카메라는 유일한 큐 ID와 허용된 양의 길이가 필요하다. 다른 큐가 같은 ID를 사용하면 뒤 설정까지 읽지
		// 않는다.
		// 예외 2. 보간·시간 곡선·흔들림 중 하나라도 읽지 못하면 사망 연출 큐를 채택하지 않는다.
		if (!Read_String(*deathCueValue, "cueId", deathCue.strCueId) ||
			!Is_StablePresentationAssetId(deathCue.strCueId) || !cueIds.insert(deathCue.strCueId).second ||
			!Read_Unsigned(
				*deathCueValue,
				"durationMs",
				CEncounterPatternReference::MAX_STAGE_DURATION_MS,
				deathCue.iDurationMs) ||
			0u == deathCue.iDurationMs || !Read_Interpolation(*deathCueValue, deathCue.eInterpolation) ||
			!Read_Easing(*deathCueValue, deathCue.eEasing) || !Read_Shake(*deathCueValue, deathCue))
		{
			outStatus = "Cinematic death cue identity is invalid";
			return false;
		}

		const DATA_JSON_VALUE* deathKeyframes = deathCueValue->Find("keyframes");

		if (nullptr == deathKeyframes || !deathKeyframes->Is_Array() || deathKeyframes->Get_Array().size() < 2u ||
			deathKeyframes->Get_Array().size() > MAX_KEYFRAME_COUNT)
		{
			outStatus = "Cinematic death cue keyframe array is invalid";
			return false;
		}

		uint32_t previousDeathTime = 0u;

		for (size_t index = 0u; index < deathKeyframes->Get_Array().size(); ++index)
		{
			const DATA_JSON_VALUE& keyframeValue = deathKeyframes->Get_Array()[index];

			if (!Is_KeyframeObject(keyframeValue))
			{
				outStatus = "Cinematic death keyframe has unexpected properties";
				return false;
			}

			VALTAN_CINEMATIC_CAMERA_KEYFRAME keyframe;

			// 예외 1. 사망 연출의 장면 ID·시점·주시점·시야각·추가 값이 유효하고 각 ID가 유일해야 한다.
			// 예외 2. 사망 큐의 첫 자세는 0 ms, 이후 키는 앞 키보다 늦고 전체 지속 시간 안이어야 한다. 유효하지 않은 순서로
			// 보간하지 않는다.
			if (!Read_String(keyframeValue, "sceneId", keyframe.strSceneId) ||
				!Is_StablePresentationAssetId(keyframe.strSceneId) || !sceneIds.insert(keyframe.strSceneId).second ||
				!Read_Unsigned(keyframeValue, "timeMs", deathCue.iDurationMs, keyframe.iTimeMs) ||
				!Read_Float3(keyframeValue, "eye", keyframe.vEye) ||
				!Read_Float3(keyframeValue, "lookAt", keyframe.vLookAt) ||
				!Read_Fov(keyframeValue, keyframe.fFovYDegrees) || !Read_KeyframeExtras(keyframeValue, keyframe) ||
				(index == 0u && 0u != keyframe.iTimeMs) || (index > 0u && keyframe.iTimeMs <= previousDeathTime))
			{
				outStatus = "Cinematic death keyframe is invalid";
				return false;
			}

			const vector_t deathEye = XMLoadFloat3(&keyframe.vEye);
			const vector_t deathLookAt = XMLoadFloat3(&keyframe.vLookAt);

			// 판단 5. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
			if (XMVectorGetX(XMVector3LengthSq(deathLookAt - deathEye)) <= 0.000001f)
			{
				outStatus = "Cinematic death eye and lookAt must differ";
				return false;
			}

			previousDeathTime = keyframe.iTimeMs;
			deathCue.Keyframes.push_back(keyframe);
		}

		if (previousDeathTime != deathCue.iDurationMs)
		{
			outStatus = "Cinematic death cue final keyframe must match duration";
			return false;
		}

		hasDeathCue = true;
	}

	CValtanCinematicCameraDocument committed;
	committed.m_strEncounterId = std::move(encounterId);
	committed.m_Cues = std::move(staged);
	committed.m_DeathCue = std::move(deathCue);
	committed.m_hasDeathCue = hasDeathCue;
	committed.m_isReady = true;
	outDocument = std::move(committed);
	outStatus = "Loaded Valtan cinematic camera cues: " + std::to_string(outDocument.m_Cues.size());

	return true;
}

// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Validate_Draft
// 카메라 편집 초안을 유효한 문서 후보에 반영해 저장 전 상태를 준비한다.
bool_t CValtanCinematicCameraDocument::Stage_CameraDraft(
	const vector<VALTAN_CINEMATIC_CAMERA_CUE>& cues,
	const bool_t hasDeathCue,
	const VALTAN_CINEMATIC_CAMERA_CUE& deathCue,
	const CEncounterPatternReference& encounter,
	CValtanCinematicCameraDocument& outDocument,
	string& outText,
	string& outStatus) const
{
	if (!m_isReady)
	{
		outStatus = "Cinematic camera authoring requires a loaded source document";
		return false;
	}

	CValtanCinematicCameraDocument staged = *this;
	staged.m_Cues = cues;
	staged.m_hasDeathCue = hasDeathCue;
	staged.m_DeathCue = hasDeathCue ? deathCue : VALTAN_CINEMATIC_CAMERA_CUE{};
	string serialized;

	// 판단 1. 카메라 수정 후보를 실제 저장 형식으로 직렬화한 뒤 Encounter 기준으로 다시 읽어 검증한다. 이
	// 왕복에 성공한 값만 활성 초안에 반영한다.
	if (!staged.Serialize_Text(serialized, outStatus))
	{
		return false;
	}

	CValtanCinematicCameraDocument validated;

	if (!Parse_Text(serialized, encounter, validated, outStatus))
	{
		return false;
	}

	outDocument = std::move(validated);
	outText = std::move(serialized);
	outStatus = "Validated cinematic camera authoring draft";

	return true;
}

// 호출 위치 · CValtanCinematicCameraDocument::Stage_CameraDraft
// 현재 카메라 문서를 디스크에 기록할 JSON 텍스트로 직렬화한다.
bool_t CValtanCinematicCameraDocument::Serialize_Text(string& outText, string& outStatus) const
{
	if (!m_isReady || m_strEncounterId.empty())
	{
		outStatus = "Cinematic camera document is not ready to serialize";
		return false;
	}

	ostringstream output;
	output << std::setprecision(numeric_limits<f32_t>::max_digits10);
	output << "{\n"
			  "  \"schema\": \""
		   << SCHEMA
		   << "\",\n"
			  "  \"formatVersion\": "
		   << FORMAT_VERSION
		   << ",\n"
			  "  \"encounterId\": \""
		   << CDataJson::Escape(m_strEncounterId)
		   << "\",\n"
			  "  \"provenance\": \"PROJECT_AUTHORED\",\n"
			  "  \"cues\": [";

	// 판단 1. 문서의 Encounter와 카메라 보간·추적 모드를 모두 저장 형식으로 표현할 수 있어야 한다. 알 수 없는
	// enum이나 잘못된 추적은 누락시키지 않고 저장 실패로 반환한다.
	for (size_t index = 0u; index < m_Cues.size(); ++index)
	{
		const VALTAN_CINEMATIC_CAMERA_CUE& cue = m_Cues[index];
		const char_t* easing = Easing_Text(cue.eEasing);
		const char_t* interpolation = Interpolation_Text(cue.eInterpolation);

		if (nullptr == easing || nullptr == interpolation)
		{
			outStatus = "Cinematic camera cue has unsupported interpolation or easing";
			return false;
		}

		output << (0u == index ? "\n" : ",\n") << "    {\n"
			   << "      \"cueId\": \"" << CDataJson::Escape(cue.strCueId) << "\",\n"
			   << "      \"patternId\": \"" << CDataJson::Escape(cue.strPatternId) << "\",\n"
			   << "      \"stageId\": \"" << CDataJson::Escape(cue.strStageId) << '"';

		if (!Write_Tracking(output, cue.eTrackingMode, cue.vTrackingOrigin))
		{
			outStatus = "Cinematic camera cue has an unsupported tracking mode";
			return false;
		}

		output << ",\n      \"durationMs\": " << cue.iDurationMs;

		if (0u != cue.iTransitionInMs)
		{
			if (cue.iTransitionInMs > cue.iDurationMs ||
				cue.iTransitionInMs > VALTAN_CINEMATIC_CAMERA_CUE::MAX_TRANSITION_IN_MS)
			{
				outStatus = "Cinematic camera cue transition is out of bounds";
				return false;
			}

			output << ",\n      \"transitionInMs\": " << cue.iTransitionInMs;
		}

		if (0u != cue.iTransitionOutMs)
		{
			if (cue.iTransitionOutMs > VALTAN_CINEMATIC_CAMERA_CUE::MAX_TRANSITION_IN_MS)
			{
				outStatus = "Cinematic camera cue exit transition is out of bounds";
				return false;
			}

			output << ",\n      \"transitionOutMs\": " << cue.iTransitionOutMs;
		}

		output << ",\n      \"interpolation\": \"" << interpolation << "\",\n"
			   << "      \"easing\": \"" << easing << "\",\n"
			   << "      \"shakeAmplitude\": " << cue.fShakeAmplitude << ",\n"
			   << "      \"shakeDurationMs\": " << cue.iShakeDurationMs << ",\n"
			   << "      \"keyframes\": ";
		Write_Keyframes(output, cue.Keyframes, "      ");
		output << "\n    }";
	}

	if (!m_Cues.empty())
	{
		output << '\n';
	}

	output << "  ],\n  \"deathCue\": ";

	if (!m_hasDeathCue)
	{
		output << "{}";
	}
	else
	{
		const char_t* easing = Easing_Text(m_DeathCue.eEasing);
		const char_t* interpolation = Interpolation_Text(m_DeathCue.eInterpolation);

		if (nullptr == easing || nullptr == interpolation)
		{
			outStatus = "Cinematic death cue has unsupported interpolation or easing";
			return false;
		}

		output << "{\n"
			   << "    \"cueId\": \"" << CDataJson::Escape(m_DeathCue.strCueId) << "\",\n"
			   << "    \"durationMs\": " << m_DeathCue.iDurationMs << ",\n"
			   << "    \"interpolation\": \"" << interpolation << "\",\n"
			   << "    \"easing\": \"" << easing << "\",\n"
			   << "    \"shakeAmplitude\": " << m_DeathCue.fShakeAmplitude << ",\n"
			   << "    \"shakeDurationMs\": " << m_DeathCue.iShakeDurationMs << ",\n"
			   << "    \"keyframes\": ";
		Write_Keyframes(output, m_DeathCue.Keyframes, "    ");
		output << "\n  }";
	}

	output << "\n}\n";
	outText = output.str();
	outStatus = "Serialized cinematic camera document";

	return true;
}

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Ready_CinematicCamera
// m_strEncounterId, m_Cues를 비우고 m_isReady 값을 false로 되돌린다.
void CValtanCinematicCameraDocument::Clear()
{
	m_strEncounterId.clear();
	m_Cues.clear();
	m_DeathCue = VALTAN_CINEMATIC_CAMERA_CUE{};
	m_hasDeathCue = false;
	m_isReady = false;
}

// 호출 위치 · ValtanCinematicCameraController.cpp의 CValtanCinematicCameraController::Update
// m_Cues에서 strPatternId 값이 patternId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::VALTAN_CINEMATIC_CAMERA_CUE* CValtanCinematicCameraDocument::Find_Cue(
	const string_view patternId, const uint32_t stageIndex, const string_view stageActionId) const
{
	const auto iter = std::find_if(
		m_Cues.begin(),
		m_Cues.end(),
		[patternId, stageIndex, stageActionId](const VALTAN_CINEMATIC_CAMERA_CUE& cue)
		{
			return cue.strPatternId == patternId && cue.iStageIndex == stageIndex &&
				   cue.strStageActionId == stageActionId;
		});

	return m_Cues.end() == iter ? nullptr : &(*iter);
}
NS_END
