#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

namespace ranges = std::ranges;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Handle_DebugGiveItem, CGameRoom::Grant_ValtanRaidClearRewards(GameRoom_WorldEntitySimulation.cpp)
bool CGameRoom::Grant_Item(SERVER_PLAYER& player, const string& itemId, const uint32_t quantity)
{
	const SERVER_ITEM_DEFINITION* itemDefinition = m_ItemCatalog.Find_Item(itemId);

	// 알 수 없는 아이템 ID는 거부한다. 인벤토리 응답은
	// 전체 교체 방식이어서 잘못된 항목을 조용히 버리거나 바꾸면
	// 호출자가 그 결과를 구별할 수 없다.
	// 판단 1. 카탈로그에서 실제 아이템을 찾았을 때만 수량을 늘리거나 가방에 행을 추가한다. 모르는 ID를 나중에 복구할 수 없는 인벤토리로 남기지 않는다.
	if (nullptr == itemDefinition)
	{
		return false;
	}

	/* 가방 항목에만 수량을 합치고 같은 아이템을 장착 중인 슬롯은 유지한다. */
	auto existing = player.Inventory.begin();

	for (; existing != player.Inventory.end(); ++existing)
	{
		const INVENTORY_ITEM_SNAPSHOT& item = *existing;

		if (item.strItemId == itemId && EQUIPMENT_SLOT::NONE == item.eEquippedSlot)
		{
			break;
		}
	}

	// 판단 2. 갖고 있지 않은 아이템만 새 인벤토리 칸이 필요하다. 전체 칸 제한을 확인한 뒤 추가하고 기존 묶음은 그 수량 경로에서 처리한다.
	if (existing == player.Inventory.end())
	{
		if (player.Inventory.size() >= MAX_INVENTORY_ITEMS)
		{
			return false;
		}

		INVENTORY_ITEM_SNAPSHOT item{};
		item.strItemId = itemId;
		item.iQuantity = (std::min)(quantity, itemDefinition->iMaxStack);

		if (Is_Upgradeable_Equipment(itemId, itemDefinition->strEquipSlot))
		{
			item.iUpgradeLevel = INITIAL_EQUIPMENT_UPGRADE_LEVEL;
		}

		player.Inventory.push_back(std::move(item));
	}
	else
	{
		const uint64_t stacked = static_cast<uint64_t>(existing->iQuantity) + static_cast<uint64_t>(quantity);
		existing->iQuantity =
			static_cast<uint32_t>((std::min)(stacked, static_cast<uint64_t>(itemDefinition->iMaxStack)));
	}

	player.bRestoreAvailable = false;

	return true;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_GIVE_ITEM를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp)
