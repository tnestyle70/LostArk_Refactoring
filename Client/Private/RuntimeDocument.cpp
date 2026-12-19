#include "RuntimeDocument.h"
#include "Client_StdDefines.h"
#include <bcrypt.h>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Client)

// LADOC001은 little-endian 정수와 IEEE 754 double을 사용한다.
// 헤더 앞 48바이트와 본문을 함께 해시해 문서 종류와 원본 지문도 확인한다.
static bool Hash_RuntimeDocument(string_view first, string_view second, array<unsigned char, 32>& digest)
{
	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;

	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
	{
		return false;
	}

	bool valid = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;

	for (const auto part : {first, second})
	{
		// 판단 1. 두 입력 조각을 순서대로 같은 해시에 누적한다. 처리할 바이트가 없는 조각과 이미 실패한 해시에 추가할 경우를 구별한다.
		if (!valid || part.empty())
		{
			continue;
		}

		auto* bytes = reinterpret_cast<PUCHAR>(const_cast<char*>(part.data()));
		valid = part.size() <= (numeric_limits<ULONG>::max)() &&
				BCryptHashData(hash, bytes, static_cast<ULONG>(part.size()), 0) >= 0;
	}

	if (valid)
	{
		valid = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
	}

	if (hash)
	{
		BCryptDestroyHash(hash);
	}

	BCryptCloseAlgorithmProvider(algorithm, 0);

	return valid;
}

bool CRuntimeDocument::Open_Map(
	const std::filesystem::path& binaryPath,
	const DATA_JSON_PARSE_LIMITS& limits,
	DATA_JSON_VALUE& outHeader,
	array<unsigned char, 32>& outSourceDigest)
{
	DATA_JSON_VALUE header;

	// 판단 1. outHeader 갱신은 Open_Binary 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Open_Binary(binaryPath, KIND::MAP_MATERIALS, limits) || !Read_Value(0, header) || !header.Is_Object())
	{
		return false;
	}

	// SHA-256 검증을 마친 헤더의 원문 지문을 편집기의 Bind_RuntimeView에 전달한다.
	std::memcpy(outSourceDigest.data(), m_Bytes.data() + 16, outSourceDigest.size());
	outHeader = std::move(header);

	return true;
}

bool CRuntimeDocument::Read_RowCount(size_t maximum, size_t& outCount, bool& outPresent)
{
	uint32_t count = 0;

	// 판단 1. outPresent 갱신은 Read_U32 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_U32(count))
	{
		return false;
	}

	outPresent = count != (numeric_limits<uint32_t>::max)();
	outCount = outPresent ? count : 0;

	if (!outPresent)
	{
		return true;
	}

	// 배열 자체도 원문의 값 하나에 해당한다.
	if (m_MaxDepth < 1 || m_ValuesLeft == 0 || count >= m_ValuesLeft || count > maximum)
	{
		return false;
	}

	--m_ValuesLeft;

	return true;
}

bool CRuntimeDocument::Read_Row(DATA_JSON_VALUE& outRow)
{
	return Read_Value(2, outRow) && outRow.Is_Object();
}

bool CRuntimeDocument::Is_Complete() const
{
	return m_Offset == m_Bytes.size();
}

std::filesystem::path CRuntimeDocument::Get_MapLayerPath(const std::filesystem::path& logicalJsonPath)
{
	auto binaryPath = logicalJsonPath;
	binaryPath += L".lbin";

	return binaryPath;
}

bool CRuntimeDocument::Load_MapLayer(
	const std::filesystem::path& logicalJsonPath, DATA_JSON_VALUE& outRoot, const DATA_JSON_PARSE_LIMITS& limits)
{
	const auto binaryPath = Get_MapLayerPath(logicalJsonPath);
	CRuntimeDocument document;
	DATA_JSON_VALUE root;

	// 판단 1. outRoot 갱신은 Open_Binary 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!document.Open_Binary(binaryPath, KIND::MAP_LAYER, limits) || !document.Read_Value(0, root) ||
		!root.Is_Object() || !document.Is_Complete())
	{
		return false;
	}

	outRoot = std::move(root);

	return true;
}

bool CRuntimeDocument::Open_Binary(
	const std::filesystem::path& binaryPath, KIND expectedKind, const DATA_JSON_PARSE_LIMITS& limits)
{
	constexpr size_t headerSize = 80;
	constexpr size_t maximumBytes = 256u * 1024u * 1024u;
	ifstream input(binaryPath, std::ios::binary | std::ios::ate);
	const std::streamoff length = input.tellg();

	if (length < static_cast<std::streamoff>(headerSize) || static_cast<uint64_t>(length) > maximumBytes)
	{
		return false;
	}

	m_Strings.clear();
	m_Bytes.resize(static_cast<size_t>(length));
	input.seekg(0);
	auto* data = reinterpret_cast<char*>(m_Bytes.data());

	if (!input.read(data, static_cast<std::streamsize>(length)) || input.peek() != std::char_traits<char>::eof() ||
		input.bad() || std::memcmp(data, "LADOC001", 8) != 0)
	{
		return false;
	}

	// 종류와 원문 길이, 지문을 포함해 검증한 후에만 문자열 표와 행을 해석한다.
	m_Offset = 8;
	uint32_t storedKind = 0;
	uint32_t sourceSize = 0;
	array<unsigned char, 32> checksum{};

	// 판단 1. m_Offset 갱신은 Read_U32 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_U32(storedKind) || storedKind != static_cast<uint32_t>(expectedKind) || !Read_U32(sourceSize) ||
		sourceSize == 0 || sourceSize > limits.iMaximumBytes ||
		!Hash_RuntimeDocument({data, 48}, {data + headerSize, m_Bytes.size() - headerSize}, checksum) ||
		std::memcmp(data + 48, checksum.data(), checksum.size()) != 0)
	{
		return false;
	}

	m_Offset = headerSize;
	m_ValuesLeft = limits.iMaximumValues;
	m_MaxDepth = limits.iMaximumDepth;

	return Read_Strings();
}

