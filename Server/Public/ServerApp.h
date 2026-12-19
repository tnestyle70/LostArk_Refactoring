#pragma once

#include "Server_Defines.h"
#include "GameData_Manager.h"
#include "Room_Manager.h"
#include "Session_Manager.h"
#include "WinSockContext.h"

NS_BEGIN(LostArk::Server)

struct SERVER_START_OPTIONS;
class CIocpService;
class CUdpListener;

// 프로세스의 시작·30Hz room worker·종료 순서를 소유한다. 세션 callback은 방 또는 제어 큐에만 넣는다.
class CServerApp final : public ISessionEvents
{
private:
	friend class CServerGameplayContractRunner;
public:
	CServerApp();
	// Run 도중 초기화가 실패해도 준비된 소켓과 worker는 Shutdown에서 회수한다.
	~CServerApp();
	// 실행을 시작한 앱에서 접속 수락, 방 스레드, 세션과 소켓 종료를 순서대로 회수한다.
	CServerApp(const CServerApp&) = delete;
	CServerApp& operator=(const CServerApp&) = delete;

private:
	friend int Run_ServerBingoContractTests();

public:
	// main이 검증한 기동 옵션을 이 호출 동안 차용한다. 준비 실패는 1, 정상 종료는 0이다.
	int Run(const SERVER_START_OPTIONS& options);

private:
	// 방 갱신과 전환 뒤 세션을 회수한다. 종료 직전 마지막 tick도 같은 순서로 실행한다.
	void Update_FixedTick(float fixedDeltaSeconds, const SERVER_ROOM_SCHEDULER_METRICS& schedulerMetrics);
	//GameRoom을 일정한 간격으로 tick한다. 초기 30Hz
	// RoomThread가 세대 교체·방 tick·종료 세션 회수를 순서대로 수행한다. gameplay 상태의 쓰기 주체다.
	void Room_Loop();
	//session receive thread가 완성된 frame을 전달하는 callback이다
	// packet을 typed 명령으로 읽고 승인된 방에 enqueue한다. callback 안에서 player 상태를 직접 변경하지 않는다.
	// 세션 워커와 보류된 입장의 재처리는 동일한 패킷 라우터를 사용한다.
	void On_Frame(SESSION_ID sessionId, const LostArk::Shared::PACKET_FRAME& frame) override;
	void On_Closed(SESSION_ID sessionId) override;

	void On_SessionFrame(SESSION_ID sessionId, const LostArk::Shared::PACKET_FRAME& frame);
	//session receive thread가 연결 종료를 발견했을 때 호출한다.
	// 송신 실패 경로도 이 callback을 부를 수 있다. LEAVE와 종료 회수를 예약하며 자기 worker를 여기서 join하지 않는다.
	void On_SessionClosed(SESSION_ID sessionId);

private:
	CWinSockContext m_WinSockContext;
	shared_ptr<CIocpService> m_pIocp;
	shared_ptr<CUdpListener> m_pUdp;
	CSession_Manager m_SessionManager;
	CGameData_Manager m_GameData;
	CRoom_Manager m_Rooms{m_SessionManager, m_GameData};
	atomic_bool m_isRunning{false};
	thread m_RoomThread;

private:
	//서버 전체 종료 순서 한 곳으로 모아서 정리
	// listener 차단 → accept/room join → 준비·저장 worker 회수 → 세션 Stop → 방 제거 → Winsock 해제 순서를 소유한다.
	void Shutdown();
};

NS_END
