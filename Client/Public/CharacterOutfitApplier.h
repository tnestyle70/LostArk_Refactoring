#pragma once

#include "Client_Defines.h"
#include "CustomizingCostumeDocument.h"
#include "EquipmentPresentationCatalog.h"
#include "EquipmentPresentationService.h"

NS_BEGIN(Client)

class CCharacter;

/* Puts the hair and the try-on costume of a saved look on a character with no customizing screen
open. It repeats the wearing rules of CLevel_CharacterSelect::Wear_CustomizingSet on purpose (the
live screen keeps its own copy untouched) and owns the same three inputs: the equipment catalog,
the costume document and the hairstyle document. Everything loads on first use and every failure
is soft: the caller gets false and the character keeps what it is wearing. Main thread only. */
class CCharacterOutfitApplier final
{
public:
	/* iCostume < 0 wears no try-on set; iHair outside the class' hairstyle list wears the class
	default hair. Costume goes on before hair, the order the screen consumes a loaded slot in.
	True when the complete outfit commits, including a default body-hair-only look. */
public:
	CCharacterOutfitApplier(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

	// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_SavedLook (반환값을 applied에 저장)
	bool_t Apply(const shared_ptr<CCharacter>& pCharacter, int32_t iHair, int32_t iCostume, bool_t requireAll = false);

private:
	// 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Apply
	bool_t Ensure_Loaded();
	/* Composes strSetId into the local candidate; Apply commits the completed outfit once. */
	// 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Apply
	// selected의 값을 출력 참조 outfit로 옮긴다.
	bool_t Wear_Set(CCharacter& character, const string& strSetId, array<string, ETOI(EQUIPMENT_SLOT_ID::END)>& outfit);
	/* The service remembers which models it admitted per prototype level, but a level change
	clears the engine's prototypes behind its back; probe one admitted model and reset the
	service's memory when it is gone. */
	// 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Apply
	void Refresh_AdmissionMemory(uint32_t iPrototypeLevelIndex);

private:
	CCustomizingCostumeDocument m_CostumeDocument{
		"lostark.customizing-costumes", "UI/Customizing/CustomizingCostumes.json", "costume"};
	CCustomizingCostumeDocument m_HairstyleDocument{
		"lostark.customizing-hairstyles", "UI/Customizing/CustomizingHairstyles.json", "hairstyle"};
	CEquipmentPresentationCatalog m_EquipmentCatalog;
	unique_ptr<CEquipmentPresentationService> m_pService;
	bool_t m_isLoaded = false;
	bool_t m_isLoadFailed = false;
	uint32_t m_iProbeLevelIndex = ETOUI(LEVEL::END);
	string m_strProbeModelAssetId;

};

NS_END
