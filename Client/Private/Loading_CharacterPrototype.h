#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Loading_Character.h"

NS_BEGIN(Client)

// 직업 준비 한 건에서 워커가 읽는 입력 사본이다.
struct CLoading_Character::AUTHORING_INPUT final
{
	vector<PLAYER_SKILL_DEFINITION> Skills;
	unordered_set<string> EffectAssetIds;
	string FaceSliderRace;
};

// 직업별 몸체·장비·무기 모델이 레벨에 등록될 때 사용하는 원형 태그다.
struct CHARACTER_PROTOTYPE_TAGS final
{
	// 태그 문자열과 표는 프로그램 수명 동안 유효하다. 지원하지 않는 직업이면 nullptr를 반환한다.
	static const CHARACTER_PROTOTYPE_TAGS* Find(CHARACTER_CLASS_ID characterClass);
	// 몸체
	const tchar_t* pBody = nullptr;
	// 장비
	array<const tchar_t*, 8> Equipment{};
	size_t iEquipmentCount = 0;
	// 무기
	array<const tchar_t*, 4> Weapons{};
	size_t iWeaponCount = 0;
};

NS_END
