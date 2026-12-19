#pragma once

#include "Server_Defines.h"

NS_BEGIN(LostArk::Server)

// main이 한 번 검증한 기동 값이다. Run이 리스너와 종료 방식을 설정할 때까지 주소를 소유한다.
// 사용처 · CServerApp::Run(ServerApp.cpp)
struct SERVER_START_OPTIONS
{
	uint32_t automaticShutdownMilliseconds = 0;
	uint16_t serverPort = 7777u;
	string bindAddress = "0.0.0.0";
	bool headless = false;
	// IOCP일 때만 UDP 진단 리스너를 연다. 미지정은 TCP와 같은 번호, 명시한 0은 OS 임시 포트다.
	bool useIocp = false;
	optional<uint16_t> udpPort;
};

optional<SERVER_START_OPTIONS> Parse_ServerOptions(int argumentCount, char** arguments);
NS_END
