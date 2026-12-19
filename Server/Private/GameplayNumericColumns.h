#pragma once

#include "Server_Defines.h"
#include "Network/PacketMessages.h"

// 숫자 편집 화면이 참조할 게시 행의 도메인·안정 ID·필드와 원본 열 위치를 연결한다.
NS_BEGIN(LostArk::Server::GameplayBootstrap)

using NUMERIC_DOMAIN = LostArk::Shared::BALANCE_DOMAIN;

// 수치 데이터의 도메인·ID·필드 이름을 게시 행의 열 번호에 연결한다. 정수 여부와 범위로 실제 값을 읽거나 검사한다.
struct NUMERIC_COLUMN final
{
	NUMERIC_DOMAIN domain;
	std::string id;
	const char* field;
	size_t column;
	bool integral;
};

using NUMERIC_KEY = std::tuple<NUMERIC_DOMAIN, std::string, std::string>;

std::vector<NUMERIC_COLUMN> Numeric_Columns(const std::vector<std::string_view>& fields);
NUMERIC_KEY Numeric_Key(NUMERIC_DOMAIN domain, const std::string& id, const std::string& field);
std::string Numeric_Text(double value);
NS_END
