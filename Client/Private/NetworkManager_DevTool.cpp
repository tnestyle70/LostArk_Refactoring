// DevTool 도메인의 typed 요청을 wire에 쓰고, 응답을 해당 소비자에 전달한다.
#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include "PlayerSkillCatalog.h"
#include "CombatHUDViewModel.h"

using namespace LostArk::Shared;

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugUseEsther
// 연결된 상태에서 C2S_DEBUG_USE_ESTHER 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.

bool CNetworkManager::Send_DebugUseEsther(
	const uint32_t requestSequence, const LostArk::Shared::ESTHER_ID esther, const float aimX, const float aimZ)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || !Is_Known_World_Id(m_eWorldId) || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_DEBUG_USE_ESTHER message{};
	message.iRequestSequence = requestSequence;
	message.eWorldId = m_eWorldId;
	message.eEsther = esther;
	message.fAimX = aimX;
	message.fAimZ = aimZ;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_USE_ESTHER, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugKillSelf
// 연결된 상태에서 C2S_DEBUG_KILL_SELF 프레임으로 직렬화해 송신한다. clientSequence는 패킷의 iClientSequence 필드에 기록한다.
#ifdef _DEBUG
bool CNetworkManager::Send_DebugKillSelf(const uint32_t clientSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_DEBUG_KILL_SELF message{};
	message.iClientSequence = clientSequence;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_KILL_SELF, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}
#endif

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugTeleportToPosition
// 연결된 상태에서 C2S_DEBUG_TELEPORT_TO_POSITION 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugTeleportToPosition(
	const uint32_t requestSequence, const float pickedX, const float pickedY, const float pickedZ)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || !Is_Known_World_Id(m_eWorldId) || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	C2S_DEBUG_TELEPORT_TO_POSITION message{};
	message.iRequestSequence = requestSequence;
	message.eWorldId = m_eWorldId;
	message.fPositionX = pickedX;
	message.fPositionY = pickedY;
	message.fPositionZ = pickedZ;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_TELEPORT_TO_POSITION, writer.Get_Buffer(), frame) &&
		   Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_DebugTeleportResult
// m_DebugTeleportResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_DebugTeleportResult(LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& result)
{
	// 판단 1. m_DebugTeleportResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_DebugTeleportResults.empty())
	{
		return false;
	}

	result = m_DebugTeleportResults.front();
	m_DebugTeleportResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugResummonWaveMonsters
// KOUKUSAYDON_ARENA에서만 C2S_DEBUG_RESUMMON_WAVE_MONSTERS 프레임으로 직렬화해 송신한다. sequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugResummonWaveMonsters(uint32_t sequence, LostArk::Shared::WAVE_MONSTER_BUTTON button)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || INVALID_PLAYER_ID == m_iLocalPlayerId ||
		(WORLD_ID::KOUKUSAYDON_ARENA != m_eWorldId && WORLD_ID::VALTAN_ARENA != m_eWorldId))
	{
		return false;
	}

	C2S_DEBUG_RESUMMON_WAVE_MONSTERS message{};
	message.iRequestSequence = sequence;
	message.eWorldId = m_eWorldId;
	message.eButton = button;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	vector<uint8_t> frame;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_RESUMMON_WAVE_MONSTERS, writer.Get_Buffer(), frame) &&
		   Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugReturnToKoukuStart
// 연결된 상태에서 C2S_DEBUG_TELEPORT_TO_PLACEMENT 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_DebugTeleportToPlacement(const uint32_t requestSequence, const string_view placementId)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_DEBUG_TELEPORT_TO_PLACEMENT message{};
	message.iRequestSequence = requestSequence;
	message.strPlacementId.assign(placementId.begin(), placementId.end());
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_TELEPORT_TO_PLACEMENT, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 연결된 상태에서 C2S_SPAWN_WORLD_ENTITY 프레임으로 직렬화해 송신한다.
// 직접 호출 · CNetworkWorldEntityCommandSink::Request_SpawnWorldEntity(NetworkWorldEntityCommandSink.cpp)
bool CNetworkManager::Send_SpawnWorldEntity(const string_view placementId, uint64_t* outRequestToken)
{
	if (outRequestToken)
	{
		*outRequestToken = 0u;
	}

	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_nextWorldEntitySpawnToken == 0u ||
		m_WorldEntitySpawnRequests.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		return false;
	}

	C2S_SPAWN_WORLD_ENTITY message{};
	message.strPlacementId = string{placementId};
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_SPAWN_WORLD_ENTITY, payloadWriter.Get_Buffer(), frameBytes))
	{
		return false;
	}

	const uint64_t token = m_nextWorldEntitySpawnToken++;

	m_WorldEntitySpawnRequests.push_back({string{placementId}, token});

	if (!Send_All(frameBytes))
	{
		// Send_All can close the connection and clear all inbound state.
		if (!m_WorldEntitySpawnRequests.empty() && m_WorldEntitySpawnRequests.back().token == token)
		{
			m_WorldEntitySpawnRequests.pop_back();
		}

		return false;
	}

	if (outRequestToken)
	{
		*outRequestToken = token;
	}

	return true;
}

