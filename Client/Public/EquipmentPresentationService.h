#pragma once

#include "Client_Defines.h"
#include "EquipmentPresentationCatalog.h"

NS_BEGIN(Client)

class CCharacter;

class CEquipmentPresentationService final
{
public:
	CEquipmentPresentationService(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	// 호출 위치 · Loader.cpp의 CLoader::Ready_For_Maharaka
	bool_t Preload_VisualSets(
		uint32_t levelIndex,
		const CEquipmentPresentationCatalog& catalog,
		span<const string> visualSetIds,
		string& outError);
	// 대표 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Apply
	bool_t Apply_Preview(
		CCharacter& character,
		const CEquipmentPresentationCatalog& catalog,
		const array<string, ETOI(EQUIPMENT_SLOT_ID::END)>& selectedVisualSetIds,
		string& outError);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_AvatarPresentation
	bool_t Reset_Preview(CCharacter& character, string& outError);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	void On_LevelChanged();

private:
	bool_t Admit_Models(
		uint32_t prototypeLevelIndex,
		CHARACTER_CLASS_ID targetClass,
		const vector<const EQUIPMENT_VISUAL_SET*>& selectedSets,
		string& outError);
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	uint32_t m_iPrototypeLevelIndex = ETOUI(LEVEL::END);
	unordered_set<string> m_AdmittedModelAssetIds;

};

NS_END
