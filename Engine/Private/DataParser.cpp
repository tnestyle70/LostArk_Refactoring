#include "DataParser.h"
#include <charconv>
#include <cstdio>

NS_BEGIN(Engine)

// 호출 위치 · DATA_JSON_READER::ReadEscape
// 유니코드 코드 포인트의 크기에 맞춰 1~4바이트 UTF-8 시퀀스를 만들어 기존 출력 문자열 끝에 추가한다.
static void Append_Utf8(string& output, const uint32_t codePoint)
{
	// 판단 1. 해석된 코드 포인트의 유효 비트 수에 따라 UTF-8 바이트 수를 정한다. ASCII 한 바이트와 다중 바이트 문자의 접두 비트를 서로 구별한다.
	if (codePoint <= 0x7fu)
	{
		output.push_back(static_cast<char>(codePoint));
	}
	else if (codePoint <= 0x7ffu)
	{
		output.push_back(static_cast<char>(0xc0u | (codePoint >> 6u)));
		output.push_back(static_cast<char>(0x80u | (codePoint & 0x3fu)));
	}
	else if (codePoint <= 0xffffu)
	{
		output.push_back(static_cast<char>(0xe0u | (codePoint >> 12u)));
		output.push_back(static_cast<char>(0x80u | ((codePoint >> 6u) & 0x3fu)));
		output.push_back(static_cast<char>(0x80u | (codePoint & 0x3fu)));
	}
	else
	{
		output.push_back(static_cast<char>(0xf0u | (codePoint >> 18u)));
		output.push_back(static_cast<char>(0x80u | ((codePoint >> 12u) & 0x3fu)));
		output.push_back(static_cast<char>(0x80u | ((codePoint >> 6u) & 0x3fu)));
		output.push_back(static_cast<char>(0x80u | (codePoint & 0x3fu)));
	}
}

// Parse 호출 하나의 읽기 위치와 한도를 소유한다. 초기화된 임시 트리에만 값을 기록한다.
class DATA_JSON_READER final
{
public:
	// Parse 소유의 임시 루트를 채운다. 마지막 공백까지 확인한 뒤 호출자가 이 루트를 채택한다.
	bool Read(DATA_JSON_VALUE& outValue, string& outError)
	{
		SkipWhitespace();

		if (!ReadValue(0u, outValue))
		{
			outError = FormatError();
			return false;
		}

		SkipWhitespace();

		// 판단 1. 루트 값 하나를 읽고 남은 공백을 건너뛴 뒤에도 바이트가 있으면 별도의 값이나 쓰레기가 뒤따른 문서다. 첫 값만 성공으로 공개하지 않는다.
		if (m_Position != m_Text.size())
		{
			SetError("Trailing data after the root value");
			outError = FormatError();
			return false;
		}

		outError.clear();

		return true;
	}

private:
	// 현재 위치에서 값 하나만 읽는다. 자식의 깊이는 배열이나 객체로 들어갈 때만 증가한다.
	bool ReadValue(const size_t depth, DATA_JSON_VALUE& outValue)
	{
		// 판단 1. 깊이와 누적 값 개수는 다음 노드를 만들기 전에 검사한다. 중첩되거나 지나치게 큰 문서를 읽다 한도를 넘으면 작성 중인 트리를 버릴 수 있다.
		if (depth > m_Limits.iMaximumDepth)
		{
			return SetError("Maximum nesting depth exceeded");
		}

		if (++m_ValueCount > m_Limits.iMaximumValues)
		{
			return SetError("Maximum value count exceeded");
		}

		SkipWhitespace();

		if (m_Position >= m_Text.size())
		{
			return SetError("Unexpected end of input");
		}

		// 판단 2. 공백을 건너뛴 뒤 첫 바이트로 리터럴·문자열·컨테이너·숫자를 구별한다. 선택된 reader만 자신의 토큰 끝까지 커서를 전진시킨다.
		switch (m_Text[m_Position])
		{
		case 'n':
			if (!ReadLiteral("null"))
			{
				return false;
			}
			outValue = DATA_JSON_VALUE::Null();
			return true;
		case 't':
			if (!ReadLiteral("true"))
			{
				return false;
			}
			outValue = DATA_JSON_VALUE::Boolean(true);
			return true;
		case 'f':
			if (!ReadLiteral("false"))
			{
				return false;
			}
			outValue = DATA_JSON_VALUE::Boolean(false);
			return true;
		case '"':
		{
			string value;

			if (!ReadString(value))
			{
				return false;
			}

			outValue = DATA_JSON_VALUE::String(std::move(value));
			return true;
		}
		case '[':
			return ReadArray(depth, outValue);
		case '{':
			return ReadObject(depth, outValue);
		default:
			return ReadNumber(outValue);
		}
	}