// 연결된 상태에서 C2S_DESPAWN_ALL_WORLD_ENTITIES 프레임으로 직렬화해 송신한다. requestSequence는 패킷의 iRequestSequence 필드에 기록한다.
// 직접 호출 · CNetworkWorldEntityCommandSink::Request_DespawnAllWorldEntities(NetworkWorldEntityCommandSink.cpp)
bool CNetworkManager::Send_DespawnAllWorldEntities(const uint32_t requestSequence)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	C2S_DESPAWN_ALL_WORLD_ENTITIES message{};
	message.iRequestSequence = requestSequence;
	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(PACKET_TYPE::C2S_DESPAWN_ALL_WORLD_ENTITIES, payloadWriter.Get_Buffer(), frameBytes) &&
		   Send_All(frameBytes);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_MaharakaAITuning
// MAHARAKA에서만 C2S_MAHARAKA_AI_TUNING 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_MaharakaAITuning(const LostArk::Shared::C2S_MAHARAKA_AI_TUNING& request)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_eWorldId != WORLD_ID::MAHARAKA || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_MAHARAKA_AI_TUNING, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_MaharakaAITuning
// m_MaharakaAITuningResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_MaharakaAITuning(LostArk::Shared::S2C_MAHARAKA_AI_TUNING& result)
{
	// 판단 1. m_MaharakaAITuningResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_MaharakaAITuningResults.empty())
	{
		return false;
	}

	result = std::move(m_MaharakaAITuningResults.front());
	m_MaharakaAITuningResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_DebugWorldPlayback
// 연결된 상태에서 C2S_DEBUG_WORLD_PLAYBACK 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_DebugWorldPlayback(const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || request.eWorldId != m_eWorldId || INVALID_PLAYER_ID == m_iLocalPlayerId)
	{
		return false;
	}

	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_DEBUG_WORLD_PLAYBACK, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_DebugWorldPlaybackResult
// m_DebugWorldPlaybackResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_DebugWorldPlaybackResult(LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT& result)
{
	// 판단 1. m_DebugWorldPlaybackResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_DebugWorldPlaybackResults.empty())
	{
		return false;
	}

	result = std::move(m_DebugWorldPlaybackResults.front());
	m_DebugWorldPlaybackResults.pop_front();

	return true;
}

// m_WorldEntitySpawnResults에서 가장 먼저 도착한 결과를 outRequestToken에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_WorldEntitySpawnResult(
	LostArk::Shared::S2C_WORLD_ENTITY_SPAWN_RESULT& message, uint64_t* outRequestToken)
{
	if (outRequestToken)
	{
		*outRequestToken = 0u;
	}

	// 판단 1. m_WorldEntitySpawnResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_WorldEntitySpawnResults.empty())
	{
		return false;
	}

	if (outRequestToken)
	{
		*outRequestToken = m_WorldEntitySpawnResults.front().token;
	}

	message = std::move(m_WorldEntitySpawnResults.front().message);
	m_WorldEntitySpawnResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_SetCooldownMode
// 연결된 상태에서 C2S_SET_COOLDOWN_MODE 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_SetCooldownMode(const LostArk::Shared::C2S_SET_COOLDOWN_MODE& request)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_SET_COOLDOWN_MODE, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_SetCooldownModeResult
// m_SetCooldownModeResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_SetCooldownModeResult(LostArk::Shared::S2C_SET_COOLDOWN_MODE_RESULT& result)
{
	// 판단 1. m_SetCooldownModeResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_SetCooldownModeResults.empty())
	{
		return false;
	}

	result = m_SetCooldownModeResults.front();
	m_SetCooldownModeResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_BalanceRefresh
// Is_Connected 검사를 통과하지 못한 경우 false를 반환한다. true 값을 m_bBalanceRefreshRequested에 기록한다.
bool CNetworkManager::Request_BalanceRefresh()
{
	if (!Is_Connected())
	{
		return false;
	}

	m_bBalanceRefreshRequested = true;

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Request_BalancePatch
// 연결된 상태에서 C2S_BALANCE_PATCH 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_BalancePatch(const LostArk::Shared::C2S_BALANCE_PATCH& request)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	CPacketWriter writer;
	vector<uint8_t> frame;

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_BALANCE_PATCH, writer.Get_Buffer(), frame) && Send_All(frame);
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Consume_BalanceResult
// m_BalanceResults에서 가장 먼저 도착한 결과를 result에 넘기고 큐에서 제거한다. 비어 있으면 false다.
bool CNetworkManager::Try_Consume_BalanceResult(LostArk::Shared::S2C_BALANCE_RESULT& result)
{
	// 판단 1. m_BalanceResults에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_BalanceResults.empty())
	{
		return false;
	}

	result = std::move(m_BalanceResults.front());
	m_BalanceResults.pop_front();

	return true;
}

// 직접 호출 · NetworkPlayerCommandSink.cpp의 CNetworkPlayerCommandSink::Copy_BalanceSnapshot
// m_BalanceNumericRevision가 유효하지 않은 경우 또는 revision 값이 m_BalanceNumericRevision와 같은 경우 false를 반환한다. m_BalanceNumericRevision 값을 인자 revision에 기록한다.
bool CNetworkManager::Copy_BalanceSnapshot(
	LostArk::Shared::GameplayDataRevision& revision, vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>& entries) const
{
	if (!m_BalanceNumericRevision.Is_Valid() || revision == m_BalanceNumericRevision)
	{
		return false;
	}

	revision = m_BalanceNumericRevision;
	entries = m_BalanceEntries;

	return true;
}

// 호출 위치 · CNetworkManager::Pump_BalanceSnapshot
// C2S_BALANCE_QUERY 프레임으로 직렬화해 송신한다. m_iBalancePendingQuery는 패킷의 iRequestSequence 필드에 기록한다.
bool CNetworkManager::Send_BalanceQueryPage(const uint32_t page)
{
	C2S_BALANCE_QUERY request;
	request.iRequestSequence = m_iBalancePendingQuery;
	request.iPageIndex = page;
	CPacketWriter writer;
	vector<uint8_t> frame;

	m_iBalanceQueryStarted = GetTickCount64();

	return Write_Message(writer, request) &&
		   Build_Packet_Frame(PACKET_TYPE::C2S_BALANCE_QUERY, writer.Get_Buffer(), frame) && Send_All(frame);
}

// Is_Connected 검사를 통과하지 못한 경우 또는 m_iLocalPlayerId 값이 LostArk::Shared::INVALID_PLAYER_ID와 같은 경우 이 단계에서 반환한다. false 값을 m_bBalanceRefreshRequested에 기록한다.
void CNetworkManager::Pump_BalanceSnapshot()
{
	if (!Is_Connected() || m_iLocalPlayerId == LostArk::Shared::INVALID_PLAYER_ID)
	{
		return;
	}

	// 판단 1. 5초 넘게 끝나지 않은 페이지 조회는 모으던 행을 버리고 첫 페이지부터 다시 요청한다. 서로 다른 요청의
	// 페이지를 섞지 않도록 새 요청 번호와 빈 임시 목록을 함께 준비한다.
	if (m_iBalancePendingQuery && GetTickCount64() - m_iBalanceQueryStarted > 5000u)
	{
		m_iBalancePendingQuery = 0u;
		m_BalanceStagingEntries.clear();
		m_bBalanceRefreshRequested = true;
	}

	if (m_iBalancePendingQuery || !m_bBalanceRefreshRequested)
	{
		return;
	}

	if (++m_iBalanceQuerySequence < 0x80000000u)
	{
		m_iBalanceQuerySequence = 0x80000001u;
	}

	m_iBalancePendingQuery = m_iBalanceQuerySequence;
	m_iBalanceNextPage = m_iBalancePageCount = 0u;
	m_BalanceStagingRevision = {};
	m_BalanceStagingEntries.clear();
	m_bBalanceRefreshRequested = false;

	if (!Send_BalanceQueryPage(0u))
	{
		m_iBalancePendingQuery = 0u;
		m_bBalanceRefreshRequested = true;
	}
}

void CNetworkManager::Receive_BalanceSnapshot(const LostArk::Shared::S2C_BALANCE_SNAPSHOT& snapshot)
{
	// 판단 1. 한 요청에서 여러 페이지를 받는다. 이미 끝난 요청이나 이전 요청에 대한 응답은 현재 조회에 섞을 수 없다.
	if (!m_iBalancePendingQuery || snapshot.iRequestSequence != m_iBalancePendingQuery)
	{
		return;
	}

	// 예외 1. 페이지가 순서대로 도착해야 빠진 행 없이 이어 붙일 수 있다.
	// 예외 2. 도중에 서버의 밸런스 값이 바뀌면 리비전이나 페이지 수가 달라질 수 있다. 현재 표시 목록은 살려 두고 처음부터 다시 요청한다.
	if (snapshot.iPageIndex != m_iBalanceNextPage || !snapshot.iPageCount ||
		snapshot.iPageCount > LostArk::Shared::MAX_BALANCE_PAGES ||
		(m_iBalanceNextPage &&
		 (snapshot.NumericRevision != m_BalanceStagingRevision || snapshot.iPageCount != m_iBalancePageCount)))
	{
		m_iBalancePendingQuery = 0u;
		m_BalanceStagingEntries.clear();
		m_bBalanceRefreshRequested = true;
		return;
	}

	// 판단 1-1. 첫 페이지가 이번 조회의 리비전과 끝을 정한다. 이후 페이지에는 같은 기준을 적용한다.
	if (!m_iBalanceNextPage)
	{
		m_BalanceStagingRevision = snapshot.NumericRevision;
		m_iBalancePageCount = snapshot.iPageCount;
	}

	m_BalanceStagingEntries.insert(m_BalanceStagingEntries.end(), snapshot.Entries.begin(), snapshot.Entries.end());

	if (++m_iBalanceNextPage < m_iBalancePageCount)
	{
		if (!Send_BalanceQueryPage(m_iBalanceNextPage))
		{
			m_iBalancePendingQuery = 0u;
			m_bBalanceRefreshRequested = true;
		}

		return;
	}

	// 판단 2. 마지막 페이지를 받았어도 요청했던 리비전과 다르면 후보 목록을 폐기한다.
	m_iBalancePendingQuery = 0u;

	if (m_BalanceExpectedRevision.Is_Valid() && m_BalanceExpectedRevision != m_BalanceStagingRevision)
	{
		m_BalanceStagingEntries.clear();
		m_bBalanceRefreshRequested = true;
		return;
	}

	// 판단 2-1. 도메인·항목·필드 조합은 전체 스냅샷에서 하나여야 한다. 서로 다른 페이지 사이에 걸친 중복도 여기서 잡는다.
	unordered_set<string> identities;

	for (const auto& entry : m_BalanceStagingEntries)
	{
		string identity =
			std::to_string(static_cast<unsigned>(entry.eDomain)) + "|" + entry.strId + "|" + entry.strField;

		if (!identities.insert(std::move(identity)).second)
		{
			Fail_Protocol(WSAEINVAL);
			return;
		}
	}

	// 판단 3. 완결된 조회 한 건을 한꺼번에 교체해 스킬 카탈로그와 전투 HUD가 같은 값을 읽게 한다.
	m_BalanceNumericRevision = m_BalanceStagingRevision;
	m_BalanceExpectedRevision = {};
	m_BalanceEntries = std::move(m_BalanceStagingEntries);
	Client::CPlayerSkillCatalog::Apply_ServerNumericSnapshot(m_BalanceEntries);
	Client::CCombatHUDViewModel::Get().Apply_ServerNumericSnapshot(m_BalanceEntries);
}

// reader에서 해석한 S2C_DEBUG_TELEPORT_TO_POSITION_RESULT 결과를 m_DebugTeleportResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugTeleportToPositionResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_TELEPORT_TO_POSITION_RESULT result{};

	// 판단 1. m_DebugTeleportResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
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

	if (m_DebugTeleportResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT,
			"m_DebugTeleportResults depth=" + std::to_string(m_DebugTeleportResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_DebugTeleportResults.push_back(result);
}

// 입력 reader와 snapshot를 Read_Message에 전달한다.
void CNetworkManager::Handle_BalanceSnapshot(LostArk::Shared::CPacketReader& reader)
{
	S2C_BALANCE_SNAPSHOT snapshot;

	if (!Read_Message(reader, snapshot) || reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	Receive_BalanceSnapshot(snapshot);
}

// m_BalanceResults에 먼저 들어온 항목을 처리한 뒤 큐에서 제거한다.
void CNetworkManager::Handle_BalanceResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_BALANCE_RESULT result;

	if (!Read_Message(reader, result) || reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	// 판단 1. 서버가 적용을 승인한 리비전만 다음 조회의 기준이 된다. 결과가 진행 중인 조회 번호에 해당하면 일부만 받은
	// 행을 버리고 최신 상태를 다시 요청한다.
	if (result.eResult == BALANCE_APPLY_RESULT::APPLIED)
	{
		m_BalanceExpectedRevision = result.ActiveNumericRevision;
		m_bBalanceRefreshRequested = true;
	}

	if (result.iRequestSequence == m_iBalancePendingQuery)
	{
		m_iBalancePendingQuery = 0u;
		m_BalanceStagingEntries.clear();
		m_bBalanceRefreshRequested = true;
	}
	else if (result.iRequestSequence)
	{
		// Only locally requested Save replies enter this queue. A closed
		// panel must never block the raw gameplay dispatch queue.
		if (m_BalanceResults.size() == MAX_REVISION_CONTROL_QUEUE)
		{
			m_BalanceResults.pop_front();
		}

		m_BalanceResults.push_back(std::move(result));
	}
}

// reader에서 해석한 S2C_SET_COOLDOWN_MODE_RESULT 결과를 m_SetCooldownModeResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_SetCooldownModeResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_SET_COOLDOWN_MODE_RESULT result{};

	// 판단 1. m_SetCooldownModeResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두
	// 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_SetCooldownModeResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(WSAENOBUFS);
		return;
	}

	m_SetCooldownModeResults.push_back(result);
}

// reader에서 해석한 S2C_MAHARAKA_AI_TUNING 결과를 m_MaharakaAITuningResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_MaharakaAITuning(LostArk::Shared::CPacketReader& reader)
{
	S2C_MAHARAKA_AI_TUNING result{};

	// 판단 1. m_MaharakaAITuningResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두
	// 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (m_eWorldId != WORLD_ID::MAHARAKA)
	{
		return;
	}

	if (m_MaharakaAITuningResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_MAHARAKA_AI_TUNING,
			"m_MaharakaAITuningResults overflow");
		return;
	}

	m_MaharakaAITuningResults.push_back(std::move(result));
}

// reader에서 해석한 S2C_DEBUG_WORLD_PLAYBACK_RESULT 결과를 m_DebugWorldPlaybackResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_DebugWorldPlaybackResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DEBUG_WORLD_PLAYBACK_RESULT result{};

	// 판단 1. m_DebugWorldPlaybackResults.push_back 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을
	// 모두 끝낸 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	if (result.eWorldId != m_eWorldId)
	{
		return;
	}

	if (m_DebugWorldPlaybackResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		Fail_Protocol(
			WSAENOBUFS,
			SESSION_DIAGNOSTIC_REASON::CLIENT_EVENT_QUEUE_OVERFLOW,
			PACKET_TYPE::S2C_DEBUG_WORLD_PLAYBACK_RESULT,
			"m_DebugWorldPlaybackResults depth=" + std::to_string(m_DebugWorldPlaybackResults.size()) +
				" limit=" + std::to_string(MAX_REVISION_CONTROL_QUEUE));
		return;
	}

	m_DebugWorldPlaybackResults.push_back(std::move(result));
}

// reader에서 해석한 S2C_WORLD_ENTITY_SPAWN_RESULT 결과를 m_WorldEntitySpawnResults에 넣어 이후 조회가 꺼낼 수 있게 한다.
void CNetworkManager::Handle_WorldEntitySpawnResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_WORLD_ENTITY_SPAWN_RESULT result{};

	if (!Read_Message(reader, result) || 0 != reader.Get_RemainingSize())
	{
		m_iLastErrorCode.store(WSAEINVAL);
		return;
	}

	uint64_t token = 0u;
	const auto request = std::find_if(
		m_WorldEntitySpawnRequests.begin(),
		m_WorldEntitySpawnRequests.end(),
		[&result](const auto& item)
		{
			return item.placementId == result.strPlacementId;
		});

	// 판단 1. request가 m_WorldEntitySpawnRequests의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (request != m_WorldEntitySpawnRequests.end())
	{
		token = request->token;
		m_WorldEntitySpawnRequests.erase(request);
	}

	if (m_WorldEntitySpawnResults.size() >= MAX_REVISION_CONTROL_QUEUE)
	{
		m_WorldEntitySpawnResults.pop_front();
	}

	m_WorldEntitySpawnResults.push_back({std::move(result), token});
}
