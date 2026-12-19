#include "Session_Manager.h"
#include "Server_Defines.h"
#include "GameRoom.h"
#include "ServerGameplayFile.h"
#include "Network/PacketWriter.h"

using namespace LostArk::Server::ServerGameplayFile;

NS_BEGIN(LostArk::Server)

// Winsock 초기화 후 호출한다. listener와 OS 오류는 세션 관리자가 함께 소유한다.
bool CSession_Manager::Open_Listener(
	const string_view address, const uint16_t port, const shared_ptr<CIocpService>& service)
{
	if (0u == port || !m_TcpListener.Open(address, port))
	{
		std::cerr << "Failed to open TCP listener. Address=" << address << ':' << port
				  << ", Error=" << m_TcpListener.Get_LastErrorCode() << '\n';
		return false;
	}

	m_pIocpService = service;

	return true;
}

// 서버는 준비된 방의 worker부터 시작한다. listener의 블로킹 accept 대기는 Stop_AcceptWorker에서 깨운다.
void CSession_Manager::Start_AcceptWorker(const atomic_bool& running, ISessionEvents& events)
{
	m_AcceptThread = thread(&CSession_Manager::Accept_Loop, this, std::cref(running), std::ref(events));
}

// 종료 콜백이 실행된 연결의 바인딩을 제거하고, 방에는 퇴장을, 회수 큐에는 세션 ID를 남긴다.
void CSession_Manager::Handle_SessionClosed(const SESSION_ID sessionId)
{
	shared_ptr<CClientSession> session;
	LostArk::Shared::WORLD_ID worldId = LostArk::Shared::WORLD_ID::END;
	bool wasBound = false;
	bool leaveEnqueued = false;
	ROOM_COMMAND_ENQUEUE_RESULT leaveEnqueueResult = ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_BINDING_MISSING;
	string leaveEnqueueContext;
	{
		scoped_lock lock{m_SessionsMutex};
		const auto sessionIter = m_Sessions.find(sessionId);

		if (sessionIter != m_Sessions.end())
		{
			session = sessionIter->second;
		}

		const auto bindingIter = m_GameplayBindingBySessionId.find(sessionId);

		// 판단 1. 세션 바인딩이 아직 있을 때만 실제 월드와 룸을 기록하고 정리 명령을 준비한다. 이미 해제된 세션을 방에서 다시 내보내지 않는다.
		if (bindingIter != m_GameplayBindingBySessionId.end())
		{
			wasBound = true;
			worldId = bindingIter->second.eWorldId;

			if (nullptr != bindingIter->second.pSimulation)
			{
				ROOM_COMMAND command{sessionId, ROOM_LEAVE{LostArk::Shared::PLAYER_DESPAWN_REASON::DISCONNECTED}};
				leaveEnqueueResult = bindingIter->second.pSimulation->Enqueue_Detailed(std::move(command));
				leaveEnqueued = Is_AcceptedRoomCommandEnqueueResult(leaveEnqueueResult);
				leaveEnqueueContext = bindingIter->second.pSimulation->Describe_EnqueueResult(leaveEnqueueResult);
			}

			m_GameplayBindingBySessionId.erase(bindingIter);
		}
	}

	// 판단 2. 바인딩 잠금을 풀고 세션의 종료 원인과 큐 통계를 값으로 가져온다.
	// 진단 출력만 별도 mutex로 직렬화해 여러 연결의 JSON 한 행이 섞이지 않게 한다.
	if (nullptr != session)
	{
		CLIENT_SESSION_CLOSE_DIAGNOSTIC diagnostic = session->Get_CloseDiagnostic();

		if (LostArk::Shared::SESSION_DIAGNOSTIC_REASON::NONE == diagnostic.eReason)
		{
			session->Request_Close(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_APPLICATION_CLOSE,
				0,
				"close callback arrived without a terminal classification");
			diagnostic = session->Get_CloseDiagnostic();
		}

		const CLIENT_SESSION_OUTBOUND_METRICS metrics = session->Get_OutboundMetrics();
		const string json = Build_ServerSessionDiagnosticJson(
			sessionId,
			session->Get_PeerEndpoint(),
			diagnostic,
			worldId,
			session->Get_PlayerId(),
			wasBound,
			leaveEnqueued,
			metrics);
		string jsonValidationStatus;
		const bool isJsonValid = CSession_Manager::Validate_ServerSessionDiagnosticJson(json, jsonValidationStatus);
		scoped_lock diagnosticLock{m_SessionDiagnosticLogMutex};

		if (!isJsonValid)
		{
			std::cerr << "[SessionDiagnostic][INVALID_JSON] SessionId=" << sessionId
					  << ", Status=" << jsonValidationStatus << '\n';
		}

		std::cout << "[SessionDiagnostic] " << json << '\n';

		if (wasBound && !leaveEnqueued && ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_ROOM_NOT_READY != leaveEnqueueResult)
		{
			std::cerr << "[SessionDiagnostic][LEAVE_ENQUEUE_INVARIANT_FAILED] SessionId=" << sessionId
					  << ", World=" << static_cast<uint16_t>(worldId)
					  << ". A live binding unexpectedly rejected its dedicated cleanup "
						 "queue; inspect room readiness/retirement invariants. "
					  << leaveEnqueueContext << '\n';
		}

		const std::filesystem::path logPath = Resolve_ServerSessionDiagnosticPath();

		// 판단 2-1. 진단 경로가 해석된 경우에만 종료 JSON을 추가 기록한다. 파일 열기 실패는 따로 알리고 이미 종료된 네트워크 세션의 판정을 바꾸지 않는다.
		if (!logPath.empty())
		{
			ofstream log{logPath, std::ios::binary | std::ios::app};

			if (log)
			{
				log << json << '\n';
			}
			else
			{
				std::cerr << "Session diagnostic log open failed. Path=" << logPath.string() << '\n';
			}
		}
		else
		{
			std::cerr << "Session diagnostic log path resolution failed.\n";
		}
	}

	// private Character Select 룸은 큐에 넣은 LEAVE를 계속 소유한다.
	// 룸 worker가 이를 소비하고 빈 큐를 봉인한 뒤 arena를 회수한다.
	{
		scoped_lock lock{m_ClosedSessionMutex};

		m_ClosedSessionIds.push_back(sessionId);
	}
}

