#include "ClientSessionDiagnostic.h"
#include "Client_StdDefines.h"
#include <Windows.h>
#include <Psapi.h>

static constexpr size_t MAX_DIAGNOSTIC_DETAIL_BYTES = 1024u;

NS_BEGIN(Client)
// 뮤텍스를 잡고 연결 시도 세대를 올린 뒤 새 진단 스냅샷에 connect.begin 이벤트를 기록한다.
// 직접 호출 위치 · CNetworkManager::Connect_To_Server(NetworkManager.cpp).
void CClientSessionDiagnostic::Begin_Attempt(
	const string_view host, const uint16_t port, const uint16_t protocolVersion)
{
	scoped_lock lock{m_Mutex};
	const uint64_t nextGeneration = m_Snapshot.iConnectionGeneration == (numeric_limits<uint64_t>::max)()
										? 1u
										: m_Snapshot.iConnectionGeneration + 1u;
	CLIENT_SESSION_DIAGNOSTIC_SNAPSHOT next{};
	next.iConnectionGeneration = nextGeneration;
	next.strEndpoint = string{host} + ":" + std::to_string(port);
	next.iProtocolVersion = protocolVersion;
	next.iConnectStartedUnixMs = Get_UnixMilliseconds();
	m_Snapshot = std::move(next);
	m_LastMainPumpTickMs = 0u;
	m_LastPumpRecordTickMs = GetTickCount64();
	Ensure_CapturePathLocked();
	Append_EventLocked("connect.begin", LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE, {});
}

// 직접 호출 · CNetworkManager::Close_ServerConnection(NetworkManager.cpp)
// m_Mutex 잠금을 보유한 동안 Append_EventLocked를 호출해 다른 스레드의 접근과 직렬화한다.
void CClientSessionDiagnostic::Record_Event(const string_view eventName, const string_view detail)
{
	scoped_lock lock{m_Mutex};

	Ensure_CapturePathLocked();
	Append_EventLocked(eventName, LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE, detail);
}

// 직접 호출 · CNetworkManager::Record_SessionRecovery(NetworkManager.cpp)
// m_Mutex 잠금을 보유한 동안 Append_EventLocked를 호출해 다른 스레드의 접근과 직렬화한다.
void CClientSessionDiagnostic::Record_Recovery(
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason, const string_view source, const string_view detail)
{
	if (!LostArk::Shared::Is_Known_SessionDiagnosticReason(reason) || source.empty())
	{
		return;
	}

	scoped_lock lock{m_Mutex};

	Ensure_CapturePathLocked();
	Append_EventLocked("recovery.reported", reason, detail, source);
}

// 진행 중인 세션의 로컬 endpoint를 진단 스냅샷에 기록한다.
// 직접 호출 위치 · CNetworkManager::Connect_To_Server(NetworkManager.cpp).
void CClientSessionDiagnostic::Record_LocalEndpoint(const string_view localEndpoint)
{
	// 판단 1. 종료된 시도는 보존하고 빈 주소는 unavailable로 표시한다.
	scoped_lock lock{m_Mutex};

	if (m_Snapshot.isTerminal)
	{
		return;
	}

	m_Snapshot.strLocalEndpoint = localEndpoint.empty() ? "unavailable" : Clamp_Detail(localEndpoint);
}

// 직접 호출 · CNetworkManager::Send_EnterWorld(NetworkManager_Session.cpp)
// m_Mutex 잠금을 보유한 동안 Append_EventLocked를 호출해 다른 스레드의 접근과 직렬화한다.
void CClientSessionDiagnostic::Record_EnterSent(const LostArk::Shared::WORLD_ID worldId)
{
	scoped_lock lock{m_Mutex};

	// Send completion can precede a worker-observed FIN even when this main-thread
	// bookkeeping runs after the terminal latch. Enrich causal context without
	// changing the first terminal reason, time, packet, or detail.
	m_Snapshot.eWorldId = worldId;
	Append_EventLocked("entry.sent", LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE, {});
}

// 직접 호출 · CNetworkManager::Handle_EnterAccepted(NetworkManager_Session.cpp)
// worldId 값을 m_Snapshot.eWorldId에 기록한다. Append_EventLocked에 "entry.accepted", LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE를 인자로 전달한다.
void CClientSessionDiagnostic::Record_EnterAccepted(
	const LostArk::Shared::WORLD_ID worldId,
	const LostArk::Shared::PLAYER_ID playerId,
	const LostArk::Shared::NET_ENTITY_ID netEntityId)
{
	scoped_lock lock{m_Mutex};

	// The frame was already received and queued before a later FIN could latch.
	// Preserve its decoded identity for Lobby/Server correlation.
	m_Snapshot.eWorldId = worldId;
	m_Snapshot.iPlayerId = playerId;
	m_Snapshot.iNetEntityId = netEntityId;
	Append_EventLocked("entry.accepted", LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE, {});
}

