// Party 도메인의 typed 요청을 wire에 쓰고, 응답을 해당 소비자에 전달한다.
#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include "LevelTransitionService.h"

using namespace LostArk::Shared;

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ConfirmNpcEntry
// 연결된 상태에서 C2S_CONFIRM_NPC_ENTRY 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.

bool CNetworkManager::Send_ConfirmNpcEntry(const uint32_t requestSequence, const string_view npcPlacementId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_CONFIRM_NPC_ENTRY message{};
	message.iRequestSequence = requestSequence;
	message.strNpcPlacementId = string{npcPlacementId};
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_CONFIRM_NPC_ENTRY, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_RaidEntryPropose
// 연결된 상태에서 C2S_RAID_ENTRY_PROPOSE 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_RaidEntryPropose(
	const uint32_t requestSequence, const string_view npcPlacementId, const LostArk::Shared::RAID_ENTRY_TARGET target)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_RAID_ENTRY_PROPOSE message{};
	message.iRequestSequence = requestSequence;
	message.strNpcPlacementId = string{npcPlacementId};
	message.eTarget = target;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_RAID_ENTRY_PROPOSE, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_RaidEntryRespond
// 연결된 상태에서 C2S_RAID_ENTRY_RESPOND 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_RaidEntryRespond(
	const uint32_t requestSequence, const uint32_t proposalId, const bool accepted)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_RAID_ENTRY_RESPOND message{};
	message.iRequestSequence = requestSequence;
	message.iProposalId = proposalId;
	message.bAccepted = accepted;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_RAID_ENTRY_RESPOND, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ColosseumQueueJoin
// 연결된 상태에서 C2S_COLOSSEUM_QUEUE_JOIN 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_ColosseumQueueJoin(const uint32_t requestSequence, const string_view npcPlacementId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_COLOSSEUM_QUEUE_JOIN message{};
	message.iRequestSequence = requestSequence;
	message.strNpcPlacementId = string{npcPlacementId};
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_COLOSSEUM_QUEUE_JOIN, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_GuideControl
// BERN에서만 C2S_GUIDE_CONTROL 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_GuideControl(const LostArk::Shared::C2S_GUIDE_CONTROL& request)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_eWorldId != WORLD_ID::BERN)
	{
		return false;
	}

	CPacketWriter writer;

	if (!Write_Message(writer, request))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_GUIDE_CONTROL, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ColosseumRecruit
// COLOSSEUM에서만 C2S_COLOSSEUM_RECRUIT 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_ColosseumRecruit(
	const uint32_t requestSequence, const uint64_t matchId, const LostArk::Shared::NET_ENTITY_ID mercenaryNetEntityId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_eWorldId != WORLD_ID::COLOSSEUM)
	{
		return false;
	}

	C2S_COLOSSEUM_RECRUIT message{requestSequence, matchId, mercenaryNetEntityId};
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_COLOSSEUM_RECRUIT, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ColosseumQueueLeave
// 연결된 상태에서 C2S_COLOSSEUM_QUEUE_LEAVE 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_ColosseumQueueLeave(const uint32_t requestSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_COLOSSEUM_QUEUE_LEAVE message{};
	message.iRequestSequence = requestSequence;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_COLOSSEUM_QUEUE_LEAVE, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ColosseumLoadReady
// COLOSSEUM에서만 C2S_COLOSSEUM_LOAD_READY 프레임으로 직렬화해 송신한다. matchId는 패킷의 iMatchId 필드에 기록한다.
bool CNetworkManager::Send_ColosseumLoadReady(const uint64_t matchId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_eWorldId != WORLD_ID::COLOSSEUM || !matchId)
	{
		return false;
	}

	C2S_COLOSSEUM_LOAD_READY message{};
	message.iMatchId = matchId;
	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, message) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_COLOSSEUM_LOAD_READY, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ColosseumReturn
// COLOSSEUM에서만 C2S_COLOSSEUM_RETURN 프레임으로 직렬화해 송신한다. matchId는 패킷의 iMatchId 필드에 기록한다.
bool CNetworkManager::Send_ColosseumReturn(const uint64_t matchId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_eWorldId != WORLD_ID::COLOSSEUM || !matchId)
	{
		return false;
	}

	C2S_COLOSSEUM_RETURN message{};
	message.iMatchId = matchId;
	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, message) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_COLOSSEUM_RETURN, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 마지막 콜로세움 서버 틱과 수신 후 경과 시간을 이용해 현재 경기 표시용 서버 틱을 추정한다.