	// 닫는 괄호까지 성공한 배열만 상위 노드로 넘긴다. 도중 실패하면 지역 배열이 자식 트리를 정리한다.
	bool ReadArray(const size_t depth, DATA_JSON_VALUE& outValue)
	{
		++m_Position;
		DATA_JSON_VALUE::ARRAY values;

		SkipWhitespace();

		if (Consume(']'))
		{
			outValue = DATA_JSON_VALUE::Array(std::move(values));
			return true;
		}

		// 판단 1. 원소 하나의 구문과 깊이 검사를 마친 뒤 배열 끝에 넣는다. 어느 원소에서든 실패하면 작성 중인 배열 전체가 외부로 넘어가지 않는다.
		while (true)
		{
			DATA_JSON_VALUE value;

			if (!ReadValue(depth + 1u, value))
			{
				return false;
			}

			Append_ArrayValue(values, std::move(value));

			SkipWhitespace();

			if (Consume(']'))
			{
				break;
			}

			if (!Consume(','))
			{
				return SetError("Expected ',' or ']' in array");
			}

			SkipWhitespace();

			if (Peek(']'))
			{
				return SetError("Trailing comma in array");
			}
		}

		outValue = DATA_JSON_VALUE::Array(std::move(values));

		return true;
	}

	// 중첩 배열을 복사하지 않도록 저장소를 늘릴 때 기존 노드도 하나씩 이동한다.
	static void Append_ArrayValue(DATA_JSON_VALUE::ARRAY& values, DATA_JSON_VALUE&& value)
	{
		if (values.size() == values.capacity())
		{
			DATA_JSON_VALUE::ARRAY expanded;
			expanded.reserve(values.empty() ? 4u : values.size() * 2u);

			for (DATA_JSON_VALUE& existing : values)
			{
				expanded.push_back(std::move(existing));
			}

			values.swap(expanded);
		}

		values.push_back(std::move(value));
	}

	// 조회용 맵과 원래 키 순서를 같은 임시 객체에 만든다. 읽던 중에는 호출자의 기존 루트에 닿지 않는다.
	bool ReadObject(const size_t depth, DATA_JSON_VALUE& outValue)
	{
		++m_Position;
		outValue = DATA_JSON_VALUE::Null();
		outValue.m_Payload.emplace<DATA_JSON_VALUE::OBJECT_STORAGE>(
			std::make_unique<DATA_JSON_VALUE::OBJECT_PAYLOAD>());
		outValue.m_eType = DATA_JSON_TYPE::OBJECT;
		auto& payload = *std::get<DATA_JSON_VALUE::OBJECT_STORAGE>(outValue.m_Payload);

		SkipWhitespace();

		// 판단 1. 여는 괄호 직후 닫히면 빈 객체다. 이때는 키와 콜론을 요구하지 않는다.
		if (Consume('}'))
		{
			return true;
		}

		while (true)
		{
			if (!ReadObjectMember(depth, payload))
			{
				return false;
			}

			// 판단 2. 키와 값이 끝난 다음에만 닫는 괄호나 구분자를 받는다.
			SkipWhitespace();

			if (Consume('}'))
			{
				return true;
			}

			if (!Consume(','))
			{
				return SetError("Expected ',' or '}' in object");
			}

			SkipWhitespace();

			if (Peek('}'))
			{
				return SetError("Trailing comma in object");
			}
		}
	}

