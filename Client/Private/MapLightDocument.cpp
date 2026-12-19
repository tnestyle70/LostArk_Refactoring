#include "MapLightDocument.h"
#include "Client_StdDefines.h"
#include "Engine_RenderTypes.h"
#include "DataJson.h"
#include "RuntimeDocument.h"
#include <cctype>

NS_BEGIN(Client::MapLightReader)
constexpr const char_t* SCHEMA = "lostark.map-light-presentation";
constexpr uint32_t FORMAT_VERSION = 1u;

// 호출 위치 · CMapLightDocument::Load
// path 경로를 바이너리 스트림 input으로 열어 읽는다. 읽은 데이터를 outText에 기록한다. buffer의 str 결과를 outText에 기록한다.
bool_t ReadTextFile(const std::filesystem::path& path, string& outText)
{
	ifstream input(path, std::ios::binary);

	// 판단 1. outText 갱신에 필요한 input의 조건을 먼저 확인한다. !input.is_open()인 경우에는 false를 반환한다.
	if (!input.is_open())
	{
		return false;
	}

	ostringstream buffer;
	buffer << input.rdbuf();

	if (input.bad())
	{
		return false;
	}

	outText = buffer.str();

	return true;
}

// 호출 위치 · CMapLightDocument::Parse
bool_t IsExactObject(const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	// 판단 1. keys의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
	if (!value.Is_Object() || value.Get_Object().size() != keys.size())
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

// 호출 위치 · CMapLightDocument::Parse
// JSON 항목에서 문자열 값을 읽어 outValue에 기록한다.
bool_t ReadString(const DATA_JSON_VALUE& parent, const char_t* key, string& outValue)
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

// 호출 위치 · CMapLightDocument::Parse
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
	if (!std::isfinite(number) || static_cast<float>(number) < static_cast<float>(minimum) ||
		static_cast<float>(number) > static_cast<float>(maximum))
	{
		return false;
	}

	outValue = static_cast<f32_t>(number);

	return std::isfinite(outValue);
}

// 호출 위치 · CMapLightDocument::Parse
// 입력 parent로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 outValues로 옮긴다.
bool_t ReadVector(
	const DATA_JSON_VALUE& parent,
	const char_t* key,
	const size_t expectedCount,
	const double minimum,
	const double maximum,
	vector<f32_t>& outValues)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || value->Get_Array().size() != expectedCount)
	{
		return false;
	}

	vector<f32_t> staged;
	staged.reserve(expectedCount);

	// 판단 2. staged에 넣을 값은 value->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& component : value->Get_Array())
	{
		// 판단 2-1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 component의 JSON 형식을 먼저 확인한다.
		if (!component.Is_Number())
		{
			return false;
		}

		const double number = component.Get_Number();

		// 판단 2-2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(number) || number < minimum || number > maximum)
		{
			return false;
		}

		const f32_t narrowed = static_cast<f32_t>(number);

		if (!std::isfinite(narrowed))
		{
			return false;
		}

		staged.push_back(narrowed);
	}

	outValues = std::move(staged);

	return true;
}

// 호출 위치 · CMapLightDocument::Parse
// value가 비어 있는 경우 또는 value.size() 값이 maximumLength 초과인 경우 false를 반환한다.
bool_t IsStableToken(const string& value, const size_t maximumLength, const bool_t allowColon)
{
	// 판단 1. value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (value.empty() || value.size() > maximumLength)
	{
		return false;
	}

	for (const unsigned char c : value)
	{
		if (!std::isalnum(c) && c != '.' && c != '_' && c != '-' && !(allowColon && c == ':'))
		{
			return false;
		}
	}

	return true;
}
NS_END

NS_BEGIN(Client)
using namespace MapLightReader;

// 대표 호출 위치 · MapLightPresentationRuntime.cpp의 CMapLightPresentationRuntime::Load
// text, expectedAreaId, outStatus를 Parse에 넘긴다.
bool_t CMapLightDocument::Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus)
{
	string text;

	// 판단 1. Parse도 text를 사용하므로 먼저 ReadTextFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (path.empty() || expectedAreaId.empty() || !ReadTextFile(path, text))
	{
		outStatus = "Map light document is unreadable: " + path.string();
		return false;
	}

	return Parse(text, expectedAreaId, outStatus);
}

