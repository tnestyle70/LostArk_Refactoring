#pragma once

#include "Shared_Macros.h"

//winsock 객체가 하는 역할이 정확하게 뭘까?
//초기화해서 객체 생성하고, winsock이 제공하는 packet server client 통신 기능을 사용할 수 있게 한다.
//정확히 어떤 기능이지? serverapp에서 initialize를 통해서 객체를 생성하고,
//해당 객체를 serverapp에서 사용을 한다.
// 이 객체는 소켓이나 연결을 만들지 않는다. WSAStartup 성공 1회에 대응하는 WSACleanup 1회를 소유한다.
// ServerApp은 listener를 열기 전에 Initialize를 호출하고 모든 session을 정리한 뒤 Shutdown한다.

NS_BEGIN(LostArk::Server)

class CWinSockContext final
{
public:
	//반환값을 무시하면 컴파일러가 경고하도록 요청한다.
	//해당 검사는 보안과 파싱 흐름에서 중요하므로 실수로 결과를 버리지 말라는 의미이다.
	// 이 컨텍스트가 WinSock 초기화를 끝냈는지 조회한다. 성공한 초기화만 종료 때 회수한다.

public:
	// 초기화된 컨텍스트의 WinSock 정리 책임을 복사 대입으로 교체하지 못하게 한다.
	CWinSockContext& operator=(const CWinSockContext&) = delete;
	// 서버 시작 전의 WinSock 상태를 만든다. 실제 WSAStartup 결과는 초기화 뒤 기록한다.
	CWinSockContext() = default;
	//winsock 초기화 소유권을 복사하지 못하게 하기 위해서이다.
	// 한 번의 WSAStartup에 대한 정리 책임이 복제되지 않도록 복사 생성을 막는다.
	CWinSockContext(const CWinSockContext&) = delete;
	~CWinSockContext();

	bool Is_Initialized() const
	{
		return m_isInitialized;
	}

private:
	// Run/Shutdown 수명 관리 경로가 사용하는 플래그다. session worker가 직접 읽거나 바꾸지 않는다.
	bool m_isInitialized = false;

public:
	// Run이 Winsock 2.2를 요청한다. 재호출은 이미 초기화됐으면 성공하며, 버전 불일치는 즉시 정리하고 false다.
	bool Initialize();
	//bool Initialize_Manual();

	// ServerApp의 종료 또는 이 객체의 소멸자가 호출한다. 자신이 성공시킨 초기화만 해제한다.
	void Shutdown();
};

NS_END
