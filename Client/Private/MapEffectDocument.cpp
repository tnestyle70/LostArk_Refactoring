#include "MapEffectDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "RuntimeDocument.h"
#include <charconv>
#include <cctype>

NS_BEGIN(Client::MapEffectReader)
constexpr const char_t* SCHEMA = "lostark.map-effect-presentation";
constexpr uint32_t FORMAT_VERSION = 1u;

constexpr uint64_t MAXIMUM_MAP_EFFECT_BYTES = 4u * 1024u * 1024u;

// 대표 호출 위치 · CMapEffectDocument::Load_WithRawBaseline
// 맵 이펙트 문서를 읽기 전용으로 열고 길이를 확인해 모든 바이트를 outText에 읽는다. 파일 열기·크기·부분 읽기에 실패하면 핸들을 정리하고 실패한다.
bool_t ReadTextFile(const std::filesystem::path& path, string& outText, string* outStatus = nullptr)
{
	outText.clear();

	const HANDLE file = CreateFileW(
		path.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	// 판단 1. CloseHandle 호출에 필요한 file의 조건을 먼저 확인한다. INVALID_HANDLE_VALUE == file인 경우에는 false를 반환한다.
	if (INVALID_HANDLE_VALUE == file)
	{
		if (nullptr != outStatus)
		{
			*outStatus = "Map Effect source could not be opened";
		}

		return false;
	}

	LARGE_INTEGER size{};

	if (FALSE == GetFileSizeEx(file, &size) || size.QuadPart <= 0ll ||
		static_cast<uint64_t>(size.QuadPart) > MAXIMUM_MAP_EFFECT_BYTES)
	{
		CloseHandle(file);

		if (nullptr != outStatus)
		{
			*outStatus = "Map Effect source is empty or exceeds 4 MiB";
		}

		return false;
	}

	outText.resize(static_cast<size_t>(size.QuadPart));
	size_t offset = 0u;

	while (offset < outText.size())
	{
		const DWORD request = static_cast<DWORD>(
			(std::min)(outText.size() - offset, static_cast<size_t>((numeric_limits<DWORD>::max)())));
		DWORD read = 0u;

		if (FALSE == ReadFile(file, outText.data() + offset, request, &read, nullptr) || 0u == read)
		{
			CloseHandle(file);
			outText.clear();

			if (nullptr != outStatus)
			{
				*outStatus = "Map Effect source read was incomplete";
			}

			return false;
		}

		offset += read;
	}

	CloseHandle(file);

	return true;
}

// 호출 위치 · WriteRawAtomicIfUnchanged (반환값을 temporary에 저장)
// 맵 이펙트 저장 목적지에 작업 역할과 단조 시계·원자 증가 번호를 붙여 트랜잭션마다 별도 임시 파일명을 만든다.
std::filesystem::path MakeSaveTransactionPath(const std::filesystem::path& destination, const wchar_t* role)
{
	static std::atomic_uint64_t counter = 0u;

	return destination.wstring() + L"." + role + L"." +
		   std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()) + L"." +
		   std::to_wstring(counter.fetch_add(1u, std::memory_order_relaxed));
}