double CNetworkManager::Get_ColosseumServerTick() const
{
	if (!m_ColosseumMatchState.iMatchId || !m_iColosseumStateReceivedMs)
	{
		return 0.0;
	}

	// The match publishes its clock at 30 Hz. A stalled connection must not run the
	// local clock indefinitely past the last authoritative sample.
	const auto elapsed = (std::min)(GetTickCount64() - m_iColosseumStateReceivedMs, 1000ull);

	return static_cast<double>(m_ColosseumMatchState.iServerTick) + static_cast<double>(elapsed) * 0.03;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_GateProgressPropose
// 연결된 상태에서 C2S_GATE_PROGRESS_PROPOSE 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_GateProgressPropose(
	const uint32_t requestSequence, const LostArk::Shared::GATE_PROGRESS_KIND kind)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || !Is_Known_World_Id(m_eWorldId))
	{
		return false;
	}

	C2S_GATE_PROGRESS_PROPOSE message{};
	message.iRequestSequence = requestSequence;
	message.eWorldId = m_eWorldId;
	message.eKind = kind;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_GATE_PROGRESS_PROPOSE, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_GateProgressRespond
// 연결된 상태에서 C2S_GATE_PROGRESS_RESPOND 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_GateProgressRespond(
	const uint32_t requestSequence, const uint32_t proposalId, const bool accepted)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_GATE_PROGRESS_RESPOND message{};
	message.iRequestSequence = requestSequence;
	message.iProposalId = proposalId;
	message.bAccepted = accepted;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_GATE_PROGRESS_RESPOND, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_GateProgressState
