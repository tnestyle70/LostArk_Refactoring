#include "PacketMessageFields.h"

NS_BEGIN(LostArk::Shared)

// 파티, 매칭, 투표와 레이드 결과
// PacketMessages.h에서 선언한 순서대로 송신과 수신을 한 쌍씩 확인한다.
using namespace PacketFields;

NS_BEGIN(PacketFields)

// 호출 · Read_Message, Write_Message
bool Is_Valid_ColosseumMatch(const S2C_COLOSSEUM_MATCH_FOUND& match)
{
	// 판단 1. 매칭 ID에 비어 있지 않은 참가자 목록이 연결되고 정원 안에 들어야 실제 경기 명단으로 쓸 수 있다.
	if (0u == match.iMatchId || match.Participants.empty() || match.Participants.size() > MAX_COLOSSEUM_MATCH_PLAYERS ||
		match.iLocalIndex >= match.Participants.size())
	{
		return false;
	}

	for (const COLOSSEUM_MATCH_PARTICIPANT& participant : match.Participants)
	{
		if (!Is_Valid_PlayerNickname(participant.strNickname) ||
			!Is_Known_Character_Class(participant.eCharacterClass) || participant.iTeam > 1u)
		{
			return false;
		}
	}

	return true;
}

// 호출 · Read_Message, Write_Message
bool ValidColosseumState(const S2C_COLOSSEUM_MATCH_STATE& state)
{
	// 판단 1. 경기 식별자와 상태 리비전이 있어야 여러 통지 중 현재 단계를 구별한다. 없는 경기나 알 수 없는 단계는 거절한다.
	if (!state.iMatchId || !state.iRevision || state.ePhase >= COLOSSEUM_MATCH_PHASE::END ||
		(state.iWinnerTeam > 1u && state.iWinnerTeam != COLOSSEUM_NO_TEAM) || state.iWinningTeam != state.iWinnerTeam ||
		(state.ePhase != COLOSSEUM_MATCH_PHASE::FINISHED && state.iWinnerTeam != COLOSSEUM_NO_TEAM) ||
		state.Players.empty() || state.Players.size() > MAX_COLOSSEUM_STATE_PLAYERS || !state.iExpectedPlayers ||
		state.iExpectedPlayers > MAX_COLOSSEUM_COMBAT_PLAYERS || state.Participants.size() > state.iExpectedPlayers ||
		state.RecentKills.size() > MAX_COLOSSEUM_RECENT_KILLS)
	{
		return false;
	}

	size_t teamParticipants[2]{};

	for (size_t index = 0; index < state.Players.size(); ++index)
	{
		const auto& row = state.Players[index];

		if (!row.iPlayerId || !row.iNetEntityId || row.iTeam > 1u)
		{
			return false;
		}

		if (row.bParticipant && ++teamParticipants[row.iTeam] > 4u)
		{
			return false;
		}

		for (size_t prior = 0; prior < index; ++prior)
		{
			if (state.Players[prior].iNetEntityId == row.iNetEntityId ||
				state.Players[prior].iPlayerId == row.iPlayerId)
			{
				return false;
			}
		}
	}

	if (teamParticipants[0] + teamParticipants[1] != state.Participants.size())
	{
		return false;
	}

	uint8_t seats = 0u;

	for (const auto& row : state.Participants)
	{
		if (!row.bParticipant || !row.iPlayerId || !row.iNetEntityId ||
			row.iArrivalIndex >= MAX_COLOSSEUM_COMBAT_PLAYERS || row.iTeam != row.iArrivalIndex % 2u ||
			(seats & (1u << row.iArrivalIndex)))
		{
			return false;
		}

		seats |= static_cast<uint8_t>(1u << row.iArrivalIndex);
		bool foundPlayer = false;

		for (const auto& other : state.Players)
		{
			if (other.iNetEntityId == row.iNetEntityId && other.iPlayerId == row.iPlayerId &&
				other.iTeam == row.iTeam && other.bParticipant)
			{
				foundPlayer = true;
				break;
			}
		}

		if (!foundPlayer)
		{
			return false;
		}

		for (const auto& other : state.Participants)
		{
			if (&row != &other && (row.iPlayerId == other.iPlayerId || row.iNetEntityId == other.iNetEntityId))
			{
				return false;
			}
		}
	}

	uint32_t previousSequence = 0u;

	for (const auto& kill : state.RecentKills)
	{
		if (kill.iSequence <= previousSequence || !kill.iKillerId || !kill.iVictimId ||
			kill.iKillerId == kill.iVictimId || kill.iKillerTeam > 1u || kill.iVictimTeam > 1u ||
			kill.iKillerTeam == kill.iVictimTeam || static_cast<int32_t>(state.iServerTick - kill.iServerTick) < 0 ||
			!Is_Valid_PlayerNickname(kill.strKillerNickname) || !Is_Valid_PlayerNickname(kill.strVictimNickname))
		{
			return false;
		}

		previousSequence = kill.iSequence;
	}

	return true;
}

// 호출 · Write_Message
void WriteColosseumPlayer(CPacketWriter& writer, const COLOSSEUM_MATCH_PLAYER_STATE& row)
{
	writer.Write_U32(row.iNetEntityId);
	writer.Write_U8(row.iTeam);
	// 판단 1. 참가 여부는 플랫폼의 bool 메모리 표현을 쓰지 않고 0 또는 1 한 바이트로 기록해 양쪽이 같은 선수를 참가자로 분류하게 한다.
	writer.Write_U8(row.bParticipant ? 1u : 0u);
	writer.Write_U32(row.iPlayerId);
	writer.Write_U8(row.iArrivalIndex);
	writer.Write_U8(row.bReady ? 1u : 0u);
	writer.Write_U32(row.iKills);
}

// 호출 · Read_Message
bool ReadColosseumPlayer(CPacketReader& reader, COLOSSEUM_MATCH_PLAYER_STATE& row)
{
	uint8_t participant = 0u, ready = 0u;

	// 판단 1. 네트워크 ID·팀·참가 여부를 비롯한 선수 상태를 끝까지 읽고 값의 범위를 확인해야 매치 한 행으로 쓸 수 있다.
	if (!reader.Read_U32(row.iNetEntityId) || !reader.Read_U8(row.iTeam) || !reader.Read_U8(participant) ||
		participant > 1u || !reader.Read_U32(row.iPlayerId) || !reader.Read_U8(row.iArrivalIndex) ||
		!reader.Read_U8(ready) || ready > 1u || !reader.Read_U32(row.iKills))
	{
		return false;
	}

	row.bParticipant = participant != 0u;
	row.bReady = ready != 0u;

	return true;
}

// 명단의 실제 제어 종류와 복제할 직업·닉네임을 함께 확인한다.
static bool Is_ValidRosterMember(const PARTY_ROSTER_MEMBER& member, PLAYER_CONTROL_KIND kind)
{
	return member.iNetEntityId != INVALID_NET_ENTITY_ID && Is_Valid_PlayerNickname(member.strNickname) &&
		   Is_Known_Character_Class(member.eCharacterClass) && member.eControlKind == kind;
}

// 호출 · Read_Message, Write_Message
bool ValidRoster(const S2C_PARTY_ROSTER& roster)
{
	// 판단 1. 가이드를 동반한 명단에도 전체 자리 제한이 적용된다. 가이드 정보를 붙이기 전에 사람과 동반자의 구성을 검사한다.
	if (roster.Members.size() > MAX_PARTY_MEMBERS || (roster.GuideCompanion && roster.Members.empty()))
	{
		return false;
	}

	size_t mercenaries = 0u;

	for (size_t index = 0; index < roster.Members.size(); ++index)
	{
		const bool mercenary = roster.Members[index].eControlKind == PLAYER_CONTROL_KIND::COLOSSEUM_MERCENARY_AI;

		if (!Is_ValidRosterMember(
				roster.Members[index],
				mercenary ? PLAYER_CONTROL_KIND::COLOSSEUM_MERCENARY_AI : PLAYER_CONTROL_KIND::HUMAN))
		{
			return false;
		}

		if (mercenary)
		{
			++mercenaries;
		}

		for (size_t prior = 0; prior < index; ++prior)
		{
			if (roster.Members[prior].iNetEntityId == roster.Members[index].iNetEntityId)
			{
				return false;
			}
		}

		if (roster.GuideCompanion && roster.GuideCompanion->iNetEntityId == roster.Members[index].iNetEntityId)
		{
			return false;
		}
	}

	if (mercenaries && (mercenaries > 4u || roster.Members.size() - mercenaries > 2u || roster.GuideCompanion))
	{
		return false;
	}

	return !roster.GuideCompanion || Is_ValidRosterMember(*roster.GuideCompanion, PLAYER_CONTROL_KIND::GUIDE_AI);
}

