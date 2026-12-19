// UI 사각형과 현재 버튼·문자 입력을 묶어 창별 소비와 게임 입력 차단을 중재한다.
#include "UIInputRouter.h"
#include "Client_StdDefines.h"
// 원시 버튼 상태·viewport 조회와 게임 입력 차단을 사용한다.
#include "GameInstance.h"

NS_BEGIN(Client)

// 처음 호출할 때 지역 static을 생성한다. 이후 같은 객체를 차용하며 정상 프로세스 종료 때 자동 소멸한다.
CUIInputRouter& CUIInputRouter::Get()
{
	static CUIInputRouter instance;

	return instance;
}

// ClientUIFrame.cpp의 CClientUIManager::Begin_InputFrame에서 한 번 채집해 모든 창이 같은 버튼·휠 표본을 읽게 한다.
void CUIInputRouter::Begin_Frame(const uint64_t worldGeneration)
{
	// 분리된 도구 창에서도 F1·F7을 쓰므로 주 창 전용 DirectInput과 별개인 단축키만 채집한다.
	constexpr int shortcutKeys[] =
		{VK_ESCAPE, VK_RETURN, VK_F1, VK_F7, 'I', 'P', 'N', 'M', 'O', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9'};

	for (const int key : shortcutKeys)
	{
		m_FrameShortcutKeys[key] = (GetAsyncKeyState(key) & 0x8000) != 0;
	}

	m_bCursorValid = GetCursorPos(&m_FrameCursor) && ScreenToClient(g_hWnd, &m_FrameCursor);
	// 직전 그리기가 생략되거나 실패해도 같은 물리 입력으로 두 번 눌림을 만들지 않는다.
	m_PreviousPointer = m_Pointer;
	m_Pointer = {};

	// 판단 1. 월드 세대가 달라지면 이전 월드에서 시작한 입력 상태를 새 대상의 클릭과 이어 붙일 수 없다. 세대 전환을 프레임 초기에 확인한다.
	if (m_WorldGeneration != worldGeneration)
	{
		// 사라진 창의 표식과 점유는 버린다. 누른 채 월드를 옮긴 버튼은 새 창의 클릭/드래그가 될 수 없다.
		m_PreviousPointer.topWindow = {};
		m_PreviousPointer.claimed = false;
		m_bLeftAwaitRelease = m_PreviousPointer.leftDown;
	}
	else if (!m_PreviousPointer.leftDown)
	{
		m_bLeftAwaitRelease = false;
	}

	m_WorldGeneration = worldGeneration;
	m_bLeftClickConsumed = false;
	m_pPointerScope = nullptr;
	m_pCinematicPointerOwner = nullptr;
	m_Pointer.leftDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(DIM::LB) & 0x80);
	m_Pointer.rightDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(DIM::RB) & 0x80);
	// 120단위의 완성된 눈금만 전달하고 고해상도 휠의 나머지는 다음 프레임에 보탠다.
	m_iWheelNotchesThisFrame = m_iWheelDeltaPending / WHEEL_DELTA;
	m_iWheelDeltaPending -= m_iWheelNotchesThisFrame * WHEEL_DELTA;
}

void CUIInputRouter::Set_CinematicSuppressed(bool_t suppressed)
{
	// 판단 1. 컷신 입력 차단을 전환한다. 해제 순간 눌려 있던 왼쪽 버튼은 놓을 때까지 새 클릭으로 받지 않는다.
	if (!suppressed && m_bCinematicSuppressed)
	{
		m_bLeftAwaitRelease = m_Pointer.leftDown;
	}

	m_bCinematicSuppressed = suppressed;
}