// 대표 호출 위치 · CMapEffectDocument::Save_AtomicIfUnchanged
// 변경 내용을 temporary 임시 파일에 쓴 뒤 path 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t WriteRawAtomicIfUnchanged(
	const std::filesystem::path& path, const string_view replacement, const string_view expected, string& outStatus)
{
	outStatus.clear();
	string observed;

	// 판단 1. MakeSaveTransactionPath도 path를 사용하므로 먼저 ReadTextFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ReadTextFile(path, observed, &outStatus) || observed != expected)
	{
		outStatus = "Map Effect source changed on disk after it was loaded; Reload before saving";
		return false;
	}

	const std::filesystem::path temporary = MakeSaveTransactionPath(path, L"tmp");
	const HANDLE file =
		CreateFileW(temporary.c_str(), GENERIC_WRITE, 0u, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (INVALID_HANDLE_VALUE == file)
	{
		outStatus = "Map Effect temporary source could not be created";
		return false;
	}

	size_t offset = 0u;
	bool_t wrote = true;

	while (offset < replacement.size())
	{
		const DWORD request = static_cast<DWORD>(
			(std::min)(replacement.size() - offset, static_cast<size_t>((numeric_limits<DWORD>::max)())));
		DWORD written = 0u;

		if (FALSE == WriteFile(file, replacement.data() + offset, request, &written, nullptr) || 0u == written)
		{
			wrote = false;
			break;
		}

		offset += written;
	}

	const bool_t flushed = wrote && FALSE != FlushFileBuffers(file);

	CloseHandle(file);

	if (!flushed)
	{
		DeleteFileW(temporary.c_str());
		outStatus = "Map Effect temporary source write/flush failed";
		return false;
	}

	/* Second exact-byte CAS immediately before the write-through replace. */
	observed.clear();

	if (!ReadTextFile(path, observed, &outStatus) || observed != expected)
	{
		DeleteFileW(temporary.c_str());
		outStatus = "Map Effect source changed during save; temporary data was discarded";
		return false;
	}

	if (FALSE == MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		DeleteFileW(temporary.c_str());
		outStatus = "Map Effect write-through source replace failed";
		return false;
	}

	outStatus = "Map Effect source replaced by exact-byte two-pass CAS";

	return true;
}

// 호출 위치 · CMapEffectDocument::Parse
bool_t IsExactObject(
	const DATA_JSON_VALUE& value,
	const initializer_list<const char_t*> keys,
	const char_t* optionalKey = nullptr,
	const char_t* secondOptionalKey = nullptr)
{
	// 판단 1. keys의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
	const size_t optionalCount = (nullptr != optionalKey && nullptr != value.Find(optionalKey) ? 1u : 0u) +
								 (nullptr != secondOptionalKey && nullptr != value.Find(secondOptionalKey) ? 1u : 0u);

	if (!value.Is_Object() || value.Get_Object().size() != keys.size() + optionalCount)
	{
		return false;
	}

	for (const auto* key : keys)
	{
		if (!value.Find(key))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CMapEffectDocument::Parse (value에 world.placementId 전달)
// value가 비어 있는 경우 또는 value.size() 값이 maximumLength 초과인 경우 false를 반환한다.
bool_t IsStableId(const string& value, const size_t maximumLength)
{
	// 판단 1. value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (value.empty() || value.size() > maximumLength)
	{
		return false;
	}

	for (const unsigned char c : value)
	{
		if (!std::isalnum(c) && c != '.' && c != '_' && c != '-')
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CMapEffectDocument::Parse (outValue에 world.placementId 전달)
// JSON 항목에서 문자열 값을 읽어 outValue에 기록한다.
bool_t ReadString(const DATA_JSON_VALUE& parent, const char_t* key, string& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String())
	{
		return false;
	}

	outValue = value->Get_String();

	return true;
}

// 호출 위치 · CMapEffectDocument::Parse (outValue에 surface.emissiveIntensity 전달)
// value가 null인 경우 또는 value가 JSON 숫자가 아닌 경우 false를 반환한다. key로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 outValue에 기록한다.
bool_t ReadFinite(
	const DATA_JSON_VALUE& parent, const char_t* key, const double minimum, const double maximum, f32_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number())
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < minimum || number > maximum)
	{
		return false;
	}

	outValue = static_cast<f32_t>(number);

	return std::isfinite(outValue);
}

// 호출 위치 · CMapEffectDocument::Parse (outValue에 surface.materialIndex 전달)
// value가 null인 경우 또는 value가 JSON 숫자가 아닌 경우 false를 반환한다. key로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 outValue에 기록한다.
bool_t ReadUInt32(const DATA_JSON_VALUE& parent, const char_t* key, const uint32_t maximum, uint32_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number())
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > maximum || std::floor(number) != number)
	{
		return false;
	}

	outValue = static_cast<uint32_t>(number);

	return true;
}

// 호출 위치 · CMapEffectDocument::Parse
// parsed 값을 인자 outValue에 기록한다.
bool_t ParsePlacementId(const string& text, uint64_t& outValue)
{
	// 판단 1. outValue 갱신에 필요한 text의 조건을 먼저 확인한다. text.empty() || text.size() > 20u || (text.size() > 1u
	// && text.front() == '0')인 경우에는 false를 반환한다.
	if (text.empty() || text.size() > 20u || (text.size() > 1u && text.front() == '0'))
	{
		return false;
	}

	uint64_t parsed = 0u;
	const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed, 10);

	if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || 0u == parsed)
	{
		return false;
	}

	outValue = parsed;

	return true;
}

// 호출 위치 · CMapEffectDocument::Parse
// JSON 항목에서 숫자 값을 읽어 staged[index]에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
template <size_t Count>
bool_t ReadVector(
	const DATA_JSON_VALUE& parent,
	const char_t* key,
	const double minimum,
	const double maximum,
	array<f32_t, Count>& outValues)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || value->Get_Array().size() != Count)
	{
		return false;
	}

	array<f32_t, Count> staged{};

	for (size_t index = 0u; index < Count; ++index)
	{
		const DATA_JSON_VALUE& component = value->Get_Array()[index];

		if (!component.Is_Number() || !std::isfinite(component.Get_Number()) || component.Get_Number() < minimum ||
			component.Get_Number() > maximum)
		{
			return false;
		}

		staged[index] = static_cast<f32_t>(component.Get_Number());

		if (!std::isfinite(staged[index]))
		{
			return false;
		}
	}

	outValues = staged;

	return true;
}

// 호출 위치 · CMapEffectDocument::Serialize (value에 surface.independentEffectId 전달)
// JSON 문자열을 깨뜨릴 수 있는 따옴표·역슬래시 등의 문자를 이스케이프한 표기로 바꾼다.
string EscapeJson(const string& value)
{
	string result;
	result.reserve(value.size() + 8u);

	// 판단 1. result에 넣을 값은 value의 각 항목에서 가져온다.
	for (const unsigned char character : value)
	{
		switch (character)
		{
		case '\\':
			result += "\\\\";
			break;
		case '"':
			result += "\\\"";
			break;
		case '\b':
			result += "\\b";
			break;
		case '\f':
			result += "\\f";
			break;
		case '\n':
			result += "\\n";
			break;
		case '\r':
			result += "\\r";
			break;
		case '\t':
			result += "\\t";
			break;
		default:
			if (character < 0x20u)
			{
				ostringstream escaped;
				escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<uint32_t>(character);
				result += escaped.str();
			}
			else
			{
				result.push_back(static_cast<char_t>(character));
			}
			break;
		}
	}

	return result;
}