	bool ReadObjectMember(const size_t depth, DATA_JSON_VALUE::OBJECT_PAYLOAD& payload)
	{
		string key;

		if (!ReadString(key))
		{
			return false;
		}

		SkipWhitespace();

		if (!Consume(':'))
		{
			return SetError("Expected ':' after object key");
		}

		// 판단 1. 값을 먼저 읽어야 중복 키와 값 오류가 함께 있어도 원래의 오류 위치가 유지된다.
		DATA_JSON_VALUE value;

		if (!ReadValue(depth + 1u, value))
		{
			return false;
		}

		// 판단 2. 같은 키를 두 번 받으면 문서 전체를 거부한다. 맵과 입력 순서 모두 임시 루트와 함께 버린다.
		payload.insertionOrder.push_back(key);

		if (!payload.values.emplace(std::move(key), std::move(value)).second)
		{
			return SetError("Duplicate object key");
		}

		return true;
	}

	// 대표 호출 위치 · DATA_JSON_READER::ReadValue
	// 출력 outValue의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	bool ReadString(string& outValue)
	{
		if (!Consume('"'))
		{
			return SetError("Expected string");
		}

		outValue.clear();

		while (m_Position < m_Text.size())
		{
			const unsigned char value = static_cast<unsigned char>(m_Text[m_Position++]);

			if ('"' == value)
			{
				return true;
			}

			// 판단 1. 역슬래시 뒤의 바이트는 문자열의 일반 내용이 아니라 이스케이프의 일부다. 해석된 UTF-8만 출력에 추가한다.
			if ('\\' == value)
			{
				if (!ReadEscape(outValue))
				{
					return false;
				}

				continue;
			}

			// 판단 2. 이스케이프 없이 들어온 제어 문자는 JSON 문자열에 허용되지 않는다. 입력의 실제 위치를 남기고 문자열 읽기를 중단한다.
			if (value < 0x20u)
			{
				return SetError("Control character in string");
			}

			outValue.push_back(static_cast<char>(value));
		}

		return SetError("Unterminated string");
	}

	// 호출 위치 · DATA_JSON_READER::ReadString
	// ReadHexQuad(codePoint) 검사를 통과하지 못한 경우 false를 반환한다. 입력 outValue와 codePoint를 AppendUtf8에 전달한다.
	bool ReadEscape(string& outValue)
	{
		if (m_Position >= m_Text.size())
		{
			return SetError("Unterminated escape sequence");
		}

		const char escape = m_Text[m_Position++];

		switch (escape)
		{
		case '"':
			outValue.push_back('"');
			return true;
		case '\\':
			outValue.push_back('\\');
			return true;
		case '/':
			outValue.push_back('/');
			return true;
		case 'b':
			outValue.push_back('\b');
			return true;
		case 'f':
			outValue.push_back('\f');
			return true;
		case 'n':
			outValue.push_back('\n');
			return true;
		case 'r':
			outValue.push_back('\r');
			return true;
		case 't':
			outValue.push_back('\t');
			return true;
		case 'u':
			break;
		default:
			return SetError("Invalid escape sequence");
		}

		uint32_t codePoint = {};

		if (!ReadHexQuad(codePoint))
		{
			return false;
		}

		// 판단 1. 상위 서로게이트 하나로는 문자를 결정할 수 없다. 다음 유니코드 이스케이프에서 하위 서로게이트를 읽어 한 코드 포인트로 결합한다.
		if (codePoint >= 0xd800u && codePoint <= 0xdbffu)
		{
			if (m_Position + 2u > m_Text.size() || '\\' != m_Text[m_Position] || 'u' != m_Text[m_Position + 1u])
			{
				return SetError("Missing low surrogate");
			}

			m_Position += 2u;
			uint32_t low = {};

			// 판단 1-1. 두 번째 코드 유닛이 하위 범위를 벗어나면 잘못된 쌍이다. 손상된 문자가 UTF-8 결과에 섞이기 전에 오류를 반환한다.
			if (!ReadHexQuad(low) || low < 0xdc00u || low > 0xdfffu)
			{
				return SetError("Invalid low surrogate");
			}

			codePoint = 0x10000u + ((codePoint - 0xd800u) << 10u) + (low - 0xdc00u);
		}
		else if (codePoint >= 0xdc00u && codePoint <= 0xdfffu)
		{
			return SetError("Unexpected low surrogate");
		}

		Append_Utf8(outValue, codePoint);

		return true;
	}