// 모든 세션에 종료를 요청하고 잠금 밖에서 합류한 뒤 binding을 정리한다.
// 호출 · CServerApp::Shutdown(ServerApp.cpp)
void CSession_Manager::Stop_ActiveSessions()
{
	// 세션들의 강한 참조를 먼저 모으고 맵 잠금 밖에서 모두 close 요청 → Stop 순으로 처리한다.
	// 각 종료 콜백이 세션 맵을 다시 조회할 수 있으므로 join 중 맵 잠금을 잡지 않는다.
	vector<shared_ptr<CClientSession>> sessions;
	{
		scoped_lock lock{m_SessionsMutex};

		for (auto& [sessionId, session] : m_Sessions)
		{
			(void)sessionId;
			sessions.push_back(session);
		}
	}

	// 판단 1. 먼저 살아 있는 모든 세션에 종료를 통보한다. 각 세션의 worker를 기다리는 작업은 목록 수집 잠금을 놓은 뒤 별도 순회에서 수행한다.
	for (const auto& session : sessions)
	{
		if (nullptr != session)
		{
			session->Request_Close(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_SHUTDOWN,
				0,
				"Server process shutdown");
		}
	}

	for (const auto& session : sessions)
	{
		if (nullptr != session)
		{
			session->Stop();
		}
	}

	{
		scoped_lock lock{m_SessionsMutex};

		m_Sessions.clear();
		m_GameplayBindingBySessionId.clear();
	}
	{
		scoped_lock lock{m_ClosedSessionMutex};

		m_ClosedSessionIds.clear();
	}
}

// 수락을 중지한 뒤 worker가 소켓 등록을 끝낼 때까지 기다린다.
// 호출 · CServerApp::Shutdown(ServerApp.cpp)
void CSession_Manager::Stop_AcceptWorker()
{
	m_TcpListener.Close();

	if (m_AcceptThread.joinable())
	{
		m_AcceptThread.join();
	}
}

