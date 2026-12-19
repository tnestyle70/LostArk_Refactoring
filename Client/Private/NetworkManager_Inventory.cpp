// Inventory 도메인의 typed 요청을 wire에 쓰고, 응답을 해당 소비자에 전달한다.
#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"

using namespace LostArk::Shared;

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_SetHonorTitle
// 연결된 상태에서 C2S_SET_HONOR_TITLE 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.

bool CNetworkManager::Send_SetHonorTitle(const uint32_t requestSequence, const LostArk::Shared::HONOR_TITLE_ID titleId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || !Is_Known_World_Id(m_eWorldId) || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_SET_HONOR_TITLE message{};
	message.iRequestSequence = requestSequence;
	message.eWorldId = m_eWorldId;
	message.iHonorTitleId = titleId;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_SET_HONOR_TITLE, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_HonorTitleResult
// m_HonorTitleResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_HonorTitleResult(LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT& result)
{
	// 판단 1. m_HonorTitleResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_HonorTitleResults.empty())
	{
		return false;
	}

	result = m_HonorTitleResults.front();
	m_HonorTitleResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugGiveItem
// 연결된 상태에서 C2S_DEBUG_GIVE_ITEM 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugGiveItem(
	const uint32_t requestSequence, const string_view itemId, const uint32_t quantity)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_DEBUG_GIVE_ITEM message{};
	message.iRequestSequence = requestSequence;
	message.strItemId = string{itemId};
	message.iQuantity = quantity;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_GIVE_ITEM, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_UseItem
// 연결된 상태에서 C2S_USE_ITEM 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_UseItem(const LostArk::Shared::C2S_USE_ITEM& message)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_USE_ITEM, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_BuyItems
// 연결된 상태에서 C2S_BUY_ITEMS 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_BuyItems(
	const uint32_t requestSequence,
	const string_view npcPlacementId,
	const vector<LostArk::Shared::SHOP_BASKET_ENTRY>& entries)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_BUY_ITEMS message{};
	message.iRequestSequence = requestSequence;
	message.strNpcPlacementId = string{npcPlacementId};
	message.Entries = entries;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_BUY_ITEMS, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_UpgradeEquipment
// 연결된 상태에서 C2S_UPGRADE_EQUIPMENT 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_UpgradeEquipment(const LostArk::Shared::C2S_UPGRADE_EQUIPMENT& request)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_UPGRADE_EQUIPMENT, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_CaptureCharacter
// 연결된 상태에서 C2S_CAPTURE_CHARACTER 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_CaptureCharacter(const uint32_t requestSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_CAPTURE_CHARACTER request{};
	request.iRequestSequence = requestSequence;
	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_CAPTURE_CHARACTER, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_RestoreCharacter
// 연결된 상태에서 C2S_RESTORE_CHARACTER 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_RestoreCharacter(
	const uint32_t requestSequence,
	const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items,
	const uint32_t silver,
	const uint32_t gold,
	const uint32_t honorTitleId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_RESTORE_CHARACTER message{};
	message.iRequestSequence = requestSequence;
	message.Items = items;
	message.iSilver = silver;
	message.iGold = gold;
	message.iHonorTitleId = honorTitleId;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_RESTORE_CHARACTER, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_SetEquipment
// 연결된 상태에서 C2S_SET_EQUIPMENT 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_SetEquipment(
	const uint32_t requestSequence,
	const LostArk::Shared::EQUIPMENT_SLOT slot,
	const bool bEquip,
	const string_view itemId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_SET_EQUIPMENT message{};
	message.iRequestSequence = requestSequence;
	message.eSlot = slot;
	message.bEquip = bEquip;
	message.strItemId = string{itemId};
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_SET_EQUIPMENT, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_RepairEquipment
// 연결된 상태에서 C2S_REPAIR_EQUIPMENT 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_RepairEquipment(const uint32_t requestSequence, const bool bAllSlots)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_REPAIR_EQUIPMENT message{};
	message.iRequestSequence = requestSequence;
	message.bAllSlots = bAllSlots;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_REPAIR_EQUIPMENT, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// reader에서 해석한 S2C_SET_HONOR_TITLE_RESULT 결과를 m_HonorTitleResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_SetHonorTitleResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_SET_HONOR_TITLE_RESULT result{};

	// 판단 1. m_HonorTitleResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_HonorTitleResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_SET_HONOR_TITLE_RESULT,
			"m_HonorTitleResults depth=" + std::to_string(m_HonorTitleResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_HonorTitleResults.push_back(result);
}

// reader에서 S2C_UPGRADE_EQUIPMENT_RESULT를 읽어 UPGRADE_EQUIPMENT_RESULT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_UpgradeEquipmentResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_UPGRADE_EQUIPMENT_RESULT result{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::UPGRADE_EQUIPMENT_RESULT;
	event.UpgradeEquipmentResult = result;
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_CAPTURE_CHARACTER_RESULT를 읽어 CAPTURE_CHARACTER_RESULT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_CaptureCharacterResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_CAPTURE_CHARACTER_RESULT result{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::CAPTURE_CHARACTER_RESULT;
	event.CaptureCharacterResult = std::move(result);
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_RESTORE_CHARACTER_RESULT를 읽어 RESTORE_CHARACTER_RESULT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_RestoreCharacterResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_RESTORE_CHARACTER_RESULT result{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::RESTORE_CHARACTER_RESULT;
	event.RestoreCharacterResult = result;
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_INVENTORY_SNAPSHOT를 읽어 INVENTORY_SNAPSHOT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_InventorySnapshot(LostArk::Shared::CPacketReader& reader)
{
	S2C_INVENTORY_SNAPSHOT snapshot{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, snapshot) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::INVENTORY_SNAPSHOT;
	event.InventorySnapshot = std::move(snapshot);
	Enqueue_ReplicationEvent(std::move(event));
}
