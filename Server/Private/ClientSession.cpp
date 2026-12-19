// 연결별 socket·worker·송신 FIFO의 구현이다.
#include "ClientSession.h"
#include "Server_Defines.h"
#include "ClientSessionSocket.h"

// 송신 I/O 취소, 종료 유예 시각, 실행 파일 위치와 프로세스 ID를 사용한다.
#include <Windows.h>
// peer IPv4/IPv6 주소를 진단 문자열로 바꾼다.
#include <WS2tcpip.h>

// 한 번의 수신 버퍼와 주소 변환 버퍼를 스택에 보관한다.

// 진행 경과는 steady_clock, 진단 시각은 system_clock으로 구분한다.

// 송신 실패 문맥을 고정 크기 버퍼에 작성한다.
#include <cstdio>
// 실행 파일 옆 Diagnostics 경로와 로그 용량·순환 파일을 관리한다.

// 송신 지연 진단을 JSONL에 추가한다.

// 받은 bytes와 송신할 bytes를 복사 없이 범위로 전달한다.

// socket callback과 frame bytes의 소유권을 큐·세션으로 이동한다.

// reliable 일괄 준비와 직렬화 bytes를 소유한다.

using namespace LostArk::Server::SessionSocket;

// 사용처 · CClientSession::RELIABLE_BATCH_TRANSACTION::Prepare
// 한 수신자의 실제 송신 큐에서 복사한 프레임·바이트 합계와 그 세션의 잠금을 함께 소유한다.
// 준비 도중 실패하면 이 사본과 잠금이 함께 사라진다. 한 세션만 먼저 갱신됐는지 조사할 때는 실제 큐와 Commit 직전 사본을 대조한다.
struct LostArk::Server::CClientSession::RELIABLE_BATCH_TRANSACTION::LOCKED_QUEUE
{
	shared_ptr<CClientSession> pSession;
	unique_lock<mutex> DiagnosticLock;
	unique_lock<mutex> Lock;
	deque<OUTBOUND_FRAME> Frames;
	size_t iQueuedBytes = 0u;
	size_t iAddedFrameCount = 0u;
};

NS_BEGIN(LostArk::Server)

using namespace LostArk::Shared;
bool CClientSession::RELIABLE_BATCH_TRANSACTION::Reject_ReliableBatch(string& status, const char* reason)
{
	status = reason;
	m_Queues.clear();

	return false;
}
bool CClientSession::RELIABLE_BATCH_TRANSACTION::Compare_SessionId(
	const CLIENT_SESSION_RELIABLE_BATCH* left, const CLIENT_SESSION_RELIABLE_BATCH* right)
{
	return left->pSession->Get_SessionId() < right->pSession->Get_SessionId();
}

// 룸 이동의 admission이 모든 세션 FIFO의 후보를 만든다. 실패는 기존 큐를 유지하며 준비 중 잡은 잠금을 해제한다.
// 주요 호출 · CGameRoom::Join(GameRoom_Admission.cpp), CGameRoom::Transfer_ColosseumMatchTo(GameRoom_Colosseum.cpp)
bool CClientSession::RELIABLE_BATCH_TRANSACTION::Prepare(
	const vector<CLIENT_SESSION_RELIABLE_BATCH>& batches, string& status)
{
	m_Queues.clear();
	status.clear();

	// 판단 1. 빈 묶음으로는 어느 세션의 전송 공간도 예약할 수 없다. 개별 큐의 잠금을 잡기 전에 준비 실패를 돌려준다.
	if (batches.empty())
	{
		return Reject_ReliableBatch(status, "reliable admission batch is empty");
	}

	vector<const CLIENT_SESSION_RELIABLE_BATCH*> ordered;
	ordered.reserve(batches.size());

	for (const auto& batch : batches)
	{
		if (nullptr == batch.pSession || INVALID_SESSION_ID == batch.pSession->Get_SessionId() || batch.Frames.empty())
		{
			return Reject_ReliableBatch(status, "reliable admission batch has invalid session/frames");
		}

		ordered.push_back(&batch);
	}

	std::sort(ordered.begin(), ordered.end(), Compare_SessionId);

	for (size_t index = 0; index < ordered.size(); ++index)
	{
		const auto& batch = *ordered[index];

		if (0u != index && ordered[index - 1u]->pSession->Get_SessionId() == batch.pSession->Get_SessionId())
		{
			return Reject_ReliableBatch(status, "reliable admission batch contains a duplicate session");
		}

		auto staged = make_unique<LOCKED_QUEUE>();
		staged->pSession = batch.pSession;
		// Record_TerminalDiagnostic과 같은 잠금 순서를 쓴다. 먼저 종료됐으면 거부하고,
		// 준비가 먼저 잠금을 얻었으면 종료 기록은 모든 큐의 commit 뒤에 진행된다.
		staged->DiagnosticLock = unique_lock{batch.pSession->m_DiagnosticMutex};
		staged->Lock = unique_lock{batch.pSession->m_OutboundMutex};
		CClientSession& session = *batch.pSession;

		if (!session.m_isSendRunning.load() || session.m_closeAfterOutboundFlush.load() ||
			SESSION_DIAGNOSTIC_REASON::NONE != session.m_CloseDiagnostic.eReason)
		{
			return Reject_ReliableBatch(status, "reliable admission participant is terminal");
		}

		if (batch.Frames.size() >
			MAX_OUTBOUND_FRAME_COUNT - (std::min)(session.m_OutboundFrames.size(), MAX_OUTBOUND_FRAME_COUNT))
		{
			return Reject_ReliableBatch(status, "reliable admission frame capacity is exhausted");
		}

		staged->Frames = session.m_OutboundFrames;
		staged->iQueuedBytes = session.m_iQueuedOutboundBytes;

		for (const PACKET_FRAME& frame : batch.Frames)
		{
			vector<uint8_t> bytes;

			if (PACKET_TYPE::S2C_WORLD_SNAPSHOT == frame.ePacketType ||
				!Build_Packet_Frame(frame.ePacketType, frame.Payload, bytes))
			{
				return Reject_ReliableBatch(status, "reliable admission frame failed encoding");
			}

			if (bytes.size() > MAX_OUTBOUND_BYTE_COUNT - (std::min)(staged->iQueuedBytes, MAX_OUTBOUND_BYTE_COUNT))
			{
				return Reject_ReliableBatch(status, "reliable admission byte capacity is exhausted");
			}

			staged->iQueuedBytes += bytes.size();
			staged->Frames.push_back({frame.ePacketType, std::move(bytes)});
		}

		staged->iAddedFrameCount = batch.Frames.size();
		m_Queues.push_back(std::move(staged));
	}

	return true;
}