// 호출 위치 · CMapEffectDocument::Serialize (value에 world.orientationPolicy 전달)
// value의 열거값을 문자열 표기로 바꾼다. 예를 들어 MAP_EFFECT_ORIENTATION_POLICY::WORLD은 "WORLD"에 대응한다.
const char_t* ToString(const MAP_EFFECT_ORIENTATION_POLICY value)
{
	// 판단 1. value의 각 값에 대응하는 문자열을 여기서 선택한다. MAP_EFFECT_ORIENTATION_POLICY::WORLD에는 "WORLD"이 대응한다.
	switch (value)
	{
	case MAP_EFFECT_ORIENTATION_POLICY::WORLD:
		return "WORLD";
	case MAP_EFFECT_ORIENTATION_POLICY::CAMERA_FACING_WORLD:
		return "CAMERA_FACING_WORLD";
	default:
		return "";
	}
}

// 호출 위치 · CMapEffectDocument::Serialize (value에 world.activationPolicy 전달)
// value의 열거값을 문자열 표기로 바꾼다. 예를 들어 MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE은 "LEVEL_ACTIVE"에 대응한다.
const char_t* ToString(const MAP_EFFECT_ACTIVATION_POLICY value)
{
	switch (value)
	{
	case MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE:
		return "LEVEL_ACTIVE";
	case MAP_EFFECT_ACTIVATION_POLICY::SERVER_PATTERN_WINDOW:
		return "SERVER_PATTERN_WINDOW";
	case MAP_EFFECT_ACTIVATION_POLICY::SERVER_PICKUP:
		return "SERVER_PICKUP";
	default:
		return "";
	}
}

// 호출 위치 · CMapEffectDocument::Serialize (value에 world.playbackPolicy 전달)
// value의 열거값을 문자열 표기로 바꾼다. 예를 들어 MAP_EFFECT_PLAYBACK_POLICY::LOCAL_LOOP은 "LOCAL_LOOP"에 대응한다.
const char_t* ToString(const MAP_EFFECT_PLAYBACK_POLICY value)
{
	// 판단 1. value의 각 값에 대응하는 문자열을 여기서 선택한다. MAP_EFFECT_PLAYBACK_POLICY::LOCAL_LOOP에는 "LOCAL_LOOP"이
	// 대응한다.
	switch (value)
	{
	case MAP_EFFECT_PLAYBACK_POLICY::LOCAL_LOOP:
		return "LOCAL_LOOP";
	case MAP_EFFECT_PLAYBACK_POLICY::SOURCE_LOOP:
		return "SOURCE_LOOP";
	case MAP_EFFECT_PLAYBACK_POLICY::SOURCE_ONCE:
		return "SOURCE_ONCE";
	case MAP_EFFECT_PLAYBACK_POLICY::SERVER_CLOCK_SAMPLE:
		return "SERVER_CLOCK_SAMPLE";
	default:
		return "";
	}
}
NS_END

NS_BEGIN(Client)
using namespace MapEffectReader;

// path, expectedAreaId, rawBaseline를 Load_WithRawBaseline에 넘긴다.
bool_t CMapEffectDocument::Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus)
{
	string rawBaseline;

	return Load_WithRawBaseline(path, expectedAreaId, rawBaseline, outStatus);
}

bool_t CMapEffectDocument::Load_Product(
	const std::filesystem::path& path, const string& expectedAreaId, string& outStatus)
{
	DATA_JSON_VALUE root;
	DATA_JSON_PARSE_LIMITS limits;
	limits.iMaximumBytes = MAXIMUM_MAP_EFFECT_BYTES;

	// 판단 1. Read_Document도 root를 사용하므로 먼저 Load_MapLayer의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (path.empty() || expectedAreaId.empty() || !CRuntimeDocument::Load_MapLayer(path, root, limits))
	{
		outStatus = "Published map effect document is missing or invalid: " + path.string() + ".lbin";
		return false;
	}

	return Read_Document(root, expectedAreaId, outStatus);
}

// path가 비어 있는 경우 또는 ReadTextFile(path, outRawBaseline, &outStatus) 검사를 통과하지 못한 경우 false를 반환한다. 입력 path와 outRawBaseline, &outStatus를 ReadTextFile에 전달한다.
bool_t CMapEffectDocument::Load_WithRawBaseline(
	const std::filesystem::path& path, const string& expectedAreaId, string& outRawBaseline, string& outStatus)
{
	outRawBaseline.clear();

	// 판단 1. Parse도 outRawBaseline를 사용하므로 먼저 ReadTextFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (path.empty() || !ReadTextFile(path, outRawBaseline, &outStatus))
	{
		outStatus = "Map Effect document is unreadable: " + path.string();
		return false;
	}

	if (!Parse(outRawBaseline, expectedAreaId, outStatus))
	{
		outRawBaseline.clear();
		return false;
	}

	return true;
}

// text를 JSON 값 root으로 해석한다. 결과의 "presentations" 필드를 확인한다.
bool_t CMapEffectDocument::Parse(const string& text, const string& expectedAreaId, string& outStatus)
{
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Read_Document도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (text.empty() || expectedAreaId.empty() || !CDataJson::Parse(text, root, parseError))
	{
		outStatus = "Map Effect document parse failed: " + parseError;
		return false;
	}

	return Read_Document(root, expectedAreaId, outStatus);
}

