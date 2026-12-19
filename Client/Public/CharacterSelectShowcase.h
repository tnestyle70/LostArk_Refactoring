#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CCharacter;
class CMapAssetManager;

/* A Level-owned presentation stage. Objects still use the ordinary Layer
update/render path; this service never controls the replicated actor's pose. */
class CCharacterSelectShowcase final
{
public:

	/* Call once per Level Update. A new clone stays hidden until the next
    normal Object Update; false with an empty status is this pending frame.
    Hide preserves that preparation, while Clear removes all owned objects. */
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CCharacterSelectShowcase& operator=(const CCharacterSelectShowcase&) = delete;
	CCharacterSelectShowcase();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CCharacterSelectShowcase(const CCharacterSelectShowcase&) = delete;
	~CCharacterSelectShowcase();

	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassShowcaseCamera (반환값을 showcaseReady에 저장)
	bool Show(const CMapAssetManager& sourceMap, const shared_ptr<CCharacter>& approvedCharacter, string& status);
	// 대표 호출 위치 · CharacterSelectShowcase.cpp의 CCharacterSelectShowcase::Show
	void Hide();
	// End PREVIEW: restore the replica and remove its display-only clone.
	// Show recreates the default idle and preserves its normal warmup frame.
	// 대표 호출 위치 · CharacterSelectShowcase.cpp의 CCharacterSelectShowcase::Clear
	void Leave();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::~CLevel_CharacterSelect
	void Clear();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Try_GetClassShowcaseFocus (반환값을 character에 저장)
	shared_ptr<CCharacter> Get_Character() const;
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Try_GetClassShowcaseFocus
	bool Is_Visible() const;
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ShowcasePresentation
	float3_t Get_LightingTranslation() const;

private:
	struct STATE;
	unique_ptr<STATE> m_State;

};

NS_END
