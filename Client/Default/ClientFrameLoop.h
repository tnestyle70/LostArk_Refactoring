#pragma once

#include "ClientEntry.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)
// 창이 가진 단축키 테이블을 빌린다. 프레임 호스트와 앱은 창 정리 전 이 호출 안에서 해제된다.
int Run_Frames(CLIENT_FRAME_HOST_FACTORY createHost, HACCEL accelerators);
NS_END
