// 수신·송신 worker가 호출하며 소켓 소유권과 종료는 CClientSession에 남긴다.
#include "ClientSessionSocket.h"
#include "Server_Defines.h"

NS_BEGIN(LostArk::Server::SessionSocket)

// 송신 한 프레임의 steady_clock 경과를 계측 단위인 마이크로초로 변환한다.
// 호출 · CClientSession::Send_All(ClientSession.cpp), CClientSession::Sender_Loop(ClientSession.cpp)
uint64_t To_Microseconds(const std::chrono::steady_clock::duration duration)
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(duration).count());
}

// 진단 파일과 종료 기록을 서로 대조할 수 있도록 Unix 기준 ms를 만든다.
// 주요 호출 · CClientSession::Record_InboundPacket(ClientSession.cpp), CClientSession::Record_SendProgressDiagnostic(ClientSession.cpp)
uint64_t Current_UnixMilliseconds()
{
	return static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
			.count());
}

// nonblocking recv/send가 다시 진행 가능한지 유한 시간만 기다린다. select의 오류/시간초과/준비 결과를 호출자에게 보낸다.
// 호출 · CClientSession::Receive_Frame(ClientSession.cpp), CClientSession::Send_All(ClientSession.cpp)
int Wait_SocketReady(const SOCKET socket, const bool writing, const uint32_t waitMilliseconds)
{
	fd_set ready;

	FD_ZERO(&ready);
	FD_SET(socket, &ready);

	const timeval timeout{
		static_cast<long>(waitMilliseconds / 1000u),
		static_cast<long>((waitMilliseconds % 1000u) * 1000u)};

	// 판단 1. 쓰기 재개를 기다릴 때는 쓰기 집합에, 수신을 기다릴 때는 읽기 집합에 같은 소켓을 넣어 해당 방향의 준비만 확인한다.
	return ::select(0, writing ? nullptr : &ready, writing ? &ready : nullptr, nullptr, &timeout);
}

NS_END
