// Boss 도메인의 typed 요청을 wire에 쓰고, 응답을 해당 소비자에 전달한다.
#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include "NetworkPresentationFiles.h"

using namespace LostArk::Shared;

using namespace Client::NetworkPresentationFiles;

// 연결된 상태에서 C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
// 직접 호출 · CNetworkWorldEntityCommandSink::Request_EnterKoukuSaydonArena(NetworkWorldEntityCommandSink.cpp)
bool CNetworkManager::Send_DebugEnterKoukuSaydonArena(const uint32_t requestSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA message{};
	message.iRequestSequence = requestSequence;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_MarioMove
// KOUKUSAYDON_ARENA에서만 C2S_MARIO_MOVE 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_MarioMove(const uint32_t clientSequence, const LostArk::Shared::MARIO_DIRECTION direction)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_MARIO_MOVE message{};
	message.iClientSequence = clientSequence;
	message.eWorldId = m_eWorldId;
	message.eDirection = direction;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_MARIO_MOVE, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_MarioReturn
// KOUKUSAYDON_ARENA에서만 C2S_MARIO_RETURN 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_MarioReturn(const uint32_t clientSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_MARIO_RETURN message{};
	message.iClientSequence = clientSequence;
	message.eWorldId = m_eWorldId;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_MARIO_RETURN, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_MarioReturnResult
// m_MarioReturnResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_MarioReturnResult(LostArk::Shared::S2C_MARIO_RETURN_RESULT& result)
{
	// 판단 1. m_MarioReturnResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_MarioReturnResults.empty())
	{
		return false;
	}

	result = m_MarioReturnResults.front();
	m_MarioReturnResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugMarioJump
// KOUKUSAYDON_ARENA에서만 C2S_DEBUG_MARIO_JUMP 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugMarioJump(
	const uint32_t clientSequence, const LostArk::Shared::MARIO_DIRECTION direction)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_DEBUG_MARIO_JUMP message{};
	message.iClientSequence = clientSequence;
	message.eWorldId = m_eWorldId;
	message.eDirection = direction;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_MARIO_JUMP, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_DebugMarioJumpResult
// m_DebugMarioJumpResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_DebugMarioJumpResult(LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT& result)
{
	// 판단 1. m_DebugMarioJumpResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_DebugMarioJumpResults.empty())
	{
		return false;
	}

	result = m_DebugMarioJumpResults.front();
	m_DebugMarioJumpResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugMadnessForm
// 연결된 상태에서 C2S_DEBUG_SET_MADNESS_FORM 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugSetMadnessForm(
	const uint32_t requestSequence, const LostArk::Shared::PLAYER_MADNESS_FORM form)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || !Is_Known_World_Id(m_eWorldId) || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_DEBUG_SET_MADNESS_FORM message{};
	message.iRequestSequence = requestSequence;
	message.eWorldId = m_eWorldId;
	message.eForm = form;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_SET_MADNESS_FORM, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugBingoFill
// KOUKUSAYDON_ARENA에서만 C2S_DEBUG_BINGO_FILL 프레임으로 직렬화해 송신한다. sequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugBingoFill(uint32_t sequence, uint32_t cellMask, bool reset)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_DEBUG_BINGO_FILL message{};
	message.iRequestSequence = sequence;
	message.eWorldId = m_eWorldId;
	message.iCellMask = cellMask;
	message.bReset = reset;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_BINGO_FILL, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugBingoBomb
// KOUKUSAYDON_ARENA에서만 C2S_DEBUG_BINGO_BOMB 프레임으로 직렬화해 송신한다. sequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugBingoBomb(uint32_t sequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_DEBUG_BINGO_BOMB message{};
	message.iRequestSequence = sequence;
	message.eWorldId = m_eWorldId;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_BINGO_BOMB, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugBingoHammer
// KOUKUSAYDON_ARENA에서만 C2S_DEBUG_BINGO_HAMMER 프레임으로 직렬화해 송신한다. sequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugBingoHammer(uint32_t sequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_DEBUG_BINGO_HAMMER message{};
	message.iRequestSequence = sequence;
	message.eWorldId = m_eWorldId;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_BINGO_HAMMER, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugKoukuHudMode
// KOUKUSAYDON_ARENA에서만 C2S_DEBUG_SET_KOUKU_HUD_MODE 프레임으로 직렬화해 송신한다. sequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugKoukuHudMode(uint32_t sequence, LostArk::Shared::KOUKU_HUD_MODE mode)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_DEBUG_SET_KOUKU_HUD_MODE message{};
	message.iRequestSequence = sequence;
	message.eWorldId = m_eWorldId;
	message.eMode = mode;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_SET_KOUKU_HUD_MODE, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_DebugKoukuHudModeResult
// m_DebugKoukuHudModeResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_DebugKoukuHudModeResult(LostArk::Shared::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT& result)
{
	// 판단 1. m_DebugKoukuHudModeResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_DebugKoukuHudModeResults.empty())
	{
		return false;
	}

	result = m_DebugKoukuHudModeResults.front();
	m_DebugKoukuHudModeResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_DebugMadnessFormResult
// m_DebugMadnessFormResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_DebugMadnessFormResult(LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT& result)
{
	// 판단 1. m_DebugMadnessFormResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_DebugMadnessFormResults.empty())
	{
		return false;
	}

	result = m_DebugMadnessFormResults.front();
	m_DebugMadnessFormResults.pop_front();

	return true;
}

// 연결된 상태에서 C2S_VALTAN_TEST_REQUEST 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
// 직접 호출 · CLevel_ValtanArena::Submit_Test(Level_ValtanArena.cpp)
bool CNetworkManager::Send_ValtanTest(
	const uint32_t requestSequence,
	const LostArk::Shared::VALTAN_TEST_OPERATION operation,
	const uint32_t targetHealthBar)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_VALTAN_TEST_REQUEST message{};
	message.iRequestSequence = requestSequence;
	message.eOperation = operation;
	message.iTargetHealthBar = targetHealthBar;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_VALTAN_TEST_REQUEST, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 연결된 상태에서 C2S_VALTAN_TEST_REQUEST 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
// 직접 호출 · CValtanPatternTestService::Send_Request(ValtanPatternTestService.cpp)
bool CNetworkManager::Send_ValtanPatternTestById(
	const uint32_t requestSequence,
	const string_view bossPlacementId,
	const string_view patternId,
	const LostArk::Shared::GameplayDataRevision& expectedActiveDefinitionRevision)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_VALTAN_TEST_REQUEST message{};
	message.iRequestSequence = requestSequence;
	message.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
	message.iTargetHealthBar = 0u;
	message.strBossPlacementId = string{bossPlacementId};
	message.strPatternId = string{patternId};
	message.ExpectedDefinitionRevision = expectedActiveDefinitionRevision;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_VALTAN_TEST_REQUEST, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// C2S_VALTAN_TEST_REQUEST 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_ValtanPatternRestart(const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& message)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || VALTAN_TEST_OPERATION::RESTART_PATTERN_ID != message.eOperation)
	{
		return false;
	}

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_VALTAN_TEST_REQUEST, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 연결된 상태에서 C2S_VALTAN_TEST_REQUEST 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_ValtanNextPatternCommand(const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& message)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || (VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID != message.eOperation &&
							VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID != message.eOperation &&
							VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID != message.eOperation))
	{
		return false;
	}

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_VALTAN_TEST_REQUEST, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_KoukuRaid
// 연결된 상태에서 C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_KoukuRaid(const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	CPacketWriter writer;

	if (!Write_Message(writer, request))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST, writer.Get_Buffer(), frame) &&
		   Send_All(frame);
}