bool_t CMapLightDocument::Load_Product(
	const std::filesystem::path& path, const string& expectedAreaId, string& outStatus)
{
	DATA_JSON_VALUE root;

	// 판단 1. Read_Document도 root를 사용하므로 먼저 Load_MapLayer의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (path.empty() || expectedAreaId.empty() || !CRuntimeDocument::Load_MapLayer(path, root))
	{
		outStatus = "Published map light document is missing or invalid: " + path.string() + ".lbin";
		return false;
	}

	return Read_Document(root, expectedAreaId, outStatus);
}

// 호출 위치 · MapLightPresentationRuntime.cpp의 CMapLightPresentationRuntime::Clear
// m_AreaId, m_Provenance, m_Lights를 비우고 m_isReady 값을 false로 되돌린다.
void CMapLightDocument::Clear()
{
	m_AreaId.clear();
	m_Provenance.clear();
	m_Lights.clear();
	m_isReady = false;
	m_FormatVersion = 1u;
	m_NextLightOrdinal = 1u;
}

// 대표 호출 위치 · CMapLightDocument::Load
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다.
bool_t CMapLightDocument::Parse(const string& text, const string& expectedAreaId, string& outStatus)
{
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Read_Document도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError))
	{
		outStatus = "Map light document parse failed: " + parseError;
		return false;
	}

	return Read_Document(root, expectedAreaId, outStatus);
}