// 직접 호출 · CNetworkManager::Handle_EnterRejected(NetworkManager_Session.cpp)
// m_Mutex 잠금을 보유한 동안 Append_EventLocked를 호출해 다른 스레드의 접근과 직렬화한다.
void CClientSessionDiagnostic::Record_EnterRejected(const LostArk::Shared::WORLD_ID worldId)
{
	scoped_lock lock{m_Mutex};

	// Rejection decode may trail the worker's FIN observation. The validated
	// world remains useful semantic context while the transport terminal stays
	// immutable.
	m_Snapshot.eWorldId = worldId;
	Append_EventLocked("entry.rejected", LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE, {});
}

// 직접 호출 · CNetworkManager::Enqueue_InboundFrame(NetworkManager.cpp)
// packetType 값을 m_Snapshot.eTriggeringPacket에 기록한다.
void CClientSessionDiagnostic::Record_InboundFrame(
	const LostArk::Shared::PACKET_TYPE packetType, const size_t rawQueueDepth)
{
	scoped_lock lock{m_Mutex};

	if (m_Snapshot.isTerminal)
	{
		m_Snapshot.iRawQueueDepth = rawQueueDepth;
		m_Snapshot.iRawQueueHighWatermark = (std::max)(m_Snapshot.iRawQueueHighWatermark, rawQueueDepth);
		return;
	}

	m_Snapshot.iLastReceiveUnixMs = Get_UnixMilliseconds();
	m_Snapshot.eTriggeringPacket = packetType;
	m_Snapshot.iRawQueueDepth = rawQueueDepth;
	m_Snapshot.iRawQueueHighWatermark = (std::max)(m_Snapshot.iRawQueueHighWatermark, rawQueueDepth);
}

// 직접 호출 · CNetworkManager::Close_ServerConnection(NetworkManager.cpp)
// rawQueueDepth 값을 m_Snapshot.iRawQueueDepth에 기록한다.
void CClientSessionDiagnostic::Record_RawQueueDepth(const size_t rawQueueDepth)
{
	scoped_lock lock{m_Mutex};

	m_Snapshot.iRawQueueDepth = rawQueueDepth;
	m_Snapshot.iRawQueueHighWatermark = (std::max)(m_Snapshot.iRawQueueHighWatermark, rawQueueDepth);
}

// 이전 메인 루프 기록과 현재 시각을 비교해 지연 사건은 즉시, 정상 동작은 주기적으로 기록해 프레임마다 같은 진단이 쌓이지 않게 한다.
void CClientSessionDiagnostic::Record_MainPump()
{
	scoped_lock lock{m_Mutex};

	if (0u == m_Snapshot.iConnectionGeneration || m_Snapshot.isTerminal)
	{
		return;
	}

	const uint64_t now = GetTickCount64();
	const uint64_t gap = 0u != m_LastMainPumpTickMs ? now - m_LastMainPumpTickMs : 0u;

	m_LastMainPumpTickMs = now;
	m_Snapshot.iLastMainPumpUnixMs = Get_UnixMilliseconds();
	m_Snapshot.iMaxMainPumpGapMs = (std::max)(m_Snapshot.iMaxMainPumpGapMs, gap);

	// 판단 1. 평소의 펌프 기록과 1초 이상 멈춘 구간을 구별한다. 긴 공백은 일반 샘플 주기 사이에서도 진단할 수 있어야 한다.
	if (gap >= 1000u)
	{
		++m_Snapshot.iMainPumpStallCount;
	}

	const bool stalled =
		gap >= 1000u && (1u == m_Snapshot.iMainPumpStallCount || now - m_LastPumpRecordTickMs >= 5000u);

	if (!stalled && now - m_LastPumpRecordTickMs < 60000u)
	{
		return;
	}

	m_LastPumpRecordTickMs = now;
	Append_EventLocked(
		stalled ? "main-pump.stall" : "connection.heartbeat",
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE,
		"mainPumpGapMs=" + std::to_string(gap));
}

// 진단 뮤텍스를 잡고 합쳐서 처리한 원본 스냅샷 수를 1 증가시킨다.
void CClientSessionDiagnostic::Record_RawSnapshotCoalesced()
{
	scoped_lock lock{m_Mutex};
	++m_Snapshot.iRawSnapshotsCoalesced;
}