// 준비한 FIFO를 전부 교체한 뒤 잠금을 풀고 sender를 깨운다. 이 단계에 socket I/O와 추가 프레임 인코딩은 없다.
// 주요 호출 · CGameRoom::Join(GameRoom_Admission.cpp), CGameRoom::Transfer_ColosseumMatchTo(GameRoom_Colosseum.cpp)
void CClientSession::RELIABLE_BATCH_TRANSACTION::Commit() noexcept
{
	// 판단 1. 준비한 큐를 세션에 모두 교체할 때까지 잠금을 쥔다. 한 수신자만 새 프레임을 관찰한 채 다른 세션의 예약이 실패하는 일을 막는다.
	for (const auto& staged : m_Queues)
	{
		CClientSession& session = *staged->pSession;
		session.m_OutboundFrames.swap(staged->Frames);
		session.m_iQueuedOutboundBytes = staged->iQueuedBytes;
		auto& metrics = session.m_OutboundMetrics;
		metrics.iReliableEnqueuedFrameCount += staged->iAddedFrameCount;
		metrics.iCurrentQueuedFrameCount = session.m_OutboundFrames.size();
		metrics.iCurrentQueuedByteCount = session.m_iQueuedOutboundBytes;
		metrics.iQueuedFrameHighWatermark =
			(std::max)(metrics.iQueuedFrameHighWatermark, metrics.iCurrentQueuedFrameCount);
		metrics.iQueuedByteHighWatermark =
			(std::max)(metrics.iQueuedByteHighWatermark, metrics.iCurrentQueuedByteCount);
	}

	for (const auto& staged : m_Queues)
	{
		staged->Lock.unlock();
		staged->DiagnosticLock.unlock();
	}

	for (const auto& staged : m_Queues)
	{
		staged->pSession->Wake_Sender();
	}

	m_Queues.clear();
}

// 전원 송신을 준비할 때 새 트랜잭션의 빈 상태를 만든다. 세션별 예약은 Prepare가 채운다.
CClientSession::RELIABLE_BATCH_TRANSACTION::RELIABLE_BATCH_TRANSACTION() = default;

// 준비한 송신 묶음의 지역 객체가 수명을 마치면 멤버가 소유한 예약 자료와 잠금을 정리한다.
CClientSession::RELIABLE_BATCH_TRANSACTION::~RELIABLE_BATCH_TRANSACTION() = default;

// Accept_Loop에서 연결 socket을 넘겨받는다. peer를 즉시 복사하고 worker 시작은 별도 Start까지 미룬다.
// Session_Manager.cpp의 Accept_Loop가 수락한 소켓과 세션 ID로 만든다. 이후 프레임 수신과 연결 종료를 알릴 콜백을 세션 수명 동안 보관한다.
CClientSession::CClientSession(
	SESSION_ID sessionId,
	SOCKET clientSocket,
	FRAME_HANDLER onFrame,
	CLOSED_HANDLER onClosed,
	shared_ptr<CIocpService> iocp)
	: m_iSessionId{sessionId}, m_PeerEndpoint{Resolve_PeerEndpoint(clientSocket)}, m_hClientSocket{clientSocket},
	  m_OnFrame{std::move(onFrame)}, m_OnClosed{std::move(onClosed)}, m_pIocpService{std::move(iocp)}
{
}

CClientSession::CClientSession(
	SESSION_ID sessionId, SOCKET clientSocket, ISessionEvents& events, shared_ptr<CIocpService> iocp)
	: CClientSession(sessionId, clientSocket, FRAME_HANDLER{}, CLOSED_HANDLER{}, std::move(iocp))
{
	m_pEvents = &events;
}

// ServerApp이 worker 밖에서 소유권을 끝낼 때 남은 송수신과 socket을 정리한다.
// 세션을 소유한 마지막 shared_ptr가 해제되면 Stop을 호출해 남은 송수신 작업을 정리한다.
CClientSession::~CClientSession()
{
	Stop();
}

// 여러 경로가 요청해도 최초 진단 원인을 보존한다. 큐를 비운 뒤 shutdown으로 I/O 대기를 깨운다.
// 주요 호출 · CClientSession::Receive_Loop, CClientSession::Request_Close_After_Flush
void CClientSession::Request_Close(
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason, const int nativeErrorCode, const string_view context)
{
	Record_TerminalDiagnostic(reason, nativeErrorCode, context);
	m_isReceiveRunning.store(false);
	m_isSendRunning.store(false);
	{
		scoped_lock lock{m_OutboundMutex};

		m_OutboundFrames.clear();
		m_iQueuedOutboundBytes = 0u;
		m_OutboundMetrics.iCurrentQueuedFrameCount = 0u;
		m_OutboundMetrics.iCurrentQueuedByteCount = 0u;
	}
	m_OutboundCondition.notify_all();

	if (m_pIocpService)
	{
		scoped_lock lock{m_IocpMutex};
		const SOCKET socket = m_hClientSocket.load();

		// 판단 1. IOCP 수신을 취소할 때 이미 닫힌 핸들은 건너뛴다. 살아 있는 핸들에만 취소를 요청하고 닫아 완료 통지를 유도한다.
		if (socket != INVALID_SOCKET)
		{
			::CancelIoEx(reinterpret_cast<HANDLE>(socket), nullptr);
			Close_Socket();
		}

		return;
	}

	const SOCKET clientSocket = m_hClientSocket.load();

	if (INVALID_SOCKET != clientSocket)
	{
		::shutdown(clientSocket, SD_BOTH);
	}
}

