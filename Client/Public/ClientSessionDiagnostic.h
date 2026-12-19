#pragma once

#include "Client_StdDefines.h"
#include "Network/PacketMessages.h"
#include "Network/SessionDiagnostic.h"

NS_BEGIN(Client)

inline constexpr string_view CLIENT_SESSION_DIAGNOSTIC_SCHEMA = "lostark.client-session-diagnostic";
inline constexpr uint32_t CLIENT_SESSION_DIAGNOSTIC_FORMAT_VERSION = 1u;

// ClientSessionDiagnostic.cpp의 CClientSessionDiagnostic::Begin_Attempt에서 지역 선언에 쓰는 형식이다.
struct CLIENT_SESSION_DIAGNOSTIC_SNAPSHOT final
{
	uint64_t iConnectionGeneration = 0u;
	LostArk::Shared::SESSION_DIAGNOSTIC_REASON eReason = LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE;
	bool isTerminal = false;
	string strEndpoint;
	string strLocalEndpoint = "unavailable";
	uint16_t iProtocolVersion = 0u;
	LostArk::Shared::WORLD_ID eWorldId = LostArk::Shared::WORLD_ID::END;
	LostArk::Shared::PLAYER_ID iPlayerId = LostArk::Shared::INVALID_PLAYER_ID;
	LostArk::Shared::NET_ENTITY_ID iNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	LostArk::Shared::PACKET_TYPE eTriggeringPacket = LostArk::Shared::PACKET_TYPE::INVALID;
	int iWsaError = 0;
	uint64_t iConnectStartedUnixMs = 0u;
	uint64_t iLastReceiveUnixMs = 0u;
	uint64_t iTerminalUnixMs = 0u;
	uint32_t iLastServerTick = 0u;
	size_t iRawQueueDepth = 0u;
	size_t iRawQueueHighWatermark = 0u;
	size_t iEventQueueDepth = 0u;
	size_t iEventQueueHighWatermark = 0u;
	uint64_t iLastMainPumpUnixMs = 0u;
	uint64_t iMaxMainPumpGapMs = 0u;
	uint64_t iMainPumpStallCount = 0u;
	uint64_t iRawSnapshotsCoalesced = 0u;
	string strDetail;
	string strCapturePath;
	string strCaptureIoStatus;
};

/* Owns one process capture file and one connection-generation snapshot.
	   Packet payloads and nicknames are never written. Frequent snapshot frames
	   update bounded counters only; connect/admission/terminal edges append one
	   JSONL line each. */
class CClientSessionDiagnostic final
{
public:
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Connect_To_Server
	void Begin_Attempt(string_view host, uint16_t port, uint16_t protocolVersion);
	// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Connect_To_Server
	void Record_Event(string_view eventName, string_view detail = {});
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Record_SessionRecovery
	void Record_Recovery(LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason, string_view source, string_view detail);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Connect_To_Server
	void Record_LocalEndpoint(string_view localEndpoint);
	// 호출 위치 · NetworkManager_Session.cpp의 CNetworkManager::Send_EnterWorld
	void Record_EnterSent(LostArk::Shared::WORLD_ID worldId);
	// 호출 위치 · NetworkManager_Session.cpp의 CNetworkManager::Handle_EnterAccepted (worldId에 accepted.eWorldId 전달)
	void Record_EnterAccepted(
		LostArk::Shared::WORLD_ID worldId,
		LostArk::Shared::PLAYER_ID playerId,
		LostArk::Shared::NET_ENTITY_ID netEntityId);
	// 호출 위치 · NetworkManager_Session.cpp의 CNetworkManager::Handle_EnterRejected (worldId에 rejected.eWorldId 전달)
	void Record_EnterRejected(LostArk::Shared::WORLD_ID worldId);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Enqueue_InboundFrame
	void Record_InboundFrame(LostArk::Shared::PACKET_TYPE packetType, size_t rawQueueDepth);
	// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Update
	void Record_RawQueueDepth(size_t rawQueueDepth);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Update
	void Record_MainPump();
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Enqueue_InboundFrame
	void Record_RawSnapshotCoalesced();
	// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Reset_WorldInboundState
	void Record_EventQueueDepth(size_t eventQueueDepth);
	// 호출 위치 · NetworkManager_World.cpp의 CNetworkManager::Handle_WorldSnapshot
	void Record_ServerTick(uint32_t serverTick);
	// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Receive_Loop (triggeringPacket에 PACKET_TYPE::INVALID 전달)
	bool Record_Terminal(
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
		int wsaError,
		LostArk::Shared::PACKET_TYPE triggeringPacket,
		string_view detail);
	// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Close_ServerConnection
	CLIENT_SESSION_DIAGNOSTIC_SNAPSHOT Get_Snapshot() const;

private:
	// 대표 호출 위치 · ClientSessionDiagnostic.cpp의 CClientSessionDiagnostic::Begin_Attempt
	static uint64_t Get_UnixMilliseconds() noexcept;
	// 대표 호출 위치 · ClientSessionDiagnostic.cpp의 CClientSessionDiagnostic::Record_Terminal
	static string Clamp_Detail(string_view detail);
	// 호출 위치 · ClientSessionDiagnostic.cpp의 CClientSessionDiagnostic::Append_EventLocked (value에 m_Snapshot.strEndpoint 전달)
	static string Escape_Json(string_view value);
	// 대표 호출 위치 · ClientSessionDiagnostic.cpp의 CClientSessionDiagnostic::Record_Event
	void Ensure_CapturePathLocked();
	// 대표 호출 위치 · ClientSessionDiagnostic.cpp의 CClientSessionDiagnostic::Record_Terminal
	void Append_EventLocked(
		string_view eventName,
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
		string_view detail,
		string_view source = {});

private:
	mutable mutex m_Mutex;
	CLIENT_SESSION_DIAGNOSTIC_SNAPSHOT m_Snapshot;
	std::filesystem::path m_CapturePath;
	string m_CaptureIoStatus;
	bool m_hasAttemptedCapturePath = false;
	uint64_t m_LastMainPumpTickMs = 0u;
	uint64_t m_LastPumpRecordTickMs = 0u;
};
NS_END
