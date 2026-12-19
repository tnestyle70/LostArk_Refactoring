#pragma once

#include "Server_Defines.h"
#include <WinSock2.h>

// session의 논블로킹 소켓을 빌려 준비 상태를 기다리고 진단에 필요한 두 시계의 단위를 맞춘다.
NS_BEGIN(LostArk::Server::SessionSocket)

uint64_t To_Microseconds(const std::chrono::steady_clock::duration duration);
uint64_t Current_UnixMilliseconds();
int Wait_SocketReady(const SOCKET socket, const bool writing, const uint32_t waitMilliseconds);
NS_END
