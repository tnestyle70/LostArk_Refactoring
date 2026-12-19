#include "PacketMessageFields.h"

NS_BEGIN(LostArk::Shared)

// 칭호, 아이템, 장비와 캐릭터 보관
// PacketMessages.h에서 선언한 순서대로 송신과 수신을 한 쌍씩 확인한다.
using namespace PacketFields;

NS_BEGIN(PacketFields)

// 호출 · Read_Message, Write_Message
bool Is_Valid_InventoryItems(const vector<INVENTORY_ITEM_SNAPSHOT>& items)
{
	// 판단 1. 송신과 수신은 같은 가방 규칙을 적용한다. 먼저 각 행의 수량과 장착 상태를 검사하고 뒤쪽 행과 충돌하는지 대조한다.
	for (size_t index = 0; index < items.size(); ++index)
	{
		const INVENTORY_ITEM_SNAPSHOT& item = items[index];
		const bool equipped = EQUIPMENT_SLOT::NONE != item.eEquippedSlot;

		// 판단 1-1. 장착한 아이템은 한 개만 나타낼 수 있다. ID·수량·슬롯·내구도가 계약을 벗어난 행이 하나라도 있으면 목록 전체를 거절한다.
		if (!Is_Valid_ItemId(item.strItemId) || 0u == item.iQuantity || item.eEquippedSlot >= EQUIPMENT_SLOT::END ||
			item.iDurabilityPercent > 100u || (equipped && 1u != item.iQuantity))
		{
			return false;
		}

		// 판단 1-2. 이미 대조한 쌍을 다시 검사하지 않도록 현재 행의 다음부터 훑는다.
		for (size_t other = index + 1; other < items.size(); ++other)
		{
			// 판단 1-2-1. 장착 슬롯 하나에 둘을 넣거나 보관함에 같은 아이템 행을 두 번 넣을 수 없다. 같은 슬롯의 행이 이 규칙을 깨면 거절한다.
			if (items[other].eEquippedSlot == item.eEquippedSlot &&
				(equipped || items[other].strItemId == item.strItemId))
			{
				return false;
			}
		}
	}

	return true;
}

// 호출 · Read_Message, Write_Message
bool Is_Valid_ShopBasket(const C2S_BUY_ITEMS& message)
{
	// 판단 1. 요청을 식별할 순번과 NPC 배치가 있어야 하고, 구매 목록이 허용 개수 안에 있어야 개별 품목을 검사한다.
	if (0u == message.iRequestSequence || message.strNpcPlacementId.empty() ||
		message.strNpcPlacementId.size() > MAX_NPC_PLACEMENT_ID_BYTES || message.Entries.empty() ||
		message.Entries.size() > MAX_SHOP_BASKET_ENTRIES)
	{
		return false;
	}

	// 판단 2. 장바구니에서 한 줄이라도 해석할 수 없으면 주문 전체를 보낼 수 없으므로 모든 품목을 확인한다.
	for (const SHOP_BASKET_ENTRY& entry : message.Entries)
	{
		// 판단 2-1. 품목에는 유효한 ID와 한 줄당 상한 이내의 양수가 필요하다. 수량 0이나 과도한 요청을 승인하지 않는다.
		if (!Is_Valid_ItemId(entry.strItemId) || 0u == entry.iQuantity || entry.iQuantity > MAX_SHOP_BASKET_QUANTITY)
		{
			return false;
		}
	}

	return true;
}

NS_END

// 호출 · CNetworkManager::Send_SetHonorTitle(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_SET_HONOR_TITLE& message)
{
	// 판단 1. 칭호 변경의 순번과 월드를 먼저 확인한다. 해제에 쓸 칭호 값까지 여기서 일괄 거절하지 않는다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U32(message.iHonorTitleId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_SET_HONOR_TITLE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_SetHonorTitle가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_SET_HONOR_TITLE& message)
{
	C2S_SET_HONOR_TITLE decoded{};
	uint16_t world = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) ||
		!reader.Read_U32(decoded.iHonorTitleId))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);

	// 판단 1. 순번과 월드를 확인한 뒤 칭호 값을 해당 월드의 변경 요청으로 넘긴다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_SetHonorTitle(GameRoom_HonorTitle.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_SET_HONOR_TITLE_RESULT& message)
{
	// 판단 1. 칭호 응답은 원래 요청과 월드가 있고 알려진 변경 결과일 때만 기록한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eResult >= HONOR_TITLE_RESULT::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U32(message.iActiveHonorTitleId);

	return true;
}