// 저작본과 게시본에 같은 Area·행 검사를 적용한다. 마지막 행까지 통과한 경우에만 기존 상태를 교체한다.
bool_t CMapEffectDocument::Read_Document(const DATA_JSON_VALUE& root, const string& expectedAreaId, string& outStatus)
{
	if (!IsExactObject(root, {"schema", "formatVersion", "areaId", "presentations"}))
	{
		outStatus = "Map Effect document root has unexpected properties";
		return false;
	}

	string schema;
	string areaId;
	uint32_t version = 0u;
	const DATA_JSON_VALUE* presentations = root.Find("presentations");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 presentations의 JSON 형식을 먼저 확인한다.
	if (!ReadString(root, "schema", schema) || schema != SCHEMA ||
		!ReadUInt32(root, "formatVersion", FORMAT_VERSION, version) || version != FORMAT_VERSION ||
		!ReadString(root, "areaId", areaId) || areaId != expectedAreaId || !IsStableId(areaId, 128u) ||
		nullptr == presentations || !presentations->Is_Array() || presentations->Get_Array().empty() ||
		presentations->Get_Array().size() > MAX_PRESENTATION_COUNT)
	{
		outStatus = "Map Effect document header is invalid";
		return false;
	}

	vector<MAP_EFFECT_SURFACE_PRESENTATION> stagedSurfaces;
	vector<MAP_EFFECT_WORLD_PRESENTATION> stagedWorldEffects;
	unordered_set<string> independentIds;
	unordered_set<string> placementIds;
	unordered_set<uint64_t> surfacePlacementIds;
	uint32_t pickupCount = 0u;

	// 판단 2. presentations->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& row : presentations->Get_Array())
	{
		string kind;
		string independentId;
		string displayName;

		// 판단 2-1. independentIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!ReadString(row, "presentationKind", kind) || !ReadString(row, "independentEffectId", independentId) ||
			!IsStableId(independentId, 160u) || !ReadString(row, "displayName", displayName) || displayName.empty() ||
			displayName.size() > 160u || !independentIds.insert(independentId).second)
		{
			outStatus = "Map Effect presentation identity is invalid or duplicated";
			return false;
		}

		if (kind == "DEPLOY_SURFACE_OVERLAY")
		{
			if (!IsExactObject(
					row,
					{"independentEffectId",
					 "displayName",
					 "presentationKind",
					 "owners",
					 "visibleStates",
					 "materialIndex",
					 "emissiveIntensity",
					 "emissiveColor",
					 "maskPower"}))
			{
				outStatus = "Map Effect surface row has unexpected properties";
				return false;
			}

			const DATA_JSON_VALUE* owners = row.Find("owners");
			const DATA_JSON_VALUE* visibleStates = row.Find("visibleStates");
			MAP_EFFECT_SURFACE_PRESENTATION surface;
			surface.independentEffectId = independentId;
			surface.displayName = displayName;
			array<f32_t, 4u> color{};

			// 판단 2-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 owners의 JSON 형식을 먼저 확인한다.
			// 실패 조건 1. 표면 소유자 목록이 존재하고 1개 이상이며 허용 수를 넘지 않아야 한다.
			// 실패 조건 2. 표면 입력과 마스크 수치까지 유효해야 소유자에 재질 효과를 연결한다.
			if (nullptr == owners || !owners->Is_Array() || owners->Get_Array().empty() ||
				owners->Get_Array().size() > MAX_SURFACE_OWNER_COUNT || nullptr == visibleStates ||
				!visibleStates->Is_Array() || visibleStates->Get_Array().empty() ||
				!ReadUInt32(row, "materialIndex", 255u, surface.materialIndex) ||
				!ReadFinite(row, "emissiveIntensity", 0.0, 64.0, surface.emissiveIntensity) ||
				!ReadVector(row, "emissiveColor", 0.0, 16.0, color) ||
				!ReadFinite(row, "maskPower", 0.01, 32.0, surface.maskPower))
			{
				outStatus = "Map Effect surface fields are invalid";
				return false;
			}

			unordered_set<string> groupIds;

			// 판단 2-3. surface.owners에 넣을 값은 owners->Get_Array()의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& owner : owners->Get_Array())
			{
				string groupId;
				string placementIdText;
				uint64_t placementId = 0u;

				// 판단 2-3-1. groupIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!IsExactObject(owner, {"groupId", "placementId"}) || !ReadString(owner, "groupId", groupId) ||
					!IsStableId(groupId, 160u) || !ReadString(owner, "placementId", placementIdText) ||
					!ParsePlacementId(placementIdText, placementId) || !groupIds.insert(groupId).second ||
					!surfacePlacementIds.insert(placementId).second)
				{
					outStatus = "Map Effect surface owner is invalid or duplicated";
					return false;
				}

				surface.owners.push_back({std::move(groupId), placementId});
			}

			/* Product rendering currently exposes one exact gate: the overlay is
			   part of the intact Deploy surface and disappears when the Server
			   advances it to BREAKING.  Reject broader authoring here so a document
			   accepted by the parser cannot later be refused by the runtime. */
			if (1u != visibleStates->Get_Array().size() || !visibleStates->Get_Array().front().Is_String() ||
				"INTACT" != visibleStates->Get_Array().front().Get_String())
			{
				outStatus = "Map Effect surface visibility must be exactly [INTACT]";
				return false;
			}

			surface.visibleStates.push_back("INTACT");
			surface.emissiveColor = {color[0], color[1], color[2], color[3]};
			stagedSurfaces.push_back(std::move(surface));
			continue;
		}

		if (kind == "EFFECT_DOCUMENT")
		{
			if (!IsExactObject(
					row,
					{"independentEffectId",
					 "displayName",
					 "presentationKind",
					 "placementId",
					 "effectAssetId",
					 "position",
					 "rotationQuaternion",
					 "scale",
					 "orientationPolicy",
					 "activationPolicy",
					 "activationSetId",
					 "activationWindows",
					 "playbackPolicy"},
					"maxDrawDistanceMeters",
					"pickup"))
			{
				outStatus = "Map Effect world row has unexpected properties";
				return false;
			}

			MAP_EFFECT_WORLD_PRESENTATION world;
			world.independentEffectId = independentId;
			world.displayName = displayName;
			string orientation;
			string activation;
			string playback;
			array<f32_t, 3u> position{};
			array<f32_t, 4u> rotation{};
			array<f32_t, 3u> scale{};
			const DATA_JSON_VALUE* activationWindows = row.Find("activationWindows");

			// 실패 조건 1. 배치 ID가 안정적이고 중복되지 않아야 하며 실제 이펙트 자산을 참조해야 한다.
			// 실패 조건 2. 변환·재생 설정과 선택 표시 거리가 맞아야 월드에 그 배치를 적용한다.
			if (!ReadString(row, "placementId", world.placementId) || !IsStableId(world.placementId, 160u) ||
				!placementIds.insert(world.placementId).second ||
				!ReadString(row, "effectAssetId", world.effectAssetId) || !IsStableId(world.effectAssetId, 160u) ||
				!ReadVector(row, "position", -100000.0, 100000.0, position) ||
				!ReadVector(row, "rotationQuaternion", -1.0, 1.0, rotation) ||
				!ReadVector(row, "scale", 0.001, 1000.0, scale) || !ReadString(row, "orientationPolicy", orientation) ||
				!ReadString(row, "activationPolicy", activation) ||
				!ReadString(row, "activationSetId", world.activationSetId) || nullptr == activationWindows ||
				!activationWindows->Is_Array() || !ReadString(row, "playbackPolicy", playback) ||
				(nullptr != row.Find("maxDrawDistanceMeters") &&
				 !ReadFinite(row, "maxDrawDistanceMeters", 0.0, 100000.0, world.maxDrawDistanceMeters)))
			{
				outStatus = "Map Effect world fields are invalid";
				return false;
			}

			const double lengthSquared =
				static_cast<double>(rotation[0]) * rotation[0] + static_cast<double>(rotation[1]) * rotation[1] +
				static_cast<double>(rotation[2]) * rotation[2] + static_cast<double>(rotation[3]) * rotation[3];

			if (lengthSquared < 0.999 || lengthSquared > 1.001)
			{
				outStatus = "Map Effect world quaternion is not normalized";
				return false;
			}

			if (orientation == "WORLD")
			{
				world.orientationPolicy = MAP_EFFECT_ORIENTATION_POLICY::WORLD;
			}
			else if (orientation == "CAMERA_FACING_WORLD")
			{
				world.orientationPolicy = MAP_EFFECT_ORIENTATION_POLICY::CAMERA_FACING_WORLD;
			}
			else
			{
				outStatus = "Map Effect orientation policy is invalid";
				return false;
			}

			if (activation == "LEVEL_ACTIVE")
			{
				world.activationPolicy = MAP_EFFECT_ACTIVATION_POLICY::LEVEL_ACTIVE;
			}
			else if (activation == "SERVER_PATTERN_WINDOW")
			{
				world.activationPolicy = MAP_EFFECT_ACTIVATION_POLICY::SERVER_PATTERN_WINDOW;
			}
			else if (activation == "SERVER_PICKUP")
			{
				world.activationPolicy = MAP_EFFECT_ACTIVATION_POLICY::SERVER_PICKUP;
			}
			else
			{
				outStatus = "Map Effect activation policy is invalid";
				return false;
			}

			if ((world.activationPolicy != MAP_EFFECT_ACTIVATION_POLICY::SERVER_PATTERN_WINDOW &&
				 (!world.activationSetId.empty() || !activationWindows->Get_Array().empty())) ||
				(world.activationPolicy == MAP_EFFECT_ACTIVATION_POLICY::SERVER_PATTERN_WINDOW &&
				 (!IsStableId(world.activationSetId, 160u) || activationWindows->Get_Array().empty() ||
				  activationWindows->Get_Array().size() > 32u)))
			{
				outStatus = "Map Effect activation set is invalid";
				return false;
			}

			unordered_set<string> activationTuples;
			uint32_t previousOffset = 0u;

			for (size_t windowIndex = 0u; windowIndex < activationWindows->Get_Array().size(); ++windowIndex)
			{
				const DATA_JSON_VALUE& value = activationWindows->Get_Array()[windowIndex];
				MAP_EFFECT_ACTIVATION_WINDOW window;

				// 실패 조건 1. 패턴·단계 ID와 이펙트 시각은 한 활성 구간을 식별하는 필수 필드다.
				// 실패 조건 2. 같은 활성 조건 조합이 반복되면 이벤트 하나가 두 배치를 동시에 뜻할 수 있어 거절한다.
				if (!IsExactObject(value, {"patternId", "stageId", "effectTimelineOffsetMs"}) ||
					!ReadString(value, "patternId", window.patternId) || !IsStableId(window.patternId, 128u) ||
					!ReadString(value, "stageId", window.stageId) || !IsStableId(window.stageId, 128u) ||
					!ReadUInt32(value, "effectTimelineOffsetMs", 3600000u, window.effectTimelineOffsetMs) ||
					(windowIndex > 0u && window.effectTimelineOffsetMs <= previousOffset) ||
					!activationTuples.insert(window.patternId + "\n" + window.stageId).second)
				{
					outStatus = "Map Effect activation window is invalid or duplicated";
					return false;
				}

				previousOffset = window.effectTimelineOffsetMs;
				world.activationWindows.push_back(std::move(window));
			}

			if (playback == "LOCAL_LOOP")
			{
				world.playbackPolicy = MAP_EFFECT_PLAYBACK_POLICY::LOCAL_LOOP;
			}
			else if (playback == "SOURCE_LOOP")
			{
				world.playbackPolicy = MAP_EFFECT_PLAYBACK_POLICY::SOURCE_LOOP;
			}
			else if (playback == "SOURCE_ONCE")
			{
				world.playbackPolicy = MAP_EFFECT_PLAYBACK_POLICY::SOURCE_ONCE;
			}
			else if (playback == "SERVER_CLOCK_SAMPLE")
			{
				world.playbackPolicy = MAP_EFFECT_PLAYBACK_POLICY::SERVER_CLOCK_SAMPLE;
			}
			else
			{
				outStatus = "Map Effect playback policy is invalid";
				return false;
			}

			if ((world.activationPolicy == MAP_EFFECT_ACTIVATION_POLICY::SERVER_PATTERN_WINDOW) !=
				(world.playbackPolicy == MAP_EFFECT_PLAYBACK_POLICY::SERVER_CLOCK_SAMPLE))
			{
				outStatus = "Map Effect activation/playback policies do not match";
				return false;
			}

			const DATA_JSON_VALUE* pickupValue = row.Find("pickup");

			if ((nullptr != pickupValue) != (world.activationPolicy == MAP_EFFECT_ACTIVATION_POLICY::SERVER_PICKUP))
			{
				outStatus = "Map Effect pickup metadata requires SERVER_PICKUP activation";
				return false;
			}

			if (nullptr != pickupValue)
			{
				if (++pickupCount > 16u)
				{
					outStatus = "Map Effect exceeds 16 Server pickups";
					return false;
				}

				MAP_EFFECT_PICKUP pickup;
				array<f32_t, 3u> landing{};

				// 실패 조건 1. 픽업에는 연결할 벽 그룹과 유한한 착지점, 허용 범위의 낙하·반경이 필요하다.
				// 실패 조건 2. 픽업을 구동하는 원본 재생 정책과 일치하는지도 함께 검사한다.
				if (!IsExactObject(
						*pickupValue,
						{"wallGroupId", "landingPosition", "fallDurationMs", "pickupRadiusM"}) ||
					!ReadString(*pickupValue, "wallGroupId", pickup.wallGroupId) ||
					!IsStableId(pickup.wallGroupId, 160u) ||
					!ReadVector(*pickupValue, "landingPosition", -100000.0, 100000.0, landing) ||
					!ReadUInt32(*pickupValue, "fallDurationMs", 60000u, pickup.fallDurationMs) ||
					0u == pickup.fallDurationMs || world.placementId.size() > 128u ||
					static_cast<double>(position[1]) - landing[1] < 0.01 ||
					!ReadFinite(*pickupValue, "pickupRadiusM", 0.001, 20.0, pickup.pickupRadiusM) ||
					world.playbackPolicy != MAP_EFFECT_PLAYBACK_POLICY::SOURCE_LOOP)
				{
					outStatus =
						"Map Effect pickup requires a wall, finite landing, bounded fall/radius and SOURCE_LOOP";
					return false;
				}

				pickup.landingPosition = {landing[0], landing[1], landing[2]};
				world.pickup = std::move(pickup);
			}

			world.position = {position[0], position[1], position[2]};
			world.rotationQuaternion = {rotation[0], rotation[1], rotation[2], rotation[3]};
			world.scale = {scale[0], scale[1], scale[2]};
			stagedWorldEffects.push_back(std::move(world));
			continue;
		}

		outStatus = "Map Effect presentation kind is unsupported: " + kind;
		return false;
	}

	m_AreaId = std::move(areaId);
	m_Surfaces = std::move(stagedSurfaces);
	m_WorldEffects = std::move(stagedWorldEffects);
	m_isReady = true;
	outStatus = "Map Effect presentation ready: " + std::to_string(m_Surfaces.size()) + " surfaces, " +
				std::to_string(m_WorldEffects.size()) + " world Effects";

	return true;
}