	// 호출 위치 · DATA_JSON_READER::ReadEscape
	// SetError에 "Incomplete unicode escape"를 인자로 전달한다.
	bool ReadHexQuad(uint32_t& outValue)
	{
		// 판단 1. 유니코드 이스케이프는 네 자리 16진수 한 단위다. 남은 입력 길이를 먼저 확인해 잘린 토큰을 다음 토큰과 합치지 않는다.
		if (m_Position + 4u > m_Text.size())
		{
			return SetError("Incomplete unicode escape");
		}

		outValue = {};

		for (size_t index = 0; index < 4u; ++index)
		{
			const char value = m_Text[m_Position++];
			uint32_t digit = {};

			if (value >= '0' && value <= '9')
			{
				digit = static_cast<uint32_t>(value - '0');
			}
			else if (value >= 'a' && value <= 'f')
			{
				digit = 10u + static_cast<uint32_t>(value - 'a');
			}
			else if (value >= 'A' && value <= 'F')
			{
				digit = 10u + static_cast<uint32_t>(value - 'A');
			}
			else
			{
				return SetError("Invalid unicode escape");
			}

			outValue = (outValue << 4u) | digit;
		}

		return true;
	}

	// 숫자 값이 같아도 1과 소수점·지수가 있는 1.0, 1e0의 표기를 저장 시 구별한다. 문법을 확인하면서 표기 정보도 기록한다.
	bool ReadNumber(DATA_JSON_VALUE& outValue)
	{
		const size_t start = m_Position;

		Consume('-');

		// 판단 1. 정수부가 0으로 시작했으면 바로 다음에 정수 자릿수가 더 올 수 없다. 일반 부동소수점 변환기가 허용할 수도 있는 앞쪽 0을 JSON 규칙으로 먼저 거른다.
		if (Consume('0'))
		{
			if (m_Position < m_Text.size() && m_Text[m_Position] >= '0' && m_Text[m_Position] <= '9')
			{
				return SetError("Leading zero in number");
			}
		}
		else if (!ReadDigits())
		{
			return SetError("Invalid number");
		}

		// 판단 2. 소수점과 지수 기호는 각각 뒤에 숫자가 필요하다.
		const bool hasFraction = Consume('.');

		if (hasFraction && !ReadDigits())
		{
			return SetError("Missing fraction digits");
		}

		const bool hasExponent = Consume('e') || Consume('E');

		if (hasExponent)
		{
			if (!Consume('+'))
			{
				Consume('-');
			}

			if (!ReadDigits())
			{
				return SetError("Missing exponent digits");
			}
		}

		// 판단 3. 토큰 전체가 유한한 값일 때만 다음 필드나 상위 컨테이너로 넘어간다.
		double number = {};
		const char* begin = m_Text.data() + start;
		const char* end = m_Text.data() + m_Position;
		const auto result = std::from_chars(begin, end, number);

		if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(number))
		{
			return SetError("Invalid or non-finite number");
		}

		outValue = DATA_JSON_VALUE::Number(number, hasFraction || hasExponent);

