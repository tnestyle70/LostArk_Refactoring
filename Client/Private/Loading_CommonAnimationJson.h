#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "DataJson.h"

NS_BEGIN(Client::AnimationBindingJson)

// 캐릭터와 보스의 문서가 같은 규칙으로 필드 형식·식별자·클립 시간을 검사한다.
inline constexpr uint32_t MAX_CLIP_PLAY_MS = 60000u;

inline const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);
	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

inline bool Has_ExactProperties(const DATA_JSON_VALUE& object, const initializer_list<string_view> names)
{
	if (!object.Is_Object() || object.Get_Object().size() != names.size())
	{
		return false;
	}
	// 판단 1. names의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const string_view name : names)
	{
		if (nullptr == object.Find(name))
		{
			return false;
		}
	}
	return true;
}

inline bool Is_StableToken(const string_view value)
{
	if (value.empty() || value.size() > 255u)
	{
		return false;
	}
	// 판단 1. value의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const unsigned char character : value)
	{
		if (!(character >= 'a' && character <= 'z') && !(character >= 'A' && character <= 'Z') &&
			!(character >= '0' && character <= '9') && character != '_' && character != '-' && character != '.')
		{
			return false;
		}
	}
	return true;
}

inline bool Try_ParsePlayRate(const DATA_JSON_VALUE& value, f32_t& outPlayRate)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number())
	{
		return false;
	}
	const double number = value.Get_Number();
	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.05 || number > 16.0)
	{
		return false;
	}
	outPlayRate = static_cast<f32_t>(number);
	return true;
}

inline bool Try_ParseSourceMs(const DATA_JSON_VALUE& value, uint32_t& outMilliseconds)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number())
	{
		return false;
	}
	const double number = value.Get_Number();
	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > static_cast<double>(MAX_CLIP_PLAY_MS) ||
		std::floor(number) != number)
	{
		return false;
	}
	outMilliseconds = static_cast<uint32_t>(number);
	return true;
}

inline bool_t Read_BinaryText(const std::filesystem::path& path, string& outText)
{
	ifstream input(path, std::ios::binary);
	if (path.empty() || !input)
	{
		return false;
	}
	string staged{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	if (input.bad())
	{
		return false;
	}
	outText = std::move(staged);
	return true;
}

NS_END