void CGameRoom::Handle_DebugGiveItem(const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_GIVE_ITEM& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (nullptr == session || sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	SERVER_PLAYER& player = playerIter->second;

	// 판단 1. 지급 수량이나 대상이 유효해서 인벤토리가 변경된 뒤에만 새 장부를 회신할 수 있다. 추가 실패를 지급 성공으로 처리하지 않는다.
	if (!Grant_Item(player, request.strItemId, request.iQuantity))
	{
		return;
	}

	if (!Send_InventorySnapshot(session, request.iRequestSequence, player))
	{
		session->Request_Close();
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_USE_ITEM를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp)
void CGameRoom::Handle_UseItem(const SESSION_ID sessionId, const LostArk::Shared::C2S_USE_ITEM& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (nullptr == session || sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	SERVER_PLAYER& player = playerIter->second;

	// 판단 1. 이미 처리한 소비 요청이 다시 도착하면 물품 수량과 회복 효과를 또 적용하지 않는다. 순번으로 재시도와 새 사용을 구분한다.
	if (!Is_NewerSequence(request.iRequestSequence, player.iLastItemUseSequence))
	{
		return;
	}

	player.iLastItemUseSequence = request.iRequestSequence;

	const SERVER_ITEM_DEFINITION* itemDefinition = m_ItemCatalog.Find_Item(request.strItemId);

	if (!itemDefinition || !player.iCurrentHp ||
		(!itemDefinition->iHealPercent && itemDefinition->BattleUse.eKind == BATTLE_ITEM_KIND::NONE))
	{
		return;
	}

	auto existing = player.Inventory.begin();

	for (; existing != player.Inventory.end(); ++existing)
	{
		const INVENTORY_ITEM_SNAPSHOT& item = *existing;

		if (item.strItemId == request.strItemId && EQUIPMENT_SLOT::NONE == item.eEquippedSlot)
		{
			break;
		}
	}

	// 판단 2. 가방에 같은 물품이 있고 수량이 남아 있어야 실제 사용으로 넘어간다. 장착 중인 장비나 수량 0인 행은 소모 대상으로 쓰지 않는다.
	if (existing == player.Inventory.end() || !existing->iQuantity)
	{
		return;
	}

	const auto& use = itemDefinition->BattleUse;

	if (use.eKind != BATTLE_ITEM_KIND::NONE)
	{
		const auto tick = m_iServerTick == (numeric_limits<uint32_t>::max)() ? 1u : m_iServerTick + 1u;
		const auto cooldown = player.ItemCooldownEndTicks.find(request.strItemId);
		const bool isThrown = use.eKind == BATTLE_ITEM_KIND::DESTRUCTION || use.eKind == BATTLE_ITEM_KIND::WHIRLWIND;
		const bool isAllyTarget = use.eKind == BATTLE_ITEM_KIND::CLEANSE;

		// 판단 3. 레이드 입력 차단·시간 정지·미니게임 등 현재 상태에서 전투 아이템 사용이 가능한지 확인한 뒤 효과를 발생시킨다.
		if (m_KoukuRaid.Is_InputBlocked() || player.Has_TimeStop(tick) || player.iMarioStage || player.bPatternBound ||
			player.TriggerMove.isActive || player.iVehicleId != INVALID_VEHICLE_ID ||
			player.eMadnessForm != PLAYER_MADNESS_FORM::NORMAL || player.eKoukuHudMode != KOUKU_HUD_MODE::NONE ||
			player.eAction != PLAYER_ACTION_STATE::NONE || player.fKnockbackRemainingSeconds > 0.f ||
			(cooldown != player.ItemCooldownEndTicks.end() && !Has_ReachedServerTick(tick, cooldown->second)) ||
			request.hasGroundTarget != isThrown ||
			(request.iTargetPlayerNetEntityId != INVALID_NET_ENTITY_ID) != isAllyTarget ||
			!std::isfinite(request.fTargetX) || !std::isfinite(request.fTargetZ) ||
			(!request.hasGroundTarget && (request.fTargetX != 0.f || request.fTargetZ != 0.f)))
		{
			return;
		}

		SERVER_NAV_POINT target{player.fPositionX, player.fPositionY, player.fPositionZ};

		// 판단 4. 지면을 지정한 소모품은 플레이어 위치와 요청 XZ 거리로 도달 범위를 확인한다. 상대가 보낸 좌표를 검증 없이 실제 명중점으로 삼지 않는다.
		if (request.hasGroundTarget)
		{
			const float dx = request.fTargetX - player.fPositionX, dz = request.fTargetZ - player.fPositionZ;
			const float range = static_cast<float>(use.iRangeCm) * .01f;

			if (dx * dx + dz * dz > range * range + .001f)
			{
				return;
			}

			target.x = request.fTargetX;
			target.z = request.fTargetZ;
		}

		// 판단 5. 파괴·회오리 폭탄은 목표가 실제 투영되는 지면인지, 플레이어가 던질 수 있는 높이인지 확인한다. 같은 XZ의 다른 층에 판정을 만들지 않는다.
		if (use.eKind == BATTLE_ITEM_KIND::DESTRUCTION || use.eKind == BATTLE_ITEM_KIND::WHIRLWIND)
		{
			if (!m_ServerNavigation.Sample_SurfacePosition(target.x, target.z, target) ||
				std::abs(target.y - player.fPositionY) > 3.f)
			{
				return;
			}

			auto transaction = m_CombatObjectRuntime.Begin_Transaction();
			string status;

			if (!m_CombatObjectRuntime.Stage_BattleItemProjectile(
					transaction,
					player,
					use,
					target.x,
					target.y,
					target.z,
					m_GameplayCatalog,
					tick,
					status) ||
				!m_CombatObjectRuntime.Commit(std::move(transaction)))
			{
				return;
			}

			if (!Broadcast_CombatObjectLifecycle())
			{
				Mark_RuntimeFailure("battle.item.projectile-spawn");
			}
		}
		else
		{
			SERVER_PLAYER* recipient = &player;

			// 판단 5-1. 정화 아이템은 같은 파티에서 적용할 플레이어를 따로 찾는다. 가까운 다른 파티 사람에게 효과가 넘어가지 않도록 소속을 먼저 확인한다.
			if (use.eKind == BATTLE_ITEM_KIND::CLEANSE)
			{
				recipient = nullptr;

				const auto sourceParty = m_PartyIdByPlayerId.find(player.iPlayerId);

				if (sourceParty == m_PartyIdByPlayerId.end() || !sourceParty->second)
				{
					return;
				}

				for (auto& [id, candidate] : m_Players)
				{
					if (candidate.iNetEntityId != request.iTargetPlayerNetEntityId)
					{
						continue;
					}

					const auto targetParty = m_PartyIdByPlayerId.find(id);
					const float dx = candidate.fPositionX - player.fPositionX;
					const float dz = candidate.fPositionZ - player.fPositionZ;
					const float range = static_cast<float>(use.iRangeCm) * .01f;

					if (id == player.iPlayerId || !candidate.Is_Human() || !candidate.iCurrentHp ||
						targetParty == m_PartyIdByPlayerId.end() || targetParty->second != sourceParty->second ||
						candidate.iMarioStage || candidate.bPatternBound || candidate.TriggerMove.isActive ||
						candidate.eKoukuHudMode != KOUKU_HUD_MODE::NONE ||
						candidate.eAttachmentSlot != PLAYER_ATTACHMENT_SLOT::NONE ||
						candidate.eAction == PLAYER_ACTION_STATE::DEAD ||
						candidate.eAction == PLAYER_ACTION_STATE::FALLING ||
						std::abs(candidate.fPositionY - player.fPositionY) > 3.f ||
						dx * dx + dz * dz > range * range + .001f)
					{
						return;
					}

					recipient = &candidate;
					break;
				}

				if (!recipient)
				{
					return;
				}
			}

			S2C_WORLD_SEQUENCE_PLAY presentation;
			presentation.strSequenceInstanceId =
				"world.item.use." + request.strItemId + "." + std::to_string(player.iNetEntityId) + "." +
				std::to_string(request.iRequestSequence) + "." + std::to_string(recipient->iNetEntityId);
			presentation.iStartTick = presentation.iServerTick = tick;
			presentation.iDurationMs = use.iDurationMs;
			presentation.fPositionOffsetX = recipient->fPositionX;
			presentation.fPositionOffsetY = recipient->fPositionY;
			presentation.fPositionOffsetZ = recipient->fPositionZ;
			CPacketWriter writer;

			if (!Write_Message(writer, presentation))
			{
				return;
			}

			const auto endTick = tick + (use.iDurationMs * SERVER_TICK_HZ + 999u) / 1000u;

			if (use.eKind == BATTLE_ITEM_KIND::CLEANSE)
			{
				recipient->iHolyCharmProtectionEndTick = endTick;

				if (recipient->eAction == PLAYER_ACTION_STATE::FEAR)
				{
					recipient->iFearEndTick = tick;
					(void)CKoukuSaydonLogicRuntime::Update_PlayerFear(*recipient, tick);
				}
			}
			else
			{
				player.iTimeStopEndTick = endTick;
				player.hasMoveGoal = false;
				player.MovePath.clear();
				player.iMovePathIndex = 0u;
				player.PendingCommand.Clear();
				player.hasBufferedComboInput = false;
			}

			for (const auto& [id, observer] : m_Players)
			{
				(void)id;

				if (auto connection = Find_Session(observer.iSessionId);
					connection && !connection->Send_Frame(PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY, writer.Get_Buffer()))
				{
					connection->Request_Close();
				}
			}
		}

		player.ItemCooldownEndTicks[request.strItemId] = tick + (use.iCooldownMs * SERVER_TICK_HZ + 999u) / 1000u;
	}
	else if (request.hasGroundTarget || request.iTargetPlayerNetEntityId != INVALID_NET_ENTITY_ID)
	{
		return;
	}

	const uint64_t healAmount =
		(static_cast<uint64_t>(player.iMaximumHp) * static_cast<uint64_t>(itemDefinition->iHealPercent)) / 100u;
	const uint32_t healedFromHp = player.iCurrentHp;
	player.iCurrentHp = static_cast<uint32_t>(
		(std::min)(static_cast<uint64_t>(player.iMaximumHp), static_cast<uint64_t>(player.iCurrentHp) + healAmount));

	/* 물약을 마신 캐릭터 위에 실제 회복량을 COLOR_HEAL로 띄운다.
	HP가 거의 찼다면 물약의 명목 회복량보다 적은 수치가 표시된다. */
	const uint32_t healedAmount = player.iCurrentHp - healedFromHp;

	// 판단 6. 실제로 회복된 양이 있고 이번 틱의 사건 목록에 자리가 있을 때 회복 사건을 추가한다. 최대 체력에서 사용했다는 이유만으로 회복 숫자를 보내지 않는다.
	if (0u != healedAmount && m_PendingCommandDamageEvents.size() < MAX_DAMAGE_EVENTS)
	{
		DAMAGE_EVENT healEvent{};
		healEvent.iTargetNetEntityId = player.iNetEntityId;
		healEvent.iAmount = healedAmount;
		healEvent.fPositionX = player.fPositionX;
		healEvent.fPositionY = player.fPositionY;
		healEvent.fPositionZ = player.fPositionZ;
		healEvent.isOutgoing = true;
		healEvent.iSourcePlayerId = playerIter->first;
		healEvent.eHitFlag = DAMAGE_HIT_FLAG::HEAL;
		m_PendingCommandDamageEvents.push_back(healEvent);
	}

	--existing->iQuantity;

	if (0u == existing->iQuantity)
	{
		player.Inventory.erase(existing);
	}

	player.bRestoreAvailable = false;

	if (!Send_InventorySnapshot(session, request.iRequestSequence, player))
	{
		session->Request_Close();
	}
}

NS_END

/* ItemCatalog.json의 characterClass 값이며 해당 직업용 아이템이 없으면 빈 문자열을 사용한다. */
// 호출 · CGameRoom::Apply_BuyItems, Is_UsableByClass
static const char* Item_ClassName(const LostArk::Shared::CHARACTER_CLASS_ID eClass)
{
	using LostArk::Shared::CHARACTER_CLASS_ID;

	switch (eClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "LanceMaster";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "Gunslinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "DimensionMaster";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "GuardianKnight";
	default:
		return "";
	}
}

// 주요 호출 · CGameRoom::Apply_SetEquipment, CGameRoom::Handle_UpgradeEquipment
static bool Is_UsableByClass(
	const LostArk::Server::SERVER_ITEM_DEFINITION& item, const LostArk::Shared::CHARACTER_CLASS_ID eClass)
{
	return item.strCharacterClass.empty() || item.strCharacterClass == Item_ClassName(eClass);
}

/* 가방에 같은 아이템 항목이 이미 있으면 장착품을 되돌릴 수 없다.
   가방에는 아이템별로 항목 하나만 허용한다. */
// 호출 · CGameRoom::Apply_SetEquipment, CGameRoom::Unequip_OtherClassItems
static bool Has_BagEntry(const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& inventory, const string& itemId)
{
	for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& item : inventory)
	{
		if (item.strItemId == itemId && LostArk::Shared::EQUIPMENT_SLOT::NONE == item.eEquippedSlot)
		{
			return true;
		}
	}

	return false;
}

NS_BEGIN(LostArk::Server)

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_SET_EQUIPMENT를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp)
void CGameRoom::Handle_SetEquipment(const SESSION_ID sessionId, const LostArk::Shared::C2S_SET_EQUIPMENT& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (nullptr == session || sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	/* 이동을 거부한 경우에도 응답해 창에서 먼저 반영했던 표시를 정리한다. */
	// 판단 1. 장착 적용 여부에 따라 서버의 장비 상태를 확정하고 현재 인벤토리 스냅숏을 요청자와 맞춘다. 클라이언트가 요청만으로 장착을 단정하지 않게 한다.
	if (Apply_SetEquipment(playerIter->second, request))
	{
		playerIter->second.bRestoreAvailable = false;
	}

	if (!Send_InventorySnapshot(session, request.iRequestSequence, playerIter->second))
	{
		session->Request_Close();
	}
}

// 호출 · CGameRoom::Handle_SetEquipment
bool CGameRoom::Apply_SetEquipment(SERVER_PLAYER& player, const LostArk::Shared::C2S_SET_EQUIPMENT& request) const
{
	vector<INVENTORY_ITEM_SNAPSHOT>& inventory = player.Inventory;
	auto occupant = inventory.begin();

	for (; occupant != inventory.end(); ++occupant)
	{
		const INVENTORY_ITEM_SNAPSHOT& item = *occupant;

		if (item.eEquippedSlot == request.eSlot)
		{
			break;
		}
	}

	if (!request.bEquip)
	{
		// 판단 1. 장착 해제로 가방에 돌아갈 행이 이미 있으면 품목을 중복 생성할 수 있다. 해제할 대상과 기존 가방 행을 함께 확인한다.
		if (occupant == inventory.end() || Has_BagEntry(inventory, occupant->strItemId))
		{
			return false;
		}

		occupant->eEquippedSlot = EQUIPMENT_SLOT::NONE;
		return true;
	}

	const SERVER_ITEM_DEFINITION* definition = m_ItemCatalog.Find_Item(request.strItemId);
	const char* slotKind = Equipment_SlotKind(request.eSlot);

	if (nullptr == definition || nullptr == slotKind || definition->strEquipSlot != slotKind ||
		!Is_UsableByClass(*definition, player.eCharacterClass))
	{
		return false;
	}

	auto bagEntry = inventory.begin();

	for (; bagEntry != inventory.end(); ++bagEntry)
	{
		const INVENTORY_ITEM_SNAPSHOT& item = *bagEntry;

		if (item.strItemId == request.strItemId && EQUIPMENT_SLOT::NONE == item.eEquippedSlot)
		{
			break;
		}
	}

	if (bagEntry == inventory.end() || 0u == bagEntry->iQuantity)
	{
		return false;
	}

	/* 슬롯에 원래 끼워져 있던 아이템은 가방으로 돌려보낸다. */
	if (occupant != inventory.end())
	{
		if (occupant->strItemId != request.strItemId && Has_BagEntry(inventory, occupant->strItemId))
		{
			return false;
		}

		if (occupant->strItemId == request.strItemId)
		{
			return false;
		}
	}

	const bool splitsStack = 1u < bagEntry->iQuantity;

	if (splitsStack && inventory.size() >= MAX_INVENTORY_ITEMS)
	{
		return false;
	}

	if (occupant != inventory.end())
	{
		occupant->eEquippedSlot = EQUIPMENT_SLOT::NONE;
	}

	// 판단 2. 묶음 중 하나를 장착하면 가방 수량을 하나 줄이고 한 개짜리 장비 행을 별도로 만든다. 묶음 전체가 한 슬롯에 장착되지 않게 한다.
	if (splitsStack)
	{
		--bagEntry->iQuantity;
		INVENTORY_ITEM_SNAPSHOT equipped{};
		equipped.strItemId = request.strItemId;
		equipped.iQuantity = 1u;
		equipped.eEquippedSlot = request.eSlot;
		equipped.iDurabilityPercent = bagEntry->iDurabilityPercent;
		equipped.iUpgradeLevel = bagEntry->iUpgradeLevel;
		inventory.push_back(std::move(equipped));
	}
	else
	{
		bagEntry->eEquippedSlot = request.eSlot;
	}

	return true;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_REPAIR_EQUIPMENT를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_RepairEquipment(const SESSION_ID sessionId, const LostArk::Shared::C2S_REPAIR_EQUIPMENT& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (nullptr == session || sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	/* 장착 수리는 착용 중인 무기·방어구를, 전체
	   수리는 가방까지 포함한 손상 장비를 대상으로
	   한다. 내구도 0%에 실링 1,000을 기준으로
	   마모량에 비례해 올림한다. 총액이 부족하면 한
	   점도 수리하지 않고 기존 상태를 회신한다. */
	SERVER_PLAYER& player = playerIter->second;
	uint32_t cost = 0u;

	for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& item : player.Inventory)
	{
		if (item.iDurabilityPercent >= 100u ||
			(!request.bAllSlots && !LostArk::Shared::Is_Durable_Slot(item.eEquippedSlot)))
		{
			continue;
		}

		cost += LostArk::Shared::Repair_Silver_Cost(item.iDurabilityPercent);
	}

	// 판단 1. 먼저 모든 수리 대상의 비용을 합산한 뒤 은화가 충분할 때만 장비들을 복구한다. 지불할 수 있는 일부 장비만 선별 수리하지 않는다.
	if (player.Purse.iSilver >= cost)
	{
		player.Purse.iSilver -= cost;

		for (LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& item : player.Inventory)
		{
			if (item.iDurabilityPercent < 100u &&
				(request.bAllSlots || LostArk::Shared::Is_Durable_Slot(item.eEquippedSlot)))
			{
				item.iDurabilityPercent = 100u;
			}
		}

		player.bDurabilityDirty = false;

		if (0u != cost)
		{
			player.bRestoreAvailable = false;
		}
	}

	if (!Send_InventorySnapshot(session, request.iRequestSequence, playerIter->second))
	{
		session->Request_Close();
	}
}

// 호출 · CGameRoom::Handle_ChangeCharacterClass(GameRoom_PlayerCommands.cpp)
bool CGameRoom::Unequip_OtherClassItems(SERVER_PLAYER& player) const
{
	bool changed = false;

	for (INVENTORY_ITEM_SNAPSHOT& item : player.Inventory)
	{
		// 판단 1. 직업 전환은 실제 장착된 아이템에만 해제를 고려한다. 가방에 보관 중인 아이템은 직업이 바뀌어도 같은 행으로 남긴다.
		if (EQUIPMENT_SLOT::NONE == item.eEquippedSlot)
		{
			continue;
		}

		const SERVER_ITEM_DEFINITION* definition = m_ItemCatalog.Find_Item(item.strItemId);

		if (nullptr == definition || Is_UsableByClass(*definition, player.eCharacterClass) ||
			Has_BagEntry(player.Inventory, item.strItemId))
		{
			continue;
		}

		item.eEquippedSlot = EQUIPMENT_SLOT::NONE;
		changed = true;
	}

	return changed;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_BUY_ITEMS를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp)
void CGameRoom::Handle_BuyItems(const SESSION_ID sessionId, const LostArk::Shared::C2S_BUY_ITEMS& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (nullptr == session || sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	/* 구매를 거절해도 기존 잔액을 회신해 창의 표시를 갱신한다. */
	(void)Apply_BuyItems(playerIter->second, request);

	// 판단 1. 구매 처리 뒤에는 권한을 가진 서버의 인벤토리 스냅숏을 회신한다. 응답을 보내지 못한 연결을 정상 동기화 상태로 유지하지 않는다.
	if (!Send_InventorySnapshot(session, request.iRequestSequence, playerIter->second))
	{
		session->Request_Close();
	}
}

auto CGameRoom::Find_UnequippedItem(vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& entries, const string& itemId)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& item = *it;

		if (item.strItemId == itemId && EQUIPMENT_SLOT::NONE == item.eEquippedSlot)
		{
			return it;
		}
	}

	return std::end(entries);
}

auto CGameRoom::Find_BagEntry(vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& staged, const string& itemId)
{
	return Find_UnequippedItem(staged, itemId);
}

// 호출 · CGameRoom::Handle_BuyItems
bool CGameRoom::Apply_BuyItems(SERVER_PLAYER& player, const LostArk::Shared::C2S_BUY_ITEMS& request) const
{
	/* 창을 열고 조금 움직여도 사용할 수 있도록 서버 검사는 Client의 정지
	   거리 3m보다 몇 m 넓게 잡는다. */
	constexpr float SHOP_INTERACTION_RADIUS = 6.f;

	if (WORLD_ID::BERN != m_eWorldId || 0u == player.iCurrentHp)
	{
		return false;
	}

	auto npc = m_WorldEntities.begin();

	for (; npc != m_WorldEntities.end(); ++npc)
	{
		const SERVER_WORLD_ENTITY& entity = *npc;

		if (WORLD_BOOTSTRAP_KIND::NPC == entity.eKind && entity.strPlacementId == request.strNpcPlacementId)
		{
			break;
		}
	}

	if (m_WorldEntities.end() == npc)
	{
		return false;
	}

	const float deltaX = player.fPositionX - npc->fPositionX;
	const float deltaZ = player.fPositionZ - npc->fPositionZ;

	// 판단 1. 플레이어와 상점 NPC의 실제 XZ 거리로 거래 범위를 다시 확인한다. 클라이언트가 유효한 상점 ID를 보내도 멀리 있으면 살 수 없다.
	if (deltaX * deltaX + deltaZ * deltaZ > SHOP_INTERACTION_RADIUS * SHOP_INTERACTION_RADIUS)
	{
		return false;
	}

	/* 장바구니의 모든 행 가격을 먼저 계산하고 전체 구매를 한꺼번에 확정한다. */
	vector<INVENTORY_ITEM_SNAPSHOT> staged = player.Inventory;
	SERVER_PURSE stagedPurse = player.Purse;

	for (const SHOP_BASKET_ENTRY& entry : request.Entries)
	{
		const SERVER_SHOP_ITEM* stock = m_ItemCatalog.Find_ShopItem(request.strNpcPlacementId, entry.strItemId);
		const SERVER_ITEM_DEFINITION* definition = m_ItemCatalog.Find_Item(entry.strItemId);

		if (nullptr == stock || nullptr == definition)
		{
			return false;
		}

		/* 상점에는 직업 공용 아이콘 하나가 보이고 구매자에게는 자기 직업용 변형을
		   지급한다. 해당 직업용 정의가 없으면 구매를 거절한다. */
		const SERVER_ITEM_DEFINITION* granted = definition;

		// 판단 2. 직업별 실제 아이템이 다른 상품은 구매자의 직업 키로 지급할 정의를 다시 찾는다. 상점에 보이는 공용 ID를 그대로 장비에 넣지 않는다.
		if (!definition->ClassVariants.empty())
		{
			const auto variant = definition->ClassVariants.find(Item_ClassName(player.eCharacterClass));

			if (definition->ClassVariants.end() == variant)
			{
				return false;
			}

			granted = m_ItemCatalog.Find_Item(variant->second);

			if (nullptr == granted)
			{
				return false;
			}
		}

		/* 아바타는 하나만 소유할 수 있다. 가방이나 장착 슬롯 중 어디에 있든 중복 구매를 거절한다. */
		if (0 == granted->strEquipSlot.compare(0, 6, "avatar") &&
			(std::ranges::find(staged, granted->strItemId, &LostArk::Shared::INVENTORY_ITEM_SNAPSHOT::strItemId) !=
			 staged.end()))
		{
			return false;
		}

		const uint64_t cost = static_cast<uint64_t>(stock->iPrice) * entry.iQuantity;
		uint32_t& purse = stagedPurse.Amount(stock->eCurrency);

		if (purse < cost)
		{
			return false;
		}

		purse -= static_cast<uint32_t>(cost);

		/* 어느 한 행이라도 중첩 상한을 넘으면 수량을 잘라내지 않고 장바구니 전체를 거절한다. */
		const auto owned = Find_BagEntry(staged, granted->strItemId);

		// 판단 3. 구매 후보에 없는 아이템은 전체 칸과 단일 묶음 최대 수량을 함께 검사한다. 한 상품이 안 들어가면 확정 전의 인벤토리를 그대로 둘 수 있다.
		if (staged.end() == owned)
		{
			if (staged.size() >= MAX_INVENTORY_ITEMS || entry.iQuantity > granted->iMaxStack)
			{
				return false;
			}

			INVENTORY_ITEM_SNAPSHOT item{};
			item.strItemId = granted->strItemId;
			item.iQuantity = entry.iQuantity;

			if (Is_Upgradeable_Equipment(item.strItemId, granted->strEquipSlot))
			{
				item.iUpgradeLevel = INITIAL_EQUIPMENT_UPGRADE_LEVEL;
			}

			staged.push_back(std::move(item));
		}
		else
		{
			if (static_cast<uint64_t>(owned->iQuantity) + entry.iQuantity > granted->iMaxStack)
			{
				return false;
			}

			owned->iQuantity += entry.iQuantity;
		}
	}

	player.Inventory = std::move(staged);
	player.Purse = stagedPurse;
	player.bRestoreAvailable = false;

	return true;
}

void CGameRoom::Reply_RestoreCharacter(
	const LostArk::Shared::C2S_RESTORE_CHARACTER& request,
	const shared_ptr<CClientSession>& session,
	const LostArk::Shared::CHARACTER_RESTORE_RESULT verdict,
	const LostArk::Shared::HONOR_TITLE_ID title)
{
	const S2C_RESTORE_CHARACTER_RESULT result{request.iRequestSequence, verdict, title};
	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_RESTORE_CHARACTER_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_RESTORE_CHARACTER를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp), CServerGameplayContractRunner::Run_CharacterStateOnly(ServerGameplayContractTests_BattleItems.cpp)
void CGameRoom::Handle_RestoreCharacter(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_RESTORE_CHARACTER& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (nullptr == session)
	{
		return;
	}

	const auto playerIter =
		sessionIter == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end() || playerIter->second.iSessionId != sessionId)
	{
		Reply_RestoreCharacter(request, session, CHARACTER_RESTORE_RESULT::REJECTED_SESSION);
		return;
	}

	SERVER_PLAYER& player = playerIter->second;

	/* 새 베른 입장 직후 플레이어가 상태를 바꾸기 전에 한 번만 받는다. 검증에
	   실패해도 기회를 소비해 여러 복원값을 차례로 시험할 수 없게 한다. */
	// 판단 1. 베른에 있고 복구 기회가 남아 있어야 저장한 캐릭터를 적용할 수 있다. 반복 요청으로 같은 복구 권한을 다시 사용하지 않게 한다.
	if (WORLD_ID::BERN != m_eWorldId || !player.bRestoreAvailable)
	{
		Reply_RestoreCharacter(request, session, CHARACTER_RESTORE_RESULT::REJECTED_UNAVAILABLE);
		return;
	}

	player.bRestoreAvailable = false;

	if (!Validate_RestoreCharacter(player, request))
	{
		m_strStatus = "A saved character restore was refused by the Server catalogs.";
		Reply_RestoreCharacter(request, session, CHARACTER_RESTORE_RESULT::REJECTED_CATALOG);
		return;
	}

	S2C_INVENTORY_SNAPSHOT inventory{request.iRequestSequence, request.Items, request.iSilver, request.iGold};
	S2C_RESTORE_CHARACTER_RESULT result{
		request.iRequestSequence,
		CHARACTER_RESTORE_RESULT::APPLIED,
		request.iHonorTitleId};
	CPacketWriter inventoryWriter, resultWriter;
	CClientSession::RELIABLE_BATCH_TRANSACTION outbound;
	string status;

	if (!Write_Message(inventoryWriter, inventory) || !Write_Message(resultWriter, result) ||
		!outbound.Prepare(
			{{session,
			  {{PACKET_TYPE::S2C_INVENTORY_SNAPSHOT, inventoryWriter.Get_Buffer()},
			   {PACKET_TYPE::S2C_RESTORE_CHARACTER_RESULT, resultWriter.Get_Buffer()}}}},
			status))
	{
		session->Request_Close();
		return;
	}

	player.Inventory = std::move(inventory.Items);
	player.Purse.iSilver = request.iSilver;
	player.Purse.iGold = request.iGold;
	player.iHonorTitleId = request.iHonorTitleId;
	outbound.Commit();
}

// 호출 · CGameRoom::Handle_RestoreCharacter
bool CGameRoom::Validate_RestoreCharacter(
	const SERVER_PLAYER& player, const LostArk::Shared::C2S_RESTORE_CHARACTER& request) const
{
	/* 패킷 해석에서 미등록 슬롯·빈 ID·0 수량·중복 슬롯 및 중복 스택을
	   이미 거른다. 여기서는 서버 카탈로그로만 확인할 수 있는 조건을 검사한다. */
	// 판단 1. 복원할 아이템 수가 통신으로 표현 가능한 인벤토리 크기를 넘으면 세부 행을 적용하기 전에 요청 전체를 거절한다.
	if (request.Items.size() > MAX_INVENTORY_ITEMS)
	{
		return false;
	}

	for (const INVENTORY_ITEM_SNAPSHOT& item : request.Items)
	{
		const SERVER_ITEM_DEFINITION* definition = m_ItemCatalog.Find_Item(item.strItemId);

		if (nullptr == definition || 0u == item.iQuantity || item.iQuantity > definition->iMaxStack)
		{
			return false;
		}

		if (Is_Upgradeable_Equipment(item.strItemId, definition->strEquipSlot)
				? item.iUpgradeLevel < INITIAL_EQUIPMENT_UPGRADE_LEVEL
				: item.iUpgradeLevel != 0u)
		{
			return false;
		}

		if (EQUIPMENT_SLOT::NONE == item.eEquippedSlot)
		{
			continue;
		}

		/* 장착 항목은 해당 직업이 착용할 수 있는 아이템 한 개이며 종류와 일치하는 슬롯에 있어야 한다. */
		const char* slotKind = Equipment_SlotKind(item.eEquippedSlot);

		if (1u != item.iQuantity || nullptr == slotKind || definition->strEquipSlot != slotKind ||
			!Is_UsableByClass(*definition, player.eCharacterClass))
		{
			return false;
		}
	}

	return INVALID_HONOR_TITLE_ID == request.iHonorTitleId || m_HonorTitleCatalog.Has_Title(request.iHonorTitleId);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_UPGRADE_EQUIPMENT를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_CharacterStateOnly(ServerGameplayContractTests_BattleItems.cpp)
void CGameRoom::Handle_UpgradeEquipment(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_UPGRADE_EQUIPMENT& request)
{
	const auto session = Find_Session(sessionId);
	const auto binding = m_PlayerIdBySessionId.find(sessionId);

	if (!session || binding == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto found = m_Players.find(binding->second);

	if (found == m_Players.end() || found->second.iSessionId != sessionId)
	{
		return;
	}

	auto& player = found->second;
	S2C_UPGRADE_EQUIPMENT_RESULT result{request.iRequestSequence, EQUIPMENT_UPGRADE_RESULT::REJECTED, 0u, m_eWorldId};
	auto staged = player.Inventory;
	auto item = staged.begin();

	for (; item != staged.end(); ++item)
	{
		const auto& owned = *item;

		if (owned.strItemId == request.strItemId && owned.eEquippedSlot == request.eSlot)
		{
			break;
		}
	}

	const auto* definition = m_ItemCatalog.Find_Item(request.strItemId);
	const auto* smith = Find_Placement("npc.bern.schmidt");
	const bool newer = Is_NewerSequence(request.iRequestSequence, player.iLastEquipmentUpgradeSequence);

	if (item != staged.end())
	{
		result.iUpgradeLevel = item->iUpgradeLevel;
	}

	auto random = m_EquipmentUpgradeRandom;

	if (newer && WORLD_ID::BERN == m_eWorldId && player.iCurrentHp && smith &&
		std::hypot(player.fPositionX - smith->fPositionX, player.fPositionZ - smith->fPositionZ) <= 6.f &&
		std::abs(player.fPositionY - smith->fPositionY) <= 3.f && definition &&
		Is_Upgradeable_Equipment(request.strItemId, definition->strEquipSlot) &&
		Is_UsableByClass(*definition, player.eCharacterClass) && item != staged.end() && item->iQuantity == 1u &&
		item->iUpgradeLevel == request.iExpectedUpgradeLevel &&
		item->iUpgradeLevel >= INITIAL_EQUIPMENT_UPGRADE_LEVEL && item->iUpgradeLevel < MAX_EQUIPMENT_UPGRADE_LEVEL)
	{
		// 비용 없이 50% 확률을 적용하는 기존 정책에 따라 결과는 서버가 확정한다.
		const bool success = std::uniform_int_distribution<unsigned>(0u, 1u)(random) != 0u;
		result.eResult = success ? EQUIPMENT_UPGRADE_RESULT::SUCCEEDED : EQUIPMENT_UPGRADE_RESULT::FAILED;

		if (success)
		{
			++item->iUpgradeLevel;
		}

		result.iUpgradeLevel = item->iUpgradeLevel;
	}

	S2C_INVENTORY_SNAPSHOT inventory{request.iRequestSequence, staged, player.Purse.iSilver, player.Purse.iGold};
	CPacketWriter inventoryWriter, resultWriter;
	CClientSession::RELIABLE_BATCH_TRANSACTION outbound;
	string status;

	// 판단 1. 갱신된 인벤토리와 강화 결과를 함께 전송할 수 있어야 새 장비 상태를 확정한다. 결과 한쪽만 전달되는 상황을 막는다.
	if (!Write_Message(inventoryWriter, inventory) || !Write_Message(resultWriter, result) ||
		!outbound.Prepare(
			{{session,
			  {{PACKET_TYPE::S2C_INVENTORY_SNAPSHOT, inventoryWriter.Get_Buffer()},
			   {PACKET_TYPE::S2C_UPGRADE_EQUIPMENT_RESULT, resultWriter.Get_Buffer()}}}},
			status))
	{
		session->Request_Close();
		return;
	}

	if (newer)
	{
		player.iLastEquipmentUpgradeSequence = request.iRequestSequence;
	}

	if (result.eResult != EQUIPMENT_UPGRADE_RESULT::REJECTED)
	{
		player.Inventory = std::move(staged);
		player.bRestoreAvailable = false;
		m_EquipmentUpgradeRandom = random;
	}

	outbound.Commit();
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_CAPTURE_CHARACTER를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_CharacterStateOnly(ServerGameplayContractTests_BattleItems.cpp)
void CGameRoom::Handle_CaptureCharacter(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_CAPTURE_CHARACTER& request)
{
	const auto session = Find_Session(sessionId);

	if (!session)
	{
		return;
	}

	S2C_CAPTURE_CHARACTER_RESULT result;
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;

	const auto binding = m_PlayerIdBySessionId.find(sessionId);
	const auto found = binding == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(binding->second);

	// 판단 1. 접속 세션이 소유하고 현재 캡처 자격도 있는 플레이어만 저장할 수 있다. 다른 방이나 다른 플레이어의 상태를 성공 결과로 돌려주지 않는다.
	if (found != m_Players.end() && found->second.iSessionId == sessionId && found->second.Is_Human())
	{
		const auto& player = found->second;
		result.eResult = CHARACTER_CAPTURE_RESULT::CAPTURED;
		result.Items = player.Inventory;
		result.iSilver = player.Purse.iSilver;
		result.iGold = player.Purse.iGold;
		result.iHonorTitleId = player.iHonorTitleId;
		result.iPlayerId = player.iPlayerId;
		result.iNetEntityId = player.iNetEntityId;
		result.eCharacterClass = player.eCharacterClass;
	}

	CPacketWriter writer;

	if (!Write_Message(writer, result) ||
		!session->Send_Frame(PACKET_TYPE::S2C_CAPTURE_CHARACTER_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DESPAWN_ALL_WORLD_ENTITIES를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_ValtanPinnedGeneration(ServerGameplayContractTests_ValtanPinnedGeneration.cpp)
void CGameRoom::Handle_DespawnAllWorldEntities(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DESPAWN_ALL_WORLD_ENTITIES& request)
{
	(void)request;

	// 판단 1. Handle_SpawnWorldEntity와 같은 방 검사를 적용한다. 이
	// 디버그 복원은 직업 선택 아레나의 스폰 버튼과 쿠크 아레나의
	// 관문 버튼에서 만든 상태에만 사용한다.
	if (m_KoukuRaid.Is_Running())
	{
		return;
	}

	const bool koukuGateWorld = WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId;
	const bool valtanWorld = WORLD_ID::VALTAN_ARENA == m_eWorldId;

	if ((WORLD_ID::CHARACTER_SELECT_ARENA != m_eWorldId && !koukuGateWorld && !valtanWorld) ||
		!m_PlayerIdBySessionId.contains(sessionId))
	{
		return;
	}

	// 판단 2. 쿠크 관문은 월드 개체 외에 카드 미로와 시험 상태도 소유한다. 개체만 지운 채 이전 기믹이 다음 틱을 진행하지 않도록 함께 정리한다.
	if (koukuGateWorld)
	{
		Reset_CardMaze();

		if (!Despawn_KoukuSaydonArenaDebugEntities())
		{
			Mark_RuntimeFailure("despawn-all.koukusaydon-arena");
		}
		else if (auto player = m_Players.find(m_PlayerIdBySessionId.at(sessionId)); player != m_Players.end())
		{
			player->second.Clear_KoukuAssignedCard();
		}

		return;
	}

	if (valtanWorld)
	{
		vector<NET_ENTITY_ID> removed;

		for (const auto& entity : m_WorldEntities)
		{
			if (entity.eKind == WORLD_BOOTSTRAP_KIND::BOSS && entity.strArchetypeId == "BOSS_VALTAN" &&
				entity.strEncounterId == "ENCOUNTER_VALTAN" && entity.iOwnerBossNetEntityId == INVALID_NET_ENTITY_ID)
			{
				removed.push_back(entity.iNetEntityId);
			}
		}

		for (bool changed = true; changed;)
		{
			changed = false;

			for (const auto& entity : m_WorldEntities)
			{
				if (std::find(removed.begin(), removed.end(), entity.iNetEntityId) == removed.end() &&
					std::find(removed.begin(), removed.end(), entity.iOwnerBossNetEntityId) != removed.end())
				{
					removed.push_back(entity.iNetEntityId);
					changed = true;
				}
			}
		}

		if (removed.empty())
		{
			return;
		}

		// 발탄이 소유한 계층만 정리한다. 웨이브 몬스터·NPC·플레이어
		// 효과·지형 파괴·세션별 요청 처리 기록은 보존한다.
		Cancel_ValtanPatternIdTest("Valtan despawned by the arena editor");

		if (Is_ValtanPatternFlowRunning())
		{
			Queue_ValtanPatternFlowLifecycle(
				VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
				Find_TestBoss(),
				"Valtan despawned by the arena editor");
		}

		m_ValtanPatternFlowTest = {};
		(void)Stop_ValtanTimelineRow(false);
		m_ValtanFightPageStart = {};
		m_iValtanTestArmedHealthBar = 0u;

		const uint32_t despawnTick = m_iServerTick ? m_iServerTick : 1u;

		for (auto id = removed.rbegin(); id != removed.rend(); ++id)
		{
			const auto entity = std::ranges::find(m_WorldEntities, *id, &SERVER_WORLD_ENTITY::iNetEntityId);

			if (entity == m_WorldEntities.end())
			{
				continue;
			}

			if (entity->eKind == WORLD_BOOTSTRAP_KIND::BOSS)
			{
				Clear_ValtanGhostRelocationState(*entity);
				(void)Release_PlayerAttachments(*id, 0.f, 0u, false, 0u, despawnTick);
			}

			m_CombatObjectRuntime.Cancel_Source(*id);

			if (!Broadcast_CombatObjectLifecycle())
			{
				Mark_RuntimeFailure("despawn-valtan.combat-object-lifecycle");
				return;
			}

			Broadcast_WorldEntityDespawned(*id);
			m_WorldEntities.erase(entity);
		}

		if (!Flush_ValtanPatternIdTestLifecycle() || !Flush_ValtanPatternFlowLifecycle())
		{
			Mark_RuntimeFailure("despawn-valtan.test-lifecycle");
		}

		m_strStatus = "Valtan and its dependents despawned: " + std::to_string(removed.size());
		return;
	}

	// 직업 선택 아레나의 정적 배치에는 활성 MONSTER/BOSS가
	// 없다. 비활성 playerSpawn 넷과
	// BOSS_VALTAN 하나만 있어 이 방의 m_WorldEntities는
	// 디버그 스폰으로 만든 개체를 모두 정리할 수 있다.
	const uint32_t despawnTick = 0u == m_iServerTick ? 1u : m_iServerTick;

	for (auto entity = m_WorldEntities.rbegin(); entity != m_WorldEntities.rend(); ++entity)
	{
		if (WORLD_BOOTSTRAP_KIND::BOSS == entity->eKind)
		{
			(void)Release_PlayerAttachments(entity->iNetEntityId, 0.f, 0u, false, 0u, despawnTick);
		}

		m_CombatObjectRuntime.Cancel_Source(entity->iNetEntityId);

		if (!Broadcast_CombatObjectLifecycle())
		{
			Mark_RuntimeFailure("despawn-all.combat-object-lifecycle");
			return;
		}

		Broadcast_WorldEntityDespawned(entity->iNetEntityId);
	}

	m_WorldEntities.clear();

	// 같은 그룹을 다시 소환할 수 있도록 스폰 그룹도
	// DORMANT로 초기화한다. 그렇지 않으면
	// Is_ActiveOrCompleted가 재요청을
	// 거부한다. 빈 방 초기화와 같은 처리를 여기서는 명시적인
	// 복원 요청으로 실행한다.
	string resetStatus;

	if (!m_SpawnGroupRuntime.Initialize(m_SpawnGroupBootstrap, resetStatus))
	{
		m_strStatus = std::move(resetStatus);
	}
}

// 주요 호출 · CGameRoom::Handle_DespawnAllWorldEntities, CGameRoom::Advance_Gate(GameRoom_GateProgress.cpp)
bool CGameRoom::Despawn_KoukuSaydonArenaDebugEntities(const bool allArenaBosses)
{
	return Despawn_KoukuSaydonArenaDebugEntities(allArenaBosses, false);
}

// 주요 호출 · CGameRoom::Despawn_KoukuSaydonArenaDebugEntities, CGameRoom::Advance_Gate(GameRoom_GateProgress.cpp)
static bool Validate_OutgoingMessages(const auto& messages)
{
	for (const auto& message : messages)
	{
		LostArk::Shared::CPacketWriter writer;

		if (!LostArk::Shared::Write_Message(writer, message))
		{
			return false;
		}
	}

	return true;
}

bool CGameRoom::Despawn_KoukuSaydonArenaDebugEntities(const bool allArenaBosses, const bool preflightOnly)
{
	/* 에스더 소환물도 피해와 보호 효과를 내므로 관문을 초기화하면
	예약 소환과 영역을 포함해 이전 전투의 소환물을 정리한다.
	사전 검사에서는 제거 가능 여부만 확인하고 현재 상태를 유지한다. */
	vector<LostArk::Shared::NET_ENTITY_ID> removedIds;

	for (const SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		// 판단 1. 에스더 소환은 보스·기믹 개체와 별도로 생성된 전투 보조물이다. 쿠크 디버그 초기화에서도 정리할 개체 번호에 포함한다.
		if (entity.isEstherSummon)
		{
			removedIds.push_back(entity.iNetEntityId);
			continue;
		}

		const WORLD_BOOTSTRAP_PLACEMENT* placement = Find_Placement(entity.strPlacementId);
		const bool debugActivated = nullptr == placement || !placement->isEnabled;
		const bool ownedByRemoved =
			LostArk::Shared::INVALID_NET_ENTITY_ID != entity.iOwnerBossNetEntityId &&
			removedIds.end() != std::find(removedIds.begin(), removedIds.end(), entity.iOwnerBossNetEntityId);

		if ((allArenaBosses ? entity.eKind == WORLD_BOOTSTRAP_KIND::BOSS : debugActivated) || ownedByRemoved)
		{
			removedIds.push_back(entity.iNetEntityId);
		}
	}

	if (allArenaBosses)
	{
		// 저장 순서에서는 소유 객체가 소유자보다 앞설 수 있다. 소유 관계를 끝까지 추적해
		// 대상만 정리하고 무관한 NPC와 몬스터는 남긴다.
		bool added = true;

		while (added)
		{
			added = false;

			for (const auto& entity : m_WorldEntities)
			{
				if (!entity.isEstherSummon &&
					std::find(removedIds.begin(), removedIds.end(), entity.iNetEntityId) == removedIds.end() &&
					std::find(removedIds.begin(), removedIds.end(), entity.iOwnerBossNetEntityId) != removedIds.end())
				{
					removedIds.push_back(entity.iNetEntityId);
					added = true;
				}
			}
		}
	}

	if (preflightOnly)
	{
		// 입장 시 아레나를 초기화하기 전에 대기 중인 생명주기 메시지의 직렬화를 검사한다.
		// Cancel_Source가 생성하는 메시지는 사본에서 먼저 확인한다.
		auto staged = m_CombatObjectRuntime;

		for (const auto id : removedIds)
		{
			staged.Cancel_Source(id);
		}

		vector<LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED> spawned;
		vector<LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT> events;
		vector<LostArk::Shared::S2C_COMBAT_OBJECT_DESPAWNED> despawned;
		staged.Drain_Lifecycle(spawned, events, despawned);

		return Validate_OutgoingMessages(spawned) && Validate_OutgoingMessages(events) &&
			   Validate_OutgoingMessages(despawned);
	}

	const uint32_t despawnTick = 0u == m_iServerTick ? 1u : m_iServerTick;

	for (auto id = removedIds.rbegin(); id != removedIds.rend(); ++id)
	{
		const auto entity = std::ranges::find(m_WorldEntities, *id, &SERVER_WORLD_ENTITY::iNetEntityId);

		if (m_WorldEntities.end() == entity)
		{
			continue;
		}

		// 판단 2. 보스를 지우기 전에 그 개체가 잡고 있는 플레이어부터 놓는다. 소유자가 사라진 뒤 결박 ID만 남으면 해제할 대상을 다시 찾을 수 없다.
		if (WORLD_BOOTSTRAP_KIND::BOSS == entity->eKind)
		{
			(void)Release_PlayerAttachments(entity->iNetEntityId, 0.f, 0u, false, 0u, despawnTick);
#ifdef _DEBUG
			if (Find_KoukuTestMember(entity->iNetEntityId))
			{
				m_strStatus = "KoukuSaydon test target was despawned by a gate change";
				Clear_KoukuSaydonPatternTest();
			}

#endif
		}

		m_CombatObjectRuntime.Cancel_Source(entity->iNetEntityId);

		if (!Broadcast_CombatObjectLifecycle())
		{
			return false;
		}

		Broadcast_WorldEntityDespawned(entity->iNetEntityId);
		m_WorldEntities.erase(entity);
	}

	m_PendingEstherSummons.clear();
	m_EstherZones.clear();

	for (auto& [id, player] : m_Players)
	{
		(void)id;
		player.bRonaunGuard = false;
		player.iRonaunGrantTick = 0u;
		player.iEstherGuardEndTick = 0u;
		player.iEstherGuardDamageTakenPercent = 0;
	}

	m_strStatus = "KoukuSaydon arena Debug entities despawned: " + std::to_string(removedIds.size());

	return true;
}

bool CGameRoom::Has_PendingTransfer(deque<SERVER_WORLD_TRANSFER_REQUEST>& entries, SESSION_ID sid)
{
	for (const auto& pending : entries)
	{
		if (pending.iSessionId == sid ||
			std::find(pending.PartyBatchSessionIds.begin(), pending.PartyBatchSessionIds.end(), sid) !=
				pending.PartyBatchSessionIds.end())
		{
			return true;
		}
	}

	return false;
}

auto CGameRoom::Find_EntryGuide(auto& entries, const LostArk::Shared::C2S_CONFIRM_NPC_ENTRY& request)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& guide = *it;

		if (request.strNpcPlacementId == guide.pNpcPlacementId)
		{
			return it;
		}
	}

	return std::end(entries);
}

bool CGameRoom::Is_EntryAlreadyStaged(SESSION_ID sid)
{
	return Has_PendingTransfer(m_PendingWorldTransfers, sid);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_CONFIRM_NPC_ENTRY를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_CharacterAdmission(ServerGameplayContractTests_CharacterAdmission.cpp), CServerGameplayContractRunner::Run_GuideAI(ServerGameplayContractTests_Guide.cpp)
void CGameRoom::Handle_ConfirmNpcEntry(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_CONFIRM_NPC_ENTRY& request)
{
	// 베른 Gameplay.world.json의 비활성
	// changeLevel 상자 두 개(trigger.bern.to-valtan
	// / valtan)에 대응한다. 두 안내 NPC의 현재 목적지는 같다.
	// CGameRoom::Handle_ConfirmNpcEntry에서 안내 NPC의 배치 ID를 입장할 월드에 대응시킨다. 같은 안내 절차에서 ID로 목표 월드를 찾는다.
	struct VALTAN_ENTRY_GUIDE_NPC
	{
		const char* pNpcPlacementId;
		WORLD_ID eTargetWorldId;
	};

	static constexpr VALTAN_ENTRY_GUIDE_NPC VALTAN_ENTRY_GUIDE_NPCS[] = {
		{"npc.bern.beda.guide", WORLD_ID::VALTAN_ARENA},
		{"npc.bern.aylara", WORLD_ID::VALTAN_ARENA},
	};

	// 기존 트리거 상자의 가장 긴 반너비 2m를 유지해 종전
	// 상자 위치에서도 NPC와 상호작용할 수 있다.
	constexpr float INTERACTION_RADIUS = 3.f;

	// 판단 1. NPC를 통해 레이드로 입장하는 요청은 베른에서만 처리한다. 목적지 방이 같은 요청을 받아 또 다른 이동을 시작하지 않게 한다.
	if (WORLD_ID::BERN != m_eWorldId)
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	const SERVER_PLAYER& player = playerIter->second;

	if (0u == player.iCurrentHp || PLAYER_ACTION_STATE::NONE != player.eAction)
	{
		return;
	}

	const auto guideIter = Find_EntryGuide(VALTAN_ENTRY_GUIDE_NPCS, request);

	if (std::end(VALTAN_ENTRY_GUIDE_NPCS) == guideIter)
	{
		return;
	}

	auto entityIter = m_WorldEntities.begin();

	for (; entityIter != m_WorldEntities.end(); ++entityIter)
	{
		const SERVER_WORLD_ENTITY& entity = *entityIter;

		if (WORLD_BOOTSTRAP_KIND::NPC == entity.eKind && entity.strPlacementId == request.strNpcPlacementId)
		{
			break;
		}
	}

	if (m_WorldEntities.end() == entityIter)
	{
		return;
	}

	const float deltaX = player.fPositionX - entityIter->fPositionX;
	const float deltaZ = player.fPositionZ - entityIter->fPositionZ;

	if (deltaX * deltaX + deltaZ * deltaZ > INTERACTION_RADIUS * INTERACTION_RADIUS)
	{
		return;
	}

	if (INVALID_SESSION_ID == player.iSessionId || CHARACTER_CLASS_ID::END == player.eCharacterClass ||
		player.strNickName.empty())
	{
		return;
	}

	if (Is_EntryAlreadyStaged(player.iSessionId))
	{
		return;
	}

	/* 기본은 1인 입장이며, 파티장이 확인하면
	   멤버 전원을 대상으로 확정한다. 최초
	   초대자인 members.front()가
	   파티장이다. 파티원의 개별 확인은 거절해 레이드
	   입장에서 파티가 갈라지지 않게 한다. */
	vector<PLAYER_ID> batchMemberIds{playerIter->first};
	const auto partyIdIter = m_PartyIdByPlayerId.find(playerIter->first);

	// 판단 2. 파티 소속 플레이어의 NPC 입장은 파티 ID로 현재 명단을 다시 찾아 처리한다. 요청자가 혼자 입장하는 경우와 전원 이동을 구분한다.
	if (partyIdIter != m_PartyIdByPlayerId.end())
	{
		const auto membersIter = m_PartyMembersByPartyId.find(partyIdIter->second);

		if (membersIter != m_PartyMembersByPartyId.end() && membersIter->second.size() > 1)
		{
			if (membersIter->second.front() != playerIter->first)
			{
				Notify_PartyTransferFailure(
					sessionId,
					request.iRequestSequence,
					guideIter->eTargetWorldId,
					PARTY_TRANSFER_RESULT::REJECTED_NOT_LEADER);
				return;
			}

			batchMemberIds = membersIter->second;
		}
	}

	SERVER_WORLD_TRANSFER_REQUEST transfer{};
	transfer.iSessionId = player.iSessionId;
	transfer.eTargetWorldId = guideIter->eTargetWorldId;
	transfer.strRaidReturnNpcPlacementId = request.strNpcPlacementId;
	transfer.eCharacterClass = player.eCharacterClass;
	transfer.strNickName = player.strNickName;
	transfer.iVoiceType = player.iVoiceType;
	transfer.strAppearanceJson = player.strAppearanceJson;
	transfer.iHonorTitleId = player.iHonorTitleId;
	transfer.iPartyRequestSequence = request.iRequestSequence;

	for (const PLAYER_ID memberId : batchMemberIds)
	{
		const auto memberIter = m_Players.find(memberId);

		if (memberIter == m_Players.end() || CHARACTER_CLASS_ID::END == memberIter->second.eCharacterClass ||
			memberIter->second.strNickName.empty() || Is_EntryAlreadyStaged(memberIter->second.iSessionId))
		{
			Notify_PartyTransferFailure(
				sessionId,
				request.iRequestSequence,
				guideIter->eTargetWorldId,
				PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE);
			return;
		}

		if (batchMemberIds.size() > 1u)
		{
			transfer.PartyBatchSessionIds.push_back(memberIter->second.iSessionId);
		}
	}

	m_PendingWorldTransfers.push_back(std::move(transfer));
}

NS_END

// 대기 요청은 베른 성 안의 콜로세움 NPC를 지목한다. 서버는 실제 플레이어가 그 NPC
// 곁에 서 있는지 다시 검사한다.
static constexpr const char* COLOSSEUM_QUEUE_NPC_PLACEMENT_ID = "npc.bern.25184_1.2";
// 대기열 정원은 네 명이다. 첫 참가자를 승인하면 10초 동안 나머지 참가자를 모집한다.
static constexpr uint8_t COLOSSEUM_MATCH_REQUIRED_PLAYERS = 4u;

NS_BEGIN(LostArk::Server)

// 검사 호출 · CServerGameplayContractRunner::Run_ColosseumOnly(ServerGameplayContractTests_CharacterAdmission.cpp)
bool CGameRoom::Configure_ColosseumMatch(const uint64_t matchId, const vector<SESSION_ID>& sessions)
{
	if (m_eWorldId != LostArk::Shared::WORLD_ID::COLOSSEUM || !matchId || m_iColosseumMatchId ||
		(sessions.empty() || sessions.size() > LostArk::Shared::MAX_COLOSSEUM_MATCH_PLAYERS) || !m_Players.empty())
	{
		return false;
	}

	set<SESSION_ID> unique(sessions.begin(), sessions.end());

	if (unique.size() != sessions.size() || unique.contains(INVALID_SESSION_ID))
	{
		return false;
	}

	m_iColosseumMatchId = matchId;
	m_ColosseumSessions = sessions;
	m_eColosseumPhase = LostArk::Shared::COLOSSEUM_MATCH_PHASE::LOADING;
	m_iColosseumPhaseStart = m_iServerTick;
	m_iColosseumPhaseEnd = m_iServerTick + 3600u;

	return true;
}

// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
void CGameRoom::Remove_ColosseumExpectedSession(const SESSION_ID sessionId)
{
	// 판단 1. 참가자가 나가도 도착 순번을 유지한다. 빈 순번을 당기거나 팀을 재배정하지 않는다.
	for (auto& expected : m_ColosseumSessions)
	{
		if (expected == sessionId)
		{
			expected = INVALID_SESSION_ID;
		}
	}
}

void CGameRoom::Reject_ColosseumQueue(const SESSION_ID sessionId)
{
	Send_ColosseumQueueState(sessionId, COLOSSEUM_QUEUE_STATE::REJECTED);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_COLOSSEUM_QUEUE_JOIN를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_ColosseumQueueJoin(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_COLOSSEUM_QUEUE_JOIN& request)
{
	constexpr float INTERACTION_RADIUS = 3.f;

	if (WORLD_ID::BERN != m_eWorldId)
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto playerIter = m_Players.find(sessionIter->second);

	if (playerIter == m_Players.end())
	{
		return;
	}

	const SERVER_PLAYER& player = playerIter->second;

	// 판단 1. 이미 대기 중인 플레이어가 다시 수락해도 상태를 변경하거나 대기 시간을 다시 시작하지 않는다.
	if ((ranges::find(
			 m_ColosseumQueue.begin(),
			 m_ColosseumQueue.end(),
			 sessionId,
			 &COLOSSEUM_QUEUE_ENTRY::iSessionId) != m_ColosseumQueue.end()))
	{
		Send_ColosseumQueueState(sessionId, COLOSSEUM_QUEUE_STATE::WAITING);
		return;
	}

	// 거절 사유를 매번 회신해 Client의 대기창이 끝없이 기다리지 않게 한다.

	if (request.strNpcPlacementId != COLOSSEUM_QUEUE_NPC_PLACEMENT_ID || 0u == player.iCurrentHp ||
		PLAYER_ACTION_STATE::NONE != player.eAction || INVALID_SESSION_ID == player.iSessionId ||
		CHARACTER_CLASS_ID::END == player.eCharacterClass || player.strNickName.empty())
	{
		Reject_ColosseumQueue(sessionId);
		return;
	}

	auto entityIter = m_WorldEntities.begin();

	for (; entityIter != m_WorldEntities.end(); ++entityIter)
	{
		const SERVER_WORLD_ENTITY& entity = *entityIter;

		if (WORLD_BOOTSTRAP_KIND::NPC == entity.eKind && entity.strPlacementId == request.strNpcPlacementId)
		{
			break;
		}
	}

	if (m_WorldEntities.end() == entityIter)
	{
		Reject_ColosseumQueue(sessionId);
		return;
	}

	const float deltaX = player.fPositionX - entityIter->fPositionX;
	const float deltaZ = player.fPositionZ - entityIter->fPositionZ;

	if (deltaX * deltaX + deltaZ * deltaZ > INTERACTION_RADIUS * INTERACTION_RADIUS)
	{
		Reject_ColosseumQueue(sessionId);
		return;
	}

	const bool alreadyStaged = Has_PendingTransfer(m_PendingWorldTransfers, sessionId);

	if (alreadyStaged)
	{
		Reject_ColosseumQueue(sessionId);
		return;
	}

	// 기존 인간 파티는 나누지 않는다. 개인 가이드는
	// 베른에서 기다리고 대기열이나 팀 슬롯을 사용하지 않는다.
	if (const auto partyIdIter = m_PartyIdByPlayerId.find(playerIter->first); partyIdIter != m_PartyIdByPlayerId.end())
	{
		const auto membersIter = m_PartyMembersByPartyId.find(partyIdIter->second);

		if (membersIter != m_PartyMembersByPartyId.end() && membersIter->second.size() > 1u)
		{
			Reject_ColosseumQueue(sessionId);
			return;
		}
	}

	if (m_ColosseumQueue.empty())
	{
		m_iColosseumQueueDeadline = m_iServerTick + 300u;
	}

	m_ColosseumQueue.push_back(COLOSSEUM_QUEUE_ENTRY{sessionId, request.iRequestSequence});
	Broadcast_ColosseumQueueState();
	Try_FormColosseumMatch();
}

size_t CGameRoom::Remove_QueuedSession(vector<COLOSSEUM_QUEUE_ENTRY>& entries, const SESSION_ID sessionId)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& entry = *it;

		// 판단 1. 나가려는 세션의 대기열 항목만 제외한다. 다른 참가자는 원래 순서를 유지한 채 다음 매칭을 기다린다.
		if (entry.iSessionId == sessionId)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_COLOSSEUM_QUEUE_LEAVE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_ColosseumQueueLeave(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_COLOSSEUM_QUEUE_LEAVE& request)
{
	(void)request;

	const size_t removed = Remove_QueuedSession(m_ColosseumQueue, sessionId);

	if (0u != removed)
	{
		Send_ColosseumQueueState(sessionId, LostArk::Shared::COLOSSEUM_QUEUE_STATE::LEFT);
	}

	// 판단 1. 마지막 대기자가 빠지면 남아 있는 모집 마감 틱을 비운다. 다음 모집이 이전 회차의 타이머로 즉시 끝나지 않게 한다.
	if (m_ColosseumQueue.empty())
	{
		m_iColosseumQueueDeadline = 0u;
	}

	if (removed)
	{
		Broadcast_ColosseumQueueState();
	}
}

// 주요 호출 · CGameRoom::Broadcast_ColosseumQueueState, CGameRoom::Handle_ColosseumQueueJoin
void CGameRoom::Send_ColosseumQueueState(const SESSION_ID sessionId, const LostArk::Shared::COLOSSEUM_QUEUE_STATE state)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	S2C_COLOSSEUM_QUEUE_STATE message{};
	message.eState = state;
	message.iQueuedCount = static_cast<uint8_t>((std::min)(m_ColosseumQueue.size(), MAX_COLOSSEUM_MATCH_PLAYERS));
	message.iRequiredCount = COLOSSEUM_MATCH_REQUIRED_PLAYERS;
	message.iServerTick = m_iServerTick;
	message.iDeadlineTick = m_iColosseumQueueDeadline;
	CPacketWriter writer;

	// 판단 1. 대기 상태를 정상 패킷으로 만들 수 있을 때만 그 세션에 보낸다. 큐 길이나 결과가 규격 밖인 응답을 완료 통지처럼 사용하지 않는다.
	if (!Write_Message(writer, message))
	{
		return;
	}

	if (!session->Send_Frame(PACKET_TYPE::S2C_COLOSSEUM_QUEUE_STATE, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

bool CGameRoom::Is_ColosseumEntryStaged(const SESSION_ID sessionId)
{
	return Has_PendingTransfer(m_PendingWorldTransfers, sessionId);
}

bool CGameRoom::Has_ConflictingParty(auto& playerIter)
{
	const auto party = m_PartyIdByPlayerId.find(playerIter->first);

	if (party == m_PartyIdByPlayerId.end())
	{
		return false;
	}

	const auto members = m_PartyMembersByPartyId.find(party->second);

	return members == m_PartyMembersByPartyId.end() || members->second.size() > 1u;
}

bool CGameRoom::Has_ColosseumVote(vector<RAID_ENTRY_PROPOSAL>& entries, auto& playerIter)
{
	for (const auto& vote : entries)
	{
		if (std::find(vote.Voters.begin(), vote.Voters.end(), playerIter->first) != vote.Voters.end())
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Handle_ColosseumQueueJoin, CGameRoom::Update_Colosseum(GameRoom_Colosseum.cpp)
void CGameRoom::Try_FormColosseumMatch()
{
	// 판단 1. 매칭은 베른 대기열이 소유한다. 직전 묶음의 방 이동이 진행 중이면 같은 회원으로 다음 경기를 먼저 만들지 않는다.
	if (WORLD_ID::BERN != m_eWorldId || m_bColosseumTransferPending)
	{
		return;
	}

	// 사망했거나 다른 이전이 준비돼 입장할 수 없어진 참가자는 대기열에서 빼고 결과를 통지한다.
	vector<SESSION_ID> dropped;

	for (auto entryIter = m_ColosseumQueue.begin(); entryIter != m_ColosseumQueue.end();)
	{
		const auto sessionIter = m_PlayerIdBySessionId.find(entryIter->iSessionId);
		const auto playerIter =
			sessionIter == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(sessionIter->second);

		const bool conflictingParty = playerIter != m_Players.end() && Has_ConflictingParty(playerIter);

		const bool pendingVote = playerIter != m_Players.end() && Has_ColosseumVote(m_RaidEntryProposals, playerIter);

		if (playerIter == m_Players.end() || 0u == playerIter->second.iCurrentHp ||
			Is_ColosseumEntryStaged(entryIter->iSessionId) || conflictingParty || pendingVote)
		{
			dropped.push_back(entryIter->iSessionId);
			entryIter = m_ColosseumQueue.erase(entryIter);
		}
		else
		{
			++entryIter;
		}
	}

	for (const SESSION_ID sessionId : dropped)
	{
		Send_ColosseumQueueState(sessionId, COLOSSEUM_QUEUE_STATE::LEFT);
	}

	if (m_ColosseumQueue.empty())
	{
		m_iColosseumQueueDeadline = 0u;
		return;
	}

	if (!m_iColosseumQueueDeadline)
	{
		m_iColosseumQueueDeadline = m_iServerTick + 300u;
	}

	if (!dropped.empty() || static_cast<int32_t>(m_iServerTick - m_iColosseumQueueBroadcastTick) >= 30)
	{
		Broadcast_ColosseumQueueState();
	}

	if (static_cast<int32_t>(m_iServerTick - m_iColosseumQueueDeadline) < 0)
	{
		return;
	}

	vector<SESSION_ID> seats;

	for (size_t i = 0; i < (std::min)(m_ColosseumQueue.size(), MAX_COLOSSEUM_MATCH_PLAYERS); ++i)
	{
		seats.push_back(m_ColosseumQueue[i].iSessionId);
	}

	const auto& leader = m_Players.at(m_PlayerIdBySessionId.at(seats.front()));
	SERVER_WORLD_TRANSFER_REQUEST transfer;
	transfer.iSessionId = seats.front();
	transfer.eTargetWorldId = WORLD_ID::COLOSSEUM;
	transfer.eCharacterClass = leader.eCharacterClass;
	transfer.strNickName = leader.strNickName;
	transfer.PartyBatchSessionIds = std::move(seats);
	transfer.bColosseumMatch = true;
	m_PendingWorldTransfers.push_back(std::move(transfer));
	m_bColosseumTransferPending = true;
}

// 주요 호출 · CGameRoom::Handle_ColosseumQueueJoin, CGameRoom::Handle_ColosseumQueueLeave
void CGameRoom::Broadcast_ColosseumQueueState()
{
	for (const auto& entry : m_ColosseumQueue)
	{
		Send_ColosseumQueueState(entry.iSessionId, LostArk::Shared::COLOSSEUM_QUEUE_STATE::WAITING);
	}

	m_iColosseumQueueBroadcastTick = m_iServerTick;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_COLOSSEUM_LOAD_READY를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_ColosseumOnly(ServerGameplayContractTests_CharacterAdmission.cpp), CServerGameplayContractRunner::Run_ColosseumMatchContracts(ServerGameplayContractTests_ColosseumMatch.cpp)
void CGameRoom::Handle_ColosseumLoadReady(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_COLOSSEUM_LOAD_READY& request)
{
	if (!m_iColosseumMatchId || request.iMatchId != m_iColosseumMatchId ||
		m_eColosseumPhase != LostArk::Shared::COLOSSEUM_MATCH_PHASE::LOADING)
	{
		return;
	}

	const auto found = m_PlayerIdBySessionId.find(sessionId);

	if (found == m_PlayerIdBySessionId.end())
	{
		return;
	}

	m_Players.at(found->second).bColosseumReady = true;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_COLOSSEUM_RETURN를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_ColosseumOnly(ServerGameplayContractTests_CharacterAdmission.cpp), CServerGameplayContractRunner::Run_ColosseumMatchContracts(ServerGameplayContractTests_ColosseumMatch.cpp)
void CGameRoom::Handle_ColosseumReturn(const SESSION_ID sessionId, const LostArk::Shared::C2S_COLOSSEUM_RETURN& request)
{
	if (request.iMatchId != m_iColosseumMatchId || !m_iColosseumMatchId ||
		m_eColosseumPhase != COLOSSEUM_MATCH_PHASE::FINISHED)
	{
		return;
	}

	const auto found = m_PlayerIdBySessionId.find(sessionId);

	if (found == m_PlayerIdBySessionId.end() ||
		(std::ranges::find(m_PendingWorldTransfers, sessionId, &SERVER_WORLD_TRANSFER_REQUEST::iSessionId) !=
		 m_PendingWorldTransfers.end()))
	{
		return;
	}

	const auto& player = m_Players.at(found->second);
	SERVER_WORLD_TRANSFER_REQUEST transfer{};
	transfer.iSessionId = sessionId;
	transfer.eTargetWorldId = WORLD_ID::BERN;
	transfer.eCharacterClass = player.eCharacterClass;
	transfer.strNickName = player.strNickName;
	transfer.iVoiceType = player.iVoiceType;
	transfer.iHonorTitleId = player.iHonorTitleId;
	transfer.strAppearanceJson = player.strAppearanceJson;
	transfer.PartyBatchSessionIds.push_back(sessionId);
	transfer.strSpawnPlacementOverrideId = COLOSSEUM_QUEUE_NPC_PLACEMENT_ID;
	transfer.CarriedInventory = player.Inventory;
	transfer.CarriedPurse = player.Purse;
	m_PendingWorldTransfers.push_back(std::move(transfer));
}

bool CGameRoom::Has_ReachedTick(const uint32_t tick, uint32_t deadline)
{
	return static_cast<int32_t>(tick - deadline) >= 0;
}

// 호출 · CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_ColosseumMatch(const uint32_t tick)
{
	if (!m_iColosseumMatchId)
	{
		return;
	}

	// 판단 1. 로딩 중에는 예약된 좌석마다 실제 접속·준비 상태를 확인한다. 첫 플레이어가 도착했다는 이유로 아직 준비되지 않은 경기의 전투를 열지 않는다.
	if (m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::LOADING)
	{
		bool allReady = true;
		size_t present = 0u;

		for (auto& expected : m_ColosseumSessions)
		{
			if (!expected)
			{
				continue;
			}

			const auto found = m_PlayerIdBySessionId.find(expected);
			const bool ready = found != m_PlayerIdBySessionId.end() && m_Players.at(found->second).bColosseumReady;

			if (!ready && Has_ReachedTick(tick, m_iColosseumPhaseEnd))
			{
				if (const auto session = Find_Session(expected))
				{
					session->Request_Close();
				}

				expected = INVALID_SESSION_ID;
				continue;
			}

			++present;
			allReady = allReady && ready;
		}

		if (present && allReady)
		{
			m_eColosseumPhase = COLOSSEUM_MATCH_PHASE::RECRUITING;
			m_iColosseumPhaseStart = tick;
			m_iColosseumPhaseEnd = 0u;
			++m_iColosseumRevision;
			Try_StartColosseumEntry();
		}
	}
	else if (m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::ENTRY_COUNTDOWN && Has_ReachedTick(tick, m_iColosseumPhaseEnd))
	{
		m_eColosseumPhase = COLOSSEUM_MATCH_PHASE::INTRO;
		m_iColosseumPhaseStart = m_iColosseumPhaseEnd;
		m_iColosseumPhaseEnd += 258u;
		++m_iColosseumRevision;
	}
	else if (m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::INTRO && Has_ReachedTick(tick, m_iColosseumPhaseEnd))
	{
		m_eColosseumPhase = COLOSSEUM_MATCH_PHASE::COUNTDOWN;
		m_iColosseumPhaseStart = m_iColosseumPhaseEnd;
		m_iColosseumPhaseEnd += 300u;
		++m_iColosseumRevision;
	}
	else if (m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::COUNTDOWN && Has_ReachedTick(tick, m_iColosseumPhaseEnd))
	{
		m_eColosseumPhase = COLOSSEUM_MATCH_PHASE::PLAYING;
		m_iColosseumPhaseStart = m_iColosseumPhaseEnd;
		m_iColosseumPhaseEnd += 3600u;
		++m_iColosseumRevision;
	}
	else if (m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::PLAYING && Has_ReachedTick(tick, m_iColosseumPhaseEnd))
	{
		m_eColosseumPhase = COLOSSEUM_MATCH_PHASE::FINISHED;
		m_iColosseumPhaseStart = m_iColosseumPhaseEnd;
		m_iColosseumPhaseEnd = 0u;
		m_iColosseumWinnerTeam = m_iColosseumScores[0] == m_iColosseumScores[1]
									 ? COLOSSEUM_NO_TEAM
									 : (m_iColosseumScores[0] > m_iColosseumScores[1] ? 0u : 1u);
		++m_iColosseumRevision;
	}

	for (auto& [id, player] : m_Players)
	{
		player.bColosseumCombatActive = m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::PLAYING &&
										player.bColosseumParticipant && player.iColosseumMatchId == m_iColosseumMatchId;
		player.isCombatReady = player.bColosseumCombatActive;

		if (!player.bColosseumCombatActive)
		{
			// 판단 2. 아군 선택 중에도 인간 플레이어는 이동할 수 있다. 피해 허용 여부는 경기 단계가 결정한다.
			if (m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::RECRUITING && player.Is_Human())
			{
				continue;
			}

			player.hasMoveGoal = false;
			player.MovePath.clear();
			player.PendingCommand.Clear();
			player.Projectiles.clear();
			m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);

			if (player.iCurrentHp)
			{
				player.eAction = PLAYER_ACTION_STATE::NONE;
				player.iCurrentSkillId = 0u;
			}

			continue;
		}

		// 판단 3. 사망자의 예약 부활 틱이 지난 경우에만 팀 스폰 위치와 전투 상태를 함께 복원한다. 아직 기다리는 플레이어를 조기 부활시키지 않는다.
		if (!player.iCurrentHp && player.iColosseumRespawnTick && Has_ReachedTick(tick, player.iColosseumRespawnTick))
		{
			player.fPositionX = player.fColosseumSpawnX;
			player.fPositionY = player.fColosseumSpawnY;
			player.fPositionZ = player.fColosseumSpawnZ;
			player.fYawDegrees = player.fColosseumSpawnYaw;
			player.iCurrentHp = player.iMaximumHp;
			player.iCurrentResource = player.iMaximumResource;
			player.isCombatReady = true;
			player.eAction = PLAYER_ACTION_STATE::NONE;
			player.iCurrentSkillId = 0u;
			player.iActionStartTick = tick;
			player.fActionElapsedSeconds = 0.f;
			player.iColosseumRespawnTick = 0u;
			player.ActiveBuffs.clear();
			player.iShield = 0u;
			player.CooldownEndTickBySkillId.clear();
			player.hasMoveGoal = false;
			player.MovePath.clear();
			player.PendingCommand.Clear();
			player.TriggerMove = {};
			player.fKnockbackRemainingSeconds = player.fKnockbackSpeed = 0.f;
			player.iKnockdownEndTick = player.iHitReactionGraceEndTick = 0u;
			player.bPushOnlyHitReaction = false;
			player.iFearEndTick = 0u;
			player.strFearPresentationId.clear();
			player.iInvulnerableEndTick = player.iTimeStopEndTick = player.iHolyCharmProtectionEndTick = 0u;
			player.fFallVelocityY = player.fFallDeathPlaneY = 0.f;
			player.iFallDeathTick = 0u;
			player.iAppliedHitMask.reset();
			player.iSpawnedProjectileMask = 0u;
			player.HitWindowTargets.clear();
			player.hasAppliedSkillDamage = false;
			player.iComboStage = 0u;
			player.hasBufferedComboInput = false;
			player.Clear_Attachment();
			player.Clear_PatternBindStatus();
			player.Clear_SilenceStatus();
			player.Clear_SkillTarget();
			CPlayerSkillSystem::Reset_Gauges(player, m_GameplayCatalog);
		}
	}
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
void CGameRoom::Broadcast_ColosseumMatchState()
{
	Broadcast_ColosseumState();
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
void CGameRoom::Score_ColosseumKills(const uint32_t tick)
{
	// 판단 1. 실제 경기가 진행 중일 때만 사망을 처치 점수로 집계한다. 모집과 경기 종료 뒤의 정리 상태를 추가 득점으로 세지 않는다.
	if (!m_iColosseumMatchId || m_eColosseumPhase != COLOSSEUM_MATCH_PHASE::PLAYING)
	{
		return;
	}

	for (auto& [id, player] : m_Players)
	{
		if (!player.bColosseumParticipant || player.iCurrentHp || player.iColosseumRespawnTick)
		{
			continue;
		}

		const auto killer = m_Players.find(player.iColosseumKillerId);

		// 판단 2. 기록된 처치자가 실재하고 상대 팀일 때만 그 팀 점수와 개인 킬을 함께 올린다. 자신·같은 팀의 사망을 적 처치로 집계하지 않는다.
		if (killer != m_Players.end() && killer->second.iColosseumTeam < 2u &&
			killer->second.iColosseumTeam != player.iColosseumTeam)
		{
			++m_iColosseumScores[killer->second.iColosseumTeam];
			++killer->second.iColosseumKills;
			m_ColosseumRecentKills.push_back(
				{++m_iColosseumKillSequence,
				 tick,
				 killer->first,
				 id,
				 killer->second.iColosseumTeam,
				 player.iColosseumTeam,
				 killer->second.strNickName,
				 player.strNickName});

			if (m_ColosseumRecentKills.size() > MAX_COLOSSEUM_RECENT_KILLS)
			{
				m_ColosseumRecentKills.erase(m_ColosseumRecentKills.begin());
			}
		}

		player.iColosseumKillerId = INVALID_PLAYER_ID;
		player.iColosseumRespawnTick = tick + 90u;
		player.Projectiles.clear();
		m_CombatObjectRuntime.Cancel_Source(player.iNetEntityId);
	}
}

NS_END