// 직접 호출 · CNetworkManager::Enqueue_ReplicationEvent(NetworkManager.cpp)
// eventQueueDepth 값을 m_Snapshot.iEventQueueDepth에 기록한다.
void CClientSessionDiagnostic::Record_EventQueueDepth(const size_t eventQueueDepth)
{
	scoped_lock lock{m_Mutex};

	m_Snapshot.iEventQueueDepth = eventQueueDepth;
	m_Snapshot.iEventQueueHighWatermark = (std::max)(m_Snapshot.iEventQueueHighWatermark, eventQueueDepth);
}

// 직접 호출 · CNetworkManager::Handle_WorldSnapshot(NetworkManager_World.cpp)
// serverTick 값을 m_Snapshot.iLastServerTick에 기록한다.
void CClientSessionDiagnostic::Record_ServerTick(const uint32_t serverTick)
{
	scoped_lock lock{m_Mutex};

	// Only frames already accepted by the raw queue reach this main-thread call;
	// a later terminal latch must not discard their final observed Server tick.
	m_Snapshot.iLastServerTick = serverTick;
}

// 직접 호출 · CNetworkManager::Enqueue_InboundFrame(NetworkManager.cpp)
// LostArk::Shared::Is_Known_SessionDiagnosticReason(reason) 검사를 통과하지 못한 경우 false를 반환한다. true 값을 m_Snapshot.isTerminal에 기록한다. 입력 reason와 "terminal", m_Snapshot.strDetail를 Append_EventLocked에 전달한다.
bool CClientSessionDiagnostic::Record_Terminal(
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
	const int wsaError,
	const LostArk::Shared::PACKET_TYPE triggeringPacket,
	const string_view detail)
{
	if (!LostArk::Shared::Is_Known_SessionDiagnosticReason(reason))
	{
		return false;
	}

	scoped_lock lock{m_Mutex};

	// 판단 1. 이미 종료가 기록된 세션에서 뒤늦게 도착한 사건이 최초 종료 원인을 덮어쓰지 않도록 한다.
	if (m_Snapshot.isTerminal)
	{
		return false;
	}

	m_Snapshot.isTerminal = true;
	m_Snapshot.eReason = reason;
	m_Snapshot.iWsaError = wsaError;

	if (LostArk::Shared::PACKET_TYPE::INVALID != triggeringPacket)
	{
		m_Snapshot.eTriggeringPacket = triggeringPacket;
	}

	m_Snapshot.iTerminalUnixMs = Get_UnixMilliseconds();
	m_Snapshot.strDetail = Clamp_Detail(detail);
	Ensure_CapturePathLocked();
	Append_EventLocked("terminal", reason, m_Snapshot.strDetail);

	return true;
}

// m_Snapshot 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
Client::CLIENT_SESSION_DIAGNOSTIC_SNAPSHOT CClientSessionDiagnostic::Get_Snapshot() const
{
	scoped_lock lock{m_Mutex};

	return m_Snapshot;
}

// 시스템 시계의 유닉스 기준 경과 시간을 밀리초 단위 정수로 반환한다.
uint64_t CClientSessionDiagnostic::Get_UnixMilliseconds() noexcept
{
	const auto Elapsed = std::chrono::system_clock::now().time_since_epoch();

	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Elapsed).count());
}

// 호출 위치 · CClientSessionDiagnostic::Record_LocalEndpoint
// detail에서 0u 위치부터 잘라 낸 문자열을 사용한다.
string CClientSessionDiagnostic::Clamp_Detail(const string_view detail)
{
	return string{detail.substr(0u, (std::min)(detail.size(), MAX_DIAGNOSTIC_DETAIL_BYTES))};
}

// 호출 위치 · CClientSessionDiagnostic::Append_EventLocked
// JSON 문자열을 깨뜨릴 수 있는 따옴표·역슬래시 등의 문자를 이스케이프한 표기로 바꾼다.
string CClientSessionDiagnostic::Escape_Json(const string_view value)
{
	string escaped;
	escaped.reserve(value.size());

	// 판단 1. escaped에 넣을 값은 value의 각 항목에서 가져온다.
	for (const unsigned char character : value)
	{
		switch (character)
		{
		case '\\':
			escaped += "\\\\";
			break;
		case '"':
			escaped += "\\\"";
			break;
		case '\n':
			escaped += "\\n";
			break;
		case '\r':
			escaped += "\\r";
			break;
		case '\t':
			escaped += "\\t";
			break;
		default:
			if (character >= 0x20u)
			{
				escaped.push_back(static_cast<char>(character));
			}
			break;
		}
	}

	return escaped;
}