// 세션 맵 잠금 안에서 shared_ptr만 확보하고 잠금 밖에서 종료를 요청한다.
// 수신·송신 종료와 콜백은 세션 책임이며 여기서는 worker를 기다리거나 맵에서 제거하지 않는다.
// 서버 제어·수신 경로가 sessionId의 연결을 닫도록 요청한다. 세션 객체를 확보한 뒤 소켓 종료 처리를 넘긴다.
void CSession_Manager::Request_SessionClose(
	const SESSION_ID sessionId,
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
	const int nativeErrorCode,
	const string_view context)
{
	shared_ptr<CClientSession> session;
	{
		scoped_lock lock{m_SessionsMutex};
		session = Find_SessionLocked(sessionId);
	}

	if (nullptr != session)
	{
		session->Request_Close(reason, nativeErrorCode, context);
	}
}

// 룸 worker가 종료 ID 큐를 가져와 맵의 세션 소유권을 지역 shared_ptr로 옮긴다.
// 세션 맵 잠금을 해제한 뒤 Stop으로 worker를 합류시켜 종료 콜백의 자기 join과 잠금 교착을 피한다.
// 호출 · CServerApp::Update_FixedTick(ServerApp.cpp)
void CSession_Manager::Update_ClosedSessions()
{
	deque<SESSION_ID> closedIds;
	{
		scoped_lock lock{m_ClosedSessionMutex};
		closedIds.swap(m_ClosedSessionIds);
	}

	for (const SESSION_ID sessionId : closedIds)
	{
		shared_ptr<CClientSession> session;
		{
			scoped_lock lock{m_SessionsMutex};
			const auto iter = m_Sessions.find(sessionId);

			if (iter == m_Sessions.end())
			{
				continue;
			}

			session = std::move(iter->second);
			m_Sessions.erase(iter);
		}

		// 판단 1. 종료 ID를 세션 표에서 제거하고 지역 shared_ptr로 수명을 넘겨받은 뒤 Stop을 호출한다. 종료 콜백이 사용하는 세션 표 잠금을 쥔 채 작업자 종료를 기다리지 않는다.
		if (nullptr != session)
		{
			session->Stop();
		}
	}
}

// 일반 수신 명령을 현재 바인딩의 룸 큐에 넣고 구체적 거부 결과를 돌려준다.
// 세션 맵 조회와 Enqueue를 같은 잠금 범위에 두어 월드 전환·종료와 명령 순서를 일치시킨다.
// 호출 · CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
LostArk::Server::ROOM_COMMAND_ENQUEUE_RESULT CSession_Manager::Enqueue_AssignedCommand(
	const SESSION_ID sessionId, ROOM_COMMAND command, string& outContext)
{
	outContext.clear();

	if (command.iSessionId != sessionId)
	{
		outContext = "enqueueResult=REJECTED_INVALID_COMMAND identityMismatch=true";
		return ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_INVALID_COMMAND;
	}

	// 조회와 Enqueue를 Transfer_SessionWorld에 대해 하나의 잠금 구간에 둔다.
	// 두 경로 모두 m_SessionsMutex → CGameRoom::m_CommandMutex 순서로 잠근다.
	scoped_lock lock{m_SessionsMutex};
	const auto iter = m_GameplayBindingBySessionId.find(sessionId);

	if (iter == m_GameplayBindingBySessionId.end() || nullptr == iter->second.pSimulation)
	{
		outContext = "enqueueResult=REJECTED_BINDING_MISSING";
		return ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_BINDING_MISSING;
	}

	const ROOM_COMMAND_ENQUEUE_RESULT result = iter->second.pSimulation->Enqueue_Detailed(std::move(command));
	outContext = iter->second.pSimulation->Describe_EnqueueResult(result);

	return result;
}