// C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_KoukuSaydonPatternTest(
	const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& message)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || (message.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED &&
							message.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_ALL &&
							message.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_BUNDLE &&
							message.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::STOP &&
							message.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::RESTART_BUNDLE))
	{
		return false;
	}

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(
			   PACKET_TYPE::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST,
			   payloadWriter.Get_Buffer(),
			   frameBytes) &&
		   Send_All(frameBytes);
}

// 연결된 상태에서 C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK 프레임으로 직렬화해 송신한다.
// 직접 호출 · CKoukuSaydonPatternTestService::Submit(KoukuSaydonPatternTestService.cpp)
bool CNetworkManager::Send_KoukuSaydonPatternTestDraft(
	LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& message, const string_view rows)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || rows.empty() || rows.size() > MAX_KOUKUSAYDON_DRAFT_BYTES ||
		(message.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED &&
		 message.eOperation != KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_BUNDLE))
	{
		return false;
	}

	string hash;

	if (!HashBytesSha256(rows, hash) || !Try_Parse_GameplayDataRevision(hash, message.Scope.DraftRowsRevision))
	{
		return false;
	}

	CPacketWriter requestShape;

	if (!Write_Message(requestShape, message))
	{
		return false;
	}

	for (size_t offset = 0u; offset < rows.size(); offset += MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES)
	{
		C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK chunk;
		chunk.iRequestSequence = message.iRequestSequence;
		chunk.iOffsetBytes = static_cast<uint32_t>(offset);
		chunk.iTotalBytes = static_cast<uint32_t>(rows.size());
		chunk.RowsRevision = message.Scope.DraftRowsRevision;
		chunk.strBytes = rows.substr(offset, MAX_KOUKUSAYDON_DRAFT_CHUNK_BYTES);
		CPacketWriter writer;
		vector<uint8_t> frame;

		if (!Write_Message(writer, chunk) ||
			!Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK, writer.Get_Buffer(), frame) ||
			!Send_All(frame, PACKET_TYPE::C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK))
		{
			return false;
		}
	}

	return Send_KoukuSaydonPatternTest(message);
}

