#include "ServerApp.h"
#include "ServerStartOptions.h"

#ifdef _DEBUG
#include <crtdbg.h>
#endif

// 기동 인자 오류는 2, 수신 준비 실패는 Run의 종료 코드로 전달한다.
// Server.exe의 C 런타임 진입점이다. argumentCount와 arguments를 Parse_ServerOptions로 검증한 뒤 이 스택에 만든 CServerApp의 종료 코드를 반환한다.
int main(const int argumentCount, char** arguments)
{
#ifdef _DEBUG
	// Debug assertion을 대화상자 대신 stderr로 보내 자동 실행에서도 진단을 수집할 수 있게 한다.
	_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
	_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
	const auto options = LostArk::Server::Parse_ServerOptions(argumentCount, arguments);

	if (!options)
	{
		return 2;
	}

	LostArk::Server::CServerApp serverApp;

	return serverApp.Run(*options);
}