// true 값을 m_hasAttemptedCapturePath에 기록한다. m_CapturePath의 string 결과를 m_Snapshot.strCapturePath에 기록한다.
void CClientSessionDiagnostic::Ensure_CapturePathLocked()
{
	// 판단 1. m_hasAttemptedCapturePath 갱신에 필요한 m_hasAttemptedCapturePath의 조건을 먼저 확인한다.
	// m_hasAttemptedCapturePath인 경우에는 이 호출을 끝낸다.
	if (m_hasAttemptedCapturePath)
	{
		m_Snapshot.strCapturePath = m_CapturePath.string();
		m_Snapshot.strCaptureIoStatus = m_CaptureIoStatus;
		return;
	}

	m_hasAttemptedCapturePath = true;

	wchar_t modulePath[32768]{};
	const DWORD length = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(std::size(modulePath)));

	if (0u == length || length >= std::size(modulePath))
	{
		m_CaptureIoStatus = "GetModuleFileNameW failed; JSONL capture is unavailable.";
		m_Snapshot.strCaptureIoStatus = m_CaptureIoStatus;
		return;
	}

	error_code error;
	const std::filesystem::path directory = std::filesystem::path(modulePath).parent_path() / L"Diagnostics";
	std::filesystem::create_directories(directory, error);

	if (error)
	{
		m_CaptureIoStatus = "Diagnostics directory creation failed: " + error.message();
		m_Snapshot.strCaptureIoStatus = m_CaptureIoStatus;
		return;
	}

	m_CapturePath = directory / (L"client-session-" + std::to_wstring(GetCurrentProcessId()) + L".jsonl");
	m_Snapshot.strCapturePath = m_CapturePath.string();
	m_CaptureIoStatus = "ready";
	m_Snapshot.strCaptureIoStatus = m_CaptureIoStatus;
}

// 호출 위치 · CClientSessionDiagnostic::Begin_Attempt
// m_CapturePath에 준비한 파일을 previous 경로로 교체한다.
void CClientSessionDiagnostic::Append_EventLocked(
	const string_view eventName,
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
	const string_view detail,
	const string_view source)
{
	if (m_CapturePath.empty())
	{
		return;
	}

	// Keep late failures recordable during long four-client sessions.
	error_code error;
	const auto bytes = std::filesystem::file_size(m_CapturePath, error);

	// 판단 1. 진단 파일이 8 MiB에 도달했는지 먼저 확인해, 새 사건을 더할 때 파일이 계속 커지는 것을 막는다.
	if (!error && bytes >= 8u * 1024u * 1024u)
	{
		const auto previous = m_CapturePath.wstring() + L".previous";
		std::filesystem::remove(previous, error);
		error.clear();
		std::filesystem::rename(m_CapturePath, previous, error);

		if (error)
		{
			return;
		}
	}

	ofstream output{m_CapturePath, std::ios::binary | std::ios::out | std::ios::app};

	if (!output)
	{
		m_CaptureIoStatus = "JSONL capture open failed; gameplay continues without file capture.";
		m_Snapshot.strCaptureIoStatus = m_CaptureIoStatus;
		return;
	}

	const string reasonName{LostArk::Shared::To_SessionDiagnosticReasonName(reason)};
	const uint64_t eventUnixMs = Get_UnixMilliseconds();
	const uint64_t elapsedEnd = 0u != m_Snapshot.iTerminalUnixMs ? m_Snapshot.iTerminalUnixMs : eventUnixMs;
	const uint64_t elapsedMs =
		elapsedEnd >= m_Snapshot.iConnectStartedUnixMs ? elapsedEnd - m_Snapshot.iConnectStartedUnixMs : 0u;
	const uint64_t lastReceiveAgeMs = 0u != m_Snapshot.iLastReceiveUnixMs && elapsedEnd >= m_Snapshot.iLastReceiveUnixMs
										  ? elapsedEnd - m_Snapshot.iLastReceiveUnixMs
										  : 0u;
	PROCESS_MEMORY_COUNTERS_EX processMemory{};
	processMemory.cb = sizeof(processMemory);

	const bool hasProcessMemory = 0 != K32GetProcessMemoryInfo(
										   GetCurrentProcess(),
										   reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&processMemory),
										   sizeof(processMemory));
	MEMORYSTATUSEX systemMemory{};
	systemMemory.dwLength = sizeof(systemMemory);

	const bool hasSystemMemory = 0 != GlobalMemoryStatusEx(&systemMemory);
	const auto mainPumpAgeMs = 0u != m_LastMainPumpTickMs ? GetTickCount64() - m_LastMainPumpTickMs : 0u;
	output << "{\"schema\":\"" << CLIENT_SESSION_DIAGNOSTIC_SCHEMA << "\""
		   << ",\"formatVersion\":" << CLIENT_SESSION_DIAGNOSTIC_FORMAT_VERSION << ",\"unixMs\":" << eventUnixMs
		   << ",\"processId\":" << GetCurrentProcessId()