// m_GateProgressStates에서 가장 먼저 도착한 결과를 outState에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_GateProgressState(LostArk::Shared::S2C_GATE_PROGRESS_STATE& outState)
{
	// 판단 1. m_GateProgressStates에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_GateProgressStates.empty())
	{
		return false;
	}

	outState = m_GateProgressStates.front();
	m_GateProgressStates.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_ColosseumQueueState
// m_ColosseumQueueStates에서 가장 먼저 도착한 결과를 outState에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_ColosseumQueueState(LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE& outState)
{
	// 판단 1. m_ColosseumQueueStates에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_ColosseumQueueStates.empty())
	{
		return false;
	}

	outState = m_ColosseumQueueStates.front();
	m_ColosseumQueueStates.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_RaidMvpResult
// m_RaidMvpResults에서 가장 먼저 도착한 결과를 outResult에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_RaidMvpResult(LostArk::Shared::S2C_RAID_MVP_RESULT& outResult)
{
	// 판단 1. m_RaidMvpResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_RaidMvpResults.empty())
	{
		return false;
	}

	outResult = std::move(m_RaidMvpResults.front());
	m_RaidMvpResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ReturnToBern
// 연결된 상태에서 C2S_RETURN_TO_BERN 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_ReturnToBern(const uint32_t requestSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_RETURN_TO_BERN message{};
	message.iRequestSequence = requestSequence;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_RETURN_TO_BERN, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_PartyInvite
// 연결된 상태에서 C2S_PARTY_INVITE 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_PartyInvite(
	const uint32_t requestSequence, const LostArk::Shared::NET_ENTITY_ID targetNetEntityId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_PARTY_INVITE message{};
	message.iRequestSequence = requestSequence;
	message.iTargetNetEntityId = targetNetEntityId;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_PARTY_INVITE, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_PartyInviteRespond
// 연결된 상태에서 C2S_PARTY_INVITE_RESPOND 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_PartyInviteRespond(
	const uint32_t requestSequence, const LostArk::Shared::NET_ENTITY_ID fromNetEntityId, const bool accepted)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_PARTY_INVITE_RESPOND message{};
	message.iRequestSequence = requestSequence;
	message.iFromNetEntityId = fromNetEntityId;
	message.bAccepted = accepted;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_PARTY_INVITE_RESPOND, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_RoomPing
// 연결된 상태에서 C2S_ROOM_PING 프레임으로 직렬화해 송신한다. sequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_RoomPing(uint32_t sequence, float x, float y, float z)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_ROOM_PING request;
	request.iClientSequence = sequence;
	request.eWorldId = m_eWorldId;
	request.fPositionX = x;
	request.fPositionY = y;
	request.fPositionZ = z;
	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_ROOM_PING, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_RoomPing
// m_RoomPings에서 가장 먼저 도착한 결과를 ping에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_RoomPing(LostArk::Shared::S2C_ROOM_PING& ping)
{
	// 판단 1. m_RoomPings에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_RoomPings.empty())
	{
		return false;
	}

	ping = m_RoomPings.front();
	m_RoomPings.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_SendChat
// 연결된 상태에서 C2S_CHAT 프레임으로 직렬화해 송신한다. text는 패킷의 strText 필드에 기록한다.
bool CNetworkManager::Send_Chat(const string& text)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_CHAT message{};
	message.strText = text;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_CHAT, payloadWriter.Get_Buffer(), frameBytes) && Send_All(frameBytes);
}

// reader에서 S2C_PARTY_INVITE_RECEIVED를 읽어 PARTY_INVITE_RECEIVED 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_PartyInviteReceived(LostArk::Shared::CPacketReader& reader)
{
	S2C_PARTY_INVITE_RECEIVED received{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, received) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::PARTY_INVITE_RECEIVED;
	event.PartyInviteReceived = std::move(received);
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_PARTY_ROSTER를 읽어 PARTY_ROSTER 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_PartyRoster(LostArk::Shared::CPacketReader& reader)
{
	S2C_PARTY_ROSTER roster{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, roster) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::PARTY_ROSTER;
	event.PartyRoster = std::move(roster);
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_PARTY_TRANSFER_RESULT를 읽어 PARTY_TRANSFER_RESULT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_PartyTransferResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_PARTY_TRANSFER_RESULT result{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0 != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_PARTY_TRANSFER_RESULT,
			"S2C_PARTY_TRANSFER_RESULT payload decode or trailing-byte validation failed.");
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::PARTY_TRANSFER_RESULT;
	event.PartyTransferResult = result;
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_RAID_ENTRY_PROMPT를 읽어 RAID_ENTRY_PROMPT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_RaidEntryPrompt(LostArk::Shared::CPacketReader& reader)
{
	S2C_RAID_ENTRY_PROMPT prompt{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, prompt) || 0 != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_RAID_ENTRY_PROMPT,
			"S2C_RAID_ENTRY_PROMPT payload decode or trailing-byte validation failed.");
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::RAID_ENTRY_PROMPT;
	event.RaidEntryPrompt = std::move(prompt);
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 해석한 S2C_COLOSSEUM_QUEUE_STATE 결과를 m_ColosseumQueueStates에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_ColosseumQueueState(LostArk::Shared::CPacketReader& reader)
{
	S2C_COLOSSEUM_QUEUE_STATE state{};

	// 판단 1. m_ColosseumQueueStates.push_back 호출에 필요한 state의 조건을 먼저 확인한다. !Read_Message(reader, state) ||
	// 0u != reader.Get_RemainingSize()인 경우에는 이 호출을 끝낸다.
	if (!Read_Message(reader, state) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_COLOSSEUM_QUEUE_STATE,
			"S2C_COLOSSEUM_QUEUE_STATE payload decode or trailing-byte validation failed.");
		return;
	}

	if (m_ColosseumQueueStates.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_COLOSSEUM_QUEUE_STATE,
			"m_ColosseumQueueStates depth=" + std::to_string(m_ColosseumQueueStates.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_ColosseumQueueStates.push_back(state);
}

// S2C_COLOSSEUM_MATCH_FOUND 본문을 reader에서 읽는다. 디코딩 실패나 뒤에 남은 바이트는 프로토콜 오류로 처리한다.
void CNetworkManager::Handle_ColosseumMatchFound(LostArk::Shared::CPacketReader& reader)
{
	S2C_COLOSSEUM_MATCH_FOUND match{};

	// 판단 1. Set_ColosseumMatch 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, match) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_COLOSSEUM_MATCH_FOUND,
			"S2C_COLOSSEUM_MATCH_FOUND payload decode or trailing-byte validation failed.");
		return;
	}

	// Stored directly (not through the replication queue): it must survive the world
	// transfer that follows, which clears every typed queue on ENTER_ACCEPTED.
	Client::CLevelTransitionService::Set_ColosseumMatch(match);
}

// S2C_COLOSSEUM_MATCH_STATE 본문을 reader에서 읽는다. 디코딩 실패나 뒤에 남은 바이트는 프로토콜 오류로 처리한다.
void CNetworkManager::Handle_ColosseumMatchState(LostArk::Shared::CPacketReader& reader)
{
	S2C_COLOSSEUM_MATCH_STATE state{};

	// 판단 1. 메시지 본문이 모두 해석되어도 남은 바이트가 있으면 이 패킷 형식과 일치하지 않는다. 읽기와 전체 소비가 모두 성공한 경우에만 다음 단계로 넘긴다.
	if (!Read_Message(reader, state) || reader.Get_RemainingSize() != 0u || m_eWorldId != WORLD_ID::COLOSSEUM)
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_COLOSSEUM_MATCH_STATE,
			"Invalid Colosseum match state or target world.");
		return;
	}

	if (m_ColosseumMatchState.iMatchId == state.iMatchId && state.iServerTick < m_ColosseumMatchState.iServerTick)
	{
		return;
	}

	m_ColosseumMatchState = std::move(state);
	m_iColosseumStateReceivedMs = GetTickCount64();
}