// 거절 응답을 큐에 넣은 뒤 호출하는 종료 경로다. 수신을 멈추고 sender에게 최종 송신·종료 알림을 넘긴다.
// 호출 · CGameRoom::Join(GameRoom_Admission.cpp)
void CClientSession::Request_Close_After_Flush(
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason, const int nativeErrorCode, const string_view context)
{
	Record_TerminalDiagnostic(reason, nativeErrorCode, context);

	// 판단 1. 송신기가 멈췄으면 마지막 프레임을 비울 작업자가 없다. 지연 종료를 예약하는 대신 그 자리에서 종료를 요청한다.
	if (!m_isSendRunning.load())
	{
		Request_Close(reason, nativeErrorCode, context);
		return;
	}

	// sender가 최종 응답을 보낼 수 있도록 송신 방향은 유지한다. SD_RECEIVE로 수신 worker가 깨어나도
	// 즉시 종료 경로로 들어가 큐를 비우지 않도록 graceful 종료 표식을 함께 사용한다.
	// 첫 명시적 종료 요청만 유예 시작 시각을 정한다. 반복 요청이 거절된 연결의 수명을 늘리지 못한다.
	// 정상 사용 중인 연결에는 이 종료 기한을 적용하지 않는다.
	uint64_t unsetStart = 0u;
	(void)m_iTerminalDrainStartTicks.compare_exchange_strong(
		unsetStart,
		(std::max)(uint64_t{1u}, static_cast<uint64_t>(GetTickCount64())));
	m_closeAfterOutboundFlush.store(true);
	m_isReceiveRunning.store(false);

	if (!m_isSendRunning.load())
	{
		// 첫 실행 상태 검사 뒤 다른 경로가 즉시 종료할 수 있다. 이 경우 worker의 graceful 알림에만
		// 기대지 않고 여기서 종료 callback을 요청한다. Notify_Closed가 중복 호출을 막는다.
		Request_Close(reason, nativeErrorCode, context);
		Notify_Closed();
		return;
	}

	// 판단 2. IOCP에서는 아직 보낼 프레임이 남아 있으므로 수신 방향 종료와 비동기 송신 진행을 나눈다. 즉시 양방향을 닫으면 마지막 응답이 유실된다.
	if (m_pIocpService)
	{
		{
			scoped_lock lock{m_IocpMutex};
			const SOCKET socket = m_hClientSocket.load();

			if (socket != INVALID_SOCKET)
			{
				::shutdown(socket, SD_RECEIVE);
			}
		}
		Wake_Sender();
		return;
	}

	const SOCKET clientSocket = m_hClientSocket.load();

	if (INVALID_SOCKET != clientSocket)
	{
		(void)::shutdown(clientSocket, SD_RECEIVE);
	}

	m_OutboundCondition.notify_all();
}

// 패킷을 독립된 byte 버퍼로 만든 뒤 큐에 소유권을 넘긴다. 실제 전달 완료와 enqueue 허용 결과를 구분한다.
// 주요 호출 · CGameData_Manager::Process_ValtanDecisionTraceQuery(GameData_Manager.cpp), CGameData_Manager::Send_DataRevisionPrepare(GameData_Manager.cpp)
bool CClientSession::Send_Frame(LostArk::Shared::PACKET_TYPE packetType, span<const uint8_t> payload)
{
	vector<uint8_t> frameBytes;

	if (!LostArk::Shared::Build_Packet_Frame(packetType, payload, frameBytes))
	{
		return false;
	}

	const OUTBOUND_ENQUEUE_RESULT result = Queue_OutboundFrame(packetType, std::move(frameBytes));

	// 판단 1. 신뢰 전송분이 큐의 한도를 넘으면 다음 프레임만 보내서 상태를 복구할 수 없다. 종료 사유를 기록한 뒤 세션을 닫는다.
	if (OUTBOUND_ENQUEUE_RESULT::RELIABLE_OVERFLOW == result)
	{
		Request_Close(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_RELIABLE_OUTBOUND_OVERFLOW,
			WSAENOBUFS,
			"reliable outbound queue capacity exceeded");
		return false;
	}

	return OUTBOUND_ENQUEUE_RESULT::CLOSED != result;
}

// GameRoom이 승인한 player identity를 진단 조회에 게시한다. 연결 ID는 생성 때 정한 값을 유지한다.
// 주요 호출 · CGameRoom::Commit_PlayerEntry(GameRoom_Admission.cpp), CGameRoom::Leave(GameRoom_Admission.cpp)
void CClientSession::Bind_PlayerId(LostArk::Shared::PLAYER_ID playerId)
{
	m_iPlayerId.store(playerId);
}

// 주요 호출 · CClientSession::RELIABLE_BATCH_TRANSACTION::Prepare, CGameRoom::Enqueue_Detailed(GameRoom.cpp)
LostArk::Server::SESSION_ID CClientSession::Get_SessionId() const
{
	return m_iSessionId;
}

// 호출 · CServerApp::On_SessionClosed(ServerPacketRouter.cpp)
LostArk::Shared::PLAYER_ID CClientSession::Get_PlayerId() const
{
	return m_iPlayerId.load();
}

// 호출 · CClientSession::Start, CGameRoom::Apply_DebugRoomPlayerArrival(GameRoom_PartyWorld.cpp)
bool CClientSession::Is_Open() const
{
	return INVALID_SOCKET != m_hClientSocket.load();
}

// 주요 호출 · CGameData_Manager::Process_NumericBalanceEvent(GameData_Manager_Balance.cpp), CGameData_Manager::Send_NumericBalanceResult(GameData_Manager_Balance.cpp)
bool CClientSession::Is_Closing() const
{
	scoped_lock lock{m_DiagnosticMutex};

	return LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE != m_CloseDiagnostic.eReason;
}

// 다른 스레드에서 기록한 마지막 세션 오류 코드를 atomic으로 읽는다. 조회가 값을 소비하거나 연결을 닫지 않는다.
int CClientSession::Get_LastErrorCode() const
{
	return m_iLastErrorCode.load();
}

// 호출 · CGameRoom::Report_TickPerformance(GameRoom.cpp), CServerApp::On_SessionClosed(ServerPacketRouter.cpp)
LostArk::Server::CLIENT_SESSION_OUTBOUND_METRICS CClientSession::Get_OutboundMetrics() const
{
	scoped_lock lock{m_OutboundMutex};

	return m_OutboundMetrics;
}

// 설정과 worker 생성을 하나의 시작 경계로 묶는다. 두 번째 worker 생성 실패도 이미 시작한 sender를 정리한다.
// 호출 · CSession_Manager::Accept_Loop(Session_Manager.cpp)
bool CClientSession::Start()
{
	// 판단 1. 종료 응답을 배출할 때는 receive만 멈춘다. 이때 재진입해도 기존 FIFO·진단·게시된 수신을 보존한다.
	if (m_pIocpService && m_IocpStartClaimed.test_and_set())
	{
		return false;
	}

	if (!Is_Open() || m_isReceiveRunning.load() || m_iSessionId == INVALID_SESSION_ID || m_ReceiveThread.joinable() ||
		m_SendThread.joinable())
	{
		Record_TerminalDiagnostic(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_START_FAILED,
			0,
			"invalid session start state");
		return false;
	}

	if (!Configure_TransportOptions())
	{
		return false;
	}

	m_iLastErrorCode.store(0);
	m_hasNotifiedClosed.store(false);
	m_closeAfterOutboundFlush.store(false);
	m_iTerminalDrainStartTicks.store(0u);
	m_isReceiveRunning.store(true);
	m_isSendRunning.store(true);
	{
		scoped_lock lock{m_OutboundMutex};

		m_OutboundFrames.clear();
		m_iQueuedOutboundBytes = 0u;
		m_OutboundMetrics = {};
		m_hasSenderExited = false;
		m_iSendStallOrdinal = 0u;
	}

	if (m_pIocpService)
	{
		return Start_Iocp();
	}

	try
	{
		m_SendThread = thread(&CClientSession::Sender_Loop, this);
		m_ReceiveThread = thread(&CClientSession::Receive_Loop, this);
	}
	catch (...)
	{
		Request_Close(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_START_FAILED,
			0,
			"session worker creation failed");
		Stop();
		return false;
	}

	return true;
}

