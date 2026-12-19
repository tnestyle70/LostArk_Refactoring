#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// 표시 이름의 UTF-8 유효성을 검사하며 wide 문자열을 만든다. 먼저 출력을 비우므로 실패 시 이전 문자열은 보존하지 않는다.
// 대표 호출 위치 · RaidHUDCombatText.cpp의 CRaidHUDPresenter::RenderBossHealthBarText (strUtf8에 boss.strDisplayName 전달)
inline bool_t ConvertUtf8ToWide(const string& strUtf8, wstring& outWide)
{
	outWide.clear();
	// 판단 1. strUtf8에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (strUtf8.empty())
	{
		return false;
	}
	const int iRequiredLength = MultiByteToWideChar(
		CP_UTF8,
		MB_ERR_INVALID_CHARS,
		strUtf8.data(),
		static_cast<int>(strUtf8.size()),
		nullptr,
		0);
	if (iRequiredLength <= 0)
	{
		return false;
	}
	outWide.resize(static_cast<size_t>(iRequiredLength));
	return iRequiredLength == MultiByteToWideChar(
								  CP_UTF8,
								  MB_ERR_INVALID_CHARS,
								  strUtf8.data(),
								  static_cast<int>(strUtf8.size()),
								  outWide.data(),
								  iRequiredLength);
}

NS_END
