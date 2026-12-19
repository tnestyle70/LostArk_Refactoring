#include "framework.h"
// Win32 RPC에서 쓰는 byte는 공용 헤더의 using namespace std보다 먼저 선언한다.
#include <objbase.h>
#include "Client.h"
#include "Client_Defines.h"
#include "ClientFrameLoop.h"
#include "ClientDiagnostics.h"
#include "ClientWindowDisplay.h"
#include "ImGuiLayer.h"
#include "UIInputRouter.h"
#include "UserSettingsDocument.h"
#include <cstdlib>
#ifdef _DEBUG
#include <crtdbg.h>
#endif

// 엔진과 제품 UI는 주 창을 빌린다. 생성과 파괴는 이 진입점에서 담당한다.
HINSTANCE g_hInst{};
HWND g_hWnd{};

static LRESULT CALLBACK WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
static INT_PTR CALLBACK About(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam);

int Client::Run_Client(HINSTANCE instance, int show, CLIENT_FRAME_HOST_FACTORY createHost, const wchar_t* title)
{
	PrepareCrashReport();
#ifdef _DEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF);
	char allocationText[32]{};
	size_t length{};
	if (getenv_s(&length, allocationText, sizeof(allocationText), "LOSTARK_BREAK_ALLOC") == 0 && length > 1)
	{
		const long allocation = std::strtol(allocationText, nullptr, 10);

		if (allocation > 0)
		{
			_CrtSetBreakAlloc(allocation);
		}
	}
#endif

	// Windows는 등록된 클래스 이름으로 WndProc을 찾는다. CreateWindowW 안에서도 메시지가 들어온다.
	wchar_t className[100]{};
	wchar_t productTitle[100]{};

	if (!LoadStringW(instance, IDC_CLIENT, className, _countof(className)) ||
		!LoadStringW(instance, IDS_APP_TITLE, productTitle, _countof(productTitle)))
	{
		return EXIT_FAILURE;
	}

	WNDCLASSEXW windowClass{};
	windowClass.cbSize = sizeof(windowClass);
	windowClass.style = CS_HREDRAW | CS_VREDRAW;
	windowClass.lpfnWndProc = WndProc;
	windowClass.hInstance = instance;
	windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_CLIENT));
	windowClass.hIconSm = LoadIconW(instance, MAKEINTRESOURCEW(IDI_SMALL));
	windowClass.hCursor = LoadCursorW(instance, MAKEINTRESOURCEW(IDC_CURSOR_DEFAULT));
	windowClass.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
	windowClass.lpszClassName = className;

	if (!RegisterClassExW(&windowClass))
	{
		return EXIT_FAILURE;
	}

	g_hInst = instance;

	// 설정 파일이 없거나 읽기에 실패하면 설정 관리자가 보유한 기본 창 모드와 해상도를 사용한다.
	auto& settings = CUserSettings::Get();

	string status;

	if (!settings.Load_Persisted(status))
	{
		OutputDebugStringA(("[Settings] " + status + "\n").c_str());
	}

	RECT initialRect{0, 0, g_iWinSizeX, g_iWinSizeY};
	int exitCode = EXIT_FAILURE;

	if (AdjustWindowRect(&initialRect, WS_OVERLAPPEDWINDOW, FALSE))
	{
		g_hWnd = CreateWindowW(
			className,
			title ? title : productTitle,
			WS_OVERLAPPEDWINDOW,
			CW_USEDEFAULT,
			0,
			initialRect.right - initialRect.left,
			initialRect.bottom - initialRect.top,
			nullptr,
			nullptr,
			instance,
			nullptr);
	}

	if (g_hWnd)
	{
		// 판단 1. 숨긴 창에 저장된 모드와 물리 픽셀 크기를 먼저 적용한다. MainApp은 표시된 창을 실측해 장치를 만든다.
		if (CClientWindowDisplay::Configure_InitialWindow(g_hWnd, settings.Get_DisplaySettings(), status))
		{
			ShowWindow(g_hWnd, show);
			UpdateWindow(g_hWnd);
			exitCode = Run_Frames(createHost, LoadAcceleratorsW(instance, MAKEINTRESOURCEW(IDC_CLIENT)));
		}

		if (IsWindow(g_hWnd))
		{
			DestroyWindow(g_hWnd);
		}

		g_hWnd = nullptr;
	}

	UnregisterClassW(className, instance);
	g_hInst = nullptr;

	return exitCode;
}

