#include "EquipmentPresentationService.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"
#include "Character.h"
#include "ActorCatalog.h"
#include "BinaryAsset/ModelAssetData.h"
#include "GameInstance.h"
#include "Model.h"
#include "RuntimeAssetRoot.h"

// 대표 호출 위치 · CEquipmentPresentationService::Admit_Models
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

// 호출 위치 · CEquipmentPresentationService::Apply_Preview
// 기본 슬롯 이름, 외형 세트 ID와 파트 ID를 결합해 장비 파트의 런타임 식별값을 만든다.
static string Make_RuntimePartId(const EQUIPMENT_VISUAL_SET& set, const EQUIPMENT_PRESENTATION_PART& part)
{
	return string(To_String(set.primarySlot)) + "." + set.visualSetId + "." + part.partId;
}

// 호출 위치 · CEquipmentPresentationService::Apply_Preview
// 성공 경로에서 outSlot에 EQUIPMENT_PRESENTATION_SLOT::HEAD를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
static bool_t Try_MapPresentationSlot(const EQUIPMENT_SLOT_ID catalogSlot, EQUIPMENT_PRESENTATION_SLOT& outSlot)
{
	switch (catalogSlot)
	{
	case EQUIPMENT_SLOT_ID::HEAD:
		outSlot = EQUIPMENT_PRESENTATION_SLOT::HEAD;
		return true;
	case EQUIPMENT_SLOT_ID::SHOULDER:
		outSlot = EQUIPMENT_PRESENTATION_SLOT::SHOULDER;
		return true;
	case EQUIPMENT_SLOT_ID::UPPER:
		outSlot = EQUIPMENT_PRESENTATION_SLOT::UPPER;
		return true;
	case EQUIPMENT_SLOT_ID::LOWER:
		outSlot = EQUIPMENT_PRESENTATION_SLOT::LOWER;
		return true;
	case EQUIPMENT_SLOT_ID::HANDS:
		outSlot = EQUIPMENT_PRESENTATION_SLOT::HANDS;
		return true;
	case EQUIPMENT_SLOT_ID::WEAPON:
		outSlot = EQUIPMENT_PRESENTATION_SLOT::WEAPON;
		return true;
	default:
		return false;
	}
}