// reader에서 해석한 S2C_GATE_PROGRESS_STATE 결과를 m_GateProgressStates에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_GateProgressState(LostArk::Shared::CPacketReader& reader)
{
	S2C_GATE_PROGRESS_STATE state{};

	// 판단 1. m_GateProgressStates.push_back 호출에 필요한 state의 조건을 먼저 확인한다. !Read_Message(reader, state) ||
	// 0u != reader.Get_RemainingSize()인 경우에는 이 호출을 끝낸다.
	if (!Read_Message(reader, state) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_GATE_PROGRESS_STATE,
			"S2C_GATE_PROGRESS_STATE payload decode or trailing-byte validation failed.");
		return;
	}

	if (state.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_GateProgressStates.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_GATE_PROGRESS_STATE,
			"m_GateProgressStates depth=" + std::to_string(m_GateProgressStates.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_GateProgressStates.push_back(state);
}

// reader에서 해석한 S2C_RAID_MVP_RESULT 결과를 m_RaidMvpResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_RaidMvpResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_RAID_MVP_RESULT result{};

	// 판단 1. m_RaidMvpResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_RAID_MVP_RESULT,
			"S2C_RAID_MVP_RESULT payload decode or trailing-byte validation failed.");
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	// 판단 2. m_RaidMvpResults.push_back 호출에 필요한 m_RaidMvpResults의 조건을 먼저 확인한다. m_RaidMvpResults.size() >=
	// MAX_REVISION_CONTROL_QUEUE인 경우에는 이 호출을 끝낸다.
	if (m_RaidMvpResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_RAID_MVP_RESULT,
			"m_RaidMvpResults depth=" + std::to_string(m_RaidMvpResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_RaidMvpResults.push_back(std::move(result));
}

// reader에서 S2C_RAID_ENTRY_VOTE를 읽어 RAID_ENTRY_VOTE 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_RaidEntryVote(LostArk::Shared::CPacketReader& reader)
{
	S2C_RAID_ENTRY_VOTE vote{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, vote) || 0 != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_RAID_ENTRY_VOTE,
			"S2C_RAID_ENTRY_VOTE payload decode or trailing-byte validation failed.");
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::RAID_ENTRY_VOTE;
	event.RaidEntryVote = vote;
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 해석한 S2C_ROOM_PING 결과를 m_RoomPings에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_RoomPing(LostArk::Shared::CPacketReader& reader)
{
	S2C_ROOM_PING ping{};

	// 판단 1. m_RoomPings.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (!Read_Message(reader, ping) || reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_ROOM_PING,
			"Room ping payload decode or trailing-byte validation failed.");
		return;
	}

	if (ping.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_RoomPings.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_ROOM_PING,
			"Room ping queue overflow.");
		return;
	}

	m_RoomPings.push_back(ping);
}

// reader에서 S2C_GUIDE_PROMPT를 읽어 GUIDE_PROMPT 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_GuidePrompt(LostArk::Shared::CPacketReader& reader)
{
	S2C_GUIDE_PROMPT message{};

	// 판단 1. 메시지 본문이 모두 해석되어도 남은 바이트가 있으면 이 패킷 형식과 일치하지 않는다. 읽기와 전체 소비가 모두 성공한 경우에만 다음 단계로 넘긴다.
	if (!Read_Message(reader, message) || reader.Get_RemainingSize() != 0u)
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_GUIDE_PROMPT,
			"Guide payload decode or trailing-byte validation failed.");
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::GUIDE_PROMPT;
	event.GuidePrompt = std::move(message);
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_GUIDE_STATE를 읽어 GUIDE_STATE 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_GuideState(LostArk::Shared::CPacketReader& reader)
{
	S2C_GUIDE_STATE message{};

	// 판단 1. 메시지 본문이 모두 해석되어도 남은 바이트가 있으면 이 패킷 형식과 일치하지 않는다. 읽기와 전체 소비가 모두 성공한 경우에만 다음 단계로 넘긴다.
	if (!Read_Message(reader, message) || reader.Get_RemainingSize() != 0u)
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_MESSAGE_DECODE_FAILED,
			PACKET_TYPE::S2C_GUIDE_STATE,
			"Guide payload decode or trailing-byte validation failed.");
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::GUIDE_STATE;
	event.GuideState = std::move(message);
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_CHAT를 읽어 CHAT_RECEIVED 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_Chat(LostArk::Shared::CPacketReader& reader)
{
	S2C_CHAT chat{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, chat) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::CHAT_RECEIVED;
	event.ChatReceived = std::move(chat);
	Enqueue_ReplicationEvent(std::move(event));
}