// 저작본과 게시본에 같은 Area·행 검사를 적용한다. 마지막 행까지 통과한 경우에만 기존 상태를 교체한다.
bool_t CMapLightDocument::Read_Document(const DATA_JSON_VALUE& root, const string& expectedAreaId, string& outStatus)
{
	const DATA_JSON_VALUE* authoredVersion = root.Find("formatVersion");

	if (authoredVersion && authoredVersion->Is_Number() && authoredVersion->Get_Number() == 2.0)
	{
		if (!IsExactObject(root, {"schema", "formatVersion", "areaId", "provenance", "nextLightOrdinal", "lights"}))
		{
			outStatus = "Map lights v2 root has unexpected fields";
			return false;
		}

		string schema, area, provenance;
		const auto* rows = root.Find("lights");
		const auto* next = root.Find("nextLightOrdinal");

		// 판단 1. next의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!ReadString(root, "schema", schema) || schema != SCHEMA || !ReadString(root, "areaId", area) ||
			area != expectedAreaId || !IsStableToken(area, 128, false) || !ReadString(root, "provenance", provenance) ||
			provenance != "PROJECT_AUTHORED" || !next || !next->Is_Number() || !std::isfinite(next->Get_Number()) ||
			next->Get_Number() < 1 || next->Get_Number() > 4294967294. ||
			std::floor(next->Get_Number()) != next->Get_Number() || !rows || !rows->Is_Array() ||
			rows->Get_Array().size() > MAX_LIGHT_COUNT)
		{
			outStatus = "Map lights v2 header is invalid";
			return false;
		}

		vector<MAP_POINT_LIGHT_RECORD> staged;
		unordered_set<string> ids;

		// 판단 2. rows->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const auto& sourceRow : rows->Get_Array())
		{
			// 판단 2-1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 sourceRow의 JSON 형식을 먼저 확인한다.
			if (!sourceRow.Is_Object())
			{
				outStatus = "Map light row must be an object";
				return false;
			}

			auto fields = sourceRow.Get_Object();
			fields.erase("staticShadowChannel");

			const auto row = DATA_JSON_VALUE::Object(std::move(fields));

			if (!IsExactObject(
					row,
					{"lightId",
					 "displayName",
					 "kind",
					 "groupId",
					 "enabled",
					 "position",
					 "rotationDegrees",
					 "rangeMeters",
					 "falloffExponent",
					 "innerConeDegrees",
					 "outerConeDegrees",
					 "color",
					 "brightness"}) &&
				!IsExactObject(
					row,
					{"lightId",
					 "displayName",
					 "kind",
					 "groupId",
					 "enabled",
					 "position",
					 "rotationDegrees",
					 "rangeMeters",
					 "falloffExponent",
					 "innerConeDegrees",
					 "outerConeDegrees",
					 "color",
					 "brightness",
					 "receiver"}))
			{
				outStatus = "Map lights v2 row has unexpected fields";
				return false;
			}

			MAP_POINT_LIGHT_RECORD record;
			string kind;

			if (const auto* channel = sourceRow.Find("staticShadowChannel"))
			{
				if (!channel->Is_Number() || !std::isfinite(channel->Get_Number()) || channel->Get_Number() < 1.0 ||
					channel->Get_Number() > 15.0 || std::floor(channel->Get_Number()) != channel->Get_Number())
				{
					outStatus = "Invalid static shadow light channel";
					return false;
				}

				record.staticShadowChannel = static_cast<uint32_t>(channel->Get_Number());
			}

			vector<f32_t> pos, rot, color;
			const auto* enabled = row.Find("enabled");

			// 실패 조건 1. 맵 조명의 안정적인 ID, 표시명 및 수치가 저장 형식에 맞아야 한다.
			// 실패 조건 2. 같은 조명 ID를 다시 읽으면 기존 조명과 구별할 수 없어 거절한다.
			if (!ReadString(row, "lightId", record.lightId) || !IsStableToken(record.lightId, 128, false) ||
				!ReadString(row, "displayName", record.displayName) || record.displayName.size() > 256 ||
				MultiByteToWideChar(
					CP_UTF8,
					MB_ERR_INVALID_CHARS,
					record.displayName.data(),
					static_cast<int>(record.displayName.size()),
					nullptr,
					0) == 0 ||
				!ReadString(row, "kind", kind) || (kind != "POINT" && kind != "SPOT" && kind != "DIRECTIONAL") ||
				!ReadString(row, "groupId", record.groupId) || !IsStableToken(record.groupId, 128, false) || !enabled ||
				!enabled->Is_Boolean() || !ReadVector(row, "position", 3, -100000, 100000, pos) ||
				!ReadVector(row, "rotationDegrees", 3, -100000, 100000, rot) ||
				!ReadVector(row, "color", 4, 0, 1, color) ||
				!ReadFinite(row, "rangeMeters", kind == "DIRECTIONAL" ? 0 : 0.01, 1000, record.radiusMeters) ||
				!ReadFinite(row, "falloffExponent", 0.01, 64, record.falloffExponent) ||
				!ReadFinite(row, "brightness", 0, 64, record.brightness) ||
				!ReadFinite(row, "innerConeDegrees", 0, 89.9, record.innerConeDegrees) ||
				!ReadFinite(row, "outerConeDegrees", 0, 89.9, record.outerConeDegrees) ||
				!ids.insert(record.lightId).second)
			{
				outStatus = "Map light v2 field is invalid or duplicated: " + record.lightId;
				return false;
			}

			if ((kind == "SPOT" &&
				 (record.outerConeDegrees <= 0 || record.innerConeDegrees > record.outerConeDegrees)) ||
				(kind != "SPOT" && (record.innerConeDegrees != 0 || record.outerConeDegrees != 0)) ||
				(kind == "DIRECTIONAL" && (record.radiusMeters != 0 || pos[0] != 0 || pos[1] != 0 || pos[2] != 0)))
			{
				outStatus = "Map light kind/cone/range conflict: " + record.lightId;
				return false;
			}

			if (const auto* receiver = row.Find("receiver"))
			{
				if (!receiver->Is_String())
				{
					outStatus = "Map light receiver is invalid: " + record.lightId;
					return false;
				}

				const auto& name = receiver->Get_String();

				if (name == "ALL")
				{
					record.receiver = LIGHT_RECEIVER::ALL;
				}
				else if (name == "SOURCE_CHARACTER")
				{
					record.receiver = LIGHT_RECEIVER::SOURCE_CHARACTER;
				}
				else if (name == "UNBAKED")
				{
					record.receiver = LIGHT_RECEIVER::UNBAKED;
				}
				else
				{
					outStatus = "Map light receiver is invalid: " + record.lightId;
					return false;
				}
			}

			record.kind = kind == "POINT" ? LIGHT::POINT : kind == "SPOT" ? LIGHT::SPOT : LIGHT::DIRECTIONAL;
			record.enabled = enabled->Get_Boolean();
			record.position = {pos[0], pos[1], pos[2]};
			record.rotationDegrees = {rot[0], rot[1], rot[2]};
			record.color = {color[0], color[1], color[2], color[3]};
			staged.push_back(std::move(record));
		}

		m_AreaId = std::move(area);
		m_Provenance = std::move(provenance);
		m_Lights = std::move(staged);
		m_FormatVersion = 2;
		m_NextLightOrdinal = static_cast<uint32_t>(next->Get_Number());
		m_isReady = true;
		outStatus = "Map light presentation ready: " + std::to_string(m_Lights.size()) + " authored lights";
		return true;
	}

	if (!IsExactObject(root, {"schema", "formatVersion", "areaId", "provenance", "lights"}))
	{
		outStatus = "Map light document root has unexpected properties";
		return false;
	}

	string schema;
	string areaId;
	string provenance;
	const DATA_JSON_VALUE* version = root.Find("formatVersion");
	const DATA_JSON_VALUE* lights = root.Find("lights");

	// 실패 조건 1. 맵 조명 문서 종류·버전·소유 영역이 유효해야 목록을 읽을 수 있다.
	// 실패 조건 2. 조명 개수가 지원 한도 안에 있는지 확인해 헤더 오류와 개별 조명 오류를 구별한다.
	if (!ReadString(root, "schema", schema) || schema != SCHEMA || nullptr == version || !version->Is_Number() ||
		!std::isfinite(version->Get_Number()) || version->Get_Number() != static_cast<double>(FORMAT_VERSION) ||
		!ReadString(root, "areaId", areaId) || areaId != expectedAreaId || !IsStableToken(areaId, 128u, false) ||
		!ReadString(root, "provenance", provenance) ||
		(provenance != "SOURCE_EXACT" && provenance != "SOURCE_INSTANCE_EXACT_FALLOFF_INFERRED" &&
		 provenance != "PROJECT_AUTHORED") ||
		nullptr == lights || !lights->Is_Array() || lights->Get_Array().empty() ||
		lights->Get_Array().size() > MAX_LIGHT_COUNT)
	{
		outStatus = "Map light document header is invalid";
		return false;
	}

	vector<MAP_POINT_LIGHT_RECORD> staged;
	staged.reserve(lights->Get_Array().size());
	unordered_set<string> lightIds;
	unordered_set<string> sourceObjectIds;

	// 판단 3. staged에 넣을 값은 lights->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& entry : lights->Get_Array())
	{
		if (!IsExactObject(
				entry,
				{"lightId",
				 "sourceLevel",
				 "sourceObjectId",
				 "position",
				 "radiusMeters",
				 "falloffExponent",
				 "color",
				 "brightness"}))
		{
			outStatus = "Map point light has unexpected properties";
			return false;
		}

		MAP_POINT_LIGHT_RECORD record;
		vector<f32_t> position;
		vector<f32_t> color;

		// 실패 조건 1. 어떤 레벨에서 온 조명인지와 고유 조명 ID를 먼저 확인한다.
		// 실패 조건 2. 위치·색·밝기를 유한한 허용 수치로 읽은 경우에만 해당 조명을 준비한다.
		if (!ReadString(entry, "lightId", record.lightId) || !IsStableToken(record.lightId, 128u, false) ||
			!ReadString(entry, "sourceLevel", record.sourceLevel) || !IsStableToken(record.sourceLevel, 128u, false) ||
			!ReadString(entry, "sourceObjectId", record.sourceObjectId) ||
			!IsStableToken(record.sourceObjectId, 256u, true) ||
			!ReadVector(entry, "position", 3u, -100000.0, 100000.0, position) ||
			!ReadFinite(entry, "radiusMeters", 0.01, 1000.0, record.radiusMeters) ||
			!ReadFinite(entry, "falloffExponent", 0.01, 64.0, record.falloffExponent) ||
			!ReadVector(entry, "color", 4u, 0.0, 1.0, color) ||
			!ReadFinite(entry, "brightness", 0.0, 64.0, record.brightness))
		{
			outStatus = "Map point light field is invalid";
			return false;
		}

		// 판단 3-1. lightIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!lightIds.insert(record.lightId).second || !sourceObjectIds.insert(record.sourceObjectId).second)
		{
			outStatus = "Map point light identity is duplicated: " + record.lightId;
			return false;
		}

		record.position = {position[0], position[1], position[2]};
		record.color = {color[0], color[1], color[2], color[3]};
		record.displayName = record.lightId;
		staged.push_back(std::move(record));
	}

	m_AreaId = std::move(areaId);
	m_Provenance = std::move(provenance);
	m_Lights = std::move(staged);
	m_isReady = true;
	m_FormatVersion = 1u;
	m_NextLightOrdinal = 1u;
	outStatus = "Map light presentation ready: " + std::to_string(m_Lights.size()) + " point lights";

	return true;
}

