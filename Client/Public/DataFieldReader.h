#pragma once

#include "Client_StdDefines.h"
#include "DataJson.h"
#include <ostream>

NS_BEGIN(Client)

// 정수 필드의 저작 키와 상한은 문서가 정한다. 멤버 포인터가 값의 타입과 소유 구조체를 고정한다.
// CDataFieldReader::Keys의 매개변수 형식으로 쓰인다.
template <typename T> struct UNSIGNED_DATA_FIELD final
{
	string_view Key;
	uint32_t T::* Member;
	uint32_t Maximum;
};

// JSON 키, 실제 멤버와 허용 범위가 한 줄에 대응한다. 배열의 행 경계와 원소 검사는 해당 문서가 맡는다.
// CDataFieldReader::Write_Field의 매개변수 형식으로 쓰인다.
template <class Owner, class Value> struct DATA_FIELD final
{
	string_view Key;
	Value Owner::* Member;
	double Minimum = 0.;
	double Maximum = 0.;
};

class CDataFieldReader final
{
public:
	// 필수 키, 일반 선택 키 및 같은 필드 표에서 얻은 선택 키만 허용한다.
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 Verify_KoukuBingoFields
	static bool Has_Properties(
		const DATA_JSON_VALUE& object,
		initializer_list<string_view> required,
		initializer_list<string_view> optional,
		span<const string_view> fieldKeys = {},
		span<const string_view> additionalFieldKeys = {})
	{
		// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 object의 JSON 형식을 먼저 확인한다.
		if (!object.Is_Object())
		{
			return false;
		}
		for (const auto key : required)
		{
			if (!object.Find(key))
			{
				return false;
			}
		}
		// 판단 2. object.Get_Object()의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
		for (const auto& property : object.Get_Object())
		{
			const string_view key = property.first;
			if (std::find(required.begin(), required.end(), key) == required.end() &&
				std::find(optional.begin(), optional.end(), key) == optional.end() &&
				std::find(fieldKeys.begin(), fieldKeys.end(), key) == fieldKeys.end() &&
				std::find(additionalFieldKeys.begin(), additionalFieldKeys.end(), key) == additionalFieldKeys.end())
			{
				return false;
			}
		}
		return true;
	}

	// 원문에서 부동소수 토큰으로 적은 정수도 구별한다. 실패하면 호출자의 출력을 유지한다.
	// 대표 호출 위치 · CDataFieldReader::Read_OptionalField
	static bool Try_ParseUnsigned(const DATA_JSON_VALUE& value, uint32_t maximum, uint32_t& output)
	{
		// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
		if (!value.Is_Number() || value.Was_FloatingPointToken())
		{
			return false;
		}
		const double number = value.Get_Number();
		// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(number) || number < 0.0 || number > maximum || std::floor(number) != number)
		{
			return false;
		}
		output = static_cast<uint32_t>(number);
		return true;
	}

	// 필드 정의 배열에서 Key만 같은 순서로 복사해 JSON 객체의 키 검증 등에 사용할 고정 길이 목록을 만든다.
	template <typename T, size_t N>
	static constexpr array<string_view, N> Keys(const UNSIGNED_DATA_FIELD<T> (&fields)[N])
	{
		array<string_view, N> keys;
		for (size_t i = 0; i < N; ++i)
		{
			keys[i] = fields[i].Key;
		}
		return keys;
	}

	// 이 표의 키는 허용 목록과 종류별 필수 키 조합에서도 사용한다.
	template <class... Fields> static constexpr auto Keys(const tuple<Fields...>& fields)
	{
		// 람다 사유: (2) 표에 서로 다른 멤버 타입이 있으므로 std::apply가 필드 묶음을 펼친다.
		return std::apply(
			[](const auto&... field)
			{
				return array{field.Key...};
			},
			fields);
	}

