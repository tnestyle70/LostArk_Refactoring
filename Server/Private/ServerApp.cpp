#include "ServerApp.h"
#include "Server_Defines.h"
#include "ServerStartOptions.h"
#include "IocpService.h"
#include "UdpListener.h"
#include <cstdio>
#include <io.h>

NS_BEGIN(LostArk::Server)

// Main.cpp의 main이 소유한다. 데이터 관리자가 입장을 재처리할 때 같은 서버의 On_SessionFrame으로 되돌아오도록 연결한다.
CServerApp::CServerApp() : m_GameData(m_SessionManager, *this)
{
}

// Run의 조기 실패 경로도 같은 정리 순서를 거치도록 소멸 시 Shutdown을 다시 호출한다.
// main이 스택의 서버를 파괴할 때 호출한다. Run의 초기화 중간에서 돌아온 경우에도 Shutdown이 worker와 리스너를 회수한다.
CServerApp::~CServerApp()
{
	Shutdown();
}

// 지연 입장은 원래 수신 경로로 즉시 되돌린다. 콜백은 생성 중 실행되지 않으며 worker 합류 뒤 폐기된다.
void CServerApp::On_Frame(SESSION_ID sessionId, const LostArk::Shared::PACKET_FRAME& frame)
{
	On_SessionFrame(sessionId, frame);
}

void CServerApp::On_Closed(SESSION_ID sessionId)
{
	On_SessionClosed(sessionId);
}

// Main이 서버 수명을 시작하는 동기 진입점이다. catalog·룸을 먼저 준비하고 listener를 연 뒤
// 룸/accept worker를 시작한다. 자동 종료 시간은 밀리초이며 0이면 콘솔 또는 headless 대기를 사용한다.
// 초기화 실패는 1, 정상 대기 종료와 Shutdown 완료는 0을 반환한다. 조기 실패 정리는 소멸자가 맡는다.
// 호출 · main(Main.cpp)
int CServerApp::Run(const SERVER_START_OPTIONS& options)
{
	// 판단 1. 방과 게임 데이터가 준비되지 않았으면 네트워크를 열어도 유효한 입장이 불가능하다. 수신 대기를 시작하기 전에 서버 초기화를 종료한다.
	if (!m_GameData.Initialize_Gameplay(m_Rooms))
	{
		return 1;
	}

	if (!m_WinSockContext.Initialize())
	{
		std::cerr << "Failed to initialize WinSock 2.2\n";
		return 1;
	}

	// 판단 2. IOCP를 선택했을 때만 완료 포트 서비스를 준비한다. 작업자를 시작할 수 없는데 연결만 수락하면 송수신 완료를 받을 수 없어 서버 시작을 중단한다.
	if (options.useIocp)
	{
		m_pIocp = std::make_shared<CIocpService>();

		if (!m_pIocp->Start())
		{
			std::cerr << "Could not start completion port workers.\n";
			return 1;
		}

		m_pUdp = std::make_shared<CUdpListener>();

		if (!m_pUdp->Open(m_pIocp, options.bindAddress, options.udpPort.value_or(options.serverPort)))
		{
			std::cerr << "UDP listener failed, error=" << m_pUdp->Get_LastErrorCode() << '\n';
			return 1;
		}
	}

	if (!m_SessionManager.Open_Listener(options.bindAddress, options.serverPort, m_pIocp))
	{
		return 1;
	}

	// 이 시점부터 worker가 프로세스 상태를 사용한다. 콘솔·headless·시간 제한은
	// 대기 방식만 결정하며 같은 Shutdown 경로로 자원을 정리한다.
	m_isRunning.store(true);
	m_RoomThread = thread(&CServerApp::Room_Loop, this);
	m_SessionManager.Start_AcceptWorker(m_isRunning, *this);

	if (m_pIocp)
	{
		std::cout << "transport=iocp tcp_port=" << options.serverPort << " udp_port=" << m_pUdp->Get_BoundPort()
				  << " workers=" << m_pIocp->Get_WorkerCount() << std::endl;
	}

	const bool useHeadlessMode = options.headless || 0 == ::_isatty(::_fileno(stdin));
	std::cout << "Listening on " << options.bindAddress << ':' << options.serverPort
			  << " with shared BERN, VALTAN_ARENA, TRAINING_GROUND, "
			  << "KOUKUSAYDON_ARENA, MAHARAKA, COLOSSEUM and "
			  << "session-private CHARACTER_SELECT_ARENA simulations.";

	if (0u == options.automaticShutdownMilliseconds && useHeadlessMode)
	{
		std::cout << " Headless mode; terminate the process to stop.\n";

		while (m_isRunning.load())
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(250));
		}
	}
	else if (0u == options.automaticShutdownMilliseconds)
	{
		std::cout << " Press Enter to stop.\n";
		std::cin.get();
	}
	else
	{
		std::cout << " Smoke timeout=" << options.automaticShutdownMilliseconds << "ms.\n";
		std::this_thread::sleep_for(std::chrono::milliseconds(options.automaticShutdownMilliseconds));
	}

	Shutdown();

	return 0;
}