// 연결된 상태에서 C2S_DEBUG_VALTAN_PATTERN_FLOW_START 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_ValtanPatternFlowStart(const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& message)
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

	return Build_Packet_Frame(
			   PACKET_TYPE::C2S_DEBUG_VALTAN_PATTERN_FLOW_START,
			   payloadWriter.Get_Buffer(),
			   frameBytes) &&
		   Send_All(frameBytes);
}

// 연결된 상태에서 C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_ValtanPatternFlowStopAfterCurrent(
	const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& message)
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

	return Build_Packet_Frame(
			   PACKET_TYPE::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT,
			   payloadWriter.Get_Buffer(),
			   frameBytes) &&
		   Send_All(frameBytes);
}

// 연결된 상태에서 C2S_VALTAN_DECISION_TRACE_QUERY 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
// 직접 호출 · CBalanceTool::RequestValtanDecisionTrace(BalanceTool.cpp)
bool CNetworkManager::Send_ValtanDecisionTraceQuery(
	const uint32_t requestSequence, const string_view bossPlacementId, const uint64_t afterTraceSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_ValtanDecisionTraceState.isQueryPending)
	{
		return false;
	}

	C2S_VALTAN_DECISION_TRACE_QUERY message{};
	message.iRequestSequence = requestSequence;
	message.strBossPlacementId = string{bossPlacementId};
	message.iAfterTraceSequence = afterTraceSequence;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_VALTAN_DECISION_TRACE_QUERY, payloadWriter.Get_Buffer(), frameBytes) ||
		!Send_All(frameBytes))
	{
		return false;
	}

	m_ValtanDecisionTraceState.isQueryPending = true;
	m_ValtanDecisionTraceState.iSubmittedRequestSequence = requestSequence;
	m_ValtanDecisionTraceState.strSubmittedBossPlacementId = string{bossPlacementId};
	m_ValtanDecisionTraceState.iSubmittedAfterTraceSequence = afterTraceSequence;

	return true;
}

// m_ValtanTestResults에서 가장 먼저 도착한 결과를 message에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_ValtanTestResult(LostArk::Shared::S2C_VALTAN_TEST_RESULT& message)
{
	// 판단 1. m_ValtanTestResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_ValtanTestResults.empty())
	{
		return false;
	}

	message = m_ValtanTestResults.front();
	m_ValtanTestResults.pop_front();

	return true;
}

// m_ValtanPatternTestByIdResults에서 가장 먼저 도착한 결과를 message에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_ValtanPatternTestByIdResult(LostArk::Shared::S2C_VALTAN_TEST_RESULT& message)
{
	// 판단 1. m_ValtanPatternTestByIdResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_ValtanPatternTestByIdResults.empty())
	{
		return false;
	}

	message = std::move(m_ValtanPatternTestByIdResults.front());
	m_ValtanPatternTestByIdResults.pop_front();

	return true;
}

// m_ValtanTestLifecycleEvents에서 가장 먼저 도착한 결과를 message에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_ValtanTestLifecycle(LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE& message)
{
	// 판단 1. m_ValtanTestLifecycleEvents에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_ValtanTestLifecycleEvents.empty())
	{
		return false;
	}

	message = std::move(m_ValtanTestLifecycleEvents.front());
	m_ValtanTestLifecycleEvents.pop_front();

	return true;
}

// m_KoukuSaydonPatternTestResults에서 가장 먼저 도착한 결과를 message에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_KoukuSaydonPatternTestResult(
	LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& message)
{
	// 판단 1. m_KoukuSaydonPatternTestResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_KoukuSaydonPatternTestResults.empty())
	{
		return false;
	}

	message = std::move(m_KoukuSaydonPatternTestResults.front());
	m_KoukuSaydonPatternTestResults.pop_front();

	return true;
}