// 잘못된 payload와 남는 바이트를 같은 종료 분류와 진단 문구로 기록한다.
void CSession_Manager::Close_MalformedPayload(const SESSION_ID id, const string_view packetName)
{
	using LostArk::Shared::SESSION_DIAGNOSTIC_REASON;
	const string context = "Malformed payload or trailing bytes for " + string{packetName};

	Request_SessionClose(id, SESSION_DIAGNOSTIC_REASON::SERVER_CLIENT_MESSAGE_DECODE_FAILED, WSAEINVAL, context);
}

// 종료 진단처럼 잠금 밖의 송신이 필요한 호출자가 세션을 고정한다.
shared_ptr<LostArk::Server::CClientSession> CSession_Manager::Find_Session(const SESSION_ID id)
{
	scoped_lock lock{m_SessionsMutex};

	return Find_SessionLocked(id);
}

// 호출 · CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp), CGameData_Manager::Validate_DataRevisionTransactionMembership(GameData_Manager.cpp)
size_t CSession_Manager::Count_BoundSessionsLocked() const
{
	size_t count = 0u;

	for (const auto& [id, binding] : m_GameplayBindingBySessionId)
	{
		if (m_Sessions.contains(id) && binding.pSimulation)
		{
			++count;
		}
	}

	return count;
}

// 호출 · CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp), CGameData_Manager::Validate_DataRevisionTransactionMembership(GameData_Manager.cpp)
bool CSession_Manager::Matches_BoundSessionLocked(
	const SESSION_ID id,
	const shared_ptr<CClientSession>& session,
	const LostArk::Shared::WORLD_ID world,
	const shared_ptr<CGameRoom>& simulation) const
{
	const auto current = m_Sessions.find(id);
	const auto binding = m_GameplayBindingBySessionId.find(id);

	return current != m_Sessions.end() && current->second == session && binding != m_GameplayBindingBySessionId.end() &&
		   binding->second.eWorldId == world && binding->second.pSimulation == simulation;
}

// 호출 · CGameData_Manager::Update_GameData(GameData_Manager.cpp), CGameData_Manager::Send_NumericBalanceResult(GameData_Manager_Balance.cpp)
shared_ptr<LostArk::Server::CClientSession> CSession_Manager::Find_SessionLocked(const SESSION_ID id) const
{
	const auto found = m_Sessions.find(id);

	return found != m_Sessions.end() ? found->second : nullptr;
}

// accept worker가 수락한 소켓을 CClientSession에 넘기고 프로세스 세션 맵에 보관한다.
// 맵 등록 후 Start해야 수신 콜백이 세션을 찾을 수 있다. 시작 실패도 같은 종료 통지·회수 경로에 넣는다.
// ServerApp.cpp의 Run이 수락 worker에 전달하는 함수다. 수락한 소켓마다 세션을 만들고 프레임·종료 콜백을 그 세션에 넘긴다.
void CSession_Manager::Accept_Loop(const atomic_bool& isRunning, ISessionEvents& events)
{
	while (isRunning.load())
	{
		const SOCKET clientSocket = m_TcpListener.Accept();

		if (INVALID_SOCKET == clientSocket)
		{
			if (isRunning.load())
			{
				std::cerr << "Accept failed. Error=" << m_TcpListener.Get_LastErrorCode() << '\n';
			}

			break;
		}

		const SESSION_ID sessionId = m_iNextSessionId.fetch_add(1);

		if (sessionId == INVALID_SESSION_ID)
		{
			::closesocket(clientSocket);
			continue;
		}

		// 세션마다 두 통지를 복사한다. 앱은 Shutdown에서 세션 worker를 합류한 뒤 소멸한다.
		auto session = std::make_shared<CClientSession>(sessionId, clientSocket, events, m_pIocpService);
		{
			scoped_lock lock{m_SessionsMutex};

			m_Sessions.emplace(sessionId, session);
		}

		// 판단 1. 세션을 표에 올린 뒤 수신을 시작하므로 시작 실패한 세션도 등록 상태일 수 있다. 종료를 요청하고 종료 ID를 남겨 다른 연결과 같은 회수 절차를 거친다.
		if (!session->Start())
		{
			session->Request_Close();
			events.On_Closed(sessionId);
			continue;
		}

		std::cout << "Client connected. SessionId=" << sessionId << '\n';
	}
}

NS_END