// m_isReady 조건이 꺼진 경우 빈 값을 반환한다.
string CMapEffectDocument::Serialize() const
{
	if (!m_isReady)
	{
		return {};
	}

	ostringstream output;
	output << std::setprecision(9);
	output << "{\n  \"schema\": \"" << SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << FORMAT_VERSION << ",\n"
		   << "  \"areaId\": \"" << EscapeJson(m_AreaId) << "\",\n"
		   << "  \"presentations\": [\n";
	size_t emitted = 0u;
	const size_t total = m_Surfaces.size() + m_WorldEffects.size();

	// 판단 1. m_Surfaces의 각 surface를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
	for (const MAP_EFFECT_SURFACE_PRESENTATION& surface : m_Surfaces)
	{
		output << "    {\n"
			   << "      \"independentEffectId\": \"" << EscapeJson(surface.independentEffectId) << "\",\n"
			   << "      \"displayName\": \"" << EscapeJson(surface.displayName) << "\",\n"
			   << "      \"presentationKind\": \"DEPLOY_SURFACE_OVERLAY\",\n"
			   << "      \"owners\": [\n";

		for (size_t index = 0u; index < surface.owners.size(); ++index)
		{
			const MAP_EFFECT_SURFACE_OWNER& owner = surface.owners[index];
			output << "        { \"groupId\": \"" << EscapeJson(owner.groupId) << "\", \"placementId\": \""
				   << owner.placementId << "\" }" << (index + 1u == surface.owners.size() ? "\n" : ",\n");
		}

		output << "      ],\n      \"visibleStates\": [";

		for (size_t index = 0u; index < surface.visibleStates.size(); ++index)
		{
			output << "\"" << EscapeJson(surface.visibleStates[index]) << "\""
				   << (index + 1u == surface.visibleStates.size() ? "" : ", ");
		}

		output << "],\n"
			   << "      \"materialIndex\": " << surface.materialIndex << ",\n"
			   << "      \"emissiveIntensity\": " << surface.emissiveIntensity << ",\n"
			   << "      \"emissiveColor\": [" << surface.emissiveColor.x << ", " << surface.emissiveColor.y << ", "
			   << surface.emissiveColor.z << ", " << surface.emissiveColor.w << "],\n"
			   << "      \"maskPower\": " << surface.maskPower << "\n    }" << (++emitted == total ? "\n" : ",\n");
	}

	for (const MAP_EFFECT_WORLD_PRESENTATION& world : m_WorldEffects)
	{
		output << "    {\n"
			   << "      \"independentEffectId\": \"" << EscapeJson(world.independentEffectId) << "\",\n"
			   << "      \"displayName\": \"" << EscapeJson(world.displayName) << "\",\n"
			   << "      \"presentationKind\": \"EFFECT_DOCUMENT\",\n"
			   << "      \"placementId\": \"" << EscapeJson(world.placementId) << "\",\n"
			   << "      \"effectAssetId\": \"" << EscapeJson(world.effectAssetId) << "\",\n"
			   << "      \"position\": [" << world.position.x << ", " << world.position.y << ", " << world.position.z
			   << "],\n"
			   << "      \"rotationQuaternion\": [" << world.rotationQuaternion.x << ", " << world.rotationQuaternion.y
			   << ", " << world.rotationQuaternion.z << ", " << world.rotationQuaternion.w << "],\n"
			   << "      \"scale\": [" << world.scale.x << ", " << world.scale.y << ", " << world.scale.z << "],\n"
			   << "      \"orientationPolicy\": \"" << ToString(world.orientationPolicy) << "\",\n"
			   << "      \"activationPolicy\": \"" << ToString(world.activationPolicy) << "\",\n"
			   << "      \"activationSetId\": \"" << EscapeJson(world.activationSetId) << "\",\n"
			   << "      \"activationWindows\": [\n";

		for (size_t windowIndex = 0u; windowIndex < world.activationWindows.size(); ++windowIndex)
		{
			const MAP_EFFECT_ACTIVATION_WINDOW& window = world.activationWindows[windowIndex];
			output << "        { \"patternId\": \"" << EscapeJson(window.patternId) << "\", \"stageId\": \""
				   << EscapeJson(window.stageId) << "\", \"effectTimelineOffsetMs\": " << window.effectTimelineOffsetMs
				   << " }" << (windowIndex + 1u == world.activationWindows.size() ? "\n" : ",\n");
		}

		output << "      ],\n"
			   << "      \"playbackPolicy\": \"" << ToString(world.playbackPolicy) << "\",\n"
			   << "      \"maxDrawDistanceMeters\": " << world.maxDrawDistanceMeters;

		if (world.pickup.has_value())
		{
			const MAP_EFFECT_PICKUP& pickup = *world.pickup;
			output << ",\n      \"pickup\": { \"wallGroupId\": \"" << EscapeJson(pickup.wallGroupId)
				   << "\", \"landingPosition\": [" << pickup.landingPosition.x << ", " << pickup.landingPosition.y
				   << ", " << pickup.landingPosition.z << "], \"fallDurationMs\": " << pickup.fallDurationMs
				   << ", \"pickupRadiusM\": " << pickup.pickupRadiusM << " }";
		}

		output << "\n    }" << (++emitted == total ? "\n" : ",\n");
	}

	output << "  ]\n}\n";

	return output.str();
}