// 소유자인 ServerApp의 회수 경로가 호출한다. worker 밖에서 socket을 닫고 join하며 sender 지연은 취소를 요청한 뒤 기다린다.
// 주요 호출 · CClientSession::Start, CClientSession::~CClientSession
void CClientSession::Stop()
{
	// 판단 1. 완료 포트 세션의 미처리 작업은 전용 종료 경로에서 회수한다. 개별 스레드를 만든 세션만 아래에서 join한다.
	if (m_pIocpService)
	{
		Stop_Iocp();
		return;
	}

	Request_Close();
	Close_Socket();

	if (m_ReceiveThread.joinable())
	{
		m_ReceiveThread.join();
	}

	// 판단 2. 실제 송신 스레드가 시작된 세션만 종료 신호와 기한을 기다린 후 합류한다. 프레임을 전송 중일 수 있어 큐가 비었다는 사실만으로 worker 종료를 판단하지 않는다.
	if (m_SendThread.joinable())
	{
		bool senderExited = false;
		{
			unique_lock lock{m_OutboundMutex};

			const auto deadline =
				std::chrono::steady_clock::now() + std::chrono::milliseconds(SENDER_JOIN_TIMEOUT_MILLISECONDS);

			while (!m_hasSenderExited)
			{
				if (m_SenderExitCondition.wait_until(lock, deadline) == std::cv_status::timeout)
				{
					break;
				}
			}

			senderExited = m_hasSenderExited;
		}

		if (!senderExited)
		{
			m_iLastErrorCode.store(WSAETIMEDOUT);
			Record_TerminalDiagnostic(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_SEND_ERROR_OR_TIMEOUT,
				WSAETIMEDOUT,
				"sender worker join timed out");
			(void)::CancelSynchronousIo(reinterpret_cast<HANDLE>(m_SendThread.native_handle()));
		}

		m_SendThread.join();
	}
}

// 호출 · CGameRoom::Join(GameRoom_Admission.cpp), CServerApp::On_SessionClosed(ServerPacketRouter.cpp)
const CLIENT_SESSION_PEER_ENDPOINT& CClientSession::Get_PeerEndpoint() const noexcept
{
	return m_PeerEndpoint;
}

// 호출 · CClientSession::Record_SendProgressDiagnostic, CServerApp::On_SessionClosed(ServerPacketRouter.cpp)
LostArk::Server::CLIENT_SESSION_CLOSE_DIAGNOSTIC CClientSession::Get_CloseDiagnostic() const
{
	scoped_lock lock{m_DiagnosticMutex};

	return m_CloseDiagnostic;
}

// 호출 · CGameRoom::Join(GameRoom_Admission.cpp)
uint64_t CClientSession::Get_LastInboundUnixMilliseconds() const noexcept
{
	return m_iLastInboundUnixMilliseconds.load();
}

// 수신 worker만 parser를 소유한다. 프레임은 callback이 돌아올 때까지 지역 변수로 살아 있다.
// CClientSession::Start가 수신 worker의 진입점으로 등록한다. 소켓으로 받은 바이트는 이 연결의 parser에서 완전한 프레임 단위로 분리된다.
void CClientSession::Receive_Loop()
{
	while (m_isReceiveRunning.load())
	{
		PACKET_FRAME frame{};

		// 판단 1. 한 프레임 전체를 읽어야 방 라우터로 넘길 수 있다. 수신 중단이나 소켓 오류로 프레임을 완성하지 못하면 통지를 건너뛰고 루프를 끝낸다.
		if (!Receive_Frame(frame))
		{
			break;
		}

		if (m_pEvents)
		{
			m_pEvents->On_Frame(m_iSessionId, frame);
		}
		else if (m_OnFrame)
		{
			m_OnFrame(m_iSessionId, frame);
		}
	}

	if (!m_closeAfterOutboundFlush.load())
	{
		Request_Close();
		Notify_Closed();
	}
}

// FIFO에서 꺼낸 frame은 worker의 지역 소유물이다. mutex를 놓고 보내므로 느린 peer가 enqueue 잠금을 붙잡지 않는다.
// 검사 호출 · CServerGameplayContractRunner::Run_SessionTransport(ServerGameplayContractTests_SessionTransport.cpp)
void CClientSession::Sender_Loop()
{
	bool isolatedSendFailure = false;
	bool gracefulDrainComplete = false;

	for (;;)
	{
		OUTBOUND_FRAME frame{};
		{
			unique_lock lock{m_OutboundMutex};

			// 판단 1. 보낼 프레임도 종료 후 배출 요청도 없을 때만 조건 변수에서 기다린다. 배출 요청은 빈 큐에서도 송신 스레드를 깨워 종료를 마칠 수 있다.
			while (m_isSendRunning.load() && m_OutboundFrames.empty() && !m_closeAfterOutboundFlush.load())
			{
				m_OutboundCondition.wait(lock);
			}

			if (!m_isSendRunning.load())
			{
				break;
			}

			if (m_OutboundFrames.empty())
			{
				gracefulDrainComplete = m_closeAfterOutboundFlush.load();
				break;
			}

			frame = std::move(m_OutboundFrames.front());
			m_OutboundFrames.pop_front();
			m_iQueuedOutboundBytes -= frame.Bytes.size();
			m_OutboundMetrics.iCurrentQueuedFrameCount = m_OutboundFrames.size();
			m_OutboundMetrics.iCurrentQueuedByteCount = m_iQueuedOutboundBytes;
		}

		// 실제 socket 송신은 outbound 잠금 밖에서 수행한다. 계측 결과만 다시 잠금 안에서 합친다.
		const auto sendStart = std::chrono::steady_clock::now();
		const bool sent = Send_All(frame.Bytes, frame.ePacketType);
		const uint64_t sendMicroseconds = To_Microseconds(std::chrono::steady_clock::now() - sendStart);
		const bool sendFailedWhileRunning = !sent && m_isSendRunning.load();
		{
			scoped_lock lock{m_OutboundMutex};

			m_OutboundMetrics.iLastFrameSendMicroseconds = sendMicroseconds;
			m_OutboundMetrics.iMaximumFrameSendMicroseconds =
				(std::max)(m_OutboundMetrics.iMaximumFrameSendMicroseconds, sendMicroseconds);

			if (sent)
			{
				++m_OutboundMetrics.iSentFrameCount;
				m_OutboundMetrics.iSentByteCount += frame.Bytes.size();
			}
			else if (sendFailedWhileRunning)
			{
				++m_OutboundMetrics.iSendFailureCount;
			}
		}

		if (!sent)
		{
			isolatedSendFailure = sendFailedWhileRunning;
			break;
		}
	}

	const bool flushCloseWasHardStopped = m_closeAfterOutboundFlush.load() && !gracefulDrainComplete;

	if (isolatedSendFailure || gracefulDrainComplete)
	{
		Request_Close();
	}

	{
		scoped_lock lock{m_OutboundMutex};

		m_OutboundFrames.clear();
		m_iQueuedOutboundBytes = 0u;
		m_OutboundMetrics.iCurrentQueuedFrameCount = 0u;
		m_OutboundMetrics.iCurrentQueuedByteCount = 0u;
		m_hasSenderExited = true;
	}
	m_isSendRunning.store(false);
	m_SenderExitCondition.notify_all();

	if (isolatedSendFailure || gracefulDrainComplete || flushCloseWasHardStopped)
	{
		Notify_Closed();
	}
}

