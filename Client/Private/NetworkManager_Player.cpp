// Player 도메인의 typed 요청을 wire에 쓰고, 응답을 해당 소비자에 전달한다.
#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"

using namespace LostArk::Shared;

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_VehicleFlightInput
// 연결된 상태에서 C2S_MOVE 프레임으로 직렬화해 송신한다. sequence는 패킷의 iClientSequence 필드에 기록한다.

bool CNetworkManager::Send_VehicleFlightInput(uint32_t sequence, float x, float z, float vertical)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_MOVE message{};
	message.iClientSequence = sequence;
	message.eIntent = PLAYER_MOVE_INTENT::VEHICLE_FLIGHT;
	message.fGoalX = x;
	message.fGoalZ = z;
	message.fVerticalInput = vertical;
	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, message) && Build_Packet_Frame(PACKET_TYPE::C2S_MOVE, writer.Get_Buffer(), frame) &&
		   Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_MoveGoal
// 연결된 상태에서 C2S_MOVE 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_MoveGoal(uint32_t clientSequence, float goalX, float goalZ)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_MOVE message{};

	message.iClientSequence = clientSequence;
	message.fGoalX = goalX;
	message.fGoalZ = goalZ;

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_MOVE, payloadWriter.Get_Buffer(), frameBytes))
	{
		return false;
	}

	return Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_UseSkill
// 연결된 상태에서 C2S_USE_SKILL 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_UseSkill(
	const uint32_t clientSequence, const LostArk::Shared::SKILL_ID skillId, const float aimX, const float aimZ)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_USE_SKILL message{};
	message.iClientSequence = clientSequence;
	message.iSkillId = skillId;
	message.fAimX = aimX;
	message.fAimZ = aimZ;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_USE_SKILL, payloadWriter.Get_Buffer(), frameBytes))
	{
		return false;
	}

	return Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_UseGroundTargetSkill
// 연결된 상태에서 C2S_USE_SKILL 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_UseGroundTargetSkill(
	const uint32_t clientSequence, const LostArk::Shared::SKILL_ID skillId, const float targetX, const float targetZ)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_USE_SKILL message{};
	message.iClientSequence = clientSequence;
	message.iSkillId = skillId;
	message.eTargetIntent = SKILL_TARGET_INTENT_KIND::GROUND_POINT;
	message.fAimX = targetX;
	message.fAimZ = targetZ;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_USE_SKILL, payloadWriter.Get_Buffer(), frameBytes))
	{
		return false;
	}

	return Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ReleaseSkill
// 연결된 상태에서 C2S_RELEASE_SKILL 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_ReleaseSkill(const uint32_t clientSequence, const LostArk::Shared::SKILL_ID skillId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_RELEASE_SKILL message{};
	message.iClientSequence = clientSequence;
	message.iSkillId = skillId;

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_RELEASE_SKILL, payloadWriter.Get_Buffer(), frameBytes))
	{
		return false;
	}

	return Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_SkillAim
// 연결된 상태에서 C2S_UPDATE_SKILL_AIM 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_SkillAim(
	const uint32_t clientSequence, const LostArk::Shared::SKILL_ID skillId, const float aimX, const float aimZ)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_UPDATE_SKILL_AIM message{};
	message.iClientSequence = clientSequence;
	message.iSkillId = skillId;
	message.fAimX = aimX;
	message.fAimZ = aimZ;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_UPDATE_SKILL_AIM, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_EstherSkill
// 연결된 상태에서 C2S_USE_ESTHER_SKILL 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_EstherSkill(
	const uint32_t clientSequence, const uint8_t slotIndex, const float aimX, const float aimZ)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_USE_ESTHER_SKILL message{};
	message.iClientSequence = clientSequence;
	message.iSlotIndex = slotIndex;
	message.fAimX = aimX;
	message.fAimZ = aimZ;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_USE_ESTHER_SKILL, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_UseSquareHole
// 연결된 상태에서 C2S_USE_SQUAREHOLE 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_UseSquareHole(const uint32_t clientSequence, const uint16_t holeId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_USE_SQUAREHOLE message{};
	message.iClientSequence = clientSequence;
	message.iSquareHoleId = holeId;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_USE_SQUAREHOLE, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_RevivePlayer
// 연결된 상태에서 C2S_REVIVE_PLAYER 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_RevivePlayer(const uint32_t clientSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_REVIVE_PLAYER message{};
	message.iClientSequence = clientSequence;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_REVIVE_PLAYER, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_SetVehicleRiding
// 연결된 상태에서 C2S_SET_VEHICLE_RIDING 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_SetVehicleRiding(const uint32_t requestSequence, const LostArk::Shared::VEHICLE_ID vehicleId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || !Is_Known_World_Id(m_eWorldId) || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_SET_VEHICLE_RIDING message{};
	message.iRequestSequence = requestSequence;
	message.eWorldId = m_eWorldId;
	message.iVehicleId = vehicleId;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_SET_VEHICLE_RIDING, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_InteractionSlot
