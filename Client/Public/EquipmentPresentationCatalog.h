#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

enum class EQUIPMENT_SLOT_ID
{
	HEAD,
	SHOULDER,
	UPPER,
	LOWER,
	HANDS,
	WEAPON,
	END
};

enum class EQUIPMENT_ATTACHMENT_MODE
{
	SKINNED,
	SOCKETED,
	END
};

// EQUIPMENT_VISUAL_SET가 parts의 원소로 보관한다. 한 원소에는 partId, partRole 값이 함께 들어간다.
struct EQUIPMENT_PRESENTATION_PART final
{
	string partId;
	string partRole;
	EQUIPMENT_ATTACHMENT_MODE attachmentMode = EQUIPMENT_ATTACHMENT_MODE::END;
	string modelAssetId;
	string socketBoneId;
	f32_t socketYawDegrees = 0.f;
	LostArk::Shared::PLAYER_STANCE_ID requiredStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;
	uint32_t hiddenMeshMask = 0u;
};

// CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Wear_Set에서 지역 선언에 쓰는 형식이다.
struct EQUIPMENT_VISUAL_SET final
{
	string visualSetId;
	CHARACTER_CLASS_ID classId = LostArk::Shared::CHARACTER_CLASS_ID::END;
	string categoryId;
	string catalogStatus;
	EQUIPMENT_SLOT_ID primarySlot = EQUIPMENT_SLOT_ID::END;
	vector<EQUIPMENT_SLOT_ID> occupiedSlots;
	vector<EQUIPMENT_PRESENTATION_PART> parts;
};

class CEquipmentPresentationCatalog final
{
public:
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_Maharaka
	bool_t Load(string& outError);

	// 소유 객체의 m_Sets에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<EQUIPMENT_VISUAL_SET>& Get_Sets() const
	{
		return m_Sets;
	}

	// 대표 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Apply
	const EQUIPMENT_VISUAL_SET* Find_Set(string_view visualSetId) const;
	vector<const EQUIPMENT_VISUAL_SET*> Find_ByClassAndPrimarySlot(
		CHARACTER_CLASS_ID classId, EQUIPMENT_SLOT_ID slot) const;

private:
	vector<EQUIPMENT_VISUAL_SET> m_Sets;
};

const char_t* To_String(EQUIPMENT_SLOT_ID slot);

NS_END