bool CRuntimeDocument::Read_Strings()
{
	uint32_t count = 0;

	// 판단 1. m_Strings.reserve 호출은 Read_U32 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_U32(count) || count > m_ValuesLeft * 2 || count > (m_Bytes.size() - m_Offset) / 4)
	{
		return false;
	}

	m_Strings.reserve((std::min)(count, 65536u));

	for (uint32_t i = 0; i < count; ++i)
	{
		uint32_t length = 0;

		if (!Read_U32(length) || length > m_Bytes.size() - m_Offset)
		{
			return false;
		}

		m_Strings.emplace_back(reinterpret_cast<const char*>(m_Bytes.data() + m_Offset), length);
		m_Offset += length;
	}

	return true;
}

// 숫자의 정수/실수 표기 구분과 객체 입력 순서를 기존 JSON reader와 동일하게 유지한다.
bool CRuntimeDocument::Read_Value(size_t depth, DATA_JSON_VALUE& outValue)
{
	// 판단 1. m_Offset를 m_Bytes의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (depth > m_MaxDepth || !m_ValuesLeft || m_Offset >= m_Bytes.size())
	{
		return false;
	}

	--m_ValuesLeft;

	const auto tag = static_cast<TAG>(m_Bytes[m_Offset++]);

	switch (tag)
	{
	case TAG::NIL:
		outValue = DATA_JSON_VALUE::Null();
		return true;
	case TAG::TRUE_VALUE:
	case TAG::FALSE_VALUE:
		outValue = DATA_JSON_VALUE::Boolean(tag == TAG::TRUE_VALUE);
		return true;
	case TAG::INTEGER:
	case TAG::REAL:
	{
		double number = 0;

		if (sizeof(number) > m_Bytes.size() - m_Offset)
		{
			return false;
		}

		std::memcpy(&number, m_Bytes.data() + m_Offset, sizeof(number));
		m_Offset += sizeof(number);

		// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(number) || (tag == TAG::INTEGER && std::trunc(number) != number))
		{
			return false;
		}

		outValue = DATA_JSON_VALUE::Number(number, tag == TAG::REAL);
		return true;
	}
	case TAG::STRING:
	{
		string_view text;

		// 판단 3. string도 text를 사용하므로 먼저 Read_String의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Read_String(text))
		{
			return false;
		}

		outValue = DATA_JSON_VALUE::String(string(text));
		return true;
	}
	case TAG::ARRAY:
		return Read_Array(depth, outValue);
	case TAG::OBJECT:
		return Read_Object(depth, outValue);
	default:
		return false;
	}
}

bool CRuntimeDocument::Read_Object(size_t depth, DATA_JSON_VALUE& outValue)
{
	uint32_t count = 0;

	if (!Read_U32(count) || count > m_ValuesLeft || count > (m_Bytes.size() - m_Offset) / 5)
	{
		return false;
	}

	DATA_JSON_VALUE::OBJECT fields;
	vector<string> order;
	order.reserve((std::min)(count, 4096u));

	for (uint32_t i = 0; i < count; ++i)
	{
		string_view name;
		DATA_JSON_VALUE value;

		// 판단 1. fields의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Read_String(name) || !Read_Value(depth + 1, value) ||
			!fields.emplace(string(name), std::move(value)).second)
		{
			return false;
		}

		order.emplace_back(name);
	}

	outValue = DATA_JSON_VALUE::Object(std::move(fields), std::move(order));

	return true;
}

bool CRuntimeDocument::Read_Array(size_t depth, DATA_JSON_VALUE& outValue)
{
	uint32_t count = 0;

	// 판단 1. values.reserve 호출은 Read_U32 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_U32(count) || count > m_ValuesLeft || count > m_Bytes.size() - m_Offset)
	{
		return false;
	}

	DATA_JSON_VALUE::ARRAY values;
	values.reserve((std::min)(count, 4096u));

	for (uint32_t i = 0; i < count; ++i)
	{
		if (!Read_Value(depth + 1, values.emplace_back()))
		{
			return false;
		}
	}

	outValue = DATA_JSON_VALUE::Array(std::move(values));

	return true;
}

bool CRuntimeDocument::Read_U32(uint32_t& outValue)
{
	if (sizeof(outValue) > m_Bytes.size() - m_Offset)
	{
		return false;
	}

	std::memcpy(&outValue, m_Bytes.data() + m_Offset, sizeof(outValue));
	m_Offset += sizeof(outValue);

	return true;
}

bool CRuntimeDocument::Read_String(string_view& outText)
{
	uint32_t index = 0;

	// 판단 1. index를 m_Strings의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!Read_U32(index) || index >= m_Strings.size())
	{
		return false;
	}

	outText = m_Strings[index];

	return true;
}

NS_END