		return true;
	}

	// 호출 위치 · DATA_JSON_READER::ReadNumber
	// 현재 읽기 위치에서 연속된 ASCII 숫자만 소비하고 한 자리 이상 읽었는지 반환한다.
	bool ReadDigits()
	{
		const size_t start = m_Position;

		// 판단 1. 숫자 범위인 바이트만 건너뛰어 다음 구분 기호를 남겨 둔다. 시작 위치에서 한 자리도 전진하지 않았다면 숫자를 기대한 상위 단계가 오류를 보고한다.
		while (m_Position < m_Text.size() && m_Text[m_Position] >= '0' && m_Text[m_Position] <= '9')
		{
			++m_Position;
		}

		return m_Position != start;
	}

	// 호출 위치 · DATA_JSON_READER::ReadValue
	// SetError에 "Invalid literal"를 인자로 전달한다.
	bool ReadLiteral(const string_view literal)
	{
		// 판단 1. null·true·false는 정확한 길이와 철자가 맞을 때만 인정한다. 확인을 마친 토큰만큼만 커서를 이동한다.
		if (m_Text.substr(m_Position, literal.size()) != literal)
		{
			return SetError("Invalid literal");
		}

		m_Position += literal.size();

		return true;
	}

	// 대표 호출 위치 · DATA_JSON_READER::Read
	// JSON에서 허용하는 공백·탭·CR·LF를 건너뛰고 다음 토큰 또는 입력 끝에 커서를 둔다.
	void SkipWhitespace()
	{
		// 판단 1. JSON에서 허용하는 공백·탭·CR·LF를 건너뛰고 다음 토큰 또는 입력 끝에 커서를 둔다.
		while (m_Position < m_Text.size())
		{
			const char value = m_Text[m_Position];

			if (' ' != value && '\t' != value && '\r' != value && '\n' != value)
			{
				break;
			}

			++m_Position;
		}
	}

	// 대표 호출 위치 · DATA_JSON_READER::Consume
	// 입력 범위 안에서 현재 문자가 value인지 확인한다. 파서의 읽기 위치는 움직이지 않는다.
	bool Peek(const char value) const
	{
		return m_Position < m_Text.size() && m_Text[m_Position] == value;
	}

	// 대표 호출 위치 · DATA_JSON_READER::ReadArray
	// 다음 바이트가 기대 문자와 일치할 때만 파서 위치를 한 칸 전진한다.
	bool Consume(const char value)
	{
		// 판단 1. 다음 바이트가 기대 문자와 일치할 때만 파서 위치를 한 칸 전진한다.
		if (!Peek(value))
		{
			return false;
		}

		++m_Position;

		return true;
	}

	// 대표 호출 위치 · DATA_JSON_READER::Read
	// 처음 발생한 파서 오류 문구만 저장하고 false를 반환해 상위 파싱 단계로 실패를 전달한다.
	bool SetError(const char* pMessage)
	{
		// 판단 1. 처음 발생한 파서 오류 문구만 저장하고 false를 반환해 상위 파싱 단계로 실패를 전달한다.
		if (m_Error.empty())
		{
			m_Error = pMessage;
		}

		return false;
	}

	// 호출 위치 · DATA_JSON_READER::Read
	// 파서의 오류 문구에 현재 바이트 위치를 붙여 원본 문서에서 실패 지점을 찾게 한다.
	string FormatError() const
	{
		return m_Error + " at byte " + std::to_string(m_Position);
	}

private:
	string_view m_Text;
	DATA_JSON_PARSE_LIMITS m_Limits;
	size_t m_Position = {};
	size_t m_ValueCount = {};
	string m_Error;

public:
	// 호출 위치 · CDataParser::Parse
	// 입력 문자열은 Parse 호출 동안만 참조하고, 현재 문서의 제한값과 함께 읽기를 시작한다.
	explicit DATA_JSON_READER(const string_view text, const DATA_JSON_PARSE_LIMITS& limits)
		: m_Text(text), m_Limits(limits)
	{
	}
};

// 자기 대입을 건너뛰고 다른 JSON 값은 임시 복사본을 완성한 다음 이동 대입해 교체한다.
DATA_JSON_VALUE& DATA_JSON_VALUE::operator=(const DATA_JSON_VALUE& other)
{
	// 판단 1. 자기 대입을 건너뛰고 다른 JSON 값은 임시 복사본을 완성한 다음 이동 대입해 교체한다.
	if (this != &other)
	{
		DATA_JSON_VALUE staged(other);
		*this = std::move(staged);
	}

	return *this;
}

// 별도 payload가 없는 기본 JSON null 값을 생성해 반환한다.
DATA_JSON_VALUE DATA_JSON_VALUE::Null()
{
	return {};
}