// 호출 · CNetworkManager::Handle_SetHonorTitleResult(NetworkManager_Inventory.cpp)
bool Read_Message(CPacketReader& reader, S2C_SET_HONOR_TITLE_RESULT& message)
{
	S2C_SET_HONOR_TITLE_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t result = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(result) ||
		!reader.Read_U32(decoded.iActiveHonorTitleId))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eResult = static_cast<HONOR_TITLE_RESULT>(result);

	// 판단 1. 현재 적용된 칭호와 요청 결과를 연결하기 전에 수신한 결과 코드와 월드를 확인한다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eResult >= HONOR_TITLE_RESULT::END)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_DebugGiveItem(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_DEBUG_GIVE_ITEM& message)
{
	// 판단 1. 테스트 지급에는 허용된 형식의 아이템 ID와 양의 수량가 필요하다. 비어 있는 지급을 보내지 않는다.
	if (0u == message.iRequestSequence || !Is_Valid_ItemId(message.strItemId) || 0u == message.iQuantity)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!writer.Write_String(message.strItemId, MAX_ITEM_ID_BYTES))
	{
		return false;
	}

	writer.Write_U32(message.iQuantity);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_DEBUG_GIVE_ITEM 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_DebugGiveItem가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_DEBUG_GIVE_ITEM& message)
{
	C2S_DEBUG_GIVE_ITEM decoded{};

	// 판단 1. 읽어 낸 아이템 ID와 수량을 확인해 유효한 테스트 지급 요청만 인계한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_String(decoded.strItemId, MAX_ITEM_ID_BYTES) ||
		!reader.Read_U32(decoded.iQuantity) || 0u == decoded.iRequestSequence || !Is_Valid_ItemId(decoded.strItemId) ||
		0u == decoded.iQuantity)
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 주요 호출 · Write_Message, CGameRoom::Handle_RestoreCharacter(GameRoom_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_INVENTORY_SNAPSHOT& message)
{
	// 판단 1. 가방의 크기와 행 간의 장착·중복 규칙을 먼저 검사해 일관된 목록만 스냅샷에 넣는다.
	if (message.Items.size() > MAX_INVENTORY_ITEMS || !Is_Valid_InventoryItems(message.Items))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.Items.size()));

	for (const INVENTORY_ITEM_SNAPSHOT& item : message.Items)
	{
		if (!writer.Write_String(item.strItemId, MAX_ITEM_ID_BYTES))
		{
			return false;
		}

		writer.Write_U32(item.iQuantity);
		writer.Write_U8(static_cast<uint8_t>(item.eEquippedSlot));
		writer.Write_U8(item.iDurabilityPercent);
		writer.Write_U16(item.iUpgradeLevel);
	}

	writer.Write_U32(message.iSilver);
	writer.Write_U32(message.iGold);

	return true;
}

