#include "CharacterOutfitApplier.h"
#include "Client_StdDefines.h"
#include "Character.h"
#include "GameInstance.h"

/* Same encoding the equipment presentation service registers its model prototypes under. */
// 호출 위치 · CCharacterOutfitApplier::Refresh_AdmissionMemory
// assetId에 “Prototype_Component_Model_EquipmentPreview_” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
static wstring_t Make_ModelPrototypeTag(const string& assetId)
{
	constexpr wchar_t HEX[] = L"0123456789ABCDEF";
	wstring_t result = L"Prototype_Component_Model_EquipmentPreview_";
	result.reserve(result.size() + assetId.size() * 2u);

	// 판단 1. result에 넣을 값은 assetId의 각 항목에서 가져온다.
	for (const unsigned char character : assetId)
	{
		result.push_back(HEX[(character >> 4u) & 0x0fu]);
		result.push_back(HEX[character & 0x0fu]);
	}

	return result;
}

// 대표 호출 위치 · CCharacterOutfitApplier::Apply
// 캐릭터 의상 적용 진단 메시지에 식별 접두사를 붙여 디버그 출력에 남긴다.
static void Log_Outfit(const string& text)
{
	OutputDebugStringA(("[CharacterOutfitApplier] " + text + "\n").c_str());
}