NS_BEGIN(Client)
// 장비 표현에 사용하는 D3D 장치·컨텍스트의 COM 참조를 서비스 수명 동안 보관한다.
// 생성 위치 · CCharacterOutfitApplier::CCharacterOutfitApplier(CharacterOutfitApplier.cpp), CCharacterSelectWindowView::Apply_StageAvatar(CharacterSelectWindowView.cpp), CClientReplication::Apply_AvatarPresentation(ClientReplication.cpp)에서 이 형식의 소유 객체를 생성한다.
CEquipmentPresentationService::CEquipmentPresentationService(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pDevice(std::move(pDevice)), m_pContext(std::move(pContext))
{
}

// 호출 위치 · Loader.cpp의 CLoader::Ready_For_Maharaka
// catalog.Find_Set에 id를 인자로 전달한다.
bool_t CEquipmentPresentationService::Preload_VisualSets(
	const uint32_t levelIndex,
	const CEquipmentPresentationCatalog& catalog,
	const span<const string> visualSetIds,
	string& outError)
{
	for (const auto& id : visualSetIds)
	{
		const auto* set = catalog.Find_Set(id);

		// 판단 1. set의 멤버 classId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!set || !LostArk::Shared::Is_Supported_Playable_Character_Class(set->classId))
		{
			outError = "Unknown preload equipment visual set: " + id;
			return false;
		}

		if (!Admit_Models(levelIndex, set->classId, {set}, outError))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Apply
// LostArk::Shared::Is_Supported_Playable_Character_Class(targetClass) 검사를 통과하지 못한 경우 false를 반환한다. occupiedSlotsMask에 EquipmentPresentationSlotMask(presentationSlot) 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
bool_t CEquipmentPresentationService::Apply_Preview(
	CCharacter& character,
	const CEquipmentPresentationCatalog& catalog,
	const array<string, ETOI(EQUIPMENT_SLOT_ID::END)>& selectedVisualSetIds,
	string& outError)
{
	outError.clear();

	if (nullptr == m_pDevice || nullptr == m_pContext || nullptr == character.Get_Spec() ||
		nullptr == character.Get_BodyModel())
	{
		outError = "Equipment presentation service or target is not initialized.";
		return false;
	}

	const CHARACTER_CLASS_ID targetClass = character.Get_Spec()->eCharacterClass;

	if (!LostArk::Shared::Is_Supported_Playable_Character_Class(targetClass))
	{
		outError = "Equipment preview target has an unsupported class.";
		return false;
	}

	array<bool_t, ETOI(EQUIPMENT_SLOT_ID::END)> occupiedSlots{};
	uint32_t occupiedSlotsMask = 0u;
	vector<const EQUIPMENT_VISUAL_SET*> selectedSets;
	selectedSets.reserve(selectedVisualSetIds.size());
	set<string> uniqueSetIds;

	for (size_t slotIndex = 0u; slotIndex < selectedVisualSetIds.size(); ++slotIndex)
	{
		const string& visualSetId = selectedVisualSetIds[slotIndex];

		// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (visualSetId.empty())
		{
			continue;
		}

		const EQUIPMENT_VISUAL_SET* set = catalog.Find_Set(visualSetId);

		// 판단 2. set의 멤버 classId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == set)
		{
			outError = "Selected equipment visual set is unknown: " + visualSetId;
			return false;
		}

		if (set->classId != targetClass)
		{
			outError = "Selected equipment visual set belongs to another class: " + visualSetId;
			return false;
		}

		if (set->primarySlot != static_cast<EQUIPMENT_SLOT_ID>(slotIndex))
		{
			outError = "Selected equipment visual set is assigned to the wrong slot: " + visualSetId;
			return false;
		}

		// 판단 3. uniqueSetIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!uniqueSetIds.insert(visualSetId).second)
		{
			outError = "Selected equipment visual set is duplicated: " + visualSetId;
			return false;
		}

		for (const EQUIPMENT_SLOT_ID occupied : set->occupiedSlots)
		{
			const size_t occupiedIndex = static_cast<size_t>(occupied);
			EQUIPMENT_PRESENTATION_SLOT presentationSlot = EQUIPMENT_PRESENTATION_SLOT::END;

			// 판단 4. occupiedIndex를 occupiedSlots의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (occupiedIndex >= occupiedSlots.size() || occupiedSlots[occupiedIndex] ||
				!Try_MapPresentationSlot(occupied, presentationSlot))
			{
				outError = "Selected equipment visual sets occupy the same slot: " + visualSetId;
				return false;
			}

			occupiedSlots[occupiedIndex] = true;
			occupiedSlotsMask |= EquipmentPresentationSlotMask(presentationSlot);
		}

		selectedSets.push_back(set);
	}

	for (const EQUIPMENT_VISUAL_SET* set : selectedSets)
	{
		for (const EQUIPMENT_PRESENTATION_PART& part : set->parts)
		{
			if (EQUIPMENT_ATTACHMENT_MODE::SOCKETED == part.attachmentMode &&
				!character.Get_BodyModel()->Has_Bone(part.socketBoneId.c_str()))
			{
				outError = "Equipment socket does not exist on the target rig: " + part.socketBoneId;
				return false;
			}
		}
	}

	if (!Admit_Models(character.Get_PrototypeLevelIndex(), targetClass, selectedSets, outError))
	{
		return false;
	}

	vector<CCharacter::EQUIPMENT_PREVIEW_PART_DESC> previewParts;

	// 판단 5. previewParts에 넣을 값은 selectedSets의 각 항목에서 가져온다.
	for (const EQUIPMENT_VISUAL_SET* set : selectedSets)
	{
		previewParts.reserve(previewParts.size() + set->parts.size());

		// 판단 5-1. previewParts에 넣을 값은 set->parts의 각 항목에서 가져온다.
		for (const EQUIPMENT_PRESENTATION_PART& part : set->parts)
		{
			CCharacter::EQUIPMENT_PREVIEW_PART_DESC previewPart;
			previewPart.runtimePartId = Make_RuntimePartId(*set, part);
			previewPart.modelPrototypeTag = Make_ModelPrototypeTag(part.modelAssetId);
			previewPart.isSocketed = EQUIPMENT_ATTACHMENT_MODE::SOCKETED == part.attachmentMode;
			previewPart.socketBoneId = part.socketBoneId;
			previewPart.socketYawDegrees = part.socketYawDegrees;
			previewPart.requiredStance = part.requiredStance;
			previewPart.isWeaponPart = set->primarySlot == EQUIPMENT_SLOT_ID::WEAPON;
			previewPart.hiddenMeshMask = part.hiddenMeshMask;
			previewParts.push_back(std::move(previewPart));
		}
	}

	return character.Apply_EquipmentPreview(previewParts, occupiedSlotsMask, outError);
}

// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_AvatarPresentation
// outError를 character의 Reset_EquipmentPreview에 넘겨 그 결과를 반환한다.
bool_t CEquipmentPresentationService::Reset_Preview(CCharacter& character, string& outError)
{
	return character.Reset_EquipmentPreview(outError);
}

// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
// m_AdmittedModelAssetIds에 보관한 항목을 비운다.
void CEquipmentPresentationService::On_LevelChanged()
{
	m_iPrototypeLevelIndex = ETOUI(LEVEL::END);
	m_AdmittedModelAssetIds.clear();
}

// 대표 호출 위치 · CEquipmentPresentationService::Apply_Preview
// 축별 배율로 스케일 행렬을 만든다. 계산 입력은 characterScale이다.
bool_t CEquipmentPresentationService::Admit_Models(
	const uint32_t prototypeLevelIndex,
	const CHARACTER_CLASS_ID targetClass,
	const vector<const EQUIPMENT_VISUAL_SET*>& selectedSets,
	string& outError)
{
	if (prototypeLevelIndex >= ETOUI(LEVEL::END))
	{
		outError = "Equipment preview target has an invalid prototype level.";
		return false;
	}

	if (m_iPrototypeLevelIndex != prototypeLevelIndex)
	{
		m_iPrototypeLevelIndex = prototypeLevelIndex;
		m_AdmittedModelAssetIds.clear();
	}

	map<string, EQUIPMENT_ATTACHMENT_MODE> modelsToAdmit;

	for (const EQUIPMENT_VISUAL_SET* set : selectedSets)
	{
		for (const EQUIPMENT_PRESENTATION_PART& part : set->parts)
		{
			const auto [iter, inserted] = modelsToAdmit.emplace(part.modelAssetId, part.attachmentMode);

			if (!inserted && iter->second != part.attachmentMode)
			{
				outError = "One equipment model is declared with two attachment modes: " + part.modelAssetId;
				return false;
			}
		}
	}

	vector<pair<wstring_t, unique_ptr<CPrototype>>> stagedPrototypes;
	stagedPrototypes.reserve(modelsToAdmit.size());

	for (const auto& [assetId, attachmentMode] : modelsToAdmit)
	{
		if (m_AdmittedModelAssetIds.contains(assetId))
		{
			continue;
		}

		// Loader and live presentation use the same level-owned prototype registry.
		if (CGameInstance::Get().Clone_Prototype(prototypeLevelIndex, Make_ModelPrototypeTag(assetId)))
		{
			m_AdmittedModelAssetIds.insert(assetId);
			continue;
		}

		const std::filesystem::path path = CRuntimeAssetRoot::Resolve(assetId);
		error_code fileError;

		// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
		if (path.empty() || !std::filesystem::is_regular_file(path, fileError) || fileError)
		{
			outError = "Equipment model is unavailable at preview time: " + assetId;
			return false;
		}

		const bool_t isSkinned = EQUIPMENT_ATTACHMENT_MODE::SKINNED == attachmentMode;
		const f32_t characterScale =
			LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER == targetClass ? 0.01f : 0.0001f;
		const matrix_t preTransform = isSkinned ? XMMatrixScaling(characterScale, characterScale, characterScale) *
													  XMMatrixRotationY(XMConvertToRadians(-90.f))
												: XMMatrixIdentity();
		Engine::MODEL_ASSET_LOAD_DESC description;

		// 판단 2. CModel::Create도 description를 사용하므로 먼저 Build_ModelLoadDescription의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!CActorCatalog::Build_ModelLoadDescription(assetId, description, outError))
		{
			return false;
		}

		unique_ptr<CPrototype> model =
			CModel::Create(m_pDevice, m_pContext, isSkinned ? MODEL::ANIM : MODEL::NONANIM, description, preTransform);

		if (nullptr == model)
		{
			outError = "Equipment model decode failed: " + assetId;
			return false;
		}

		stagedPrototypes.emplace_back(Make_ModelPrototypeTag(assetId), std::move(model));
	}

	if (!stagedPrototypes.empty() &&
		FAILED(CGameInstance::Get().Add_Prototypes(prototypeLevelIndex, std::move(stagedPrototypes))))
	{
		outError = "Equipment model prototype batch commit failed.";
		return false;
	}

	for (const auto& [assetId, attachmentMode] : modelsToAdmit)
	{
		(void)attachmentMode;
		m_AdmittedModelAssetIds.insert(assetId);
	}

	return true;
}

NS_END