// KOUKUSAYDON_ARENA에서만 C2S_INTERACTION_SLOT 프레임으로 직렬화해 송신한다. sequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_InteractionSlot(uint32_t sequence, LostArk::Shared::INTERACTION_SLOT slot)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_INTERACTION_SLOT message{};
	message.iRequestSequence = sequence;
	message.eWorldId = m_eWorldId;
	message.eSlot = slot;

	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_INTERACTION_SLOT, writer.Get_Buffer(), frame))
	{
		return false;
	}

	return Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_VehicleRidingResult
// m_VehicleRidingResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_VehicleRidingResult(LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT& result)
{
	// 판단 1. m_VehicleRidingResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_VehicleRidingResults.empty())
	{
		return false;
	}

	result = m_VehicleRidingResults.front();
	m_VehicleRidingResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_ChangeCharacterClass
// 연결된 상태에서 C2S_CHANGE_CHARACTER_CLASS 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_ChangeCharacterClass(const uint32_t clientSequence, const CHARACTER_CLASS_ID characterClass)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_CHANGE_CHARACTER_CLASS message{};
	message.iClientSequence = clientSequence;
	message.eCharacterClass = characterClass;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_CHANGE_CHARACTER_CLASS, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_InteractTrigger
// 연결된 상태에서 C2S_INTERACT_TRIGGER 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_InteractTrigger(const uint32_t requestSequence, const string_view triggerPlacementId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_INTERACT_TRIGGER message{};
	message.iRequestSequence = requestSequence;
	message.strTriggerPlacementId = string{triggerPlacementId};
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_INTERACT_TRIGGER, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Consume_ClassChangeResults
// m_CharacterClassChangeResults에서 가장 먼저 도착한 결과를 message에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_CharacterClassChangeResult(
	LostArk::Shared::S2C_CHARACTER_CLASS_CHANGE_RESULT& message)
{
	// 판단 1. m_CharacterClassChangeResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_CharacterClassChangeResults.empty())
	{
		return false;
	}

	message = std::move(m_CharacterClassChangeResults.front());
	m_CharacterClassChangeResults.pop_front();

	return true;
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_PLAYER_SPAWNED를 읽어 PLAYER_SPAWNED 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_PlayerSpawned(LostArk::Shared::CPacketReader& reader)
{
	S2C_PLAYER_SPAWNED spawned{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, spawned) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	//Client Replication Event
	if (spawned.iPlayerId == m_iLocalPlayerId && spawned.iNetEntityId == m_iLocalNetEntityId &&
		std::isfinite(spawned.fPositionX) && std::isfinite(spawned.fPositionY) && std::isfinite(spawned.fPositionZ) &&
		std::isfinite(spawned.fYawDegrees))
	{
		m_LocalSpawn = spawned;
		m_hasLocalSpawn = true;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::PLAYER_SPAWNED;
	event.PlayerSpawned = std::move(spawned);

	Enqueue_ReplicationEvent(std::move(event));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 해석한 S2C_SET_VEHICLE_RIDING_RESULT 결과를 m_VehicleRidingResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_SetVehicleRidingResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_SET_VEHICLE_RIDING_RESULT result{};

	// 판단 1. m_VehicleRidingResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	// 판단 2. m_VehicleRidingResults.push_back 호출에 필요한 m_VehicleRidingResults의 조건을 먼저 확인한다.
	// m_VehicleRidingResults.size() >= MAX_REVISION_CONTROL_QUEUE인 경우에는 이 호출을 끝낸다.
	if (m_VehicleRidingResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_SET_VEHICLE_RIDING_RESULT,
			"m_VehicleRidingResults depth=" + std::to_string(m_VehicleRidingResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_VehicleRidingResults.push_back(result);
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 해석한 S2C_CHARACTER_CLASS_CHANGE_RESULT 결과를 m_CharacterClassChangeResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_CharacterClassChangeResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_CHARACTER_CLASS_CHANGE_RESULT result{};

	// 판단 1. m_CharacterClassChangeResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을
	// 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (CHARACTER_CLASS_CHANGE_RESULT::ACCEPTED == result.eResult)
	{
		m_eLocalCharacterClass = result.eActiveClass;

		if (m_hasLocalSpawn)
		{
			m_LocalSpawn.eCharacterClass = result.eActiveClass;
		}
	}

	m_CharacterClassChangeResults.push_back(std::move(result));
}

// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
// reader에서 S2C_PLAYER_DESPAWNED를 읽어 PLAYER_DESPAWNED 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_PlayerDespawned(LostArk::Shared::CPacketReader& reader)
{
	S2C_PLAYER_DESPAWNED despawned{};

	// 판단 1. event.eType 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, despawned) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (despawned.iNetEntityId == m_iLocalNetEntityId)
	{
		m_hasLocalSpawn = false;
		m_LocalSpawn = {};
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::PLAYER_DESPAWNED;
	event.PlayerDespawned = despawned;
	Enqueue_ReplicationEvent(std::move(event));
}