// 누적 버퍼에서 완성 프레임을 먼저 꺼낸다. 모자란 bytes만 recv로 추가하고 오류·종료는 false로 상위 루프에 전달한다.
// 호출 · CClientSession::Receive_Loop
bool CClientSession::Receive_Frame(LostArk::Shared::PACKET_FRAME& frame)
{
	for (;;)
	{
		if (!m_isReceiveRunning.load())
		{
			return false;
		}

		// 직전 recv에 여러 frame이 함께 들어왔을 수 있으므로 socket을 더 읽기 전에 parser부터 확인한다.
		const PACKET_PARSE_RESULT parseResult = m_StreamParser.Try_Pop(frame);

		// 판단 1. 파서에 앞서 받은 바이트가 남을 수 있다. 완성된 프레임은 추가 소켓 읽기 없이 호출자에게 건네고 부족할 때만 더 받는다.
		if (PACKET_PARSE_RESULT::FRAME_READY == parseResult)
		{
			Record_InboundPacket(frame.ePacketType);
			return true;
		}

		if (PACKET_PARSE_RESULT::INVALID_FRAME == parseResult)
		{
			m_iLastErrorCode.store(WSAEPROTONOSUPPORT);
			Record_TerminalDiagnostic(
				SESSION_DIAGNOSTIC_REASON::SERVER_INVALID_FRAME,
				WSAEPROTONOSUPPORT,
				"packet header or frame contract invalid");
			return false;
		}

		array<uint8_t, 4096> receiveBuffer{};

		const SOCKET clientSocket = m_hClientSocket.load();

		if (INVALID_SOCKET == clientSocket)
		{
			return false;
		}

		// Client가 보낸 TCP 바이트 스트림을 receiveBuffer에 최대 receiveBuffer.size()바이트까지 읽는다.
		// 양수 반환값은 실제 수신 바이트 수다. 한 번의 recv가 frame 하나와 일치한다고 가정하지 않는다.
		// 받은 바이트는 아래 Append로 누적하고, 다음 반복의 Try_Pop이 완성된 frame을 분리한다.
		const int receivedByteCount = ::recv(
			clientSocket,
			reinterpret_cast<char*>(receiveBuffer.data()),
			static_cast<int>(receiveBuffer.size()),
			0);

		//Client NetworkManager와 동일하게 0과 SOCKET_ERROR 여부를 검토한다.
		if (0 == receivedByteCount)
		{
			Record_TerminalDiagnostic(
				SESSION_DIAGNOSTIC_REASON::SERVER_PEER_CLOSED,
				0,
				"peer completed orderly TCP shutdown");

			return false;
		}

		// 판단 2. recv 실패는 모두 같은 종료 사유가 아니다. 일시적으로 읽을 수 없으면 준비 상태를 기다리고, 실제 소켓 오류면 코드를 보관해 연결 종료를 알린다.
		if (SOCKET_ERROR == receivedByteCount)
		{
			int errorCode = ::WSAGetLastError();

			// 판단 2-1. 수신이 계속 허용될 때만 소켓 읽기 준비를 기다리고 다시 recv한다. 종료 요청 후의 WSAEWOULDBLOCK은 새 프레임을 기다릴 이유가 없다.
			if (WSAEWOULDBLOCK == errorCode)
			{
				if (!m_isReceiveRunning.load())
				{
					return false;
				}

				if (SOCKET_ERROR != Wait_SocketReady(clientSocket, false, TRANSPORT_POLL_MILLISECONDS))
				{
					continue;
				}

				errorCode = ::WSAGetLastError();
			}

			if (m_isReceiveRunning.load())
			{
				m_iLastErrorCode.store(errorCode);

				Record_TerminalDiagnostic(
					SESSION_DIAGNOSTIC_REASON::SERVER_RECEIVE_ERROR,
					errorCode,
					"recv failed while session was active");
			}

			return false;
		}

		// span은 이 반복의 스택 버퍼만 차용한다. Append가 내용을 자체 누적 버퍼에 보관한다.
		const span<const uint8_t> receivedBytes{receiveBuffer.data(), static_cast<size_t>(receivedByteCount)};

		if (!m_StreamParser.Append(receivedBytes))
		{
			m_iLastErrorCode.store(WSAEMSGSIZE);

			Record_TerminalDiagnostic(
				SESSION_DIAGNOSTIC_REASON::SERVER_PARSER_OVERFLOW,
				WSAEMSGSIZE,
				"packet stream parser buffer capacity exceeded");
			return false;
		}
	}
}