// 호출 · Read_Message, CNetworkManager::Handle_InventorySnapshot(NetworkManager_Inventory.cpp)
bool Read_Message(CPacketReader& reader, S2C_INVENTORY_SNAPSHOT& message)
{
	S2C_INVENTORY_SNAPSHOT decoded{};
	uint16_t itemCount = 0;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(itemCount) || itemCount > MAX_INVENTORY_ITEMS)
	{
		return false;
	}

	decoded.Items.reserve(itemCount);

	for (uint16_t index = 0; index < itemCount; ++index)
	{
		INVENTORY_ITEM_SNAPSHOT item{};
		uint8_t equippedSlot = 0u;

		if (!reader.Read_String(item.strItemId, MAX_ITEM_ID_BYTES) || !reader.Read_U32(item.iQuantity) ||
			!reader.Read_U8(equippedSlot) || !reader.Read_U8(item.iDurabilityPercent) ||
			!reader.Read_U16(item.iUpgradeLevel))
		{
			return false;
		}

		item.eEquippedSlot = static_cast<EQUIPMENT_SLOT>(equippedSlot);
		decoded.Items.push_back(move(item));
	}

	if (!reader.Read_U32(decoded.iSilver) || !reader.Read_U32(decoded.iGold))
	{
		return false;
	}

	// 판단 1. 모든 아이템 행을 받은 뒤 슬롯이 충돌하거나 중복 집계되는 품목이 없는지 확인한다.
	if (!Is_Valid_InventoryItems(decoded.Items))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_UseItem(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_USE_ITEM& message)
{
	// 판단 1. 아이템 사용은 지정한 물건과 목표 위치를 해석할 수 있어야 한다. 잘못된 ID나 유한하지 않은 위치는 제외한다.
	if (0u == message.iRequestSequence || !Is_Valid_ItemId(message.strItemId) || !isfinite(message.fTargetX) ||
		!isfinite(message.fTargetZ) || abs(message.fTargetX) > 100000.f || abs(message.fTargetZ) > 100000.f ||
		(!message.hasGroundTarget && (message.fTargetX != 0.f || message.fTargetZ != 0.f)) ||
		(message.hasGroundTarget && message.iTargetPlayerNetEntityId != INVALID_NET_ENTITY_ID))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!writer.Write_String(message.strItemId, MAX_ITEM_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(message.hasGroundTarget ? 1u : 0u);
	writer.Write_F32(message.fTargetX);
	writer.Write_F32(message.fTargetZ);
	writer.Write_U32(message.iTargetPlayerNetEntityId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_USE_ITEM 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_UseItem가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_USE_ITEM& message)
{
	C2S_USE_ITEM decoded{};
	uint8_t hasTarget = 0u;

	// 판단 1. 요청 순번·아이템·목표 수치를 함께 검사해 재고 사용과 월드 대상 지정에 넘길 값을 확정한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_String(decoded.strItemId, MAX_ITEM_ID_BYTES) ||
		!reader.Read_U8(hasTarget) || hasTarget > 1u || !reader.Read_F32(decoded.fTargetX) ||
		!reader.Read_F32(decoded.fTargetZ) || !reader.Read_U32(decoded.iTargetPlayerNetEntityId) ||
		!isfinite(decoded.fTargetX) || !isfinite(decoded.fTargetZ) || abs(decoded.fTargetX) > 100000.f ||
		abs(decoded.fTargetZ) > 100000.f || (!hasTarget && (decoded.fTargetX != 0.f || decoded.fTargetZ != 0.f)) ||
		(hasTarget && decoded.iTargetPlayerNetEntityId != INVALID_NET_ENTITY_ID) || 0u == decoded.iRequestSequence ||
		!Is_Valid_ItemId(decoded.strItemId))
	{
		return false;
	}

	decoded.hasGroundTarget = hasTarget != 0u;
	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_SetEquipment(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_SET_EQUIPMENT& message)
{
	// 판단 1. 장착과 해제는 같은 슬롯 명령을 쓰지만 필요한 아이템 ID가 다르므로 동작과 ID 조합을 확인한다.
	if (0u == message.iRequestSequence || EQUIPMENT_SLOT::NONE == message.eSlot ||
		message.eSlot >= EQUIPMENT_SLOT::END ||
		(message.bEquip ? !Is_Valid_ItemId(message.strItemId) : !message.strItemId.empty()))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eSlot));
	writer.Write_U8(message.bEquip ? 1u : 0u);

	return writer.Write_String(message.strItemId, MAX_ITEM_ID_BYTES);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_SET_EQUIPMENT 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_SetEquipment가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_SET_EQUIPMENT& message)
{
	C2S_SET_EQUIPMENT decoded{};
	uint8_t slot = 0u;
	uint8_t equip = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U8(slot) || !reader.Read_U8(equip) ||
		!reader.Read_String(decoded.strItemId, MAX_ITEM_ID_BYTES) || equip > 1u)
	{
		return false;
	}

	decoded.eSlot = static_cast<EQUIPMENT_SLOT>(slot);
	decoded.bEquip = 1u == equip;

	// 판단 1. 슬롯과 장착 플래그에 맞는 ID인지 확인해 해제를 잘못된 장착으로 처리하지 않게 한다.
	if (0u == decoded.iRequestSequence || EQUIPMENT_SLOT::NONE == decoded.eSlot ||
		decoded.eSlot >= EQUIPMENT_SLOT::END ||
		(decoded.bEquip ? !Is_Valid_ItemId(decoded.strItemId) : !decoded.strItemId.empty()))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_RepairEquipment(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_REPAIR_EQUIPMENT& message)
{
	// 판단 1. 장비 수리 요청은 독립된 순번으로 구분한다. 0이면 수리 명령을 쓰지 않는다.
	if (0u == message.iRequestSequence)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(message.bAllSlots ? 1u : 0u);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_REPAIR_EQUIPMENT 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_RepairEquipment가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_REPAIR_EQUIPMENT& message)
{
	C2S_REPAIR_EQUIPMENT decoded{};
	uint8_t allSlots = 0u;

	// 판단 1. 수리할 요청을 식별하는 순번과 전체 슬롯 수리 플래그를 함께 확인한 뒤 방으로 전달한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U8(allSlots) || 0u == decoded.iRequestSequence ||
		allSlots > 1u)
	{
		return false;
	}

	decoded.bAllSlots = 1u == allSlots;
	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_BuyItems(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_BUY_ITEMS& message)
{
	// 판단 1. NPC 배치와 구매 행을 한 장바구니로 검사해 일부만 유효한 주문을 보내지 않는다.
	if (!Is_Valid_ShopBasket(message))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!writer.Write_String(message.strNpcPlacementId, MAX_NPC_PLACEMENT_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.Entries.size()));

	for (const SHOP_BASKET_ENTRY& entry : message.Entries)
	{
		if (!writer.Write_String(entry.strItemId, MAX_ITEM_ID_BYTES))
		{
			return false;
		}

		writer.Write_U32(entry.iQuantity);
	}

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_BUY_ITEMS 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_BuyItems가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_BUY_ITEMS& message)
{
	C2S_BUY_ITEMS decoded{};
	uint8_t count = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) ||
		!reader.Read_String(decoded.strNpcPlacementId, MAX_NPC_PLACEMENT_ID_BYTES) || !reader.Read_U8(count) ||
		0u == count || count > MAX_SHOP_BASKET_ENTRIES)
	{
		return false;
	}

	decoded.Entries.resize(count);

	for (SHOP_BASKET_ENTRY& entry : decoded.Entries)
	{
		if (!reader.Read_String(entry.strItemId, MAX_ITEM_ID_BYTES) || !reader.Read_U32(entry.iQuantity))
		{
			return false;
		}
	}

	// 판단 1. 구매 행을 전부 읽은 장바구니가 동일한 유효성 검사를 통과해야 주문을 넘긴다.
	if (!Is_Valid_ShopBasket(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_RestoreCharacter(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_RESTORE_CHARACTER& message)
{
	// 판단 1. 캐릭터 복원은 보유 아이템과 화폐까지 받으므로 가방 상한과 각 보관 값의 범위를 검사한다.
	if (0u == message.iRequestSequence || message.Items.size() > MAX_INVENTORY_ITEMS ||
		!Is_Valid_InventoryItems(message.Items) || message.iSilver > MAX_RESTORE_PURSE_AMOUNT ||
		message.iGold > MAX_RESTORE_PURSE_AMOUNT)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.Items.size()));

	for (const INVENTORY_ITEM_SNAPSHOT& item : message.Items)
	{
		if (!writer.Write_String(item.strItemId, MAX_ITEM_ID_BYTES))
		{
			return false;
		}

		writer.Write_U32(item.iQuantity);
		writer.Write_U8(static_cast<uint8_t>(item.eEquippedSlot));
		writer.Write_U8(item.iDurabilityPercent);
		writer.Write_U16(item.iUpgradeLevel);
	}

	writer.Write_U32(message.iSilver);
	writer.Write_U32(message.iGold);
	writer.Write_U32(message.iHonorTitleId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_RESTORE_CHARACTER 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_RestoreCharacter가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_RESTORE_CHARACTER& message)
{
	C2S_RESTORE_CHARACTER decoded{};
	uint16_t itemCount = 0;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(itemCount) || 0u == decoded.iRequestSequence ||
		itemCount > MAX_INVENTORY_ITEMS)
	{
		return false;
	}

	decoded.Items.reserve(itemCount);

	for (uint16_t index = 0; index < itemCount; ++index)
	{
		INVENTORY_ITEM_SNAPSHOT item{};
		uint8_t equippedSlot = 0u;

		if (!reader.Read_String(item.strItemId, MAX_ITEM_ID_BYTES) || !reader.Read_U32(item.iQuantity) ||
			!reader.Read_U8(equippedSlot) || !reader.Read_U8(item.iDurabilityPercent) ||
			!reader.Read_U16(item.iUpgradeLevel))
		{
			return false;
		}

		item.eEquippedSlot = static_cast<EQUIPMENT_SLOT>(equippedSlot);
		decoded.Items.push_back(move(item));
	}

	if (!reader.Read_U32(decoded.iSilver) || !reader.Read_U32(decoded.iGold) || !reader.Read_U32(decoded.iHonorTitleId))
	{
		return false;
	}

	// 판단 1. 복원 자료가 장비·재화 규칙까지 통과한 뒤에만 원래 캐릭터 복원 요청을 인계한다.
	if (!Is_Valid_InventoryItems(decoded.Items) || decoded.iSilver > MAX_RESTORE_PURSE_AMOUNT ||
		decoded.iGold > MAX_RESTORE_PURSE_AMOUNT)
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Handle_RestoreCharacter(GameRoom_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_RESTORE_CHARACTER_RESULT& message)
{
	// 판단 1. 복원 응답은 순번으로 원래 요청을 찾는다. 해석할 수 없는 복원 결과 값은 보내지 않는다.
	if (!message.iRequestSequence || message.eResult >= CHARACTER_RESTORE_RESULT::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U32(message.iHonorTitleId);

	return true;
}

// 호출 · CNetworkManager::Handle_RestoreCharacterResult(NetworkManager_Inventory.cpp)
bool Read_Message(CPacketReader& reader, S2C_RESTORE_CHARACTER_RESULT& message)
{
	S2C_RESTORE_CHARACTER_RESULT decoded{};
	uint8_t result = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U8(result) ||
		!reader.Read_U32(decoded.iHonorTitleId))
	{
		return false;
	}

	decoded.eResult = static_cast<CHARACTER_RESTORE_RESULT>(result);

	// 판단 1. 응답의 복원 결과가 enum 범위 안에 있어야 해당 요청의 성공·거절을 구별할 수 있다.
	if (!decoded.iRequestSequence || decoded.eResult >= CHARACTER_RESTORE_RESULT::END)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_UpgradeEquipment(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_UPGRADE_EQUIPMENT& message)
{
	// 판단 1. 강화 명령에는 대상 아이템과 슬롯을 명시해 다른 장비를 강화하는 모호한 요청을 배제한다.
	if (!message.iRequestSequence || !Is_Valid_ItemId(message.strItemId) || message.eSlot >= EQUIPMENT_SLOT::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!writer.Write_String(message.strItemId, MAX_ITEM_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eSlot));
	writer.Write_U16(message.iExpectedUpgradeLevel);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_UPGRADE_EQUIPMENT 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_UpgradeEquipment가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_UPGRADE_EQUIPMENT& message)
{
	C2S_UPGRADE_EQUIPMENT decoded;
	uint8_t slot = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_String(decoded.strItemId, MAX_ITEM_ID_BYTES) ||
		!reader.Read_U8(slot) || !reader.Read_U16(decoded.iExpectedUpgradeLevel))
	{
		return false;
	}

	decoded.eSlot = static_cast<EQUIPMENT_SLOT>(slot);

	// 판단 1. 해석한 슬롯과 아이템 ID가 유효한 조합일 때 강화 요청을 전달한다.
	if (!decoded.iRequestSequence || !Is_Valid_ItemId(decoded.strItemId) || decoded.eSlot >= EQUIPMENT_SLOT::END)
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Handle_UpgradeEquipment(GameRoom_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_UPGRADE_EQUIPMENT_RESULT& message)
{
	// 판단 1. 강화 결과는 적용된 월드와 원래 요청 순번에 대응해야 한다.
	if (!message.iRequestSequence || message.eResult >= EQUIPMENT_UPGRADE_RESULT::END ||
		!Is_Known_World_Id(message.eWorldId))
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U16(message.iUpgradeLevel);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));

	return true;
}