// 대표 호출 위치 · AreaLightAuthoringSession.cpp의 CAreaLightAuthoringSession::Commit
bool_t CMapLightDocument::Replace_Authored(
	const vector<MAP_POINT_LIGHT_RECORD>& lights, uint32_t nextOrdinal, string& status)
{
	// 판단 1. m_isReady 조건이 꺼진 경우 또는 m_FormatVersion 값이 2u와 다른 경우 false를 반환한다. verified에 준비한 전체 상태를 마지막에 현재 객체로 이동해 반영한다.
	if (!m_isReady || m_FormatVersion != 2u)
	{
		status = "Imported v1 map lights are read-only.";
		return false;
	}

	CMapLightDocument staged = *this;
	staged.m_Lights = lights;
	staged.m_NextLightOrdinal = nextOrdinal;
	CMapLightDocument verified;

	if (!verified.Parse(staged.Serialize(), m_AreaId, status))
	{
		return false;
	}

	*this = std::move(verified);

	return true;
}

// 대표 호출 위치 · CMapLightDocument::Replace_Authored
string CMapLightDocument::Serialize() const
{
	// 판단 1. m_isReady 조건이 꺼진 경우 또는 m_FormatVersion 값이 2u와 다른 경우 빈 값을 반환한다.
	if (!m_isReady || m_FormatVersion != 2u)
	{
		return {};
	}

	ostringstream o;
	o << std::setprecision(9);
	o << "{\n  \"schema\": \"lostark.map-light-presentation\",\n  \"formatVersion\": 2,\n  \"areaId\": \""
	  << CDataJson::Escape(m_AreaId)
	  << "\",\n  \"provenance\": \"PROJECT_AUTHORED\",\n  \"nextLightOrdinal\": " << m_NextLightOrdinal
	  << ",\n  \"lights\": [";

	for (size_t i = 0; i < m_Lights.size(); ++i)
	{
		const auto& r = m_Lights[i];
		const char* kind = r.kind == LIGHT::SPOT          ? "SPOT"
						   : r.kind == LIGHT::POINT       ? "POINT"
						   : r.kind == LIGHT::DIRECTIONAL ? "DIRECTIONAL"
														  : "INVALID";

		o << (i ? ",\n" : "\n") << "    {\"lightId\": \"" << CDataJson::Escape(r.lightId) << "\", \"displayName\": \""
		  << CDataJson::Escape(r.displayName) << "\", \"kind\": \"" << kind << "\", \"groupId\": \""
		  << CDataJson::Escape(r.groupId) << "\", \"enabled\": " << (r.enabled ? "true" : "false")
		  << ", \"position\": [" << r.position.x << "," << r.position.y << "," << r.position.z
		  << "], \"rotationDegrees\": [" << r.rotationDegrees.x << "," << r.rotationDegrees.y << ","
		  << r.rotationDegrees.z << "], \"rangeMeters\": " << r.radiusMeters
		  << ", \"falloffExponent\": " << r.falloffExponent << ", \"innerConeDegrees\": " << r.innerConeDegrees
		  << ", \"outerConeDegrees\": " << r.outerConeDegrees << ", \"color\": [" << r.color.x << "," << r.color.y
		  << "," << r.color.z << "," << r.color.w << "], \"brightness\": " << r.brightness;

		if (r.staticShadowChannel != 0u)
		{
			o << ", \"staticShadowChannel\": " << r.staticShadowChannel;
		}

		if (r.receiver != LIGHT_RECEIVER::ALL)
		{
			o << ", \"receiver\": \""
			  << (r.receiver == LIGHT_RECEIVER::SOURCE_CHARACTER ? "SOURCE_CHARACTER"
				  : r.receiver == LIGHT_RECEIVER::UNBAKED        ? "UNBAKED"
																 : "INVALID")
			  << "\"";
		}

		o << "}";
	}

	o << "\n  ]\n}\n";

	return o.str();
}
NS_END