// 호출 · CClientSession::Send_Frame
LostArk::Server::CClientSession::OUTBOUND_ENQUEUE_RESULT
// snapshot의 최신 값 교체와 reliable FIFO 상한을 한 임계 구역에서 판단한다. 상위 Send_Frame이 결과별 종료 정책을 정한다.
CClientSession::Queue_OutboundFrame(const LostArk::Shared::PACKET_TYPE packetType, vector<uint8_t> frameBytes)
{
	using LostArk::Shared::PACKET_TYPE;
	const bool isSnapshot = PACKET_TYPE::S2C_WORLD_SNAPSHOT == packetType;
	OUTBOUND_ENQUEUE_RESULT result = OUTBOUND_ENQUEUE_RESULT::QUEUED;
	{

		scoped_lock lock{m_OutboundMutex};

		if (!m_isSendRunning.load() || m_closeAfterOutboundFlush.load())
		{
			return OUTBOUND_ENQUEUE_RESULT::CLOSED;
		}

		// 판단 1. 아직 송신하지 않은 이전 snapshot을 제거해 최신 상태만 남긴다. 이미 worker가 꺼낸 frame은 건드리지 않는다.
		if (isSnapshot)
		{
			auto snapshotIter = m_OutboundFrames.begin();

			for (; snapshotIter != m_OutboundFrames.end(); ++snapshotIter)
			{
				const OUTBOUND_FRAME& queued = *snapshotIter;

				if (PACKET_TYPE::S2C_WORLD_SNAPSHOT == queued.ePacketType)
				{
					break;
				}
			}

			if (snapshotIter != m_OutboundFrames.end())
			{
				m_iQueuedOutboundBytes -= snapshotIter->Bytes.size();
				m_OutboundFrames.erase(snapshotIter);
				++m_OutboundMetrics.iSnapshotCoalescedFrameCount;
				result = OUTBOUND_ENQUEUE_RESULT::COALESCED;
			}

			// reliable 최종 응답·전투 이벤트가 들어갈 여유를 남기기 위해 snapshot에 더 낮은 상한을 적용한다.
			constexpr size_t SNAPSHOT_FRAME_LIMIT = MAX_OUTBOUND_FRAME_COUNT - RELIABLE_FRAME_RESERVE;
			constexpr size_t SNAPSHOT_BYTE_LIMIT = MAX_OUTBOUND_BYTE_COUNT - RELIABLE_BYTE_RESERVE;

			if (m_OutboundFrames.size() >= SNAPSHOT_FRAME_LIMIT ||
				frameBytes.size() > SNAPSHOT_BYTE_LIMIT - (std::min)(m_iQueuedOutboundBytes, SNAPSHOT_BYTE_LIMIT))
			{
				++m_OutboundMetrics.iSnapshotDroppedFrameCount;
				m_OutboundMetrics.iCurrentQueuedFrameCount = m_OutboundFrames.size();
				m_OutboundMetrics.iCurrentQueuedByteCount = m_iQueuedOutboundBytes;
				return OUTBOUND_ENQUEUE_RESULT::DROPPED_SNAPSHOT;
			}
		}
		else if (
			m_OutboundFrames.size() >= MAX_OUTBOUND_FRAME_COUNT ||
			frameBytes.size() > MAX_OUTBOUND_BYTE_COUNT - (std::min)(m_iQueuedOutboundBytes, MAX_OUTBOUND_BYTE_COUNT))
		{
			++m_OutboundMetrics.iReliableRejectedFrameCount;
			return OUTBOUND_ENQUEUE_RESULT::RELIABLE_OVERFLOW;
		}

		m_iQueuedOutboundBytes += frameBytes.size();
		m_OutboundFrames.push_back({packetType, std::move(frameBytes)});

		if (isSnapshot)
		{
			++m_OutboundMetrics.iSnapshotEnqueuedFrameCount;
		}
		else
		{
			++m_OutboundMetrics.iReliableEnqueuedFrameCount;
		}

		m_OutboundMetrics.iCurrentQueuedFrameCount = m_OutboundFrames.size();
		m_OutboundMetrics.iCurrentQueuedByteCount = m_iQueuedOutboundBytes;
		m_OutboundMetrics.iQueuedFrameHighWatermark =
			(std::max)(m_OutboundMetrics.iQueuedFrameHighWatermark, m_OutboundFrames.size());
		m_OutboundMetrics.iQueuedByteHighWatermark =
			(std::max)(m_OutboundMetrics.iQueuedByteHighWatermark, m_iQueuedOutboundBytes);
	}
	Wake_Sender();

	return result;
}

// worker 시작 전에 작은 packet의 지연 정책과 nonblocking을 설정한다. 오류는 최초 종료 진단에 남긴다.
// 호출 · CClientSession::Start
bool CClientSession::Configure_TransportOptions()
{
	const SOCKET clientSocket = m_hClientSocket.load();

	if (INVALID_SOCKET == clientSocket)
	{
		return false;
	}

	// 작은 입력·snapshot을 Nagle 묶음과 상대 delayed ACK 때문에 기다리지 않도록 TCP_NODELAY를 켠다.
	const BOOL noDelay = TRUE;

	if (SOCKET_ERROR == ::setsockopt(
							clientSocket,
							IPPROTO_TCP,
							TCP_NODELAY,
							reinterpret_cast<const char*>(&noDelay),
							static_cast<int>(sizeof(noDelay))))
	{
		const int errorCode = ::WSAGetLastError();

		m_iLastErrorCode.store(errorCode);
		Record_TerminalDiagnostic(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_START_FAILED,
			errorCode,
			"failed to disable TCP movement batching");
		return false;
	}

	// 판단 1. blocking 송신 시간 초과 뒤의 불명확한 진행 상태를 피한다. nonblocking send/recv와 준비 대기를
	// 사용하고 WSAEWOULDBLOCK만 일시적인 압력으로 재시도한다.
	if (m_pIocpService)
	{
		return true;
	}

	u_long nonblocking = 1u;

	if (SOCKET_ERROR == ::ioctlsocket(clientSocket, FIONBIO, &nonblocking))
	{
		const int errorCode = ::WSAGetLastError();

		m_iLastErrorCode.store(errorCode);
		Record_TerminalDiagnostic(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_START_FAILED,
			errorCode,
			"failed to configure nonblocking session transport");
		return false;
	}

	return true;
}

// handle을 교환해 정리 권한을 한 호출에만 준다. worker가 이전 handle로 진행 중이면 API 실패로 빠져나온다.
// 호출 · CClientSession::Stop
void CClientSession::Close_Socket()
{
	const SOCKET clientSocket = m_hClientSocket.exchange(INVALID_SOCKET);

	// 판단 1. 닫을 핸들을 이미 다른 경로에서 회수했으면 두 번째 closesocket을 건너뛴다.
	if (INVALID_SOCKET == clientSocket)
	{
		return;
	}

	::shutdown(clientSocket, SD_BOTH);
	::closesocket(clientSocket);
}

// 프레임 파싱 성공 시점만 기록하므로 불완전한 TCP 조각이 최근 정상 입력 시각을 갱신하지 않는다.
// 호출 · CClientSession::Receive_Frame
void CClientSession::Record_InboundPacket(const LostArk::Shared::PACKET_TYPE packetType) noexcept
{
	m_eLastInboundPacket.store(packetType);
	m_iLastInboundUnixMilliseconds.store(Current_UnixMilliseconds());
}

