#include "Gameplay/MaharakaAITuningDocument.h"
#include "Shared_Defines.h"
#include <iomanip>
#include <istream>
#include <locale>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <ios>

NS_BEGIN(LostArk::Shared::MaharakaAI)

// 저장과 읽기, 편집 충돌 검사에서 같은 필드에 접근한다. revision은 저장 성공 때 문서가 올린다.
template <class T> struct MAHARAKA_AI_FIELD
{
	const char* name;
	T MAHARAKA_AI_TUNING::* member;
};

static constexpr MAHARAKA_AI_FIELD<uint32_t> integerFields[] = {
	{"botCount", &MAHARAKA_AI_TUNING::iBotCount},
	{"decisionTicks", &MAHARAKA_AI_TUNING::iDecisionTicks},
	{"moveRetargetTicks", &MAHARAKA_AI_TUNING::iMoveRetargetTicks},
	{"skillIntervalTicks", &MAHARAKA_AI_TUNING::iSkillIntervalTicks},
	{"knockbackMs", &MAHARAKA_AI_TUNING::iKnockbackMs}};
static constexpr MAHARAKA_AI_FIELD<float> floatFields[] = {
	{"targetRangeM", &MAHARAKA_AI_TUNING::fTargetRangeM},
	{"moveProbability", &MAHARAKA_AI_TUNING::fMoveProbability},
	{"aggression", &MAHARAKA_AI_TUNING::fAggression},
	{"knockbackRangeM", &MAHARAKA_AI_TUNING::fKnockbackRangeM}};

// 서버와 편집기는 각자 연 스트림을 넘긴다. 기존 ABI의 16 KiB 제한 안에서 한 파일 전체를 읽는다.
string Read_SourceBytes(istream& input)
{
	input.seekg(0, ios::end);

	const auto size = static_cast<streamoff>(input.tellg());

	// 판단 1. 튜닝 원본은 최대 16 KiB다. 파일 길이를 읽을 수 없거나 비어 있거나 한도를 넘으면 버퍼를 할당하기 전에 원본 오류를 알린다.
	if (size <= 0 || size > 16384)
	{
		throw runtime_error("AI source is unavailable, empty, or exceeds 16 KiB");
	}

	string bytes(static_cast<size_t>(size), '\0');
	input.seekg(0);

	if (!input.read(bytes.data(), size) || input.peek() != char_traits<char>::eof())
	{
		throw runtime_error("AI source changed while reading");
	}

	return bytes;
}

// 원본 숫자 토큰을 끝까지 소비한 유한값만 편집 설정으로 받는다.
static double Read_Number(const map<string, string>& values, const char* key)
{
	const auto& value = values.at(key);
	const auto* end = value.data() + value.size();
	double result{};
	const auto parsed = from_chars(value.data(), end, result);

	// 판단 1. 숫자로 보이는 앞부분만 읽힌 값도 오류다. 토큰을 끝까지 소비했고 유한한 실수일 때만 해당 튜닝 필드에 사용한다.
	if (parsed.ec != errc{} || parsed.ptr != end || !isfinite(result))
	{
		throw runtime_error(string("Invalid AI number: ") + key);
	}

	return result;
}

// 정수 필드는 음수·소수·범위를 벗어난 수를 거부한다.
static uint32_t Read_Integer(const map<string, string>& values, const char* key)
{
	const double value = Read_Number(values, key);

	// 판단 1. 정수 튜닝 필드의 소수부나 음수·32비트 범위 초과는 변환 시 사라질 수 있어 대입 전에 거절한다.
	if (value < 0 || value > UINT32_MAX || value != floor(value))
	{
		throw runtime_error(string("Invalid AI integer: ") + key);
	}

	return static_cast<uint32_t>(value);
}