// 호출 위치 · DATA_JSON_READER::ReadValue
// 반환할 result의 m_eType에 DATA_JSON_TYPE::BOOLEAN를 기록한다. m_Boolean에는 value를 대응시킨다.
DATA_JSON_VALUE DATA_JSON_VALUE::Boolean(const bool value)
{
	DATA_JSON_VALUE result;
	result.m_eType = DATA_JSON_TYPE::BOOLEAN;
	result.m_Boolean = value;

	return result;
}

// 호출 위치 · DATA_JSON_READER::ReadNumber
// 반환할 result의 m_eType에 DATA_JSON_TYPE::NUMBER를 기록한다. m_Number에는 value를 대응시킨다.
DATA_JSON_VALUE DATA_JSON_VALUE::Number(const double value, const bool bFloatingPointToken)
{
	DATA_JSON_VALUE result;
	result.m_eType = DATA_JSON_TYPE::NUMBER;
	result.m_Number = value;
	result.m_bFloatingPointToken = bFloatingPointToken;

	return result;
}

// 반환할 result의 m_eType에 DATA_JSON_TYPE::STRING를 기록한다.
DATA_JSON_VALUE DATA_JSON_VALUE::String(string value)
{
	DATA_JSON_VALUE result;
	result.m_eType = DATA_JSON_TYPE::STRING;
	result.m_Payload.emplace<string>(std::move(value));

	return result;
}

// 반환할 result의 m_eType에 DATA_JSON_TYPE::ARRAY를 기록한다.
DATA_JSON_VALUE DATA_JSON_VALUE::Array(ARRAY value)
{
	DATA_JSON_VALUE result;
	result.m_eType = DATA_JSON_TYPE::ARRAY;
	result.m_Payload.emplace<ARRAY>(std::move(value));

	return result;
}

// 반환할 result의 m_eType에 DATA_JSON_TYPE::OBJECT를 기록한다.
DATA_JSON_VALUE DATA_JSON_VALUE::Object(OBJECT value, vector<string> insertionOrder)
{
	DATA_JSON_VALUE result;
	result.m_eType = DATA_JSON_TYPE::OBJECT;

	// 판단 1. 맵 항목 수와 전달받은 키 순서의 길이가 다르면 기존 순서를 사용하지 않는다. 모든 키를 맵에서 다시 모아 저장기가 순회할 목록을 갖춘다.
	if (insertionOrder.size() != value.size())
	{
		insertionOrder.clear();
		insertionOrder.reserve(value.size());

		for (const auto& [key, child] : value)
		{
			insertionOrder.push_back(key);
		}
	}

	result.m_Payload.emplace<OBJECT_STORAGE>(
		std::make_unique<OBJECT_PAYLOAD>(std::move(value), std::move(insertionOrder)));

	return result;
}

// 직접 호출 · ParseBosses(ActorCatalog.cpp)
// m_Payload에 string 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다. 다른 형식에는 empty를 반환한다.
const string& DATA_JSON_VALUE::Get_String() const
{
	// 판단 1. 직접 호출 · ParseBosses(ActorCatalog.cpp) m_Payload에 string 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다.
	if (const auto* value = std::get_if<string>(&m_Payload))
	{
		return *value;
	}

	static const string empty;

	return empty;
}

// 직접 호출 · ParseBosses(ActorCatalog.cpp)
// m_Payload에 ARRAY 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다. 다른 형식에는 empty를 반환한다.
const DATA_JSON_VALUE::ARRAY& DATA_JSON_VALUE::Get_Array() const
{
	// 판단 1. 직접 호출 · ParseBosses(ActorCatalog.cpp) m_Payload에 ARRAY 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다.
	if (const auto* value = std::get_if<ARRAY>(&m_Payload))
	{
		return *value;
	}

	static const ARRAY empty;

	return empty;
}