// 직접 호출 · CEffect_Tool::Try_RegisterStaticAreaWorldEffectDraft(Effect_Tool_ValtanWorld.cpp)
// expectedRawBytes가 비어 있는 경우 false를 반환한다. path, canonical, expectedRawBytes를 WriteRawAtomicIfUnchanged에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CMapEffectDocument::Save_AtomicIfUnchanged(
	const std::filesystem::path& path, const string_view expectedRawBytes, string& outStatus) const
{
	outStatus.clear();

	if (!m_isReady || path.empty() || m_AreaId.empty())
	{
		outStatus = "Map Effect authoring save has no ready document or path";
		return false;
	}

	const string canonical = Serialize();
	CMapEffectDocument roundTrip;

	// 판단 1. WriteRawAtomicIfUnchanged도 canonical를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (canonical.empty() || !roundTrip.Parse(canonical, m_AreaId, outStatus) || roundTrip.Serialize() != canonical)
	{
		outStatus = "Map Effect authoring draft failed canonical round-trip: " + outStatus;
		return false;
	}

	if (expectedRawBytes.empty())
	{
		outStatus = "Map Effect existing source save requires an exact raw-byte baseline";
		return false;
	}

	return WriteRawAtomicIfUnchanged(path, canonical, expectedRawBytes, outStatus);
}