	// 호출 위치 · CDataFieldReader::Read_StagedFields 내부 람다
	// JSON 항목에서 숫자 값을 읽어 staged.*field.Member에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
	template <class Owner, class Value>
	static bool Read_OptionalField(const DATA_JSON_VALUE& object, Owner& staged, const DATA_FIELD<Owner, Value>& field)
	{
		// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!object.Is_Object())
		{
			return false;
		}
		const auto* value = object.Find(field.Key);
		// 판단 2. value의 멤버 Is_Number에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!value)
		{
			return true;
		}
		if constexpr (std::is_same_v<Value, uint32_t>)
		{
			return Try_ParseUnsigned(*value, static_cast<uint32_t>(field.Maximum), staged.*field.Member);
		}
		else if constexpr (std::is_same_v<Value, double>)
		{
			// 판단 3. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
			if (!value->Is_Number() || !std::isfinite(value->Get_Number()) || value->Get_Number() < field.Minimum ||
				value->Get_Number() > field.Maximum)
			{
				return false;
			}
			staged.*field.Member = value->Get_Number();
		}
		else if constexpr (std::is_same_v<Value, string>)
		{
			if (!value->Is_String())
			{
				return false;
			}
			staged.*field.Member = value->Get_String();
		}
		else
		{
			static_assert(std::is_same_v<Value, bool>);
			if (!value->Is_Boolean())
			{
				return false;
			}
			staged.*field.Member = value->Get_Boolean();
		}
		return true;
	}

	// Parse_LogicResources가 새로 만든 임시 행만 받는다. 어느 키든 실패하면 호출자는 그 행을 폐기한다.
	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 Verify_KoukuLogicFieldGroups (fields에 PushFields::Fields 전달)
	template <class Owner, class... Fields>
	static bool Read_StagedFields(const DATA_JSON_VALUE& object, Owner& staged, const tuple<Fields...>& fields)
	{
		// 람다 사유: (2) std::apply가 타입이 다른 필드의 같은 읽기 연산을 차례대로 호출한다.
		return std::apply(
			[&](const auto&... field)
			{
				return (Read_OptionalField(object, staged, field) && ...);
			},
			fields);
	}

	// 호출 위치 · CDataFieldReader::Write_Fields 내부 람다
	// indent, field.Key 값을 출력 스트림에 기록해 해당 자료의 저장 표현을 구성한다.
	template <class Owner, class Value>
	static void Write_Field(
		std::ostream& output, const Owner& source, const DATA_FIELD<Owner, Value>& field, string_view indent)
	{
		output << ",\n" << indent << '"' << field.Key << "\": ";
		if constexpr (std::is_same_v<Value, string>)
		{
			output << '"' << CDataJson::Escape(source.*field.Member) << '"';
		}
		else if constexpr (std::is_same_v<Value, bool>)
		{
			output << (source.*field.Member ? "true" : "false");
		}
		else
		{
			output << source.*field.Member;
		}
	}

	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 Verify_KoukuLogicFieldGroups (fields에 RandomVolleyFields::Fields 전달)
	template <class Owner, class... Fields>
	static void Write_Fields(
		std::ostream& output, const Owner& source, const tuple<Fields...>& fields, string_view indent)
	{
		// 람다 사유: (2) std::apply가 표에 적힌 기존 저장 순서로 각 멤버를 보낸다.
		std::apply(
			[&](const auto&... field)
			{
				(Write_Field(output, source, field, indent), ...);
			},
			fields);
	}

	// 선택 키를 전부 검사한 뒤 반영한다. 생략이나 뒤쪽 키의 오류가 기존 편집값을 지우지 않도록 한다.
	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 Verify_KoukuBingoFields
	template <typename T, size_t N>
	static bool Read_OptionalUnsigned(
		const DATA_JSON_VALUE& object, const UNSIGNED_DATA_FIELD<T> (&fields)[N], T& staged)
	{
		// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!object.Is_Object())
		{
			return false;
		}
		array<uint32_t, N> values;
		for (size_t i = 0; i < N; ++i)
		{
			const auto& field = fields[i];
			values[i] = staged.*field.Member;
			const auto* value = object.Find(field.Key);
			if (value && !Try_ParseUnsigned(*value, field.Maximum, values[i]))
			{
				return false;
			}
		}
		for (size_t i = 0; i < N; ++i)
		{
			staged.*fields[i].Member = values[i];
		}
		return true;
	}

	// 첫 속성 뒤에 추가할 키들이다. 호출자가 정한 들여쓰기와 표의 순서를 유지한다.
	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 Verify_KoukuBingoFields
	template <typename T, size_t N>
	static void Write_UnsignedFields(
		std::ostream& output, const UNSIGNED_DATA_FIELD<T> (&fields)[N], const T& source, string_view indent)
	{
		// 판단 1. fields의 각 field를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
		for (const auto& field : fields)
		{
			output << ",\n" << indent << '"' << field.Key << "\": " << source.*field.Member;
		}
	}
};
NS_END