// 호출 위치 · DATA_JSON_VALUE::Find
// m_Payload에 OBJECT_STORAGE 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다. 다른 형식에는 empty를 반환한다.
const DATA_JSON_VALUE::OBJECT& DATA_JSON_VALUE::Get_Object() const
{
	// 판단 1. m_Payload에 OBJECT_STORAGE 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다.
	if (const auto* value = std::get_if<OBJECT_STORAGE>(&m_Payload); value && *value)
	{
		return (*value)->values;
	}

	static const OBJECT empty;

	return empty;
}

// 직접 호출 · ReplaceRows(CharacterActionCombatDocument.cpp)
// m_Payload에 OBJECT_STORAGE 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다. 다른 형식에는 empty를 반환한다.
const vector<string>& DATA_JSON_VALUE::Get_ObjectInsertionOrder() const
{
	// 판단 1. 직접 호출 · ReplaceRows(CharacterActionCombatDocument.cpp) m_Payload에 OBJECT_STORAGE 형식이 들어 있는지 확인해 해당 경우의 값을 노출한다.
	if (const auto* value = std::get_if<OBJECT_STORAGE>(&m_Payload); value && *value)
	{
		return (*value)->insertionOrder;
	}

	static const vector<string> empty;

	return empty;
}

// 직접 호출 · ParseBosses(ActorCatalog.cpp)
// values에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const DATA_JSON_VALUE* DATA_JSON_VALUE::Find(const string_view key) const
{
	// 판단 1. 직접 호출 · ParseBosses(ActorCatalog.cpp) values에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
	if (!Is_Object())
	{
		return nullptr;
	}

	const OBJECT& values = Get_Object();
	const auto iterator = values.find(key);

	return iterator == values.end() ? nullptr : &iterator->second;
}

bool DATA_JSON_VALUE::Replace_ExistingPath(const vector<variant<string, size_t>>& path, DATA_JSON_VALUE replacement)
{
	// 주 스레드 저작자가 검증한 후보를 값으로 넘긴다. 경로 전체를 먼저 차용해 확인하고,
	// 마지막 값만 noexcept move로 바꾸므로 실패한 탐색은 원본의 어떤 행도 수정하지 않는다.
	if (path.empty())
	{
		return false;
	}

	DATA_JSON_VALUE* target = this;

	// 판단 1. 경로를 끝까지 확인한 뒤 마지막 값만 교체한다. 중간 키나 배열 원소가 없으면 상위 컨테이너에 새 항목을 만들지 않는다.
	for (const auto& part : path)
	{
		// 판단 1-1. 문자열 경로는 객체 키다. 이동된 객체의 저장소가 비었거나 키를 찾을 수 없으면 기존 문서에 손대지 않는다.
		if (const auto* key = std::get_if<string>(&part))
		{
			if (!target->Is_Object())
			{
				return false;
			}

			auto* storage = std::get_if<OBJECT_STORAGE>(&target->m_Payload);

			if (!storage || !*storage)
			{
				return false;
			}

			const auto found = (*storage)->values.find(*key);

			if (found == (*storage)->values.end())
			{
				return false;
			}

			target = &found->second;
		}
		// 판단 1-2. 숫자 경로는 현재 배열의 원소 번호다. 크기 안에 있을 때만 해당 원소를 다음 경로의 기준으로 쓴다.
		else if (const auto* index = std::get_if<size_t>(&part))
		{
			if (!target->Is_Array())
			{
				return false;
			}

			auto* values = std::get_if<ARRAY>(&target->m_Payload);

			if (!values || *index >= values->size())
			{
				return false;
			}

			target = &(*values)[*index];
		}
		else
		{
			return false;
		}
	}

	// map/array의 원소를 추가·삭제하지 않아 상위 순서와 무관한 행의 소유권은 그대로다.
	*target = std::move(replacement);

	return true;
}

