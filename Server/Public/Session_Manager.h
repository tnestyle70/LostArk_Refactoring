#pragma once

#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerIds.h"
#include "TcpListener.h"
#include "RoomCommand.h"
#include "Network/SessionDiagnostic.h"

NS_BEGIN(LostArk::Server)

class CClientSession;
class CGameRoom;

// 접속 소켓, 활성 세션과 입력을 배정할 방의 binding을 소유한다. 회수 중 Stop은 map 잠금 밖에서 실행한다.
class CSession_Manager final
{
	friend class CRoom_Manager;
	friend class CGameData_Manager;
	friend class CServerGameplayContractRunner;
public:
	CSession_Manager() = default;
	// 접속 수락 스레드가 등록한 세션을 같은 관리자가 종료 큐에서 회수한다.
	CSession_Manager(const CSession_Manager&) = delete;
	CSession_Manager& operator=(const CSession_Manager&) = delete;

private:
	friend int Run_ServerBingoContractTests();

public:
	bool Open_Listener(string_view address, uint16_t port, const shared_ptr<CIocpService>& service = {});
	void Start_AcceptWorker(const atomic_bool& running, ISessionEvents& events);
	void Handle_SessionClosed(SESSION_ID sessionId);
	// 모든 세션에 종료를 요청하고 잠금 밖에서 합류한 뒤 binding을 정리한다.
	void Stop_ActiveSessions();
	// 수락을 중지한 뒤 worker가 소켓 등록을 끝낼 때까지 기다린다.
	void Stop_AcceptWorker();
	//Session map에서 대상을 찾고, request_close만 호출
	// mutex 안에서 강한 참조를 얻고 잠금을 푼 뒤 종료를 요청해 컨테이너 잠금을 socket 처리까지 끌고 가지 않는다.
	// 주요 호출 · CGameData_Manager::Abort_DataRevisionTransaction(GameData_Manager.cpp), CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp)
	void Request_SessionClose(
		SESSION_ID sessionId,
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason =
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_APPLICATION_CLOSE,
		int nativeErrorCode = 0,
		string_view context = {});
	//종료 callback이 남긴 sessionid를 안전하게 정리
	// RoomThread가 소유 map에서 제거하고 Stop으로 worker를 회수한다. 종료 queue mutex는 회수 대기 중 잡지 않는다.
	// 방 틱을 마친 CServerApp가 호출한다.
	// 종료 통지에서 받은 ID를 세션 등록소에서 분리한 뒤 잠금 밖에서 Stop을 호출해 작업자를 회수한다.
	void Update_ClosedSessions();
	// 수신 명령을 현재 binding의 방에 넣는다. lookup과 enqueue를 같은 잠금으로 묶어 월드 전환과 순서를 맞춘다.
	ROOM_COMMAND_ENQUEUE_RESULT Enqueue_AssignedCommand(SESSION_ID sessionId, ROOM_COMMAND command, string& outContext);
	void Close_MalformedPayload(SESSION_ID id, string_view packetName);

private:
	shared_ptr<CClientSession> Find_Session(SESSION_ID id);
	// 호출자가 세션 잠금을 보유한다. 승인 준비 전·디스크 승격 후에 같은 기준으로 현재 binding을 대조한다.
	size_t Count_BoundSessionsLocked() const;
	bool Matches_BoundSessionLocked(
		SESSION_ID id,
		const shared_ptr<CClientSession>& session,
		LostArk::Shared::WORLD_ID world,
		const shared_ptr<CGameRoom>& simulation) const;
	// 일반 응답은 세션만 고정한다. 강한 참조를 복사한 뒤 잠금 밖에서 송신할 수 있다.
	// Request_SessionClose와 friend인 CGameData_Manager가 세션 잠금을 잡은 상태에서
	// ID를 강한 참조로 바꾼다.
	// 별도 잠금 없이 호출할 수 있는 외부 조회 함수로 노출하지 않는다.
	shared_ptr<CClientSession> Find_SessionLocked(SESSION_ID id) const;
	//접속을 계속 받아 새로운 session을 생성
	// AcceptThread가 실행한다. 연결 소켓의 소유권을 새 ClientSession에 넘기고 수신·송신 worker를 시작한다.
	void Accept_Loop(const atomic_bool& isRunning, ISessionEvents& events);
	// 로그에 쓰기 전 진단 JSON의 구조와 필수 필드를 검증한다. 게임 상태를 변경하지 않는다.
	static bool Validate_ServerSessionDiagnosticJson(string_view json, string& status);

private:
	// 한 연결의 명령 전달 대상이다. world ID만으로 개인 선택창 방을 구분할 수 없어 owner session도 보관한다.
	// 검사 사용처 · CServerGameplayContractRunner::Run_CharacterAdmission(ServerGameplayContractTests_CharacterAdmission.cpp), CServerGameplayContractRunner::Run_ColosseumMatchContracts(ServerGameplayContractTests_ColosseumMatch.cpp)
	struct SESSION_GAMEPLAY_BINDING
	{
		LostArk::Shared::WORLD_ID eWorldId = LostArk::Shared::WORLD_ID::END;
		SESSION_ID iPrivateArenaOwnerSessionId = INVALID_SESSION_ID;
		shared_ptr<CGameRoom> pSimulation;
	};

	CTcpListener m_TcpListener;
	shared_ptr<CIocpService> m_pIocpService;
	atomic<SESSION_ID> m_iNextSessionId{1};
	//thread
	// Run이 시작하고 Shutdown이 합류한다. 세션별 송수신 worker는 각 CClientSession이 소유한다.
	thread m_AcceptThread;
	//session owner map - sessionid의 유일한 장기 강한 owner
	//gameroom은 같은 session을 weak_ptr로만 참조
	// 이 맵은 연결의 기본 소유자다. 세대 승인 대기 중 DATA_REVISION_PARTICIPANT도 pSession을 강하게 보유하며,
	// 회수·종료 처리의 지역 shared_ptr는 맵에서 제거한 뒤에도 Stop이 끝날 때까지 세션을 유지할 수 있다.
	mutex m_SessionsMutex;
	unordered_map<SESSION_ID, shared_ptr<CClientSession>> m_Sessions;
	// 세션, binding, 공유 방, 개인 방, 경기 방은 m_SessionsMutex를 함께 사용한다.
	// 방 명령 큐까지 잠글 때는 항상 sessions → room 순서를 유지한다.
	unordered_map<SESSION_ID, SESSION_GAMEPLAY_BINDING> m_GameplayBindingBySessionId;
	//종료 대기 Queue
	mutex m_ClosedSessionMutex;
	deque<SESSION_ID> m_ClosedSessionIds;
	mutex m_SessionDiagnosticLogMutex;

};

NS_END
