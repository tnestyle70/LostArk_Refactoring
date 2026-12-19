#include "PacketMessageFields.h"

NS_BEGIN(LostArk::Shared)

// 월드 입장, 승인과 거절
// PacketMessages.h에서 선언한 순서대로 송신과 수신을 한 쌍씩 확인한다.
using namespace PacketFields;

// 호출 · CNetworkManager::Send_EnterWorld(NetworkManager_Session.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_ENTER_WORLD& message)
{
	if (NETWORK_PROTOCOL_VERSION != message.iProtocolVersion || !Is_Known_World_Id(message.eWorldId))
	{
		return false;
	}

	//입장 요청에 기록하는 직업 ID는 부호 없는 1바이트다.
	const uint8_t rawCharacterClass = static_cast<uint8_t>(message.eCharacterClass);

	if (rawCharacterClass >= static_cast<uint8_t>(CHARACTER_CLASS_ID::END))
	{
		return false;
	}

	if (!Is_Valid_PlayerNickname(message.strNickName) || !Is_Valid_VoiceType(message.iVoiceType) ||
		!Is_Valid_PlayerAppearance(message.strAppearanceJson, message.eCharacterClass))
	{
		return false;
	}

	writer.Write_U16(message.iProtocolVersion);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));

	//입장 요청에 기록하는 직업 ID는 부호 없는 1바이트다.
	writer.Write_U8(rawCharacterClass);

	// 판단 1. 닉네임은 MAX_NICKNAME_BYTES 한도 안에서 입장 요청에 기록한다.
	if (!writer.Write_String(message.strNickName, MAX_NICKNAME_BYTES))
	{
		return false;
	}

	writer.Write_U8(message.iVoiceType);

	return writer.Write_String(message.strAppearanceJson, MAX_PLAYER_APPEARANCE_BYTES);
}

// 호출 · CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
bool Read_Message(CPacketReader& reader, C2S_ENTER_WORLD& message)
{
	uint16_t protocolVersion = {};
	uint16_t rawWorldId = {};
	uint8_t rawCharacterClass = {};
	string nickName;
	uint8_t voiceType = {};

	if (!reader.Read_U16(protocolVersion) || !reader.Read_U16(rawWorldId) ||
		NETWORK_PROTOCOL_VERSION != protocolVersion || !Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)))
	{
		return false;
	}

	//character class 예외처리
	if (!reader.Read_U8(rawCharacterClass))
	{
		return false;
	}

	if (rawCharacterClass >= static_cast<uint8_t>(CHARACTER_CLASS_ID::END))
	{
		return false;
	}

	// 판단 1. 입장 요청의 닉네임을 MAX_NICKNAME_BYTES 한도 안에서 읽은 뒤 허용된 이름인지 확인한다.
	if (!reader.Read_String(nickName, MAX_NICKNAME_BYTES))
	{
		return false;
	}

	if (!Is_Valid_PlayerNickname(nickName))
	{
		return false;
	}

	if (!reader.Read_U8(voiceType) || !Is_Valid_VoiceType(voiceType))
	{
		return false;
	}

	C2S_ENTER_WORLD decoded{};
	decoded.iProtocolVersion = protocolVersion;
	decoded.iVoiceType = voiceType;
	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);

	decoded.eCharacterClass = static_cast<CHARACTER_CLASS_ID>(rawCharacterClass);

	decoded.strNickName = move(nickName);

	if (!reader.Read_String(decoded.strAppearanceJson, MAX_PLAYER_APPEARANCE_BYTES) ||
		!Is_Valid_PlayerAppearance(decoded.strAppearanceJson, decoded.eCharacterClass))
	{
		return false;
	}

	//const라서 대입이 안 되는 상황?
	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_Accepted(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_ENTER_ACCEPTED& message)
{
	// 판단 1. 입장 승인도 같은 버전과 월드에 대한 응답이어야 이후 플레이어·엔티티 식별자를 사용할 수 있다.
	if (NETWORK_PROTOCOL_VERSION != message.iProtocolVersion || !Is_Known_World_Id(message.eWorldId) ||
		!Are_Valid_RequiredPinnedRevisions(message.ActiveGameplayRevision, message.RequiredPinnedGameplayRevisions))
	{
		return false;
	}

	//playerid가 유효한지 검사
	if (message.iPlayerId == INVALID_PLAYER_ID)
	{
		return false;
	}

	//netid가 유효한지 검사
	if (message.iNetEntityId == INVALID_NET_ENTITY_ID)
	{
		return false;
	}

	writer.Write_U16(message.iProtocolVersion);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));

	//playerid, netentityid를 u32로 기록
	writer.Write_U32(message.iPlayerId);
	writer.Write_U32(message.iNetEntityId);

	return Write_RequiredPinnedRevisions(
		writer,
		message.ActiveGameplayRevision,
		message.RequiredPinnedGameplayRevisions);
}