// m_KoukuSaydonPatternTestLifecycleEvents에서 가장 먼저 도착한 결과를 message에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_KoukuSaydonPatternTestLifecycle(
	LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE& message)
{
	// 판단 1. m_KoukuSaydonPatternTestLifecycleEvents에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_KoukuSaydonPatternTestLifecycleEvents.empty())
	{
		return false;
	}

	message = std::move(m_KoukuSaydonPatternTestLifecycleEvents.front());
	m_KoukuSaydonPatternTestLifecycleEvents.pop_front();

	return true;
}

// m_ValtanPatternFlowResults에서 가장 먼저 도착한 결과를 message에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_ValtanPatternFlowResult(
	LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& message)
{
	// 판단 1. m_ValtanPatternFlowResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_ValtanPatternFlowResults.empty())
	{
		return false;
	}

	message = std::move(m_ValtanPatternFlowResults.front());
	m_ValtanPatternFlowResults.pop_front();

	return true;
}

// m_ValtanPatternFlowLifecycleEvents에서 가장 먼저 도착한 결과를 message에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_ValtanPatternFlowLifecycle(
	LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& message)
{
	// 판단 1. m_ValtanPatternFlowLifecycleEvents에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_ValtanPatternFlowLifecycleEvents.empty())
	{
		return false;
	}

	message = std::move(m_ValtanPatternFlowLifecycleEvents.front());
	m_ValtanPatternFlowLifecycleEvents.pop_front();

	return true;
}

// 수신해 보관한 최신 발탄 의사결정 추적이 있는 경우에만 out으로 복사한다. 기록을 소비하지 않아 반복 조회할 수 있다.
bool CNetworkManager::Try_Get_LatestValtanDecisionTrace(
	LostArk::Shared::GameplayDataRevision& outDefinitionRevision,
	LostArk::Shared::VALTAN_DECISION_TRACE_WIRE& outTrace) const
{
	// 판단 1. outDefinitionRevision 갱신에 필요한 m_ValtanDecisionTraceState의 조건을 먼저 확인한다.
	// !m_ValtanDecisionTraceState.hasLatestTrace인 경우에는 false를 반환한다.
	if (!m_ValtanDecisionTraceState.hasLatestTrace)
	{
		return false;
	}

	outDefinitionRevision = m_ValtanDecisionTraceState.LatestDefinitionRevision;
	outTrace = m_ValtanDecisionTraceState.LatestTrace;

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugKillGateBosses
// 연결된 상태에서 C2S_DEBUG_KILL_GATE_BOSSES 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_DebugKillGateBosses(const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES& request)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_KILL_GATE_BOSSES, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_DebugKillGateBossesResult
// m_DebugKillGateBossesResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_DebugKillGateBossesResult(LostArk::Shared::S2C_DEBUG_KILL_GATE_BOSSES_RESULT& result)
{
	// 판단 1. m_DebugKillGateBossesResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_DebugKillGateBossesResults.empty())
	{
		return false;
	}

	result = m_DebugKillGateBossesResults.front();
	m_DebugKillGateBossesResults.pop_front();

	return true;
}

// reader에서 해석한 S2C_MARIO_RETURN_RESULT 결과를 m_MarioReturnResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_MarioReturnResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_MARIO_RETURN_RESULT result{};

	// 판단 1. m_MarioReturnResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_MarioReturnResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_MARIO_RETURN_RESULT,
			"m_MarioReturnResults depth=" + std::to_string(m_MarioReturnResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_MarioReturnResults.push_back(result);
}

// reader에서 해석한 S2C_DEBUG_MARIO_JUMP_RESULT 결과를 m_DebugMarioJumpResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugMarioJumpResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_MARIO_JUMP_RESULT result{};

	// 판단 1. m_DebugMarioJumpResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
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

	if (m_DebugMarioJumpResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_MARIO_JUMP_RESULT,
			"m_DebugMarioJumpResults depth=" + std::to_string(m_DebugMarioJumpResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_DebugMarioJumpResults.push_back(result);
}

// reader에서 해석한 S2C_DEBUG_KILL_GATE_BOSSES_RESULT 결과를 m_DebugKillGateBossesResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugKillGateBossesResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_KILL_GATE_BOSSES_RESULT result{};

	// 판단 1. m_DebugKillGateBossesResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을
	// 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_DebugKillGateBossesResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(WSAENOBUFS);
		return;
	}

	m_DebugKillGateBossesResults.push_back(result);
}