// 호출 위치 · CEffect_Tool::Try_SavePublishValtanAreaStaticEffects(Effect_Tool_ValtanWorld.cpp)
// path, replacementRawBytes, expectedCurrentRawBytes를 WriteRawAtomicIfUnchanged에 넘긴다.
bool_t CMapEffectDocument::Restore_RawBytesAtomicIfUnchanged(
	const std::filesystem::path& path,
	const string& expectedAreaId,
	const string_view replacementRawBytes,
	const string_view expectedCurrentRawBytes,
	string& outStatus)
{
	CMapEffectDocument replacement;

	// 판단 1. WriteRawAtomicIfUnchanged 호출은 Parse 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (replacementRawBytes.empty() || expectedCurrentRawBytes.empty() ||
		!replacement.Parse(string(replacementRawBytes), expectedAreaId, outStatus))
	{
		outStatus = "Map Effect raw rollback payload is invalid: " + outStatus;
		return false;
	}

	return WriteRawAtomicIfUnchanged(path, replacementRawBytes, expectedCurrentRawBytes, outStatus);
}

// m_AreaId, m_Surfaces, m_WorldEffects를 비우고 m_isReady 값을 false로 되돌린다.
void CMapEffectDocument::Clear()
{
	m_AreaId.clear();
	m_Surfaces.clear();
	m_WorldEffects.clear();
	m_isReady = false;
}

