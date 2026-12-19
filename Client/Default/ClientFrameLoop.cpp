#include "framework.h"
#include "Client_StdDefines.h"
#include <objbase.h>
#include "ClientFrameLoop.h"
#include "ClientFrameLimiter.h"
#include "ClientWindowDisplay.h"
#include "GameInstance.h"
#include "MainApp.h"
#include "Profiler.h"
#include <cstdlib>

NS_BEGIN(Client)
// 앱과 프레임 제한 타이머는 이 구간이 소유한다. 어느 경로로 반환해도 창을 정리하기 전에 소멸한다.
int Run_Frames(CLIENT_FRAME_HOST_FACTORY createHost, HACCEL accelerators)
{
	auto app = Client::CMainApp::Create(createHost);

	// 판단 1. app의 멤버 Update에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!app)
	{
		return EXIT_FAILURE;
	}

	auto& game = Engine::CGameInstance::Get();

	constexpr wchar_t timerTag[] = L"Timer_60";

	if (FAILED(game.Add_Timer(timerTag)))
	{
		return EXIT_FAILURE;
	}

	Client::CClientFrameLimiter frameLimiter;
	MSG message{};
	string displayStatus;

	for (;;)
	{
		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			if (message.message == WM_QUIT)
			{
				return static_cast<int>(message.wParam);
			}

			if (!TranslateAcceleratorW(message.hwnd, accelerators, &message))
			{
				TranslateMessage(&message);
				DispatchMessageW(&message);
			}
		}

		// 판단 2. 드래그 중 반복된 WM_SIZE는 마지막 크기만 남긴다. 그 크기로 GPU 대상을 맞춘 다음 프레임을 시작한다.
		if (!Client::CClientWindowDisplay::Process_PendingResize(displayStatus))
		{
			return EXIT_FAILURE;
		}

		if (Client::CClientWindowDisplay::Is_Minimized())
		{
			MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
		}

		game.Update_TimeDelta(timerTag);
		Engine::CProfiler* profiler = game.Get_Profiler();

		if (profiler)
		{
			profiler->Begin_Frame();
		}

		{
			// Engine::CProfilerScope scope(profiler, "Client.Update");
			app->Update(game.Get_TimeDelta(timerTag));
		}
		HRESULT renderResult;
		{
			// Engine::CProfilerScope scope(profiler, "Client.Render");
			renderResult = app->Render();
		}

		if (profiler)
		{
			profiler->End_Frame();
		}

		if (FAILED(renderResult))
		{
			return EXIT_FAILURE;
		}

		frameLimiter.Wait_ForNextFrame();
	}
}
NS_END