// 호출 · CNetworkManager::Handle_UpgradeEquipmentResult(NetworkManager_Inventory.cpp)
bool Read_Message(CPacketReader& reader, S2C_UPGRADE_EQUIPMENT_RESULT& message)
{
	S2C_UPGRADE_EQUIPMENT_RESULT decoded;
	uint8_t result = 0u;
	uint16_t world = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U8(result) ||
		!reader.Read_U16(decoded.iUpgradeLevel) || !reader.Read_U16(world))
	{
		return false;
	}

	decoded.eResult = static_cast<EQUIPMENT_UPGRADE_RESULT>(result);
	decoded.eWorldId = static_cast<WORLD_ID>(world);

	// 판단 1. 월드와 강화 결과 코드를 확인한 뒤 원래 장비 요청의 응답으로 공개한다.
	if (!decoded.iRequestSequence || decoded.eResult >= EQUIPMENT_UPGRADE_RESULT::END ||
		!Is_Known_World_Id(decoded.eWorldId))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_CaptureCharacter(NetworkManager_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_CAPTURE_CHARACTER& message)
{
	// 판단 1. 캐릭터 상태 캡처는 요청 순번으로 결과를 되찾으므로 0번을 쓰지 않는다.
	if (!message.iRequestSequence)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_CAPTURE_CHARACTER 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_CaptureCharacter가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_CAPTURE_CHARACTER& message)
{
	C2S_CAPTURE_CHARACTER decoded;

	// 판단 1. 캡처 요청은 다른 필드로 식별할 수 없으므로 순번을 읽지 못하면 거절한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !decoded.iRequestSequence)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_CaptureCharacter(GameRoom_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_CAPTURE_CHARACTER_RESULT& message)
{
	// 판단 1. 캐릭터 캡처의 성공·거절에 맞는 저장 자료와 월드가 전달되는지 확인한다.
	if (!message.iRequestSequence || message.eResult >= CHARACTER_CAPTURE_RESULT::END ||
		!Is_Known_World_Id(message.eWorldId) ||
		(message.eResult == CHARACTER_CAPTURE_RESULT::CAPTURED &&
		 (!message.iPlayerId || !message.iNetEntityId ||
		  !Is_Supported_Playable_Character_Class(message.eCharacterClass))))
	{
		return false;
	}

	const S2C_INVENTORY_SNAPSHOT inventory{message.iRequestSequence, message.Items, message.iSilver, message.iGold};

	if (!Write_Message(writer, inventory))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eResult));
	writer.Write_U32(message.iHonorTitleId);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U32(message.iPlayerId);
	writer.Write_U32(message.iNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(message.eCharacterClass));

	return true;
}