// reader에서 해석한 S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT 결과를 m_DebugKoukuHudModeResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugSetKoukuHUDModeResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT result{};

	// 판단 1. m_DebugKoukuHudModeResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두
	// 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_DebugKoukuHudModeResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT,
			"m_DebugKoukuHudModeResults depth=" + std::to_string(m_DebugKoukuHudModeResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_DebugKoukuHudModeResults.push_back(result);
}

// reader에서 해석한 S2C_DEBUG_SET_MADNESS_FORM_RESULT 결과를 m_DebugMadnessFormResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugSetMadnessFormResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_SET_MADNESS_FORM_RESULT result{};

	// 판단 1. m_DebugMadnessFormResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두
	// 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_DebugMadnessFormResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_SET_MADNESS_FORM_RESULT,
			"m_DebugMadnessFormResults depth=" + std::to_string(m_DebugMadnessFormResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_DebugMadnessFormResults.push_back(result);
}

// reader에서 해석한 S2C_VALTAN_TEST_RESULT 결과를 m_ValtanPatternTestByIdResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_ValtanTestResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_VALTAN_TEST_RESULT result{};

	if (!Read_Message(reader, result) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	if (VALTAN_TEST_OPERATION::PLAY_PATTERN_ID == result.eOperation ||
		VALTAN_TEST_OPERATION::RESTART_PATTERN_ID == result.eOperation ||
		VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID == result.eOperation ||
		VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID == result.eOperation ||
		VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == result.eOperation)
	{
		// 판단 1. m_ValtanPatternTestByIdResults.push_back 호출에 필요한 m_ValtanPatternTestByIdResults의 조건을 먼저
		// 확인한다. m_ValtanPatternTestByIdResults.size() >= MAX_REVISION_CONTROL_QUEUE인 경우에는 이 호출을 끝낸다.
		if (m_ValtanPatternTestByIdResults.size() >= MAX_REVISION_CONTROL_QUEUE)
		{
			Fail_Protocol(
				WSAENOBUFS,
				SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
				PACKET_TYPE::S2C_VALTAN_TEST_RESULT,
				"m_ValtanPatternTestByIdResults depth=" + std::to_string(m_ValtanPatternTestByIdResults.size()) +
					" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
			return;
		}

		m_ValtanPatternTestByIdResults.push_back(std::move(result));
	}
	else
	{
		m_ValtanTestResults.push_back(std::move(result));
	}
}

// reader에서 해석한 S2C_VALTAN_TEST_LIFECYCLE 결과를 m_ValtanTestLifecycleEvents에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_ValtanTestLifecycle(LostArk::Shared::CPacketReader& reader)
{
	S2C_VALTAN_TEST_LIFECYCLE lifecycle{};

	// 판단 1. m_ValtanTestLifecycleEvents.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을
	// 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, lifecycle) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (m_ValtanTestLifecycleEvents.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE,
			"m_ValtanTestLifecycleEvents depth=" + std::to_string(m_ValtanTestLifecycleEvents.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_ValtanTestLifecycleEvents.push_back(std::move(lifecycle));
}

// reader에서 해석한 S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT 결과를 m_KoukuSaydonPatternTestResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugKoukuSaydonPatternTestResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};

	// 판단 1. m_KoukuSaydonPatternTestResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두
	// 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
			PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT,
			"S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT payload decode failed or trailing bytes present.");
		return;
	}

	if (m_KoukuSaydonPatternTestResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT,
			"m_KoukuSaydonPatternTestResults depth=" + std::to_string(m_KoukuSaydonPatternTestResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_KoukuSaydonPatternTestResults.push_back(std::move(result));
}

// reader에서 해석한 S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE 결과를 m_KoukuSaydonPatternTestLifecycleEvents에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugKoukuSaydonPatternTestLifecycle(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE lifecycle{};

	// 판단 1. m_KoukuSaydonPatternTestLifecycleEvents.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가
	// 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, lifecycle) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(
			WSAEINVAL,
			SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
			PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE,
			"S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE payload decode failed or trailing bytes present.");
		return;
	}

	if (m_KoukuSaydonPatternTestLifecycleEvents.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE,
			"m_KoukuSaydonPatternTestLifecycleEvents depth=" +
				std::to_string(m_KoukuSaydonPatternTestLifecycleEvents.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_KoukuSaydonPatternTestLifecycleEvents.push_back(std::move(lifecycle));
}

// reader에서 해석한 S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT 결과를 m_ValtanPatternFlowResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugValtanPatternFlowResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT result{};

	// 판단 1. m_ValtanPatternFlowResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두
	// 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (m_ValtanPatternFlowResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT,
			"m_ValtanPatternFlowResults depth=" + std::to_string(m_ValtanPatternFlowResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_ValtanPatternFlowResults.push_back(std::move(result));
}

// reader에서 해석한 S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE 결과를 m_ValtanPatternFlowLifecycleEvents에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugValtanPatternFlowLifecycle(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE lifecycle{};

	// 판단 1. m_ValtanPatternFlowLifecycleEvents.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이
	// 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, lifecycle) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (m_ValtanPatternFlowLifecycleEvents.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE,
			"m_ValtanPatternFlowLifecycleEvents depth=" + std::to_string(m_ValtanPatternFlowLifecycleEvents.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_ValtanPatternFlowLifecycleEvents.push_back(std::move(lifecycle));
}

// S2C_VALTAN_DECISION_TRACE_RESPONSE 본문을 reader에서 읽는다. 디코딩 실패나 뒤에 남은 바이트는 프로토콜 오류로 처리한다.
void CNetworkManager::Handle_ValtanDecisionTraceResponse(LostArk::Shared::CPacketReader& reader)
{
	S2C_VALTAN_DECISION_TRACE_RESPONSE response{};

	// 판단 1. m_ValtanDecisionTraceState.isQueryPending 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두
	// 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, response) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (!m_ValtanDecisionTraceState.isQueryPending ||
		response.iRequestSequence != m_ValtanDecisionTraceState.iSubmittedRequestSequence ||
		response.strBossPlacementId != m_ValtanDecisionTraceState.strSubmittedBossPlacementId ||
		(VALTAN_DECISION_TRACE_QUERY_RESULT::TRACE == response.eResult &&
		 response.Trace.iTraceSequence <= m_ValtanDecisionTraceState.iSubmittedAfterTraceSequence))
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	m_ValtanDecisionTraceState.isQueryPending = false;
	m_ValtanDecisionTraceState.hasLatestResponse = true;
	m_ValtanDecisionTraceState.iLatestResponseRequestSequence = response.iRequestSequence;
	m_ValtanDecisionTraceState.eLatestResponse = response.eResult;

	if (VALTAN_DECISION_TRACE_QUERY_RESULT::TRACE == response.eResult)
	{
		m_ValtanDecisionTraceState.hasLatestTrace = true;
		m_ValtanDecisionTraceState.strLatestBossPlacementId = std::move(response.strBossPlacementId);
		m_ValtanDecisionTraceState.LatestDefinitionRevision = response.DefinitionRevision;
		m_ValtanDecisionTraceState.LatestTrace = std::move(response.Trace);
	}
}