DATA_JSON_VALUE::DATA_JSON_VALUE(const DATA_JSON_VALUE& other)
	: m_eType(other.m_eType), m_Boolean(other.m_Boolean), m_Number(other.m_Number),
	  m_bFloatingPointToken(other.m_bFloatingPointToken)
{
	// 판단 1. 값 종류에 맞는 활성 payload만 복제한다. 객체는 소유 포인터를 공유하지 않아 복사본에서 키를 바꿔도 원래 트리가 바뀌지 않는다.
	switch (m_eType)
	{
	case DATA_JSON_TYPE::STRING:
		m_Payload.emplace<string>(other.Get_String());
		break;
	case DATA_JSON_TYPE::ARRAY:
		m_Payload.emplace<ARRAY>(other.Get_Array());
		break;
	case DATA_JSON_TYPE::OBJECT:
	{
		const OBJECT_STORAGE& source = std::get<OBJECT_STORAGE>(other.m_Payload);

		if (source)
		{
			m_Payload.emplace<OBJECT_STORAGE>(std::make_unique<OBJECT_PAYLOAD>(*source));
		}
		else
		{
			m_Payload.emplace<OBJECT_STORAGE>();
		}

		break;
	}
	default:
		break;
	}
}

// 기본 DATA_JSON_PARSE_LIMITS를 사용해 제한값을 받는 Parse 구현에 처리를 맡긴다.
// 직접 호출 위치 · ReadDocument(ActorCatalog.cpp), CAnimationEffectCueDocument::Load_Projectiles(Loading_CharacterEffectCue.cpp), CAnimationSkillBindingDocument::Parse_Text(Loading_CharacterSkillBinding.cpp).
bool CDataParser::Parse(const string_view text, DATA_JSON_VALUE& outValue, string& outError)
{
	return Parse(text, outValue, outError, DATA_JSON_PARSE_LIMITS{});
}

// 빈 문서와 크기 제한을 먼저 확인한다. 임시 값에 파싱이 끝난 후에만 outValue를 교체한다.
// 직접 호출 위치 · Parse(ArenaCameraProfile.cpp), Read_Config(CharacterSelectShowcase.cpp), LoadScenes(ClassSelectionPresentation.cpp).
bool CDataParser::Parse(
	const string_view text, DATA_JSON_VALUE& outValue, string& outError, const DATA_JSON_PARSE_LIMITS& limits)
{
	if (text.empty())
	{
		outError = "JSON document is empty";
		return false;
	}

	if (0u == limits.iMaximumBytes || 0u == limits.iMaximumDepth || 0u == limits.iMaximumValues)
	{
		outError = "JSON parse limits must be positive";
		return false;
	}

	if (text.size() > limits.iMaximumBytes)
	{
		outError = "JSON document exceeds its byte limit";
		return false;
	}

	// 판단 1. 구문과 자원 한도를 모두 통과한 문서만 호출자의 기존 값과 교체한다. 읽다가 실패한 배열·객체는 임시 값의 수명과 함께 정리된다.
	DATA_JSON_VALUE staged;

	if (!DATA_JSON_READER(text, limits).Read(staged, outError))
	{
		return false;
	}

	outValue = std::move(staged);

	return true;
}

// 호출 위치 · CAnimation_Tool::Save_CustomChainLibrary(Animation_Tool_PatternAuthoring.cpp)
// 저장기는 반환한 내용을 큰따옴표로 감싼다. 여기서는 문자열 내부의 제어 문자와 따옴표 등을 이스케이프한다.
string CDataParser::Escape(const string_view value)
{
	string output;
	output.reserve(value.size() + 2u);

	for (const unsigned char character : value)
	{
		switch (character)
		{
		case '"':
			output += "\\\"";
			break;
		case '\\':
			output += "\\\\";
			break;
		case '\b':
			output += "\\b";
			break;
		case '\f':
			output += "\\f";
			break;
		case '\n':
			output += "\\n";
			break;
		case '\r':
			output += "\\r";
			break;
		case '\t':
			output += "\\t";
			break;
		default:
			// 판단 1. 이름 있는 단축 이스케이프가 없는 제어 바이트는 네 자리 유니코드 이스케이프로 기록한다. 일반 UTF-8 바이트는 그대로 보존한다.
			if (character < 0x20u)
			{
				char buffer[7]{};
				std::snprintf(buffer, sizeof(buffer), "\\u%04x", character);
				output += buffer;
			}
			else
			{
				output.push_back(static_cast<char>(character));
			}
			break;
		}
	}

	return output;
}
NS_END