// 각 view의 사각형을 viewport로 확대해 Client 커서와 비교한다.
bool_t CUIInputRouter::Is_Hovered(
	f32_t fX, f32_t fY, f32_t fWidth, f32_t fHeight, f32_t fRefWidth, f32_t fRefHeight) const
{
	// 판단 1. 입력 차단·조회 실패면 false다.
	if (Is_PointerInputSuppressed())
	{
		return false;
	}

	// Windows 화면 좌표를 주 창 Client 좌표로 바꿔 ImGui 없이 제품 UI를 검사한다.
	if (!m_bCursorValid)
	{
		return false;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	if (vViewportSize.x <= 0.f || vViewportSize.y <= 0.f || fRefWidth <= 0.f || fRefHeight <= 0.f)
	{
		return false;
	}

	const f32_t fScaleX = vViewportSize.x / fRefWidth;
	const f32_t fScaleY = vViewportSize.y / fRefHeight;
	const f32_t fLeft = fX * fScaleX;
	const f32_t fTop = fY * fScaleY;
	const f32_t fRight = fLeft + fWidth * fScaleX;
	const f32_t fBottom = fTop + fHeight * fScaleY;

	const f32_t fCursorX = static_cast<f32_t>(m_FrameCursor.x);
	const f32_t fCursorY = static_cast<f32_t>(m_FrameCursor.y);

	return fCursorX >= fLeft && fCursorX < fRight && fCursorY >= fTop && fCursorY < fBottom;
}

// 각 view가 호출한다.
bool_t CUIInputRouter::Is_Clicked(f32_t fX, f32_t fY, f32_t fWidth, f32_t fHeight, f32_t fRefWidth, f32_t fRefHeight)
{
	// 판단 1. 영역·왼쪽 눌림·앞 창·중복 소비를 차례로 검사하고 승인한 클릭만 소비한다.
	if (!Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		return false;
	}

	// 앞 창이 클릭을 가져가더라도 UI 위 커서는 게임 마우스 입력을 막는다.
	Claim_Mouse_This_Frame();

	if (!Is_LeftClickEdge())
	{
		return false;
	}

	// 이전 프레임 최상위 창 안의 클릭은 그 창의 위젯만 받을 수 있다.
	// 컷신 전용 조작은 숨겨진 일반 창 영역에 막히지 않는다.
	const TOP_WINDOW& previous = m_PreviousPointer.topWindow;

	if (!m_bCinematicSuppressed && m_pPointerScope != previous.owner &&
		previous.Contains(static_cast<f32_t>(m_FrameCursor.x), static_cast<f32_t>(m_FrameCursor.y)))
	{
		return false;
	}

	// 같은 눌림을 이미 가져간 위젯이 있으면 두 번째 동작을 막는다.
	if (m_bLeftClickConsumed)
	{
		return false;
	}

	m_bLeftClickConsumed = true;

	return true;
}

// 이전 프레임에는 안 눌렸고 지금 눌린 상태만 반환한다. 영역·중복 소비 검사는 Is_Clicked가 맡는다.
bool_t CUIInputRouter::Is_LeftClickEdge() const
{
	return !Is_PointerInputSuppressed() && !m_bLeftAwaitRelease && m_Pointer.leftDown && !m_PreviousPointer.leftDown;
}

// Party 메뉴 등의 바깥 우클릭 검사에 쓰는 오른쪽 눌림이다.
bool_t CUIInputRouter::Is_RightClickEdge() const
{
	return !Is_PointerInputSuppressed() && m_Pointer.rightDown && !m_PreviousPointer.rightDown;
}

// 드래그 호출자가 쓸 문서 좌표로 환산한다. 모든 조회를 통과한 뒤 출력 참조를 바꾼다.
bool_t CUIInputRouter::Get_MousePosition(f32_t fRefWidth, f32_t fRefHeight, f32_t& outX, f32_t& outY) const
{
	if (Is_PointerInputSuppressed())
	{
		return false;
	}

	if (!m_bCursorValid)
	{
		return false;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	// 판단 1. vViewportSize.x는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
	if (vViewportSize.x <= 0.f || vViewportSize.y <= 0.f || fRefWidth <= 0.f || fRefHeight <= 0.f)
	{
		return false;
	}

	outX = static_cast<f32_t>(m_FrameCursor.x) * fRefWidth / vViewportSize.x;
	outY = static_cast<f32_t>(m_FrameCursor.y) * fRefHeight / vViewportSize.y;

	return true;
}

// 드롭 위치·앞 창 중재에 필요한 Client 픽셀을 반환한다.
bool_t CUIInputRouter::Get_ClientCursorPosition(f32_t& outX, f32_t& outY) const
{
	// 판단 1. 실패는 출력값을 보존한다.
	if (Is_PointerInputSuppressed())
	{
		return false;
	}

	if (!m_bCursorValid)
	{
		return false;
	}

	outX = static_cast<f32_t>(m_FrameCursor.x);
	outY = static_cast<f32_t>(m_FrameCursor.y);

	return true;
}

// Is_Clicked 등 제품 UI가 현재 표본에 점유를 남긴다. 도구의 Update_FrameInput과 그리기 종료 시 End_Frame이 이 값을 읽는다.
void CUIInputRouter::Claim_Mouse_This_Frame()
{
	m_Pointer.claimed = true;
}

void CUIInputRouter::Claim_ModalMouse_This_Frame()
{
	m_Pointer.modal = true;
	Claim_Mouse_This_Frame();
}

// 열린 최상위 view가 자신의 주소 표식과 Client 픽셀 영역을 등록한다.
void CUIInputRouter::Set_TopWindowRect(
	const void* pOwner, f32_t fScreenX, f32_t fScreenY, f32_t fScreenWidth, f32_t fScreenHeight)
{
	m_Pointer.topWindow = {pOwner, fScreenX, fScreenY, fScreenWidth, fScreenHeight, true};
	// 이 함수는 글자 clip을 바꾸지 않는다. 창별 글자 가림은 CUITextOcclusion과 호출자가 처리한다.
}

// 글자·입력 소비자가 현재 등록된 앞 창 영역 안인지 확인한다.
bool_t CUIInputRouter::Is_UnderTopWindow(f32_t fScreenX, f32_t fScreenY) const
{
	return m_Pointer.topWindow.Contains(fScreenX, fScreenY);
}
NS_END

bool_t Client::CUIInputRouter::TOP_WINDOW::Contains(f32_t cursorX, f32_t cursorY) const
{
	return registered && cursorX >= x && cursorX < x + width && cursorY >= y && cursorY < y + height;
}

NS_BEGIN(Client)
// WndProc이 전달한 휠 증분을 누적하고 다음 Begin_Frame에서 눈금으로 나눈다.
void CUIInputRouter::On_MouseWheel(const int32_t iWheelDelta)
{
	m_iWheelDeltaPending += iWheelDelta;
}

void CUIInputRouter::Set_PointerScope(const void* pScope)
{
	m_pPointerScope = pScope;
}

// 닉네임·채팅창이 입력을 시작할 때 이전 큐를 버리고 WM_CHAR 수신을 켠다.
void CUIInputRouter::Start_TextInput()
{
	m_bTextInputActive = true;
	m_TypedChars.clear();
}

// 입력창 종료 시 수신을 끄고 남은 문자를 버린다.
void CUIInputRouter::Stop_TextInput()
{
	m_bTextInputActive = false;
	m_TypedChars.clear();
}

// WndProc의 확정 문자를 보관하고 제어 문자 해석은 입력창에 맡긴다.
void CUIInputRouter::On_Char(wchar_t ch)
{
	if (!m_bTextInputActive || m_bCinematicSuppressed)
	{
		return;
	}

	// 판단 1. 프레임이 지연돼도 문자 큐는 256개를 넘기지 않는다.
	if (m_TypedChars.size() < 256)
	{
		m_TypedChars.push_back(ch);
	}
}

// 입력창이 큐의 문자열을 가져간다. move 뒤 큐를 비워 같은 문자를 다시 처리하지 않는다.
wstring_t CUIInputRouter::Take_TypedChars()
{
	wstring_t typed = std::move(m_TypedChars);

	m_TypedChars.clear();

	return typed;
}

// 마지막으로 등록된 UI 점유를 반영하고 텍스트 클립을 정리한다. 입력 교대는 Begin_Frame이 맡는다.
void CUIInputRouter::End_Frame()
{
	if (m_bCinematicSuppressed)
	{
		CGameInstance::Get().SetInputBlocked(true, true);
	}
	else if (m_bLeftAwaitRelease || m_Pointer.claimed)
	{
		CGameInstance::Get().SetInputBlocked(false, true);
	}

	CGameInstance::Get().Clear_TextClipOutRect();
}
NS_END
