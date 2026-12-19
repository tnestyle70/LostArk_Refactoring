#pragma once

#include "Engine_Export.h"
#include "Engine_StdDefines.h"

NS_BEGIN(Engine)

// 값 트리의 각 노드는 파싱 당시의 JSON 종류를 보관한다. 변환과 저장은 이 종류로 payload를 해석한다.
enum class DATA_JSON_TYPE
{
	NULL_VALUE,
	BOOLEAN,
	NUMBER,
	STRING,
	ARRAY,
	OBJECT
};

// SDK와 단독 도구가 같은 MSVC STL·CRT 설정에서 값 트리를 공유한다.
// 클래스 내보내기가 variant 멤버에 내는 C4251은 이 선언 안에서만 제외한다.
#if defined(_MSC_VER) && defined(ENGINE_EXPORTS)
#pragma warning(push)
#pragma warning(disable : 4251)
#endif
class ENGINE_DATA_PARSER_API DATA_JSON_VALUE final
{
public:
	using ARRAY = vector<DATA_JSON_VALUE>;
	using OBJECT = map<string, DATA_JSON_VALUE, std::less<>>;
	DATA_JSON_VALUE& operator=(const DATA_JSON_VALUE& other);
	DATA_JSON_VALUE& operator=(DATA_JSON_VALUE&& other) noexcept = default;

	// 파서와 저작 도구가 해당 종류의 값을 만든다. Object는 멤버 조회용 맵과 문서의 입력 순서를 함께 받는다.
	static DATA_JSON_VALUE Null();
	static DATA_JSON_VALUE Boolean(bool value);
	static DATA_JSON_VALUE Number(double value, bool bFloatingPointToken = false);
	static DATA_JSON_VALUE String(string value);
	static DATA_JSON_VALUE Array(ARRAY value);
	static DATA_JSON_VALUE Object(OBJECT value, vector<string> insertionOrder = {});

	// 포맷별 reader가 필드를 읽기 전에 저장된 종류를 확인한다.
	DATA_JSON_TYPE Get_Type() const
	{
		return m_eType;
	}
	bool Is_Null() const
	{
		return DATA_JSON_TYPE::NULL_VALUE == m_eType;
	}
	bool Is_Boolean() const
	{
		return DATA_JSON_TYPE::BOOLEAN == m_eType;
	}
	bool Is_Number() const
	{
		return DATA_JSON_TYPE::NUMBER == m_eType;
	}
	bool Is_String() const
	{
		return DATA_JSON_TYPE::STRING == m_eType;
	}
	bool Is_Array() const
	{
		return DATA_JSON_TYPE::ARRAY == m_eType;
	}
	bool Is_Object() const
	{
		return DATA_JSON_TYPE::OBJECT == m_eType;
	}

	bool Get_Boolean() const
	{
		return m_Boolean;
	}
	double Get_Number() const
	{
		return m_Number;
	}
	// 저장기가 숫자 토큰의 소수점·지수 표기를 구분할 때 사용한다.
	bool Was_FloatingPointToken() const
	{
		return m_bFloatingPointToken;
	}
	const string& Get_String() const;
	const ARRAY& Get_Array() const;
	const OBJECT& Get_Object() const;
	const vector<string>& Get_ObjectInsertionOrder() const;
	const DATA_JSON_VALUE* Find(string_view key) const;
	// 검증을 끝낸 저작 후보 한 행만 기존 경로에 교체해 전체 문서 복사를 피한다.
	// 빈 경로·누락·타입·범위 오류는 false이며 기존 문서와 상위 컨테이너 구조를 보존한다.
	bool Replace_ExistingPath(const vector<variant<string, size_t>>& path, DATA_JSON_VALUE replacement);

private:
	friend class DATA_JSON_READER;

	// 조회용 맵과 원본 키 순서를 하나의 소유자로 묶어 객체 이동 시 두 자료를 함께 넘긴다.
	struct OBJECT_PAYLOAD final
	{
		OBJECT values;
		vector<string> insertionOrder;
	};
	using OBJECT_STORAGE = unique_ptr<OBJECT_PAYLOAD>;

	DATA_JSON_TYPE m_eType = DATA_JSON_TYPE::NULL_VALUE;
	bool m_Boolean = false;
	double m_Number = {};
	bool m_bFloatingPointToken = false;
	// 스칼라는 빈 컨테이너나 Debug STL의 iterator proxy를 만들지 않는다.
	// 이동된 객체의 포인터가 비어 있으면 조회 함수가 빈 객체를 돌려준다.
	variant<monostate, string, ARRAY, OBJECT_STORAGE> m_Payload;
	static_assert(std::is_nothrow_move_constructible_v<decltype(m_Payload)>);
	static_assert(std::is_nothrow_move_assignable_v<decltype(m_Payload)>);

public:
	// 기본값은 JSON null이다. 복사는 트리 전체를 복제하고, 이동은 payload의 소유권을 넘긴다.
	DATA_JSON_VALUE() = default;
	DATA_JSON_VALUE(const DATA_JSON_VALUE& other);
	DATA_JSON_VALUE(DATA_JSON_VALUE&& other) noexcept = default;
	~DATA_JSON_VALUE() = default;
};
#if defined(_MSC_VER) && defined(ENGINE_EXPORTS)
#pragma warning(pop)
#endif

// 문서 하나에 허용하는 입력 바이트·중첩 깊이·값 개수다. Parse가 읽기를 시작하기 전에 검사한다.
struct DATA_JSON_PARSE_LIMITS final
{
	size_t iMaximumBytes = 16u * 1024u * 1024u;
	size_t iMaximumDepth = 64u;
	size_t iMaximumValues = 1'000'000u;
};

class ENGINE_DATA_PARSER_API CDataParser final
{
public:
	// 기본 한도로 문서 전체를 한 번 읽는다.
	static bool Parse(string_view text, DATA_JSON_VALUE& outValue, string& outError);
	// 지정한 한도 안에서 완성한 트리만 outValue에 넘긴다. 실패하면 outError로 이유를 돌려준다.
	static bool Parse(
		string_view text, DATA_JSON_VALUE& outValue, string& outError, const DATA_JSON_PARSE_LIMITS& limits);
	// 저작 파일 저장 시 따옴표·제어 문자 등을 JSON 문자열의 내용으로 이스케이프한다.
	static string Escape(string_view value);
};
NS_END