static LRESULT CALLBACK WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_SIZE:
		// 창 생성 도중에는 장치가 아직 없다. 여기서는 OS가 보낸 client 영역의 물리 픽셀 수만 저장한다.
		Client::CClientWindowDisplay::Queue_Size(LOWORD(lParam), HIWORD(lParam), wParam == SIZE_MINIMIZED);
		break;
	case WM_DPICHANGED:
		Client::CClientWindowDisplay::On_DpiChanged(HIWORD(wParam), *reinterpret_cast<const RECT*>(lParam));
		return 0;
	case WM_GETMINMAXINFO:
	{
		// 드래그 한도는 게임 화면 크기다. Windows에는 현재 DPI의 테두리와 제목 표시줄까지 더해 돌려준다.
		const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE));
		const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
		const UINT dpi = GetDpiForWindow(window);
		RECT minimum{0, 0, 640, 480};
		RECT maximum{0, 0, 16384, 16384};
		auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);

		// 판단 1. 사용자가 조절하는 값은 바깥 창 크기다. 최소 클라이언트 영역을 현재 DPI의 창 크기로 변환한 결과로 드래그 하한을 정한다.
		if (AdjustWindowRectExForDpi(&minimum, style, FALSE, exStyle, dpi))
		{
			limits->ptMinTrackSize = {minimum.right - minimum.left, minimum.bottom - minimum.top};
		}

		if (AdjustWindowRectExForDpi(&maximum, style, FALSE, exStyle, dpi))
		{
			limits->ptMaxTrackSize = {maximum.right - maximum.left, maximum.bottom - maximum.top};
		}

		return 0;
	}
	}

	if (Engine::CImGuiLayer::HandleWindowMessage(window, message, wParam, lParam))
	{
		return 1;
	}

	switch (message)
	{
	case WM_CHAR:
		Client::CUIInputRouter::Get().On_Char(static_cast<wchar_t>(wParam));
		return 0;
	case WM_MOUSEWHEEL:
		Client::CUIInputRouter::Get().On_MouseWheel(GET_WHEEL_DELTA_WPARAM(wParam));
		return 0;
	case WM_COMMAND:
		switch (LOWORD(wParam))
		{
		case IDM_ABOUT:
			DialogBoxW(g_hInst, MAKEINTRESOURCEW(IDD_ABOUTBOX), window, About);
			return 0;
		case IDM_EXIT:
			DestroyWindow(window);
			return 0;
		}
		break;
	case WM_PAINT:
	{
		// Win32의 갱신 영역을 확인한다. D3D 장면은 프레임마다 MainApp::Render가 그린다.
		PAINTSTRUCT paint{};

		BeginPaint(window, &paint);
		EndPaint(window, &paint);
		return 0;
	}
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}

	return DefWindowProcW(window, message, wParam, lParam);
}

static INT_PTR CALLBACK About(HWND dialog, UINT message, WPARAM wParam, LPARAM)
{
	if (message == WM_INITDIALOG)
	{
		return TRUE;
	}

	// 판단 1. 입력 message == WM_COMMAND && (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)에 대응하는
	// 반환값은 TRUE이다. 이 조건을 통과하지 않은 입력에는 FALSE를 사용한다.
	if (message == WM_COMMAND && (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL))
	{
		EndDialog(dialog, LOWORD(wParam));
		return TRUE;
	}

	return FALSE;
}