// 호출 · Read_Message, Write_Message
bool ValidRoomPingPoint(float x, float y, float z)
{
	return isfinite(x) && isfinite(y) && isfinite(z) && abs(x) <= 1000000.f && abs(y) <= 1000000.f &&
		   abs(z) <= 1000000.f;
}

// 호출 · Read_Message, Write_Message
bool ValidGuidePrompt(const S2C_GUIDE_PROMPT& value)
{
	return value.iGuideNetEntityId != INVALID_NET_ENTITY_ID && value.iEventSequence != 0u && value.iRevision != 0u &&
		   Is_Valid_StableId(value.strPromptId, false) && ValidGuideText(value.strText, MAX_GUIDE_PROMPT_TEXT_BYTES) &&
		   value.iDurationMs >= 1000u && value.iDurationMs <= 20000u;
}

// 호출 · Read_Message, Write_Message
bool ValidGuideState(const S2C_GUIDE_STATE& value)
{
	return value.iGuideNetEntityId != INVALID_NET_ENTITY_ID && value.iRevision != 0u && value.iContext <= 15u &&
		   value.iAction <= 15u && isfinite(value.fFollowScore) && isfinite(value.fEvadeScore) &&
		   isfinite(value.fCombatScore) && isfinite(value.fThreat) && value.fThreat >= 0.f &&
		   isfinite(value.fAnchorDistance) && value.fAnchorDistance >= 0.f && isfinite(value.fHpRatio) &&
		   value.fHpRatio >= 0.f && value.fHpRatio <= 1.f && ValidGuideText(value.strReason, 512u, true) &&
		   Is_Valid_StableId(value.strComboId, true);
}

NS_END