// 마지막 종료 tick까지 제어 세대 교체 → 룸 갱신·전환 → 닫힌 세션 회수 순서를 지킨다.
// 호출 · CServerApp::Room_Loop
void CServerApp::Update_FixedTick(const float fixedDeltaSeconds, const SERVER_ROOM_SCHEDULER_METRICS& schedulerMetrics)
{
	m_GameData.Update_GameData(m_Rooms);
	m_Rooms.Update_Rooms(fixedDeltaSeconds, schedulerMetrics);
	m_SessionManager.Update_ClosedSessions();
}

// 룸 worker만 30 Hz 고정 delta로 게임플레이와 제어 트랜잭션을 진행한다.
// 한 주기보다 더 늦으면 기준 시각을 현재로 옮겨 무한 추격을 피하고, 종료 시 남은 정리 명령을 한 번 더 처리한다.
// CServerApp::Run이 m_RoomThread의 진입점으로 전달하고 Shutdown에서 합류한다. 룸 틱과 종료 직전의 마지막 명령 소비가 이 스레드에서 실행된다.
void CServerApp::Room_Loop()
{
	CRoomTickSchedule schedule;

	while (m_isRunning.load())
	{
		schedule.Begin_Tick();
		Update_FixedTick(CRoomTickSchedule::FIXED_DELTA_SECONDS, schedule.Get_Metrics());
		schedule.Wait_ForNextTick();
	}

	// 종료 직전에 큐에 들어간 LEAVE와 제어 결과도 기존 마지막 tick에서 소비한다.
	Update_FixedTick(CRoomTickSchedule::FIXED_DELTA_SECONDS, schedule.Get_Metrics());
}

// 새 연결을 막고 accept·룸 worker를 합류한 뒤 준비/저장 worker와 세션을 정리한다.
// 콜로세움 준비에는 협력 취소를 전달하고 저장 worker는 완료를 기다려 이미 영속화된 수치를 확정한다.
// 그 뒤 모든 세션 worker를 중지하고 룸 소유 컨테이너·WinSock·프로세스 mutex를 순서대로 해제한다.
// 호출 · CServerApp::Run, CServerApp::~CServerApp
void CServerApp::Shutdown()
{
	// listener를 닫아 accept 대기를 깨우고 룸 worker까지 합류해 주 진행자를 멈춘다.
	m_isRunning.store(false);
	m_SessionManager.Stop_AcceptWorker();

	if (m_RoomThread.joinable())
	{
		m_RoomThread.join();
	}

	m_Rooms.Stop_RoomPreparation();
	m_GameData.Stop_Transactions(m_Rooms);
	m_SessionManager.Stop_ActiveSessions();

	// 판단 1. UDP의 재등록을 먼저 중단한다. 늦게 도착하는 취소 완료까지 회수한 뒤 Winsock을 정리한다.
	if (m_pUdp)
	{
		m_pUdp->Close();
	}

	if (m_pIocp)
	{
		m_pIocp->Stop();

		const auto counts = m_pIocp->Get_Metrics();
		std::cout << "iocp_shutdown posted=" << counts.iPostedOperations << " completed=" << counts.iCompletedOperations
				  << " pending=" << counts.iPendingOperations << std::endl;
	}

	m_pUdp.reset();
	m_pIocp.reset();
	m_GameData.Shutdown_Gameplay(m_Rooms);
	m_WinSockContext.Shutdown();
	m_GameData.Release_ProcessLock();
}

NS_END