NS_BEGIN(Client)
// m_pService에 CEquipmentPresentationService 인스턴스를 생성해 두고 이후 호출이 같은 상태를 사용하게 한다.
// 생성 위치 · CCustomizingView::Apply_SavedLook(CustomizingView.cpp)에서 이 형식의 소유 객체를 생성한다.
CCharacterOutfitApplier::CCharacterOutfitApplier(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pService(std::make_unique<CEquipmentPresentationService>(std::move(pDevice), std::move(pContext)))
{
}

// 직접 호출 · CCustomizingView::Apply_SavedLook(CustomizingView.cpp)
// pCharacter가 null인 경우 false를 반환한다. m_pService->Apply_Preview에 m_EquipmentCatalog, outfit, error를 인자로 전달한다.
bool_t CCharacterOutfitApplier::Apply(
	const shared_ptr<CCharacter>& pCharacter, const int32_t iHair, const int32_t iCostume, const bool_t requireAll)
{
	// 판단 1. pCharacter의 멤버 Get_Spec에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pCharacter)
	{
		return false;
	}

	const CHARACTER_SPEC* const pSpec = pCharacter->Get_Spec();

	// 판단 2. pSpec의 멤버 pAssetName에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pSpec || nullptr == pSpec->pAssetName)
	{
		return false;
	}

	if (!Ensure_Loaded())
	{
		return false;
	}

	/* Compose the complete saved outfit before touching the character. A missing model
	or failed hair clone must not leave only the costume from a half-finished restore. */
	array<string, ETOI(EQUIPMENT_SLOT_ID::END)> outfit{};
	const vector<string>* const pCostumeIds = m_CostumeDocument.Find(pSpec->pAssetName);

	if (iCostume >= 0)
	{
		if (nullptr == pCostumeIds || static_cast<size_t>(iCostume) >= pCostumeIds->size() ||
			!Wear_Set(*pCharacter, (*pCostumeIds)[static_cast<size_t>(iCostume)], outfit))
		{
			return false;
		}
	}

	const vector<string>* const pHairIds = m_HairstyleDocument.Find(pSpec->pAssetName);

	// 판단 3. pHairIds의 참조를 얻은 경우에만 멤버 size에 접근한다.
	if (nullptr != pHairIds)
	{
		const int32_t iDefaultHair = m_HairstyleDocument.Get_DefaultIndex(pSpec->pAssetName);

		if (iDefaultHair == -1 && !pSpec->isBodyHairFallback)
		{
			Log_Outfit("Body hair default is unsupported for this character.");
			return false;
		}

		const auto acceptsHair = [&](const int32_t index)
		{
			if (index == -1)
			{
				return iDefaultHair == -1 && pSpec->isBodyHairFallback;
			}

			// 판단 3-1. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
			if (index < 0 || static_cast<size_t>(index) >= pHairIds->size())
			{
				return false;
			}

			const auto* set = m_EquipmentCatalog.Find_Set((*pHairIds)[static_cast<size_t>(index)]);

			return nullptr != set && set->classId == pSpec->eCharacterClass &&
				   set->primarySlot == EQUIPMENT_SLOT_ID::HEAD && !set->parts.empty();
		};

		if (requireAll && iHair >= 0 && !acceptsHair(iHair))
		{
			return false;
		}

		int32_t iWantedHair = acceptsHair(iHair) ? iHair : iDefaultHair;

		if (!acceptsHair(iWantedHair))
		{
			iWantedHair = -1;

			for (size_t index = 0u; index < pHairIds->size(); ++index)
			{
				if (acceptsHair(static_cast<int32_t>(index)))
				{
					iWantedHair = static_cast<int32_t>(index);
					break;
				}
			}
		}

		if (!acceptsHair(iWantedHair))
		{
			return false;
		}

		if (iWantedHair >= 0 && !Wear_Set(*pCharacter, (*pHairIds)[static_cast<size_t>(iWantedHair)], outfit))
		{
			return false;
		}
	}

	if (requireAll && iHair >= 0 && nullptr == pHairIds)
	{
		return false;
	}

	const uint32_t iLevel = pCharacter->Get_PrototypeLevelIndex();

	Refresh_AdmissionMemory(iLevel);
	string error;

	if (!m_pService->Apply_Preview(*pCharacter, m_EquipmentCatalog, outfit, error))
	{
		Log_Outfit(error);
		return false;
	}

	for (const string& setId : outfit)
	{
		const auto* set = setId.empty() ? nullptr : m_EquipmentCatalog.Find_Set(setId);

		if (nullptr == set || set->parts.empty())
		{
			continue;
		}

		m_iProbeLevelIndex = iLevel;
		m_strProbeModelAssetId = set->parts.front().modelAssetId;
		break;
	}

	return true;
}

bool_t CCharacterOutfitApplier::Ensure_Loaded()
{
	// 판단 1. m_isLoaded 조건이 켜진 경우 true를 반환한다. true 값을 m_isLoaded에 기록한다. m_EquipmentCatalog.Load에 error를 인자로 전달한다.
	if (m_isLoaded)
	{
		return true;
	}

	if (m_isLoadFailed)
	{
		return false;
	}

	string error;

	if (!m_EquipmentCatalog.Load(error) || !m_CostumeDocument.Load() || !m_HairstyleDocument.Load())
	{
		/* One failure is final for this run so a missing document is not re-read per character. */
		m_isLoadFailed = true;
		Log_Outfit("Equipment data: " + (error.empty() ? m_CostumeDocument.Get_Status() : error));
		return false;
	}

	m_isLoaded = true;

	return true;
}

bool_t CCharacterOutfitApplier::Wear_Set(
	CCharacter& character, const string& strSetId, array<string, ETOI(EQUIPMENT_SLOT_ID::END)>& outfit)
{
	const EQUIPMENT_VISUAL_SET* const pSet = m_EquipmentCatalog.Find_Set(strSetId);

	// 판단 1. pSet의 멤버 primarySlot에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pSet || pSet->primarySlot >= EQUIPMENT_SLOT_ID::END || nullptr == character.Get_Spec() ||
		pSet->classId != character.Get_Spec()->eCharacterClass)
	{
		Log_Outfit("set is unavailable for this character: " + strSetId);
		return false;
	}

	/* Same rule as the screen: everything worn stays on, only a piece this one physically
	overlaps comes off. */
	array<string, ETOI(EQUIPMENT_SLOT_ID::END)> selected = outfit;
	selected[ETOI(pSet->primarySlot)].clear();

	for (const EQUIPMENT_SLOT_ID occupied : pSet->occupiedSlots)
	{
		for (string& worn : selected)
		{
			if (worn.empty())
			{
				continue;
			}

			const EQUIPMENT_VISUAL_SET* const pWorn = m_EquipmentCatalog.Find_Set(worn);

			if (nullptr == pWorn || pWorn->occupiedSlots.end() !=
										std::find(pWorn->occupiedSlots.begin(), pWorn->occupiedSlots.end(), occupied))
			{
				worn.clear();
			}
		}
	}

	selected[ETOI(pSet->primarySlot)] = strSetId;

	/* Compose only; Apply commits costume and hair together after both validate. */
	outfit = std::move(selected);

	return true;
}

// 호출 위치 · CCharacterOutfitApplier::Apply
void CCharacterOutfitApplier::Refresh_AdmissionMemory(const uint32_t iPrototypeLevelIndex)
{
	// 판단 1. m_iProbeLevelIndex 값이 iPrototypeLevelIndex와 다른 경우 또는 m_strProbeModelAssetId가 비어 있는 경우 이 단계에서 반환한다. m_pService에 On_LevelChanged를 호출해 레벨 전환을 통지한다.
	if (m_iProbeLevelIndex != iPrototypeLevelIndex || m_strProbeModelAssetId.empty())
	{
		return;
	}

	if (nullptr ==
		CGameInstance::Get().Clone_Prototype(iPrototypeLevelIndex, Make_ModelPrototypeTag(m_strProbeModelAssetId)))
	{
		m_pService->On_LevelChanged();
		m_strProbeModelAssetId.clear();
	}
}

NS_END
