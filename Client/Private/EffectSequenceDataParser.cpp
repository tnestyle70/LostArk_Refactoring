#include "EffectSequenceDataParser.h"
#include "Client_StdDefines.h"
#include "Loading_EffectCatalog.h"
#include "EffectV2_Document.h"
#include "ProjectDataRoot.h"
#include <ostream>

NS_BEGIN(Client)

bool CEffectSequenceDataParser::Resolve_Path(
	const string& sequenceId,
	std::filesystem::path& path,
	string& error,
	const std::filesystem::path* capturedAuthoredPath)
{
	if (!CEffectV2Document::Is_ValidEffectId(sequenceId))
	{
		error = "Invalid sequence ID.";
		return false;
	}

	// Loader의 worker는 메인 스레드가 확정해 넘긴 경로만 읽는다. 편집기는 현재 등록 경로를 조회한다.
	const auto authored =
		capturedAuthoredPath ? *capturedAuthoredPath : CEffectCatalog::Get_DirectAuthoredPath(sequenceId);

	if (authored.empty())
	{
		error = "Sequence ID has no available authoring path.";
		return false;
	}

	const std::filesystem::path directory = "Effects/Sequences";

	// 기존 ID로 저장된 시간축도 다시 열 수 있다. 이름 두 개가 같은 문서를 가리키면 덮어쓰기 전에 충돌을 알린다.
	auto filename = authored.filename().stem().stem();
	filename += ".effectsequence.json";

	const auto registered = CProjectDataRoot::Resolve(directory / filename);

	if (registered.empty())
	{
		error = "Sequence path is unavailable.";
		return false;
	}

	const std::filesystem::path legacyFilename = sequenceId + ".effectsequence.json";

	if (filename == legacyFilename)
	{
		path = registered;
		return true;
	}

	const auto legacy = CProjectDataRoot::Resolve(directory / legacyFilename);

	if (legacy.empty())
	{
		error = "Legacy sequence path is unavailable.";
		return false;
	}

	error_code ec;
	const bool hasLegacy = std::filesystem::exists(legacy, ec);

	if (ec)
	{
		error = "Cannot inspect sequence: " + ec.message();
		return false;
	}

	if (hasLegacy)
	{
		const bool hasRegistered = std::filesystem::exists(registered, ec);

		if (ec)
		{
			error = "Cannot inspect sequence: " + ec.message();
			return false;
		}

		// 판단 1. 이전 이름의 파일과 현재 등록된 파일이 같은 시퀀스 ID를 동시에 주장하면 어느 문서가 정본인지 결정할 수 없다. 발견 순서로 고르지 않고 경로 충돌을 돌려준다.
		if (hasRegistered)
		{
			error = "Two sequence files claim " + sequenceId;
			return false;
		}

		path = legacy;
		return true;
	}

	path = registered;

	return true;
}

// 파일명으로 카메라 종류를 판단하면 이름이 바뀐 복원 시퀀스를 빠뜨린다. 등록된 ID의 복원 구분을 읽는다.
string CEffectSequenceDataParser::Recovery_IdFromFilename(const std::filesystem::path& filename)
{
	constexpr string_view suffix = ".effectsequence.json";
	const auto utf8 = filename.filename().generic_u8string();
	const string name(utf8.begin(), utf8.end());

	if (!name.ends_with(suffix))
	{
		return {};
	}

	const auto id = CEffectCatalog::Get_AssetIdForAuthoredStem(name.substr(0u, name.size() - suffix.size()));

	return id.ends_with(".restore") ? id : string{};
}

// 호출 위치 · EffectAuthoringSequencer_Tracks.cpp의 CEffectAuthoringSequencer::Parse_AdditionalRows
// key로 지정한 JSON 값을 진릿값 형식으로 읽는다. 해석된 결과는 result에 기록한다.
bool CEffectSequenceDataParser::Read_Bool(const DATA_JSON_VALUE& object, const char* key, bool& result)
{
	const auto* value = object.Find(key);

	// 판단 1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Boolean())
	{
		return false;
	}

	result = value->Get_Boolean();

	return true;
}

// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
// path 경로를 바이너리 스트림 input으로 열어 읽는다. 읽은 데이터를 exists에 기록한다.
bool CEffectSequenceDataParser::Read_File(const std::filesystem::path& path, string& text, bool& exists, string& error)
{
	error_code ec;
	const bool found = std::filesystem::exists(path, ec);

	if (ec)
	{
		error = "Cannot inspect sequence: " + ec.message();
		return false;
	}

	if (!found)
	{
		text.clear();
		exists = false;
		return true;
	}

	const auto size = std::filesystem::file_size(path, ec);

	// 판단 1. 시퀀스 파일이 없을 때와 있는 파일을 읽을 수 없을 때를 구분한다. 실제 파일은 1MiB 한도 안에서 읽어 과도한 문서를 파서에 넘기지 않는다.
	if (ec || size > 1024u * 1024u)
	{
		error = "Sequence exceeds the 1 MiB authoring limit.";
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		error = "Cannot read " + path.generic_string();
		return false;
	}

	string candidate(std::istreambuf_iterator<char>(input), {});

	if (input.bad())
	{
		error = "Sequence read failed.";
		return false;
	}

	text.swap(candidate);
	exists = true;

	return true;
}

// 호출 위치 · EffectAuthoringSequencer_Tracks.cpp의 CEffectAuthoringSequencer::Parse_AdditionalRows
// JSON 항목에서 숫자 값을 읽어 result에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool CEffectSequenceDataParser::Read_Number(const DATA_JSON_VALUE& object, const char* key, double& result)
{
	const auto* value = object.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Number() || !std::isfinite(value->Get_Number()))
	{
		return false;
	}

	result = value->Get_Number();

	return true;
}

// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
// JSON 항목에서 문자열 값을 읽어 result에 기록한다.
bool CEffectSequenceDataParser::Read_Text(const DATA_JSON_VALUE& object, const char* key, string& result)
{
	const auto* value = object.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_String())
	{
		return false;
	}

	result = value->Get_String();

	return true;
}

// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
// JSON 항목에서 숫자 값을 읽어 value에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool CEffectSequenceDataParser::Read_Unsigned(
	const DATA_JSON_VALUE& object, const char* key, uint32_t& value, uint32_t limit)
{
	const auto* field = object.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 field의 JSON 형식을 먼저 확인한다.
	if (!field || !field->Is_Number() || !std::isfinite(field->Get_Number()) || field->Get_Number() < 0 ||
		field->Get_Number() > limit || std::floor(field->Get_Number()) != field->Get_Number())
	{
		return false;
	}

	value = static_cast<uint32_t>(field->Get_Number());

	return true;
}

// Read_Vector(object, key, value) 검사를 통과하지 못한 경우 false를 반환한다. 입력 object와 key, value를 Read_Vector에 전달한다.
bool CEffectSequenceDataParser::Read_Vector(const DATA_JSON_VALUE& object, const char* key, Engine::float3_t& result)
{
	array<double, 3u> value{};

	if (!Read_Vector(object, key, value))
	{
		return false;
	}

	result = {static_cast<float>(value[0]), static_cast<float>(value[1]), static_cast<float>(value[2])};

	return true;
}

// key에 해당하는 배열의 길이와 성분 형식을 검사해 임시 벡터를 채운다. 전체 성분이 유효할 때만 result에 넣는다.
bool CEffectSequenceDataParser::Read_Vector(const DATA_JSON_VALUE& object, const char* key, array<double, 3u>& result)
{
	const auto* value = object.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Array() || value->Get_Array().size() != 3u)
	{
		return false;
	}

	array<double, 3u> parsed{};

	for (size_t i = 0u; i < parsed.size(); ++i)
	{
		const auto& component = value->Get_Array()[i];

		if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
			std::abs(component.Get_Number()) > 100000.0)
		{
			return false;
		}

		parsed[i] = component.Get_Number();
	}

	result = parsed;

	return true;
}

// 호출 위치 · EffectAuthoringSequencer_Tracks.cpp의 CEffectAuthoringSequencer::Write_AdditionalRows
// value.x, value.y, value.z 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
void CEffectSequenceDataParser::Write_Vector(std::ostream& out, const Engine::float3_t& value)
{
	out << '[' << value.x << ", " << value.y << ", " << value.z << ']';
}

NS_END
