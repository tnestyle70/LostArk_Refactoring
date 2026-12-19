#include "framework.h"
#include "ClientEntry.h"

// 편집기도 같은 로비·장치와 서버 승인 경로를 거친다. 이 프로세스에서만 저작 창과 세션을 만든다.
int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int show)
{
	return Client::Run_Client(instance, show, Client::Create_EditorFrameHost, L"LostArk Editor");
}