// 최초 종료 원인과 당시 큐량을 복사한다. Reliable transaction과 같은 진단 → outbound 잠금 순서를 유지한다.
// 주요 호출 · CClientSession::Configure_TransportOptions, CClientSession::Receive_Frame
void CClientSession::Record_TerminalDiagnostic(
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason, const int nativeErrorCode, const string_view context)
{
	using LostArk::Shared::SESSION_DIAGNOSTIC_REASON;

	if (SESSION_DIAGNOSTIC_REASON::NONE == reason)
	{
		return;
	}

	scoped_lock lock{m_DiagnosticMutex};

	// 판단 1. 송수신 양쪽이 차례로 종료되더라도 최초 종료 사유가 연결 단절의 출발점을 가리킨다. 후속 통지가 그 기록을 덮어쓰지 못하게 한다.
	if (SESSION_DIAGNOSTIC_REASON::NONE != m_CloseDiagnostic.eReason)
	{
		return;
	}

	m_CloseDiagnostic.eReason = reason;
	m_CloseDiagnostic.eLastInboundPacket = m_eLastInboundPacket.load();
	m_CloseDiagnostic.iNativeErrorCode = nativeErrorCode;
	m_CloseDiagnostic.iOccurredUnixMilliseconds = Current_UnixMilliseconds();
	m_CloseDiagnostic.iLastInboundUnixMilliseconds = m_iLastInboundUnixMilliseconds.load();
	{
		scoped_lock outboundLock{m_OutboundMutex};

		m_CloseDiagnostic.iQueuedFrameCountAtClose = m_OutboundFrames.size();
		m_CloseDiagnostic.iQueuedByteCountAtClose = m_iQueuedOutboundBytes;
	}
	m_CloseDiagnostic.strContext.assign(context.begin(), context.end());
}

// 호출 · CClientSession::CClientSession
LostArk::Server::CLIENT_SESSION_PEER_ENDPOINT
// 생성자의 socket 조회 결과를 값으로 보관한다. 주소 변환 실패는 기본 unknown을 남기며 연결을 닫지 않는다.
CClientSession::Resolve_PeerEndpoint(const SOCKET clientSocket) noexcept
{
	CLIENT_SESSION_PEER_ENDPOINT endpoint{};

	if (INVALID_SOCKET == clientSocket)
	{
		return endpoint;
	}

	sockaddr_storage peer{};
	int peerLength = static_cast<int>(sizeof(peer));

	// 판단 1. 연결이 아직 성립하지 않았거나 이미 닫혔으면 상대 주소를 알아낼 수 없다. 진단에는 기본 endpoint를 남긴다.
	if (SOCKET_ERROR == ::getpeername(clientSocket, reinterpret_cast<sockaddr*>(&peer), &peerLength))
	{
		return endpoint;
	}

	array<char, INET6_ADDRSTRLEN> address{};

	if (AF_INET == peer.ss_family)
	{
		const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(&peer);

		if (nullptr != ::InetNtopA(
						   AF_INET,
						   const_cast<IN_ADDR*>(&ipv4->sin_addr),
						   address.data(),
						   static_cast<DWORD>(address.size())))
		{
			endpoint.strAddress = address.data();
		}

		endpoint.iPort = ::ntohs(ipv4->sin_port);
	}
	else if (AF_INET6 == peer.ss_family)
	{
		const auto* ipv6 = reinterpret_cast<const sockaddr_in6*>(&peer);

		if (nullptr != ::InetNtopA(
						   AF_INET6,
						   const_cast<IN6_ADDR*>(&ipv6->sin6_addr),
						   address.data(),
						   static_cast<DWORD>(address.size())))
		{
			endpoint.strAddress = address.data();
		}

		endpoint.iPort = ::ntohs(ipv6->sin6_port);
	}

	return endpoint;
}

bool CClientSession::Report_SendFailure(
	span<const uint8_t>& bytes,
	const LostArk::Shared::PACKET_TYPE& packetType,
	size_t& sentByteCount,
	std::chrono::steady_clock::time_point& lastProgress,
	const int errorCode,
	const char* reason)
{
	// 판단 1. 송신 중에 발생한 실패만 연결 장애로 기록한다. 종료 절차가 이미 송신을 중단한 경우에는 취소 결과로 새 원인을 만들지 않는다.
	if (m_isSendRunning.load())
	{
		m_iLastErrorCode.store(errorCode);

		const auto noProgressMs = To_Microseconds(std::chrono::steady_clock::now() - lastProgress) / 1000u;
		char context[256]{};
		std::snprintf(
			context,
			sizeof(context),
			"%s; sentFrameBytes=%zu; totalFrameBytes=%zu; noProgressMs=%llu",
			reason,
			sentByteCount,
			bytes.size(),
			static_cast<unsigned long long>(noProgressMs));
		Record_SendProgressDiagnostic("send.terminal", packetType, sentByteCount, bytes.size(), noProgressMs);
		Record_TerminalDiagnostic(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_SEND_ERROR_OR_TIMEOUT,
			errorCode,
			context);
	}

	return false;
}

