#pragma once

#include "Client_StdDefines.h"
#include "DataJson.h"

NS_BEGIN(Client)

// 맵 문서의 바이너리와 문자열 표를 소유한다. 저작 원문과의 비교는 에디터가 맡는다.
class CRuntimeDocument final
{
public:
	CRuntimeDocument& operator=(const CRuntimeDocument&) = delete;
	CRuntimeDocument() = default;
	CRuntimeDocument(const CRuntimeDocument&) = delete;

	// LADOC001 자체 무결성을 검사하고, 저작 원문을 다시 열지 않고 게시 당시의 지문을 반환한다.
	bool Open_Map(
		const std::filesystem::path& binaryPath,
		const DATA_JSON_PARSE_LIMITS& limits,
		DATA_JSON_VALUE& outHeader,
		array<unsigned char, 32>& outSourceDigest);
	bool Read_RowCount(size_t maximum, size_t& outCount, bool& outPresent);
	bool Read_Row(DATA_JSON_VALUE& outRow);
	bool Is_Complete() const;

	// 선택 레이어의 존재 여부도 실제로 여는 게시본 경로에서 확인한다.
	static std::filesystem::path Get_MapLayerPath(const std::filesystem::path& logicalJsonPath);

	// 맵 레이어는 원문 이름에 대응하는 게시본 전체를 복원한다. 실패하면 기존 출력은 유지한다.
	static bool Load_MapLayer(
		const std::filesystem::path& logicalJsonPath,
		DATA_JSON_VALUE& outRoot,
		const DATA_JSON_PARSE_LIMITS& limits = {});

private:
	enum class KIND : uint32_t
	{
		MAP_MATERIALS = 1,
		MAP_LAYER = 3
	};
	enum class TAG : uint8_t
	{
		NIL,
		FALSE_VALUE,
		TRUE_VALUE,
		INTEGER,
		REAL,
		STRING,
		ARRAY,
		OBJECT
	};

	bool Open_Binary(const std::filesystem::path& binaryPath, KIND expectedKind, const DATA_JSON_PARSE_LIMITS& limits);
	bool Read_Strings();
	bool Read_Value(size_t depth, DATA_JSON_VALUE& outValue);
	bool Read_Object(size_t depth, DATA_JSON_VALUE& outValue);
	bool Read_Array(size_t depth, DATA_JSON_VALUE& outValue);
	bool Read_U32(uint32_t& outValue);
	bool Read_String(string_view& outText);

private:
	// 문자열 뷰는 m_Bytes만 가리킨다. 도메인 객체에 넘길 때에는 소유 문자열로 복사한다.
	vector<unsigned char> m_Bytes;
	vector<string_view> m_Strings;
	size_t m_Offset = 0;
	size_t m_ValuesLeft = 0;
	size_t m_MaxDepth = 0;

};

NS_END
