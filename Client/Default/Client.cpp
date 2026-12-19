#include "framework.h"
#include "ClientEntry.h"

// 제품 실행 파일은 공통 창·프레임 루프에 런타임 호스트를 선택한다.
int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int show)
{
	return Client::Run_Client(instance, show, Client::Create_RuntimeFrameHost);
}