// sender가 한 frame의 남은 bytes를 반복 송신한다. 부분 송신은 offset을 전진시키고 WSAEWOULDBLOCK은 준비 대기 뒤 재시도한다.
// 호출 · CClientSession::Sender_Loop
bool CClientSession::Send_All(span<const uint8_t> bytes, const LostArk::Shared::PACKET_TYPE packetType)
{
	size_t sentByteCount = 0;
	auto lastProgress = std::chrono::steady_clock::now();
	bool stalled = false;
	bool reportStall = false;

	// 판단 1. TCP가 한 번에 받아 간 바이트 수는 프레임보다 적을 수 있다. 전송 위치를 누적하며 남은 범위만 다시 보낸다.
	while (sentByteCount < bytes.size())
	{
		if (!m_isSendRunning.load())
		{
			return false;
		}

		if (m_closeAfterOutboundFlush.load() &&
			GetTickCount64() - m_iTerminalDrainStartTicks.load() >= TERMINAL_DRAIN_TIMEOUT_MILLISECONDS)
		{
			Record_SendProgressDiagnostic(
				"send.terminal-drain-expired",
				packetType,
				sentByteCount,
				bytes.size(),
				To_Microseconds(std::chrono::steady_clock::now() - lastProgress) / 1000u);
			// 이미 종료가 확정된 연결의 최종 응답 유예만 취소한다. 정상 연결의 일시 송신 압력에는 적용하지 않는다.
			// Request_Close는 먼저 기록한 ROOM_FULL 등의 원인과 문맥을 보존한다.
			Request_Close();
			return false;
		}

		//Client 소켓 가지고 오기
		const SOCKET clientSocket = m_hClientSocket.load();

		if (INVALID_SOCKET == clientSocket)
		{
			return false;
		}

		//::send 함수를 통해서 clientSocket에 해당 bytes 데이터 보내기
		const int result = ::send(
			clientSocket,
			reinterpret_cast<const char*>(bytes.data() + sentByteCount),
			static_cast<int>(bytes.size() - sentByteCount),
			0);

		if (SOCKET_ERROR == result)
		{
			const int errorCode = ::WSAGetLastError();

			if (WSAEWOULDBLOCK != errorCode)
			{
				return Report_SendFailure(
					bytes,
					packetType,
					sentByteCount,
					lastProgress,
					errorCode,
					"nonblocking send failed while session was active");
			}

			const auto noProgressMs = To_Microseconds(std::chrono::steady_clock::now() - lastProgress) / 1000u;

			if (!stalled && noProgressMs >= SEND_STALL_REPORT_MILLISECONDS)
			{
				stalled = true;
				++m_iSendStallOrdinal;
				// 1, 2, 4, 8번째 지연만 기록해 반복적인 압력으로 로그가 과도하게 늘지 않게 한다.
				reportStall = (m_iSendStallOrdinal & (m_iSendStallOrdinal - 1u)) == 0u;

				if (reportStall)
				{
					Record_SendProgressDiagnostic(
						"send.stalled",
						packetType,
						sentByteCount,
						bytes.size(),
						noProgressMs);
				}
			}

			if (SOCKET_ERROR == Wait_SocketReady(clientSocket, true, TRANSPORT_POLL_MILLISECONDS))
			{
				return Report_SendFailure(
					bytes,
					packetType,
					sentByteCount,
					lastProgress,
					::WSAGetLastError(),
					"send readiness wait failed");
			}

			continue;
		}

		if (0 == result)
		{
			return Report_SendFailure(
				bytes,
				packetType,
				sentByteCount,
				lastProgress,
				WSAECONNRESET,
				"send returned zero bytes");
		}

		sentByteCount += static_cast<size_t>(result);

		if (stalled && reportStall)
		{
			Record_SendProgressDiagnostic(
				"send.recovered",
				packetType,
				sentByteCount,
				bytes.size(),
				To_Microseconds(std::chrono::steady_clock::now() - lastProgress) / 1000u);
		}

		lastProgress = std::chrono::steady_clock::now();
		stalled = false;
		reportStall = false;
	}

	return true;
}

// 송신 정지·복구 정보를 프로세스별 JSONL 두 파일에 제한해 기록한다. static mutex는 서로 다른 session sender의 파일 접근을 직렬화한다.
// 호출 · CClientSession::Send_All
void CClientSession::Record_SendProgressDiagnostic(
	const char* eventName,
	const LostArk::Shared::PACKET_TYPE packetType,
	const size_t sentBytes,
	const size_t totalBytes,
	const uint64_t noProgressMilliseconds) noexcept
{
	try
	{
		static mutex fileMutex;
		scoped_lock lock{fileMutex};
		wchar_t modulePath[32768]{};
		const auto length = GetModuleFileNameW(nullptr, modulePath, 32768u);

		// 판단 1. 경로를 받지 못했거나 버퍼에 전부 담지 못했으면 불완전한 위치에 진단 파일을 쓰지 않는다.
		if (!length || length >= 32768u)
		{
			return;
		}

		const auto directory = std::filesystem::path(modulePath).parent_path() / L"Diagnostics";
		error_code error;
		std::filesystem::create_directories(directory, error);

		if (error)
		{
			return;
		}

		const auto path = directory / (L"server-send-progress-" + std::to_wstring(GetCurrentProcessId()) + L".jsonl");
		const auto size = std::filesystem::file_size(path, error);

		// 판단 2. 현재 진단 로그가 2MiB에 이른 경우 이전 파일을 교체해 기록량을 제한한다. 로그 순환 작업의 오류는 송신 중인 프레임 자체의 성공 여부와 분리한다.
		if (!error && size >= 2u * 1024u * 1024u)
		{
			const auto previous = path.wstring() + L".previous";
			std::filesystem::remove(previous, error);

			if (error)
			{
				return;
			}

			std::filesystem::rename(path, previous, error);

			if (error)
			{
				return;
			}
		}

		ofstream log{path, std::ios::binary | std::ios::app};

		if (!log)
		{
			return;
		}

		const auto now = Current_UnixMilliseconds();
		const auto inbound = m_iLastInboundUnixMilliseconds.load();
		const bool terminalDrain = m_closeAfterOutboundFlush.load();
		const auto drainStart = m_iTerminalDrainStartTicks.load();
		const auto terminal = Get_CloseDiagnostic();
		log << "{\"schema\":\"lostark.server-send-progress\",\"formatVersion\":1"
			<< ",\"unixMs\":" << now << ",\"processId\":" << GetCurrentProcessId() << ",\"sessionId\":" << m_iSessionId
			<< ",\"peerAddress\":\"" << m_PeerEndpoint.strAddress << "\",\"peerPort\":" << m_PeerEndpoint.iPort
			<< ",\"event\":\"" << eventName << "\",\"packetType\":" << static_cast<unsigned>(packetType)
			<< ",\"stallOrdinal\":" << m_iSendStallOrdinal << ",\"sentFrameBytes\":" << sentBytes
			<< ",\"totalFrameBytes\":" << totalBytes << ",\"noProgressMs\":" << noProgressMilliseconds
			<< ",\"closeOnBackpressure\":false"
			<< ",\"terminalDrainRequested\":" << (terminalDrain ? "true" : "false")
			<< ",\"terminalDrainElapsedMs\":" << (terminalDrain ? GetTickCount64() - drainStart : 0u)
			<< ",\"terminalDrainLimitMs\":" << (terminalDrain ? TERMINAL_DRAIN_TIMEOUT_MILLISECONDS : 0u)
			<< ",\"terminalReason\":\"" << LostArk::Shared::To_SessionDiagnosticReasonName(terminal.eReason) << '"'
			<< ",\"lastInboundAgeMs\":" << (inbound && now >= inbound ? now - inbound : 0u) << "}\n";
	}
	catch (...)
	{
	} // 진단 실패로 송신 진행이나 연결 종료 결과를 바꾸지 않는다.
}

// 수신·송신 worker가 경쟁해도 exchange에서 이긴 한 번만 상위 회수를 예약한다.
// 주요 호출 · CClientSession::Receive_Loop, CClientSession::Sender_Loop
void CClientSession::Notify_Closed()
{
	// 판단 1. 수신·송신 종료가 함께 도착할 수 있다. 최초 통지만 세션 소유자에게 넘겨 같은 연결을 두 번 정리하지 않게 한다.
	if (m_hasNotifiedClosed.exchange(true))
	{
		return;
	}

	if (m_pEvents)
	{
		m_pEvents->On_Closed(m_iSessionId);
	}
	else if (m_OnClosed)
	{
		m_OnClosed(m_iSessionId);
	}
}

NS_END
