#include "MapAuthoringHost.h"

// 현재 Level ID로 올바른 live host를 선택한다.
#include "GameInstance.h"
// 캐릭터 선택 Level의 활성 인스턴스를 host로 반환한다.
#include "Level_CharacterSelect.h"
// 베른 Level의 활성 인스턴스를 host로 반환한다.
#include "Level_Bern.h"
// 발탄 Level의 활성 인스턴스를 host로 반환한다.
#include "Level_ValtanArena.h"
// 쿠크 Level의 활성 인스턴스를 host로 반환한다.
#include "Level_KoukuSaydonArena.h"

// 현재 활성 Level을 조회할 뿐 생성하지 않는다. Level 전환 뒤에는 반환 주소를 다시 조회해야 한다.
// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Host
IMapAuthoringHost* Client::Find_ActiveMapAuthoringHost()
{
#ifdef _DEBUG
	const uint32_t levelIndex = CGameInstance::Get().Get_CurrentLevelID();
	// 판단 1. 편집 대상 맵은 현재 레벨이 소유한다. 현재 레벨의 구체적인 편집 호스트를 찾아 다른 레벨의 배치를 수정하지 않게 한다.
	if (levelIndex == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		return CLevel_KoukuSaydonArena::Get_Active();
	}
	if (levelIndex == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		return CLevel_CharacterSelect::Get_Active();
	}
	if (levelIndex == ETOUI(LEVEL::BERN))
	{
		return CLevel_Bern::Get_Active();
	}
	if (levelIndex == ETOUI(LEVEL::VALTAN_ARENA))
	{
		return CLevel_ValtanArena::Get_Active();
	}
#endif
	return nullptr;
}