// 호출 · CNetworkManager::Handle_EnterAccepted(NetworkManager_Session.cpp)
bool Read_Message(CPacketReader& reader, S2C_ENTER_ACCEPTED& message)
{
	uint16_t protocolVersion = {};
	uint16_t rawWorldId = {};
	PLAYER_ID playerId = INVALID_PLAYER_ID;

	NET_ENTITY_ID netEntityId = INVALID_NET_ENTITY_ID;

	if (!reader.Read_U16(protocolVersion) || !reader.Read_U16(rawWorldId) ||
		NETWORK_PROTOCOL_VERSION != protocolVersion || !Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)))
	{
		return false;
	}

	if (!reader.Read_U32(playerId))
	{
		return false;
	}

	if (!reader.Read_U32(netEntityId))
	{
		return false;
	}

	GameplayDataRevision activeRevision{};
	vector<GameplayDataRevision> requiredPinnedRevisions;

	// 판단 1. 배정된 플레이어·엔티티와 유지할 게임 리비전 목록이 유효해야 입장이 승인된 상태로 넘긴다.
	if (playerId == 0 || netEntityId == 0 ||
		!Read_RequiredPinnedRevisions(reader, activeRevision, requiredPinnedRevisions))
	{
		return false;
	}

	S2C_ENTER_ACCEPTED decoded{};

	decoded.iProtocolVersion = protocolVersion;
	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);
	decoded.iPlayerId = playerId;
	decoded.iNetEntityId = netEntityId;
	decoded.ActiveGameplayRevision = activeRevision;
	decoded.RequiredPinnedGameplayRevisions = move(requiredPinnedRevisions);

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Send_EnterRejected(GameRoom_Replication.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_ENTER_REJECTED& message)
{
	// 판단 1. 입장 거절은 요청과 같은 프로토콜·월드 및 알려진 거절 사유로만 통지한다.
	if (NETWORK_PROTOCOL_VERSION != message.iProtocolVersion || !Is_Known_World_Id(message.eWorldId) ||
		ENTER_WORLD_REJECTION_REASON::ROOM_FULL != message.eReason)
	{
		return false;
	}

	writer.Write_U16(message.iProtocolVersion);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eReason));

	return true;
}

// 호출 · CNetworkManager::Handle_EnterRejected(NetworkManager_Session.cpp)
bool Read_Message(CPacketReader& reader, S2C_ENTER_REJECTED& message)
{
	uint16_t protocolVersion = 0;
	uint16_t rawWorldId = 0;
	uint8_t rawReason = 0;

	// 판단 1. 버전과 월드, 거절 사유를 함께 확인해 인식할 수 없는 번호를 사용자에게 보일 사유로 처리하지 않는다.
	if (!reader.Read_U16(protocolVersion) || !reader.Read_U16(rawWorldId) || !reader.Read_U8(rawReason) ||
		NETWORK_PROTOCOL_VERSION != protocolVersion || !Is_Known_World_Id(static_cast<WORLD_ID>(rawWorldId)) ||
		static_cast<uint8_t>(ENTER_WORLD_REJECTION_REASON::ROOM_FULL) != rawReason)
	{
		return false;
	}

	S2C_ENTER_REJECTED decoded{};
	decoded.iProtocolVersion = protocolVersion;
	decoded.eWorldId = static_cast<WORLD_ID>(rawWorldId);
	decoded.eReason = static_cast<ENTER_WORLD_REJECTION_REASON>(rawReason);
	message = decoded;

	return true;
}

NS_END