// m_Surfaces에서 independentEffectId 값이 independentEffectId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::MAP_EFFECT_SURFACE_PRESENTATION* CMapEffectDocument::Find_Surface(const string& independentEffectId) const
{
	const auto found =
		std::ranges::find(m_Surfaces, independentEffectId, &MAP_EFFECT_SURFACE_PRESENTATION::independentEffectId);

	return found == m_Surfaces.end() ? nullptr : &*found;
}

// 직접 호출 · CEffect_Tool::Render_ValtanAreaStaticEffectSection(Effect_Tool_ValtanWorld.cpp)
// m_Surfaces에서 independentEffectId 값이 independentEffectId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::MAP_EFFECT_SURFACE_PRESENTATION* CMapEffectDocument::Edit_Surface(const string& independentEffectId)
{
	const auto found =
		std::ranges::find(m_Surfaces, independentEffectId, &MAP_EFFECT_SURFACE_PRESENTATION::independentEffectId);

	return found == m_Surfaces.end() ? nullptr : &*found;
}

// 직접 호출 · CEffect_Tool::Discard_ValtanAreaStaticEffectDraft(Effect_Tool_ValtanWorld.cpp)
// m_WorldEffects에서 independentEffectId 값이 independentEffectId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::MAP_EFFECT_WORLD_PRESENTATION* CMapEffectDocument::Find_WorldEffect(
	const string& independentEffectId) const
{
	const auto found =
		std::ranges::find(m_WorldEffects, independentEffectId, &MAP_EFFECT_WORLD_PRESENTATION::independentEffectId);

	return found == m_WorldEffects.end() ? nullptr : &*found;
}

// 직접 호출 · CEffect_Tool::Render_ValtanAreaStaticEffectSection(Effect_Tool_ValtanWorld.cpp)
// m_WorldEffects에서 independentEffectId 값이 independentEffectId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::MAP_EFFECT_WORLD_PRESENTATION* CMapEffectDocument::Edit_WorldEffect(const string& independentEffectId)
{
	const auto found =
		std::ranges::find(m_WorldEffects, independentEffectId, &MAP_EFFECT_WORLD_PRESENTATION::independentEffectId);

	return found == m_WorldEffects.end() ? nullptr : &*found;
}

bool_t CMapEffectDocument::Add_WorldEffectForAuthoring(
	const MAP_EFFECT_WORLD_PRESENTATION& presentation, string& outStatus)
{
	// 판단 1. m_isReady 조건이 꺼진 경우 false를 반환한다. validated에 준비한 전체 상태를 마지막에 현재 객체로 이동해 반영한다.
	if (!m_isReady)
	{
		outStatus = "Map Effect authoring document is not ready";
		return false;
	}

	CMapEffectDocument staged = *this;
	staged.m_WorldEffects.push_back(presentation);
	CMapEffectDocument validated;

	if (!validated.Parse(staged.Serialize(), m_AreaId, outStatus))
	{
		return false;
	}

	*this = std::move(validated);

	return true;
}

// 두 맵 이펙트 문서가 준비되어 있고 Area 및 월드 이펙트 내용이 일치해야 같은 의미의 문서로 본다.
bool_t CMapEffectDocument::Semantically_Equals(const CMapEffectDocument& other) const
{
	return m_isReady && other.m_isReady && m_AreaId == other.m_AreaId && m_Surfaces == other.m_Surfaces &&
		   m_WorldEffects == other.m_WorldEffects;
}
NS_END