// 호출 · CNetworkManager::Handle_CaptureCharacterResult(NetworkManager_Inventory.cpp)
bool Read_Message(CPacketReader& reader, S2C_CAPTURE_CHARACTER_RESULT& message)
{
	S2C_CAPTURE_CHARACTER_RESULT decoded;
	S2C_INVENTORY_SNAPSHOT inventory;
	uint8_t result = 0u, characterClass = 0u;
	uint16_t world = 0u;

	if (!Read_Message(reader, inventory) || !reader.Read_U8(result) || !reader.Read_U32(decoded.iHonorTitleId) ||
		!reader.Read_U16(world) || !reader.Read_U32(decoded.iPlayerId) || !reader.Read_U32(decoded.iNetEntityId) ||
		!reader.Read_U8(characterClass))
	{
		return false;
	}

	decoded.iRequestSequence = inventory.iRequestSequence;
	decoded.Items = move(inventory.Items);
	decoded.iSilver = inventory.iSilver;
	decoded.iGold = inventory.iGold;
	decoded.eResult = static_cast<CHARACTER_CAPTURE_RESULT>(result);
	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eCharacterClass = static_cast<CHARACTER_CLASS_ID>(characterClass);

	// 판단 1. 받은 캡처 결과와 선택적인 캐릭터 자료의 조합을 확인한 뒤 완성된 응답을 넘긴다.
	if (!decoded.iRequestSequence || decoded.eResult >= CHARACTER_CAPTURE_RESULT::END ||
		!Is_Known_World_Id(decoded.eWorldId) ||
		(decoded.eResult == CHARACTER_CAPTURE_RESULT::CAPTURED &&
		 (!decoded.iPlayerId || !decoded.iNetEntityId ||
		  !Is_Supported_Playable_Character_Class(decoded.eCharacterClass))))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

NS_END