// reader에서 S2C_KOUKUSAYDON_RAID_STATE를 읽어 KOUKUSAYDON_RAID_STATE 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_KoukuSaydonRaidState(LostArk::Shared::CPacketReader& reader)
{
	S2C_KOUKUSAYDON_RAID_STATE state{};

	// 판단 1. 메시지 본문이 모두 해석되어도 남은 바이트가 있으면 이 패킷 형식과 일치하지 않는다. 읽기와 전체 소비가 모두 성공한 경우에만 다음 단계로 넘긴다.
	if (!Read_Message(reader, state) || reader.Get_RemainingSize() != 0u)
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::KOUKUSAYDON_RAID_STATE;
	event.KoukuRaidState = std::move(state);
	Enqueue_ReplicationEvent(std::move(event));
}

// reader에서 S2C_KOUKUSAYDON_BUNDLE_STATE를 읽어 KOUKUSAYDON_BUNDLE_STATE 복제 이벤트로 큐에 넘긴다.
void CNetworkManager::Handle_KoukuSaydonBundleState(LostArk::Shared::CPacketReader& reader)
{
	S2C_KOUKUSAYDON_BUNDLE_STATE state{};

	// 판단 1. event.eType 갱신에 필요한 state의 조건을 먼저 확인한다. !Read_Message(reader, state) || 0 !=
	// reader.Get_RemainingSize()인 경우에는 이 호출을 끝낸다.
	if (!Read_Message(reader, state) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	Client::CLIENT_REPLICATION_EVENT event{};
	event.eType = Client::CLIENT_REPLICATION_EVENT_TYPE::KOUKUSAYDON_BUNDLE_STATE;
	event.KoukuBundleState = std::move(state);
	Enqueue_ReplicationEvent(std::move(event));
}