#ifdef _DEBUG
		   << ",\"buildConfig\":\"Debug\""
#else
		   << ",\"buildConfig\":\"Release\""
#endif
		   << ",\"generation\":" << m_Snapshot.iConnectionGeneration << ",\"event\":\"" << Escape_Json(eventName)
		   << "\""
		   << ",\"source\":\"" << Escape_Json(Clamp_Detail(source)) << "\""
		   << ",\"remoteEndpoint\":\"" << Escape_Json(m_Snapshot.strEndpoint) << "\""
		   << ",\"localEndpoint\":\"" << Escape_Json(m_Snapshot.strLocalEndpoint) << "\""
		   << ",\"protocolVersion\":" << m_Snapshot.iProtocolVersion << ",\"reason\":\"" << Escape_Json(reasonName)
		   << "\""
		   << ",\"worldId\":" << static_cast<uint16_t>(m_Snapshot.eWorldId) << ",\"playerId\":" << m_Snapshot.iPlayerId
		   << ",\"netEntityId\":" << m_Snapshot.iNetEntityId
		   << ",\"packetType\":" << static_cast<uint16_t>(m_Snapshot.eTriggeringPacket)
		   << ",\"wsaError\":" << m_Snapshot.iWsaError
		   << ",\"connectStartedUnixMs\":" << m_Snapshot.iConnectStartedUnixMs
		   << ",\"lastReceiveUnixMs\":" << m_Snapshot.iLastReceiveUnixMs
		   << ",\"terminalUnixMs\":" << m_Snapshot.iTerminalUnixMs << ",\"elapsedMs\":" << elapsedMs
		   << ",\"lastReceiveAgeMs\":" << lastReceiveAgeMs << ",\"lastServerTick\":" << m_Snapshot.iLastServerTick
		   << ",\"rawQueueDepth\":" << m_Snapshot.iRawQueueDepth
		   << ",\"rawQueueHighWatermark\":" << m_Snapshot.iRawQueueHighWatermark
		   << ",\"eventQueueDepth\":" << m_Snapshot.iEventQueueDepth
		   << ",\"eventQueueHighWatermark\":" << m_Snapshot.iEventQueueHighWatermark
		   << ",\"isTerminal\":" << (m_Snapshot.isTerminal ? "true" : "false") << ",\"terminalReason\":\""
		   << Escape_Json(LostArk::Shared::To_SessionDiagnosticReasonName(m_Snapshot.eReason)) << "\""
		   << ",\"terminalDetail\":\"" << Escape_Json(m_Snapshot.strDetail) << "\""
		   << ",\"lastMainPumpUnixMs\":" << m_Snapshot.iLastMainPumpUnixMs << ",\"mainPumpAgeMs\":" << mainPumpAgeMs
		   << ",\"maxMainPumpGapMs\":" << m_Snapshot.iMaxMainPumpGapMs
		   << ",\"mainPumpStallCount\":" << m_Snapshot.iMainPumpStallCount
		   << ",\"rawSnapshotsCoalesced\":" << m_Snapshot.iRawSnapshotsCoalesced
		   << ",\"processMemoryAvailable\":" << (hasProcessMemory ? "true" : "false")
		   << ",\"privateBytes\":" << processMemory.PrivateUsage
		   << ",\"workingSetBytes\":" << processMemory.WorkingSetSize
		   << ",\"systemMemoryAvailable\":" << (hasSystemMemory ? "true" : "false")
		   << ",\"availablePhysicalBytes\":" << systemMemory.ullAvailPhys << ",\"detail\":\""
		   << Escape_Json(Clamp_Detail(detail)) << "\"}\n";
	output.flush();

	if (!output)
	{
		m_CaptureIoStatus = "JSONL capture write failed; gameplay continues without file capture.";
		m_Snapshot.strCaptureIoStatus = m_CaptureIoStatus;
	}
}
NS_END