MAHARAKA_AI_TUNING Parse_Source(const string& text)
{
	// 한 단계짜리 기존 JSON 규격을 전부 소비해 중복 키·잘린 객체·끝에 붙은 입력을 잡는다.
	static const regex row(
		R"json(\s*"([A-Za-z][A-Za-z0-9]*)"\s*:\s*("[A-Za-z0-9._-]+"|-?(?:0|[1-9][0-9]*)(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?)\s*)json");
	const auto first = text.find_first_not_of(" \r\n\t");

	// 판단 1. AI 튜닝 입력은 크기 제한 안의 JSON 객체여야 한다. 배열이나 빈 문서는 필드 순회를 시작하지 않는다.
	if (first == string::npos || text[first] != '{' || text.size() > 16384)
	{
		throw runtime_error("Expected an AI JSON object of at most 16 KiB");
	}

	auto cursor = text.begin() + first + 1;
	map<string, string> values;

	for (;;)
	{
		smatch match;

		if (!regex_search(cursor, text.end(), match, row, regex_constants::match_continuous) ||
			!values.emplace(match[1].str(), match[2].str()).second)
		{
			throw runtime_error("Invalid or duplicate AI JSON field");
		}

		cursor = match[0].second;

		if (cursor == text.end())
		{
			throw runtime_error("Unclosed AI JSON object");
		}

		const char separator = *cursor++;

		if (separator == '}')
		{
			break;
		}

		if (separator != ',')
		{
			throw runtime_error("Invalid AI JSON separator");
		}
	}

	if (text.find_first_not_of(" \r\n\t", cursor - text.begin()) != string::npos ||
		values.size() != size(integerFields) + size(floatFields) + 3 ||
		values.at("schema") != "\"lostark.maharaka-waterpang-ai\"" || values.at("formatVersion") != "1")
	{
		throw runtime_error("Unsupported AI JSON schema");
	}

	MAHARAKA_AI_TUNING tuning;
	tuning.iRevision = Read_Integer(values, "revision");

	for (const auto& field : integerFields)
	{
		tuning.*field.member = Read_Integer(values, field.name);
	}

	for (const auto& field : floatFields)
	{
		tuning.*field.member = static_cast<float>(Read_Number(values, field.name));
	}

	if (!Is_Valid_MaharakaAITuning(tuning))
	{
		throw runtime_error("AI tuning value outside bounds");
	}

	return tuning;
}

string Serialize_Source(const MAHARAKA_AI_TUNING& tuning)
{
	// 판단 1. 사용자 사본을 저장용 문자열로 만들기 전에 수치 범위를 검사해 제품이 다시 읽을 수 없는 튜닝 자료가 게시되지 않게 한다.
	if (!Is_Valid_MaharakaAITuning(tuning))
	{
		throw runtime_error("AI tuning value outside bounds");
	}

	ostringstream output;
	output.imbue(locale::classic());
	output << setprecision(numeric_limits<float>::max_digits10)
		   << "{\n  \"schema\": \"lostark.maharaka-waterpang-ai\",\n  \"formatVersion\": 1,\n  \"revision\": "
		   << tuning.iRevision;

	for (const auto& field : integerFields)
	{
		output << ",\n  \"" << field.name << "\": " << tuning.*field.member;
	}

	for (const auto& field : floatFields)
	{
		output << ",\n  \"" << field.name << "\": " << tuning.*field.member;
	}

	output << "\n}\n";

	return output.str();
}

// 현재 디스크에서 같은 필드가 함께 바뀌었으면 저장을 거부하고 무관한 편집은 보존한다.
template <class T>
static void Merge_Field(
	const MAHARAKA_AI_TUNING& baseline,
	const MAHARAKA_AI_TUNING& draft,
	const MAHARAKA_AI_TUNING& current,
	MAHARAKA_AI_TUNING& merged,
	bool& changed,
	const MAHARAKA_AI_FIELD<T>& field)
{
	const auto value = draft.*field.member;

	if (value == baseline.*field.member || value == current.*field.member)
	{
		return;
	}

	// 판단 1. 기준본 이후 디스크와 초안이 같은 필드를 다르게 바꿨으면 어느 쪽도 임의로 덮지 않고 충돌을 알린다.
	if (current.*field.member != baseline.*field.member)
	{
		throw runtime_error(string("Local source conflict: ") + field.name);
	}

	merged.*field.member = value;
	changed = true;
}

MAHARAKA_AI_TUNING Merge_Source(
	const MAHARAKA_AI_TUNING& baseline, const MAHARAKA_AI_TUNING& draft, const MAHARAKA_AI_TUNING& current)
{
	auto merged = current;
	bool changed = false;

	for (const auto& field : integerFields)
	{
		Merge_Field(baseline, draft, current, merged, changed, field);
	}

	for (const auto& field : floatFields)
	{
		Merge_Field(baseline, draft, current, merged, changed, field);
	}

	// 판단 1. 실제로 바뀐 튜닝 필드가 있을 때만 리비전을 전진시킨다. 값이 같은 저장 요청은 기존 세대를 보존한다.
	if (changed)
	{
		if (current.iRevision == UINT32_MAX || !Is_Valid_MaharakaAITuning(merged))
		{
			throw runtime_error("Merged AI settings or next revision are outside bounds");
		}

		++merged.iRevision;
	}

	return merged;
}

NS_END