// 호출 · CNetworkManager::Send_ConfirmNpcEntry(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_CONFIRM_NPC_ENTRY& message)
{
	// 판단 1. 입장을 확인한 NPC를 배치 ID로 구분한다. 요청 순번과 길이 제한 안의 식별자가 필요하다.
	if (0u == message.iRequestSequence || message.strNpcPlacementId.empty() ||
		message.strNpcPlacementId.size() > MAX_NPC_PLACEMENT_ID_BYTES)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!writer.Write_String(message.strNpcPlacementId, MAX_NPC_PLACEMENT_ID_BYTES))
	{
		return false;
	}

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_CONFIRM_NPC_ENTRY 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ConfirmNpcEntry가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_CONFIRM_NPC_ENTRY& message)
{
	C2S_CONFIRM_NPC_ENTRY decoded{};

	// 판단 1. NPC 배치를 빠뜨린 입장 확인은 어느 상호작용에 대한 것인지 구별할 수 없어 거절한다.
	if (!reader.Read_U32(decoded.iRequestSequence) ||
		!reader.Read_String(decoded.strNpcPlacementId, MAX_NPC_PLACEMENT_ID_BYTES) || 0u == decoded.iRequestSequence ||
		decoded.strNpcPlacementId.empty())
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_ColosseumQueueJoin(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_COLOSSEUM_QUEUE_JOIN& message)
{
	// 판단 1. 콜로세움 대기열 신청은 해당 NPC와의 상호작용으로 시작하므로 배치 ID를 빈 값으로 보낼 수 없다.
	if (0u == message.iRequestSequence || message.strNpcPlacementId.empty() ||
		message.strNpcPlacementId.size() > MAX_NPC_PLACEMENT_ID_BYTES)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	return writer.Write_String(message.strNpcPlacementId, MAX_NPC_PLACEMENT_ID_BYTES);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_COLOSSEUM_QUEUE_JOIN 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ColosseumQueueJoin가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_COLOSSEUM_QUEUE_JOIN& message)
{
	C2S_COLOSSEUM_QUEUE_JOIN decoded{};

	// 판단 1. 요청 순번과 NPC 배치 문자열을 확인한 뒤 대기열 참가 요청으로 전달한다.
	if (!reader.Read_U32(decoded.iRequestSequence) ||
		!reader.Read_String(decoded.strNpcPlacementId, MAX_NPC_PLACEMENT_ID_BYTES) || 0u == decoded.iRequestSequence ||
		decoded.strNpcPlacementId.empty())
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_ColosseumQueueLeave(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_COLOSSEUM_QUEUE_LEAVE& message)
{
	// 판단 1. 대기열 이탈도 독립된 요청이다. 순번 0은 보내지 않는다.
	if (0u == message.iRequestSequence)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_COLOSSEUM_QUEUE_LEAVE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ColosseumQueueLeave가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_COLOSSEUM_QUEUE_LEAVE& message)
{
	C2S_COLOSSEUM_QUEUE_LEAVE decoded{};

	// 판단 1. 순번이 없으면 어느 이탈 요청인지 응답에 연결할 수 없으므로 읽기를 실패로 끝낸다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence)
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Send_ColosseumQueueState(GameRoom_Inventory.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_COLOSSEUM_QUEUE_STATE& message)
{
	// 판단 1. 대기 중인 인원과 필요한 인원은 경기 정원을 넘을 수 없다. 상태 코드와 함께 확인한다.
	if (message.eState >= COLOSSEUM_QUEUE_STATE::END || message.iRequiredCount > MAX_COLOSSEUM_MATCH_PLAYERS ||
		message.iQueuedCount > MAX_COLOSSEUM_MATCH_PLAYERS)
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eState));
	writer.Write_U8(message.iQueuedCount);
	writer.Write_U8(message.iRequiredCount);
	writer.Write_U32(message.iServerTick);
	writer.Write_U32(message.iDeadlineTick);

	return true;
}

// 호출 · CNetworkManager::Handle_ColosseumQueueState(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_COLOSSEUM_QUEUE_STATE& message)
{
	uint8_t state = 0u;
	S2C_COLOSSEUM_QUEUE_STATE decoded{};

	// 판단 1. 대기열 표시가 받을 상태와 인원수를 정해진 경기 범위로 제한한다.
	if (!reader.Read_U8(state) || !reader.Read_U8(decoded.iQueuedCount) || !reader.Read_U8(decoded.iRequiredCount) ||
		!reader.Read_U32(decoded.iServerTick) || !reader.Read_U32(decoded.iDeadlineTick) ||
		state >= static_cast<uint8_t>(COLOSSEUM_QUEUE_STATE::END) ||
		decoded.iQueuedCount > MAX_COLOSSEUM_MATCH_PLAYERS || decoded.iRequiredCount > MAX_COLOSSEUM_MATCH_PLAYERS)
	{
		return false;
	}

	decoded.eState = static_cast<COLOSSEUM_QUEUE_STATE>(state);
	message = decoded;

	return true;
}

// 검사 호출 · Test_ColosseumQueueProtocol(NetworkProtocolHarness.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_COLOSSEUM_MATCH_FOUND& message)
{
	// 판단 1. 매칭 완료는 경기 전체를 가리킨다. 명단과 경기 식별 정보가 함께 유효해야 통지할 수 있다.
	if (!Is_Valid_ColosseumMatch(message))
	{
		return false;
	}

	Write_U64(writer, message.iMatchId);
	writer.Write_U8(message.iLocalIndex);
	writer.Write_U8(static_cast<uint8_t>(message.Participants.size()));

	for (const COLOSSEUM_MATCH_PARTICIPANT& participant : message.Participants)
	{
		if (!writer.Write_String(participant.strNickname, MAX_NICKNAME_BYTES))
		{
			return false;
		}

		writer.Write_U8(static_cast<uint8_t>(participant.eCharacterClass));
		writer.Write_U8(participant.iTeam);
	}

	return true;
}

// 호출 · CNetworkManager::Handle_ColosseumMatchFound(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_COLOSSEUM_MATCH_FOUND& message)
{
	S2C_COLOSSEUM_MATCH_FOUND decoded{};
	uint8_t count = 0u;

	if (!Read_U64(reader, decoded.iMatchId) || !reader.Read_U8(decoded.iLocalIndex) || !reader.Read_U8(count) ||
		0u == count || count > MAX_COLOSSEUM_MATCH_PLAYERS)
	{
		return false;
	}

	decoded.Participants.resize(count);

	for (COLOSSEUM_MATCH_PARTICIPANT& participant : decoded.Participants)
	{
		uint8_t characterClass = 0u;

		if (!reader.Read_String(participant.strNickname, MAX_NICKNAME_BYTES) || !reader.Read_U8(characterClass) ||
			!reader.Read_U8(participant.iTeam))
		{
			return false;
		}

		participant.eCharacterClass = static_cast<CHARACTER_CLASS_ID>(characterClass);
	}

	// 판단 1. 참가자 명단을 모두 읽고 경기 전체의 일관성을 확인한 뒤 매칭 결과를 인계한다.
	if (!Is_Valid_ColosseumMatch(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_ColosseumRecruit(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_COLOSSEUM_RECRUIT& message)
{
	// 판단 1. 영입 요청은 어느 경기의 어느 용병인지 구별하도록 경기 ID와 엔티티 ID를 모두 요구한다.
	if (!message.iRequestSequence || !message.iMatchId || !message.iMercenaryNetEntityId)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	Write_U64(writer, message.iMatchId);
	writer.Write_U32(message.iMercenaryNetEntityId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_COLOSSEUM_RECRUIT 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ColosseumRecruit가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_COLOSSEUM_RECRUIT& message)
{
	C2S_COLOSSEUM_RECRUIT decoded{};

	// 판단 1. 입력 순번·경기 ID·용병 엔티티 중 하나라도 없으면 영입 대상을 결정하지 않는다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !Read_U64(reader, decoded.iMatchId) ||
		!reader.Read_U32(decoded.iMercenaryNetEntityId) || !decoded.iRequestSequence || !decoded.iMatchId ||
		!decoded.iMercenaryNetEntityId)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · Write_Message, CNetworkManager::Send_ColosseumLoadReady(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_COLOSSEUM_LOAD_READY& message)
{
	// 판단 1. 로딩 완료는 특정 경기의 준비 상태를 갱신하므로 미지정 경기 ID를 보내지 않는다.
	if (!message.iMatchId)
	{
		return false;
	}

	Write_U64(writer, message.iMatchId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_COLOSSEUM_LOAD_READY 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ColosseumLoadReady가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_COLOSSEUM_LOAD_READY& message)
{
	C2S_COLOSSEUM_LOAD_READY value{};

	// 판단 1. 64비트 경기 ID 전체가 도착하고 값이 0이 아닐 때만 로딩 완료로 인정한다.
	if (!Read_U64(reader, value.iMatchId) || !value.iMatchId)
	{
		return false;
	}

	message = value;

	return true;
}

// 호출 · CNetworkManager::Send_ColosseumReturn(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_COLOSSEUM_RETURN& message)
{
	return Write_Message(writer, C2S_COLOSSEUM_LOAD_READY{message.iMatchId});
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_COLOSSEUM_RETURN 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ColosseumReturn가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_COLOSSEUM_RETURN& message)
{
	C2S_COLOSSEUM_LOAD_READY value{};

	// 판단 1. 복귀는 준비 완료와 같은 경기 ID 표현을 사용한다. 공통 해석이 실패하면 별도의 복귀 값을 만들지 않는다.
	if (!Read_Message(reader, value))
	{
		return false;
	}

	message.iMatchId = value.iMatchId;

	return true;
}

// 호출 · CGameRoom::Broadcast_ColosseumState(GameRoom_Colosseum.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_COLOSSEUM_MATCH_STATE& message)
{
	// 판단 1. 경기의 단계와 참가자 상태는 한 묶음이므로 스냅샷 전체가 유효해야 보낸다.
	if (!ValidColosseumState(message))
	{
		return false;
	}

	Write_U64(writer, message.iMatchId);
	writer.Write_U32(message.iServerTick);
	writer.Write_U8(static_cast<uint8_t>(message.ePhase));
	writer.Write_U32(message.iPhaseStartTick);
	writer.Write_U32(message.iPhaseEndTick);
	writer.Write_U32(message.iLeftScore);
	writer.Write_U32(message.iRightScore);
	writer.Write_U8(message.iWinningTeam);
	writer.Write_U8(message.iExpectedPlayers);
	writer.Write_U8(message.iWinnerTeam);
	writer.Write_U32(message.iRevision);
	writer.Write_U8(static_cast<uint8_t>(message.Players.size()));

	for (const auto& row : message.Players)
	{
		WriteColosseumPlayer(writer, row);
	}

	writer.Write_U8(static_cast<uint8_t>(message.Participants.size()));

	for (const auto& row : message.Participants)
	{
		WriteColosseumPlayer(writer, row);
	}

	writer.Write_U8(static_cast<uint8_t>(message.RecentKills.size()));

	for (const auto& kill : message.RecentKills)
	{
		writer.Write_U32(kill.iSequence);
		writer.Write_U32(kill.iServerTick);
		writer.Write_U32(kill.iKillerId);
		writer.Write_U32(kill.iVictimId);
		writer.Write_U8(kill.iKillerTeam);
		writer.Write_U8(kill.iVictimTeam);

		if (!writer.Write_String(kill.strKillerNickname, MAX_NICKNAME_BYTES) ||
			!writer.Write_String(kill.strVictimNickname, MAX_NICKNAME_BYTES))
		{
			return false;
		}
	}

	return true;
}

// 호출 · CNetworkManager::Handle_ColosseumMatchState(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_COLOSSEUM_MATCH_STATE& message)
{
	S2C_COLOSSEUM_MATCH_STATE value{};
	uint8_t phase = 0u, count = 0u;

	if (!Read_U64(reader, value.iMatchId) || !reader.Read_U32(value.iServerTick) || !reader.Read_U8(phase) ||
		!reader.Read_U32(value.iPhaseStartTick) || !reader.Read_U32(value.iPhaseEndTick) ||
		!reader.Read_U32(value.iLeftScore) || !reader.Read_U32(value.iRightScore) ||
		!reader.Read_U8(value.iWinningTeam) || !reader.Read_U8(value.iExpectedPlayers) ||
		!reader.Read_U8(value.iWinnerTeam) || !reader.Read_U32(value.iRevision) || !reader.Read_U8(count) ||
		count > MAX_COLOSSEUM_STATE_PLAYERS)
	{
		return false;
	}

	value.ePhase = static_cast<COLOSSEUM_MATCH_PHASE>(phase);
	value.Players.resize(count);

	for (auto& row : value.Players)
	{
		if (!ReadColosseumPlayer(reader, row))
		{
			return false;
		}
	}

	if (!reader.Read_U8(count) || count > MAX_COLOSSEUM_COMBAT_PLAYERS)
	{
		return false;
	}

	value.Participants.resize(count);

	for (auto& row : value.Participants)
	{
		if (!ReadColosseumPlayer(reader, row))
		{
			return false;
		}
	}

	if (!reader.Read_U8(count) || count > MAX_COLOSSEUM_RECENT_KILLS)
	{
		return false;
	}

	value.RecentKills.resize(count);

	for (auto& kill : value.RecentKills)
	{
		if (!reader.Read_U32(kill.iSequence) || !reader.Read_U32(kill.iServerTick) ||
			!reader.Read_U32(kill.iKillerId) || !reader.Read_U32(kill.iVictimId) || !reader.Read_U8(kill.iKillerTeam) ||
			!reader.Read_U8(kill.iVictimTeam) || !reader.Read_String(kill.strKillerNickname, MAX_NICKNAME_BYTES) ||
			!reader.Read_String(kill.strVictimNickname, MAX_NICKNAME_BYTES))
		{
			return false;
		}
	}

	// 판단 1. 선수별 행을 복원한 뒤 전체 경기 상태 검사를 통과해야 기존 경기 표시를 갱신할 수 있다.
	if (!ValidColosseumState(value))
	{
		return false;
	}

	message = move(value);

	return true;
}

// 호출 · CNetworkManager::Send_ReturnToBern(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_RETURN_TO_BERN& message)
{
	// 판단 1. 베른 귀환은 요청 순번으로 완료를 식별한다. 0번 귀환은 전송하지 않는다.
	if (0u == message.iRequestSequence)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_RETURN_TO_BERN 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_ReturnToBern가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_RETURN_TO_BERN& message)
{
	C2S_RETURN_TO_BERN decoded{};

	// 판단 1. 순번을 읽지 못하거나 값이 0이면 베른 귀환을 새 요청으로 받지 않는다.
	if (!reader.Read_U32(decoded.iRequestSequence) || 0u == decoded.iRequestSequence)
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_PartyInvite(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_PARTY_INVITE& message)
{
	// 판단 1. 파티 초대는 화면에 보이는 대상의 네트워크 ID를 사용한다. 대상 없는 초대는 거절한다.
	if (0u == message.iRequestSequence || INVALID_NET_ENTITY_ID == message.iTargetNetEntityId)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U32(message.iTargetNetEntityId);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_PARTY_INVITE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_PartyInvite가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_PARTY_INVITE& message)
{
	C2S_PARTY_INVITE decoded{};

	// 판단 1. 누구를 초대하는 요청인지 네트워크 ID와 순번으로 확인한 뒤 전달한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U32(decoded.iTargetNetEntityId) ||
		0u == decoded.iRequestSequence || INVALID_NET_ENTITY_ID == decoded.iTargetNetEntityId)
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Handle_PartyInvite(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_PARTY_INVITE_RECEIVED& message)
{
	// 판단 1. 초대 알림은 초대한 엔티티와 표시할 닉네임이 모두 유효해야 한다.
	if (INVALID_NET_ENTITY_ID == message.iFromNetEntityId || !Is_Valid_PlayerNickname(message.strFromNickname))
	{
		return false;
	}

	writer.Write_U32(message.iFromNetEntityId);

	if (!writer.Write_String(message.strFromNickname, MAX_NICKNAME_BYTES))
	{
		return false;
	}

	return true;
}

// 호출 · CNetworkManager::Handle_PartyInviteReceived(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_PARTY_INVITE_RECEIVED& message)
{
	S2C_PARTY_INVITE_RECEIVED decoded{};

	// 판단 1. 발신자 식별자와 닉네임을 함께 검사해 출처를 알 수 없는 초대가 표시되지 않게 한다.
	if (!reader.Read_U32(decoded.iFromNetEntityId) ||
		!reader.Read_String(decoded.strFromNickname, MAX_NICKNAME_BYTES) ||
		INVALID_NET_ENTITY_ID == decoded.iFromNetEntityId || !Is_Valid_PlayerNickname(decoded.strFromNickname))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_PartyInviteRespond(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_PARTY_INVITE_RESPOND& message)
{
	// 판단 1. 초대 응답은 원래 초대한 사람에게 연결돼야 하므로 그 엔티티와 응답 순번을 확인한다.
	if (0u == message.iRequestSequence || INVALID_NET_ENTITY_ID == message.iFromNetEntityId)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U32(message.iFromNetEntityId);
	writer.Write_U8(message.bAccepted ? 1u : 0u);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_PARTY_INVITE_RESPOND 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_PartyInviteRespond가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_PARTY_INVITE_RESPOND& message)
{
	C2S_PARTY_INVITE_RESPOND decoded{};
	uint8_t rawAccepted = 0u;

	// 판단 1. 발신자 ID와 함께 수락 여부가 0·1인지 확인해 임의의 값을 수락으로 읽지 않는다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U32(decoded.iFromNetEntityId) ||
		!reader.Read_U8(rawAccepted) || 0u == decoded.iRequestSequence ||
		INVALID_NET_ENTITY_ID == decoded.iFromNetEntityId || rawAccepted > 1u)
	{
		return false;
	}

	decoded.bAccepted = (1u == rawAccepted);
	message = move(decoded);

	return true;
}

// 일반 멤버와 가이드 모두 같은 필드 순서로 전송한다.
static bool Write_RosterMember(CPacketWriter& writer, const PARTY_ROSTER_MEMBER& member)
{
	writer.Write_U32(member.iNetEntityId);

	// 판단 1. 파티원 닉네임은 바이트 한도 안에서만 쓴다. 변환 실패 뒤의 필드까지 기록해 깨진 한 행을 만들지 않는다.
	if (!writer.Write_String(member.strNickname, MAX_NICKNAME_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(member.eCharacterClass));
	writer.Write_U8(static_cast<uint8_t>(member.eControlKind));

	return true;
}

// 호출 · CGameRoom::Broadcast_PartyRoster(GameRoom_PartyWorld.cpp), CGameRoom::Transfer_PartyTo(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_PARTY_ROSTER& message)
{
	// 판단 1. 파티 명단은 구성원이 모인 스냅샷 단위로 검증한 뒤 보낸다.
	if (!ValidRoster(message))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.Members.size()));

	for (const auto& member : message.Members)
	{
		if (!Write_RosterMember(writer, member))
		{
			return false;
		}
	}

	writer.Write_U8(message.GuideCompanion ? 1u : 0u);

	return !message.GuideCompanion || Write_RosterMember(writer, *message.GuideCompanion);
}

// 공통 wire 순서대로 한 명을 읽고 완성된 명단의 유효성은 호출자가 확인한다.
static bool Read_RosterMember(CPacketReader& reader, PARTY_ROSTER_MEMBER& member)
{
	uint8_t characterClass = 0u, controlKind = 0u;

	// 판단 1. 파티원 식별자와 닉네임 등을 온전히 읽어야 누가 그 자리를 점유하는지 복원할 수 있다.
	if (!reader.Read_U32(member.iNetEntityId) || !reader.Read_String(member.strNickname, MAX_NICKNAME_BYTES) ||
		!reader.Read_U8(characterClass) || !reader.Read_U8(controlKind))
	{
		return false;
	}

	member.eCharacterClass = static_cast<CHARACTER_CLASS_ID>(characterClass);
	member.eControlKind = static_cast<PLAYER_CONTROL_KIND>(controlKind);

	return true;
}

// 호출 · CNetworkManager::Handle_PartyRoster(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_PARTY_ROSTER& message)
{
	S2C_PARTY_ROSTER decoded{};
	uint8_t count = 0u, hasGuide = 0u;

	if (!reader.Read_U8(count) || count > MAX_PARTY_MEMBERS)
	{
		return false;
	}

	decoded.Members.resize(count);

	for (auto& member : decoded.Members)
	{
		if (!Read_RosterMember(reader, member))
		{
			return false;
		}
	}

	if (!reader.Read_U8(hasGuide) || hasGuide > 1u)
	{
		return false;
	}

	if (hasGuide)
	{
		decoded.GuideCompanion.emplace();

		if (!Read_RosterMember(reader, *decoded.GuideCompanion))
		{
			return false;
		}
	}

	// 판단 1. 모든 파티원을 읽은 뒤 전체 명단 규칙을 거쳐 구성원 상태를 인계한다.
	if (!ValidRoster(decoded))
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_RoomPing(NetworkManager_Party.cpp), CGameRoom::Handle_RoomPing(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_ROOM_PING& message)
{
	// 판단 1. 월드 핑은 요청 순번과 해석할 수 있는 월드 좌표를 필요로 한다.
	if (!message.iClientSequence || !Is_Known_World_Id(message.eWorldId) ||
		!ValidRoomPingPoint(message.fPositionX, message.fPositionY, message.fPositionZ))
	{
		return false;
	}

	writer.Write_U32(message.iClientSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_F32(message.fPositionX);
	writer.Write_F32(message.fPositionY);
	writer.Write_F32(message.fPositionZ);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_ROOM_PING 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_RoomPing가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_ROOM_PING& message)
{
	C2S_ROOM_PING decoded{};
	uint16_t world = 0u;

	if (!reader.Read_U32(decoded.iClientSequence) || !reader.Read_U16(world) || !reader.Read_F32(decoded.fPositionX) ||
		!reader.Read_F32(decoded.fPositionY) || !reader.Read_F32(decoded.fPositionZ))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);

	// 판단 1. 수신 좌표가 핑 위치의 허용 범위에 있을 때만 어느 월드에 표시할지 전달한다.
	if (!decoded.iClientSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		!ValidRoomPingPoint(decoded.fPositionX, decoded.fPositionY, decoded.fPositionZ))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Handle_RoomPing(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_ROOM_PING& message)
{
	// 판단 1. 다른 플레이어에게 전달하는 핑에는 위치뿐 아니라 누가 찍었는지 나타내는 엔티티 ID가 필요하다.
	if (message.iFromNetEntityId == INVALID_NET_ENTITY_ID || !message.iClientSequence ||
		!Is_Known_World_Id(message.eWorldId) ||
		!ValidRoomPingPoint(message.fPositionX, message.fPositionY, message.fPositionZ))
	{
		return false;
	}

	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U32(message.iFromNetEntityId);
	writer.Write_U32(message.iClientSequence);
	writer.Write_F32(message.fPositionX);
	writer.Write_F32(message.fPositionY);
	writer.Write_F32(message.fPositionZ);

	return true;
}

// 호출 · CNetworkManager::Handle_RoomPing(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_ROOM_PING& message)
{
	S2C_ROOM_PING decoded{};
	uint16_t world = 0u;

	if (!reader.Read_U16(world) || !reader.Read_U32(decoded.iFromNetEntityId) ||
		!reader.Read_U32(decoded.iClientSequence) || !reader.Read_F32(decoded.fPositionX) ||
		!reader.Read_F32(decoded.fPositionY) || !reader.Read_F32(decoded.fPositionZ))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);

	// 판단 1. 월드와 좌표가 맞아도 발신자를 식별할 수 없는 핑은 클라이언트에 넘기지 않는다.
	if (decoded.iFromNetEntityId == INVALID_NET_ENTITY_ID || !decoded.iClientSequence ||
		!Is_Known_World_Id(decoded.eWorldId) ||
		!ValidRoomPingPoint(decoded.fPositionX, decoded.fPositionY, decoded.fPositionZ))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_Chat(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_CHAT& message)
{
	// 판단 1. 채팅 본문은 비어 있지 않고 바이트 상한 안에 있어야 한다. 글자 수 대신 실제 전송 크기를 제한한다.
	if (message.strText.empty() || message.strText.size() > MAX_CHAT_TEXT_BYTES)
	{
		return false;
	}

	return writer.Write_String(message.strText, MAX_CHAT_TEXT_BYTES);
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_CHAT 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_Chat가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_CHAT& message)
{
	C2S_CHAT decoded{};

	// 판단 1. 길이 접두부와 본문 바이트를 읽은 뒤 빈 메시지를 다시 배제한다.
	if (!reader.Read_String(decoded.strText, MAX_CHAT_TEXT_BYTES) || decoded.strText.empty())
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Handle_Chat(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_CHAT& message)
{
	// 판단 1. 방송할 채팅은 본문뿐 아니라 발신 엔티티와 표시할 닉네임까지 유효해야 한다.
	if (INVALID_NET_ENTITY_ID == message.iFromNetEntityId || !Is_Valid_PlayerNickname(message.strFromNickname) ||
		message.strText.empty() || message.strText.size() > MAX_CHAT_TEXT_BYTES)
	{
		return false;
	}

	writer.Write_U32(message.iFromNetEntityId);

	if (!writer.Write_String(message.strFromNickname, MAX_NICKNAME_BYTES))
	{
		return false;
	}

	return writer.Write_String(message.strText, MAX_CHAT_TEXT_BYTES);
}

// 호출 · CNetworkManager::Handle_Chat(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_CHAT& message)
{
	S2C_CHAT decoded{};

	// 판단 1. 발신자·닉네임·본문을 한 메시지로 검사해 출처와 내용이 모두 있는 채팅만 전달한다.
	if (!reader.Read_U32(decoded.iFromNetEntityId) ||
		!reader.Read_String(decoded.strFromNickname, MAX_NICKNAME_BYTES) ||
		!reader.Read_String(decoded.strText, MAX_CHAT_TEXT_BYTES) ||
		INVALID_NET_ENTITY_ID == decoded.iFromNetEntityId || !Is_Valid_PlayerNickname(decoded.strFromNickname) ||
		decoded.strText.empty())
	{
		return false;
	}

	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_GuideControl(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_GUIDE_CONTROL& message)
{
	// 판단 1. 개인 가이드 제어에는 가이드 엔티티와 제어 동작이 있어야 한다. 대상이 없거나 지원하지 않는 동작은 보내지 않는다.
	if (!message.iRequestSequence || !message.iGuideNetEntityId || message.eAction >= GUIDE_CONTROL_ACTION::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U32(message.iGuideNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(message.eAction));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_GUIDE_CONTROL 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_GuideControl가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_GUIDE_CONTROL& message)
{
	C2S_GUIDE_CONTROL staged;
	uint8_t action = 0u;

	// 판단 1. 수신 동작을 가이드 명령으로 바꾸기 전에 요청 순번과 해당 가이드가 지정됐는지 확인한다.
	if (!reader.Read_U32(staged.iRequestSequence) || !reader.Read_U32(staged.iGuideNetEntityId) ||
		!reader.Read_U8(action) || !staged.iRequestSequence || !staged.iGuideNetEntityId ||
		action >= static_cast<uint8_t>(GUIDE_CONTROL_ACTION::END))
	{
		return false;
	}

	staged.eAction = static_cast<GUIDE_CONTROL_ACTION>(action);
	message = staged;

	return true;
}

// 검사 호출 · Test_GuideCompanionProtocol(NetworkProtocolHarness.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_GUIDE_PROMPT& message)
{
	// 판단 1. 가이드 대사는 어느 가이드의 어느 이벤트인지와 표시 시간·문구가 함께 해석될 때만 보낸다.
	if (!ValidGuidePrompt(message))
	{
		return false;
	}

	writer.Write_U32(message.iGuideNetEntityId);
	writer.Write_U32(message.iEventSequence);
	Write_U64(writer, message.iRevision);
	writer.Write_U32(message.iDurationMs);

	return writer.Write_String(message.strPromptId, MAX_STABLE_NETWORK_ID_BYTES) &&
		   writer.Write_String(message.strText, MAX_GUIDE_PROMPT_TEXT_BYTES);
}

// 호출 · CNetworkManager::Handle_GuidePrompt(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_GUIDE_PROMPT& message)
{
	S2C_GUIDE_PROMPT staged;

	// 판단 1. 가이드 식별자와 이벤트 순번, 표시할 자료를 복원하고 대사 통지 계약으로 검증한다.
	if (!reader.Read_U32(staged.iGuideNetEntityId) || !reader.Read_U32(staged.iEventSequence) ||
		!Read_U64(reader, staged.iRevision) || !reader.Read_U32(staged.iDurationMs) ||
		!reader.Read_String(staged.strPromptId, MAX_STABLE_NETWORK_ID_BYTES) ||
		!reader.Read_String(staged.strText, MAX_GUIDE_PROMPT_TEXT_BYTES) || !ValidGuidePrompt(staged))
	{
		return false;
	}

	message = move(staged);

	return true;
}

// 호출 · CGameRoom::Broadcast_GuideState(GameRoom_Guide.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_GUIDE_STATE& message)
{
	// 판단 1. 개인 가이드의 상태는 소유자와 가이드, 상태가 기록된 세대를 연결할 수 있어야 한다.
	if (!ValidGuideState(message))
	{
		return false;
	}

	writer.Write_U32(message.iGuideNetEntityId);
	writer.Write_U32(message.iOwnerNetEntityId);
	Write_U64(writer, message.iRevision);
	writer.Write_U32(message.iServerTick);
	writer.Write_U8(message.iContext);
	writer.Write_U8(message.iAction);
	writer.Write_F32(message.fFollowScore);
	writer.Write_F32(message.fEvadeScore);
	writer.Write_F32(message.fCombatScore);
	writer.Write_F32(message.fThreat);
	writer.Write_F32(message.fAnchorDistance);
	writer.Write_F32(message.fHpRatio);
	writer.Write_U8(message.bSurvivalOverride ? 1u : 0u);
	writer.Write_U32(message.iComboStep);

	return writer.Write_String(message.strReason, 512u) &&
		   writer.Write_String(message.strComboId, MAX_STABLE_NETWORK_ID_BYTES);
}

// 호출 · CNetworkManager::Handle_GuideState(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_GUIDE_STATE& message)
{
	S2C_GUIDE_STATE staged;
	uint8_t survivalOverride = 0u;

	// 판단 1. 가이드와 소유자 엔티티, 리비전, 서버 틱이 포함된 상태를 검증한 뒤 표시 계층에 넘긴다.
	if (!reader.Read_U32(staged.iGuideNetEntityId) || !reader.Read_U32(staged.iOwnerNetEntityId) ||
		!Read_U64(reader, staged.iRevision) || !reader.Read_U32(staged.iServerTick) ||
		!reader.Read_U8(staged.iContext) || !reader.Read_U8(staged.iAction) || !reader.Read_F32(staged.fFollowScore) ||
		!reader.Read_F32(staged.fEvadeScore) || !reader.Read_F32(staged.fCombatScore) ||
		!reader.Read_F32(staged.fThreat) || !reader.Read_F32(staged.fAnchorDistance) ||
		!reader.Read_F32(staged.fHpRatio) || !reader.Read_U8(survivalOverride) || survivalOverride > 1u ||
		!reader.Read_U32(staged.iComboStep) || !reader.Read_String(staged.strReason, 512u) ||
		!reader.Read_String(staged.strComboId, MAX_STABLE_NETWORK_ID_BYTES) || !ValidGuideState(staged))
	{
		return false;
	}

	staged.bSurvivalOverride = survivalOverride != 0u;
	message = move(staged);

	return true;
}

// 호출 · CGameRoom::Flush_PartyTransferResults(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_PARTY_TRANSFER_RESULT& message)
{
	const auto result = static_cast<uint8_t>(message.eResult);

	// 판단 1. 파티 이동 결과는 이 경로에서 실제로 지원하는 목적지 월드와 요청 순번만 담을 수 있다.
	if (0u == message.iRequestSequence ||
		(WORLD_ID::BERN != message.eTargetWorldId && WORLD_ID::VALTAN_ARENA != message.eTargetWorldId &&
		 WORLD_ID::KOUKUSAYDON_ARENA != message.eTargetWorldId && WORLD_ID::MAHARAKA != message.eTargetWorldId &&
		 WORLD_ID::COLOSSEUM != message.eTargetWorldId) ||
		result < 1u || result > 5u)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eTargetWorldId));
	writer.Write_U8(result);

	return true;
}

// 호출 · CNetworkManager::Handle_PartyTransferResult(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_PARTY_TRANSFER_RESULT& message)
{
	S2C_PARTY_TRANSFER_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t result = 0u;

	// 판단 1. 목적지와 결과 값을 확인해 파티 이동과 무관한 월드 번호가 귀환·입장 통지로 처리되지 않게 한다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(result) ||
		0u == decoded.iRequestSequence ||
		(static_cast<uint16_t>(WORLD_ID::BERN) != world && static_cast<uint16_t>(WORLD_ID::VALTAN_ARENA) != world &&
		 static_cast<uint16_t>(WORLD_ID::KOUKUSAYDON_ARENA) != world &&
		 static_cast<uint16_t>(WORLD_ID::MAHARAKA) != world && static_cast<uint16_t>(WORLD_ID::COLOSSEUM) != world) ||
		result < 1u || result > 5u)
	{
		return false;
	}

	decoded.eTargetWorldId = static_cast<WORLD_ID>(world);
	decoded.eResult = static_cast<PARTY_TRANSFER_RESULT>(result);
	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_RaidEntryPropose(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_RAID_ENTRY_PROPOSE& message)
{
	// 판단 1. 레이드 입장을 제안하려면 어느 NPC에서 어떤 레이드를 선택했는지와 요청 순번이 필요하다.
	if (0u == message.iRequestSequence || message.strNpcPlacementId.empty() ||
		message.strNpcPlacementId.size() > MAX_NPC_PLACEMENT_ID_BYTES || message.eTarget >= RAID_ENTRY_TARGET::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);

	if (!writer.Write_String(message.strNpcPlacementId, MAX_NPC_PLACEMENT_ID_BYTES))
	{
		return false;
	}

	writer.Write_U8(static_cast<uint8_t>(message.eTarget));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_RAID_ENTRY_PROPOSE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_RaidEntryPropose가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_RAID_ENTRY_PROPOSE& message)
{
	C2S_RAID_ENTRY_PROPOSE decoded{};
	uint8_t target = 0u;

	// 판단 1. 레이드 대상과 NPC 배치 문자열을 함께 읽어 입장을 제안한 상호작용을 식별한다.
	if (!reader.Read_U32(decoded.iRequestSequence) ||
		!reader.Read_String(decoded.strNpcPlacementId, MAX_NPC_PLACEMENT_ID_BYTES) || !reader.Read_U8(target) ||
		0u == decoded.iRequestSequence || decoded.strNpcPlacementId.empty() ||
		target >= static_cast<uint8_t>(RAID_ENTRY_TARGET::END))
	{
		return false;
	}

	decoded.eTarget = static_cast<RAID_ENTRY_TARGET>(target);
	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Handle_RaidEntryPropose(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_RAID_ENTRY_PROMPT& message)
{
	// 판단 1. 입장 제안 알림은 투표 ID, 제안한 플레이어, 목표 레이드가 모두 정해져야 한다.
	if (0u == message.iProposalId || INVALID_NET_ENTITY_ID == message.iProposerNetEntityId ||
		message.eTarget >= RAID_ENTRY_TARGET::END || !Is_Valid_PlayerNickname(message.strProposerNickname))
	{
		return false;
	}

	writer.Write_U32(message.iProposalId);
	writer.Write_U32(message.iProposerNetEntityId);
	writer.Write_U8(static_cast<uint8_t>(message.eTarget));

	if (!writer.Write_String(message.strProposerNickname, MAX_NICKNAME_BYTES))
	{
		return false;
	}

	return true;
}

// 호출 · CNetworkManager::Handle_RaidEntryPrompt(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_RAID_ENTRY_PROMPT& message)
{
	S2C_RAID_ENTRY_PROMPT decoded{};
	uint8_t target = 0u;

	// 판단 1. 알림의 제안자와 표시 이름을 확인해 어떤 제안에 응답하는지 구별할 수 있게 한다.
	if (!reader.Read_U32(decoded.iProposalId) || !reader.Read_U32(decoded.iProposerNetEntityId) ||
		!reader.Read_U8(target) || !reader.Read_String(decoded.strProposerNickname, MAX_NICKNAME_BYTES) ||
		0u == decoded.iProposalId || INVALID_NET_ENTITY_ID == decoded.iProposerNetEntityId ||
		target >= static_cast<uint8_t>(RAID_ENTRY_TARGET::END) || !Is_Valid_PlayerNickname(decoded.strProposerNickname))
	{
		return false;
	}

	decoded.eTarget = static_cast<RAID_ENTRY_TARGET>(target);
	message = move(decoded);

	return true;
}

// 호출 · CNetworkManager::Send_RaidEntryRespond(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_RAID_ENTRY_RESPOND& message)
{
	// 판단 1. 입장 투표 응답에는 제안 ID와 응답 요청의 순번이 모두 있어야 한다.
	if (0u == message.iRequestSequence || 0u == message.iProposalId)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U32(message.iProposalId);
	writer.Write_U8(message.bAccepted ? 1u : 0u);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_RAID_ENTRY_RESPOND 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_RaidEntryRespond가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_RAID_ENTRY_RESPOND& message)
{
	C2S_RAID_ENTRY_RESPOND decoded{};
	uint8_t rawAccepted = 0u;

	// 판단 1. 수락 여부의 바이트 값과 제안 ID를 검사해 특정 투표의 찬반으로 넘긴다.
	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U32(decoded.iProposalId) ||
		!reader.Read_U8(rawAccepted) || 0u == decoded.iRequestSequence || 0u == decoded.iProposalId || rawAccepted > 1u)
	{
		return false;
	}

	decoded.bAccepted = (1u == rawAccepted);
	message = move(decoded);

	return true;
}

// 호출 · CGameRoom::Broadcast_RaidEntryVote(GameRoom_PartyWorld.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_RAID_ENTRY_VOTE& message)
{
	const bool validOpen = !message.bClosed && message.eResult == RAID_ENTRY_VOTE_RESULT::END;
	const bool validClosed = message.bClosed && message.eResult < RAID_ENTRY_VOTE_RESULT::END;

	// 판단 1. 레이드 입장 투표는 찬성 수가 전체 인원을 넘지 않아야 하고 열림·종료 상태가 같은 집계와 맞아야 한다.
	if (0u == message.iProposalId || message.iTotal < 1u || message.iTotal > MAX_PARTY_MEMBERS ||
		message.iAccepted > message.iTotal || !(validOpen || validClosed))
	{
		return false;
	}

	writer.Write_U32(message.iProposalId);
	writer.Write_U8(message.iAccepted);
	writer.Write_U8(message.iTotal);
	writer.Write_U8(message.bClosed ? 1u : 0u);
	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	return true;
}

// 호출 · CNetworkManager::Handle_RaidEntryVote(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_RAID_ENTRY_VOTE& message)
{
	S2C_RAID_ENTRY_VOTE decoded{};
	uint8_t rawClosed = 0u;
	uint8_t result = 0u;

	if (!reader.Read_U32(decoded.iProposalId) || !reader.Read_U8(decoded.iAccepted) ||
		!reader.Read_U8(decoded.iTotal) || !reader.Read_U8(rawClosed) || !reader.Read_U8(result) ||
		0u == decoded.iProposalId || decoded.iTotal < 1u || decoded.iTotal > MAX_PARTY_MEMBERS ||
		decoded.iAccepted > decoded.iTotal || rawClosed > 1u ||
		result > static_cast<uint8_t>(RAID_ENTRY_VOTE_RESULT::END))
	{
		return false;
	}

	decoded.bClosed = (1u == rawClosed);
	decoded.eResult = static_cast<RAID_ENTRY_VOTE_RESULT>(result);

	const bool validOpen = !decoded.bClosed && decoded.eResult == RAID_ENTRY_VOTE_RESULT::END;
	const bool validClosed = decoded.bClosed && decoded.eResult < RAID_ENTRY_VOTE_RESULT::END;

	// 판단 1. 열린 투표와 종료한 투표 중 어느 규칙도 만족하지 않으면 집계 결과를 공개하지 않는다.
	if (!(validOpen || validClosed))
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_GateProgressPropose(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_GATE_PROGRESS_PROPOSE& message)
{
	// 판단 1. 관문 진행을 제안할 때는 어떤 월드에서 어느 종류의 진행을 요청하는지 먼저 확인한다.
	if (0u == message.iRequestSequence || !Is_Known_World_Id(message.eWorldId) ||
		message.eKind >= GATE_PROGRESS_KIND::END)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(static_cast<uint8_t>(message.eKind));

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_GATE_PROGRESS_PROPOSE 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_GateProgressPropose가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_GATE_PROGRESS_PROPOSE& message)
{
	C2S_GATE_PROGRESS_PROPOSE decoded{};
	uint16_t world = 0u;
	uint8_t kind = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U16(world) || !reader.Read_U8(kind))
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.eKind = static_cast<GATE_PROGRESS_KIND>(kind);

	// 판단 1. 관문 제안의 진행 종류를 enum으로 해석한 뒤 월드·요청 순번과 함께 유효성을 확인한다.
	if (0u == decoded.iRequestSequence || !Is_Known_World_Id(decoded.eWorldId) ||
		decoded.eKind >= GATE_PROGRESS_KIND::END)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CNetworkManager::Send_GateProgressRespond(NetworkManager_Party.cpp)
bool Write_Message(CPacketWriter& writer, const C2S_GATE_PROGRESS_RESPOND& message)
{
	// 판단 1. 관문 투표 응답은 원래 제안에 연결해야 하므로 요청 번호와 제안 번호 중 하나도 생략할 수 없다.
	if (0u == message.iRequestSequence || 0u == message.iProposalId)
	{
		return false;
	}

	writer.Write_U32(message.iRequestSequence);
	writer.Write_U32(message.iProposalId);
	writer.Write_U8(message.bAccepted ? 1u : 0u);

	return true;
}

// ServerPacketRouter.cpp의 Decode_RoomMessage가 C2S_GATE_PROGRESS_RESPOND 본문을 읽어 큐에 넣는다. 방 틱에서 CGameRoom::Handle_GateProgressRespond가 소비한다.
bool Read_Message(CPacketReader& reader, C2S_GATE_PROGRESS_RESPOND& message)
{
	C2S_GATE_PROGRESS_RESPOND decoded{};
	uint8_t accepted = 0u;

	if (!reader.Read_U32(decoded.iRequestSequence) || !reader.Read_U32(decoded.iProposalId) ||
		!reader.Read_U8(accepted) || accepted > 1u)
	{
		return false;
	}

	decoded.bAccepted = 1u == accepted;

	// 판단 1. 읽은 응답에 유효한 요청·제안 번호가 있어야 해당 관문 투표에 반영할 수 있다.
	if (0u == decoded.iRequestSequence || 0u == decoded.iProposalId)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Broadcast_GateProgressState(GameRoom_GateProgress.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_GATE_PROGRESS_STATE& message)
{
	// 판단 1. 현재 관문은 전체 관문 수 안에 있어야 하고 전체 수도 여덟을 넘지 않아야 한다.
	if (!Is_Known_World_Id(message.eWorldId) || message.iGateCount > 8u || message.iCurrentGate > message.iGateCount ||
		message.eResult >= GATE_PROGRESS_VOTE_RESULT::END || message.eKind >= GATE_PROGRESS_KIND::END ||
		message.iAccepted > message.iTotal)
	{
		return false;
	}

	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(message.iGateCount);
	writer.Write_U8(message.iCurrentGate);
	writer.Write_U8(message.iClearedMask);
	writer.Write_U32(message.iProposalId);
	writer.Write_U8(static_cast<uint8_t>(message.eKind));
	writer.Write_U32(message.iProposerNetEntityId);
	writer.Write_U8(message.iAccepted);
	writer.Write_U8(message.iTotal);
	writer.Write_U8(message.bClosed ? 1u : 0u);
	writer.Write_U8(static_cast<uint8_t>(message.eResult));

	return true;
}

// 호출 · CNetworkManager::Handle_GateProgressState(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_GATE_PROGRESS_STATE& message)
{
	S2C_GATE_PROGRESS_STATE decoded{};
	uint16_t world = 0u;
	uint8_t closed = 0u;
	uint8_t result = 0u;
	uint8_t kind = 0u;

	if (!reader.Read_U16(world) || !reader.Read_U8(decoded.iGateCount) || !reader.Read_U8(decoded.iCurrentGate) ||
		!reader.Read_U8(decoded.iClearedMask) || !reader.Read_U32(decoded.iProposalId) || !reader.Read_U8(kind) ||
		!reader.Read_U32(decoded.iProposerNetEntityId) || !reader.Read_U8(decoded.iAccepted) ||
		!reader.Read_U8(decoded.iTotal) || !reader.Read_U8(closed) || !reader.Read_U8(result) || closed > 1u)
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);
	decoded.bClosed = 1u == closed;
	decoded.eResult = static_cast<GATE_PROGRESS_VOTE_RESULT>(result);
	decoded.eKind = static_cast<GATE_PROGRESS_KIND>(kind);

	if (decoded.eKind >= GATE_PROGRESS_KIND::END)
	{
		return false;
	}

	// 판단 1. 현재 관문과 전체 수, 월드와 투표 결과가 함께 맞을 때만 관문 진행 상태를 넘긴다.
	if (!Is_Known_World_Id(decoded.eWorldId) || decoded.iGateCount > 8u || decoded.iCurrentGate > decoded.iGateCount ||
		decoded.eResult >= GATE_PROGRESS_VOTE_RESULT::END || decoded.iAccepted > decoded.iTotal)
	{
		return false;
	}

	message = decoded;

	return true;
}

// 호출 · CGameRoom::Broadcast_RaidMvpResult(GameRoom_GateProgress.cpp)
bool Write_Message(CPacketWriter& writer, const S2C_RAID_MVP_RESULT& message)
{
	// 판단 1. MVP 결과에는 유효한 관문과 허용 수 이내의 참가자가 있어야 한다. 한도 밖 명단은 기록하지 않는다.
	if (!Is_Known_World_Id(message.eWorldId) || 0u == message.iGate || message.iGate > 8u ||
		message.Participants.size() > MAX_RAID_MVP_PARTICIPANTS)
	{
		return false;
	}

	writer.Write_U16(static_cast<uint16_t>(message.eWorldId));
	writer.Write_U8(message.iGate);
	writer.Write_U8(static_cast<uint8_t>(message.Participants.size()));

	for (const RAID_MVP_PARTICIPANT& participant : message.Participants)
	{
		if (INVALID_PLAYER_ID == participant.iPlayerId || !Is_Known_Character_Class(participant.eCharacterClass) ||
			!Is_Valid_PlayerNickname(participant.strNickname) || participant.iAliveTicks > participant.iFightTicks ||
			participant.iLowestHpPermille > 1000u)
		{
			return false;
		}

		writer.Write_U32(participant.iPlayerId);
		writer.Write_U32(participant.iNetEntityId);
		writer.Write_U8(static_cast<uint8_t>(participant.eCharacterClass));

		if (!writer.Write_String(participant.strNickname, MAX_NICKNAME_BYTES))
		{
			return false;
		}

		writer.Write_U32(static_cast<uint32_t>(participant.iDamage >> 32u));
		writer.Write_U32(static_cast<uint32_t>(participant.iDamage));
		writer.Write_U32(static_cast<uint32_t>(participant.iStagger >> 32u));
		writer.Write_U32(static_cast<uint32_t>(participant.iStagger));
		writer.Write_U32(participant.iCounterCount);
		writer.Write_U32(participant.iAliveTicks);
		writer.Write_U32(participant.iFightTicks);
		writer.Write_U32(static_cast<uint32_t>(participant.iPartDamage >> 32u));
		writer.Write_U32(static_cast<uint32_t>(participant.iPartDamage));
		writer.Write_U32(participant.iFinishingBlows);
		writer.Write_U32(participant.iDamagingHitsTaken);
		writer.Write_U16(participant.iLowestHpPermille);
		writer.Write_U8(participant.bAliveAtClear ? 1u : 0u);
		writer.Write_U32(participant.iMinCounterGapMs);
		writer.Write_U32(participant.iKnockdowns);
		writer.Write_U32(participant.iFightMs);
	}

	return true;
}

// 호출 · CNetworkManager::Handle_RaidMvpResult(NetworkManager_Party.cpp)
bool Read_Message(CPacketReader& reader, S2C_RAID_MVP_RESULT& message)
{
	S2C_RAID_MVP_RESULT decoded{};
	uint16_t world = 0u;
	uint8_t count = 0u;

	if (!reader.Read_U16(world) || !reader.Read_U8(decoded.iGate) || !reader.Read_U8(count) || 0u == decoded.iGate ||
		decoded.iGate > 8u || count > MAX_RAID_MVP_PARTICIPANTS)
	{
		return false;
	}

	decoded.eWorldId = static_cast<WORLD_ID>(world);

	if (!Is_Known_World_Id(decoded.eWorldId))
	{
		return false;
	}

	decoded.Participants.reserve(count);

	for (uint8_t index = 0u; index < count; ++index)
	{
		RAID_MVP_PARTICIPANT participant{};
		uint8_t rawClass = 0u;
		uint32_t damageHigh = 0u, damageLow = 0u, staggerHigh = 0u, staggerLow = 0u;
		uint32_t partHigh = 0u, partLow = 0u;
		uint8_t aliveAtClear = 0u;

		// 판단 1. 참가자 ID·개체·직업·닉네임 뒤에 피해와 무력량의 상하 32비트, 카운터·생존·전투 틱, 부위 피해 상하 값을 차례로 읽는다.
		//   마무리·피격·최저 체력 비율·클리어 생존·카운터 간격·넘어짐·전투 시간까지 읽고 생존 플래그 0/1과 최저 HP 1000‰ 상한을 확인한다.
		//   읽기나 값 검증이 실패하면 해당 참가자 행을 완성하지 않는다. 앞선 바이트는 소비됐고 최종 MVP 응답은 호출자에게 대입되지 않는다.
		if (!reader.Read_U32(participant.iPlayerId) || !reader.Read_U32(participant.iNetEntityId) ||
			!reader.Read_U8(rawClass) || !reader.Read_String(participant.strNickname, MAX_NICKNAME_BYTES) ||
			!reader.Read_U32(damageHigh) || !reader.Read_U32(damageLow) || !reader.Read_U32(staggerHigh) ||
			!reader.Read_U32(staggerLow) || !reader.Read_U32(participant.iCounterCount) ||
			!reader.Read_U32(participant.iAliveTicks) || !reader.Read_U32(participant.iFightTicks) ||
			!reader.Read_U32(partHigh) || !reader.Read_U32(partLow) || !reader.Read_U32(participant.iFinishingBlows) ||
			!reader.Read_U32(participant.iDamagingHitsTaken) || !reader.Read_U16(participant.iLowestHpPermille) ||
			!reader.Read_U8(aliveAtClear) || !reader.Read_U32(participant.iMinCounterGapMs) ||
			!reader.Read_U32(participant.iKnockdowns) || !reader.Read_U32(participant.iFightMs) || aliveAtClear > 1u ||
			participant.iLowestHpPermille > 1000u)
		{
			return false;
		}

		participant.iPartDamage = (static_cast<uint64_t>(partHigh) << 32u) | partLow;
		participant.bAliveAtClear = 1u == aliveAtClear;
		participant.eCharacterClass = static_cast<CHARACTER_CLASS_ID>(rawClass);
		participant.iDamage = (static_cast<uint64_t>(damageHigh) << 32u) | damageLow;
		participant.iStagger = (static_cast<uint64_t>(staggerHigh) << 32u) | staggerLow;

		// 판단 2. 참가자 한 명의 플레이어 ID·직업·닉네임이 잘못돼도 온전한 MVP 명단으로 전달할 수 없다.
		if (INVALID_PLAYER_ID == participant.iPlayerId || !Is_Known_Character_Class(participant.eCharacterClass) ||
			!Is_Valid_PlayerNickname(participant.strNickname) || participant.iAliveTicks > participant.iFightTicks)
		{
			return false;
		}

		decoded.Participants.push_back(move(participant));
	}

	message = move(decoded);

	return true;
}

NS_END
