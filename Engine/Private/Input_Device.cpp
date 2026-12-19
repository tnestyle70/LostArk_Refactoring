// foreground 장치 읽기와 키 edge/focus 복구를 구현한다. 공개 조회와 같은 snapshot/release 상태를 갱신한다.
#include "Input_Device.h"

// foreground Update가 빌린 장치에서 snapshot을 읽는다. 장치 소실/미획득이면 획득을 한 번만 재시도한다.
// background 창에서 무한 Acquire 루프를 돌지 않으며 최종 실패는 호출자가 입력을 비우게 한다.
// 호출 위치 · Input_Device.cpp의 CInput_Device::Update
static bool Read_ForegroundDeviceState(IDirectInputDevice8* device, const DWORD size, void* state)
{
	HRESULT result = device->GetDeviceState(size, state);

	// 판단 1. foreground Update가 빌린 장치에서 snapshot을 읽는다. 장치 소실/미획득이면 획득을 한 번만 재시도한다. background 창에서 무한 Acquire 루프를 돌지 않으며 최종 실패는 호출자가 입력을 비우게 한다.
	if (DIERR_INPUTLOST == result || DIERR_NOTACQUIRED == result)
	{
		result = device->Acquire();

		if (SUCCEEDED(result))
		{
			result = device->GetDeviceState(size, state);
		}
	}

	return SUCCEEDED(result);
}

NS_BEGIN(Engine)

// Create에서 DirectInput 장치를 연결하기 전에 256개 키의 현재 프레임 입력 상태를 0으로 초기화한다.
// 호출 위치 · Input_Device.cpp의 CInput_Device::Create에서 CInput_Device 인스턴스를 생성한다.
CInput_Device::CInput_Device(void)
{
	ZeroMemory(m_byKeyState, sizeof(m_byKeyState));
}

// 입력 객체 소멸 시 키보드·마우스와 DirectInput 인터페이스에 대해 이 객체가 보유한 COM 참조가 해제된다.
// 호출 위치 · Input_Device.cpp의 CInput_Device::Create에서 만든 CInput_Device의 소유 수명이 끝날 때 C++ 해제 경로가 소멸자를 호출한다.
CInput_Device::~CInput_Device(void)
{
}

// 키보드/마우스를 foreground, nonexclusive 방식으로 준비한다. HWND는 차용하며 창 수명은 Client가 관리한다.
// 초기 Acquire의 반환값은 검사하지 않고, 매 Update의 읽기/제한 재획득으로 준비 상태를 판단한다.
// 호출 위치 · Input_Device.cpp의 CInput_Device::Create.
HRESULT CInput_Device::Initialize(HINSTANCE hInst, HWND hWnd)
{
	m_hInputWindow = hWnd;

	// 판단 1. DInput 컴객체를 생성하는 함수
	// 보충: 장치 생성에 사용할 DirectInput 인터페이스를 ComPtr로 소유한다. 실패는 초기화 실패로 전달한다.
	if (FAILED(DirectInput8Create(hInst, DIRECTINPUT_VERSION, IID_IDirectInput8, (void**)&m_pInputSDK, NULL)))
	{
		return E_FAIL;
	}

	// 판단 2. 키보드 객체 생성
	// 보충: 이후 매 Update에서 상태를 읽을 키보드 장치를 준비한다. 값은 아래 SetDataFormat이 정한 byte 배열로 받는다.
	if (FAILED(m_pInputSDK->CreateDevice(GUID_SysKeyboard, &m_pKeyBoard, nullptr)))
	{
		return E_FAIL;
	}

	// 판단 3. 생성된 키보드 객체의 대한 정보를 컴 객체에게 전달하는 함수
	// 보충: c_dfDIKeyboard는 이후 GetDeviceState가 채울 데이터의 형식이다. 현재 키 입력 자체를 전달하는 호출은 아니다.
	if (FAILED(m_pKeyBoard->SetDataFormat(&c_dfDIKeyboard)))
	{
		return E_FAIL;
	}

	// 판단 4. 장치에 대한 독점권을 설정해주는 함수, (클라이언트가 떠있는 상태에서 키 입력을 받을지 말지를 결정하는 함수)
	// 보충: 여기서는 foreground + nonexclusive를 선택한다. focus와 읽기 실패에 따른 입력 차단/재획득은 Update가 이어서 처리한다.
	if (FAILED(m_pKeyBoard->SetCooperativeLevel(hWnd, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE)))
	{
		return E_FAIL;
	}

	// 장치에 대한 access 버전을 받아오는 함수
	// 보충: Acquire는 버전을 조회하는 API가 아니라 입력 장치를 획득하는 요청이다. 여기서는 반환값을 검사하지 않고 Update에서 읽기 결과를 확인한다.
	m_pKeyBoard->Acquire();

	// 마우스 객체 생성
	// 보충: 버튼과 상대 이동/휠 상태를 읽을 마우스 장치를 준비한다.
	if (FAILED(m_pInputSDK->CreateDevice(GUID_SysMouse, &m_pMouse, nullptr)))
	{
		return E_FAIL;
	}

	// 생성된 마우스 객체의 대한 정보를 컴 객체에게 전달하는 함수
	// 보충: c_dfDIMouse는 GetDeviceState 출력의 메모리 형식이며 위치나 버튼 값을 여기서 읽지는 않는다.
	if (FAILED(m_pMouse->SetDataFormat(&c_dfDIMouse)))
	{
		return E_FAIL;
	}

	// 판단 5. 장치에 대한 독점권을 설정해주는 함수, 클라이언트가 떠있는 상태에서 키 입력을 받을지 말지를 결정하는 함수
	// 보충: 마우스에도 foreground + nonexclusive를 지정한다. 백그라운드 복귀 후 눌림과 이동의 처리는 Update의 복구 규칙을 따른다.
	if (FAILED(m_pMouse->SetCooperativeLevel(hWnd, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE)))
	{
		return E_FAIL;
	}

	// 장치에 대한 access 버전을 받아오는 함수
	// 보충: Acquire는 버전을 조회하는 API가 아니라 입력 장치를 획득하는 요청이다. 여기서는 반환값을 검사하지 않고 Update에서 읽기 결과를 확인한다.
	m_pMouse->Acquire();

	return S_OK;
}

int8_t CInput_Device::Get_DIKeyState(uint8_t byKeyID)
{
	// 판단 1. UI 차단과 창 focus/장치 준비를 적용한 키 상태다.
	if (IsKeyboardInputBlocked())
	{
		return 0;
	}

	return m_byKeyState[byKeyID];
}

bool_t CInput_Device::Get_DIKeyPressed(uint8_t byKeyID)
{
	// 판단 1. 직전 Update에는 안 눌리고 이번에는 눌린 경우다.
	if (IsKeyboardInputBlocked())
	{
		return false;
	}

	return 0 != (m_byKeyState[byKeyID] & 0x80) && 0 == (m_byPreviousKeyState[byKeyID] & 0x80);
}

int8_t CInput_Device::Get_DIKeyStateRaw(uint8_t byKeyID) const
{
	// 판단 1. 포커스와 키보드 표본이 모두 유효한 경우만 현재 키를 읽는다. 창이 비활성화된 동안 마지막으로 눌렸던 키 상태가 계속 전달되지 않게 한다.
	if (!Has_InputFocus() || !m_bKeyboardStateReady)
	{
		return 0;
	}

	return m_byKeyState[byKeyID];
}

bool_t CInput_Device::Get_DIKeyPressedRaw(uint8_t byKeyID) const
{
	// 판단 1. UI capture만 우회하는 edge 조회다. focus 복귀 때 계속 누른 키는 Update가 해제 전까지 숨긴다.
	if (!Has_InputFocus() || !m_bKeyboardStateReady)
	{
		return false;
	}

	return 0 != (m_byKeyState[byKeyID] & 0x80) && 0 == (m_byPreviousKeyState[byKeyID] & 0x80);
}

int8_t CInput_Device::Get_DIMouseState(DIM eMouse)
{
	const uint32_t index = ETOUI(eMouse);

	// 판단 1. 차단 중 시작한 물리 누름은 UI가 닫혀도 release gate에 남는다. 뗀 뒤 새로 눌러야 gameplay가 소비한다.
	if (index >= ETOUI(DIM::END))
	{
		return 0;
	}

	if (!m_MouseReleaseGates[index].Observe(
			0 != (Get_DIMouseStateRaw(eMouse) & 0x80),
			m_bMouseBlocked || m_MouseButtonBlocked[index]))
	{
		return 0;
	}

	return m_tMouseState.rgbButtons[index];
}

int8_t CInput_Device::Get_DIMouseStateRaw(DIM eMouse) const
{
	const uint32_t index = ETOUI(eMouse);

	// 판단 1. 준비된 foreground 창에서 Win32의 현재 버튼 상태를 읽는다. focus 복구 중 계속 누른 버튼은 여기서도 숨긴다.
	if (!Has_InputFocus() || !m_bMouseStateReady || index >= ETOUI(DIM::END) || m_MouseFocusReleaseRequired[index])
	{
		return 0;
	}

	return m_FrameMouseDown[index] ? static_cast<int8_t>(0x80) : 0;
}

int32_t CInput_Device::Get_DIMouseMove(DIMM eMouseState)
{
	// 판단 1. UI가 마우스 입력을 차단한 프레임에는 축 이동을 0으로 돌려준다. 같은 드래그나 휠이 카메라·게임 조작에도 적용되지 않게 한다.
	if (IsMouseInputBlocked())
	{
		return 0;
	}

	switch (eMouseState)
	{
	case DIMM::X:
		return m_tMouseState.lX;
	case DIMM::Y:
		return m_tMouseState.lY;
	case DIMM::WHEEL:
		return m_tMouseState.lZ;
	default:
		return 0;
	}
}

void CInput_Device::SetInputBlocked(bool_t bKeyboardBlocked, bool_t bMouseBlocked)
{
	m_bKeyboardBlocked = bKeyboardBlocked;
	m_bMouseBlocked = bMouseBlocked;

	// 판단 1. MainApp이 UI capture를 전달한다. mouse 차단 시 현재 누름을 gate에도 기록하여 UI 닫힘 뒤 누름이 새 명령이 되지 않게 한다.
	for (uint32_t index = 0u; index < ETOUI(DIM::END); ++index)
	{
		(void)m_MouseReleaseGates[index].Observe(
			0 != (Get_DIMouseStateRaw(static_cast<DIM>(index)) & 0x80),
			bMouseBlocked);
	}
}

void CInput_Device::SetMouseButtonBlocked(DIM eMouse, bool_t blocked)
{
	const uint32_t index = ETOUI(eMouse);

	// 판단 1. 제품 UI/저작 도구가 소비한 특정 버튼만 차단한다. 전체 mouse 차단과 함께 최종 조회에 적용한다.
	if (index < ETOUI(DIM::END))
	{
		m_MouseButtonBlocked[index] = blocked;
		(void)m_MouseReleaseGates[index].Observe(0 != (Get_DIMouseStateRaw(eMouse) & 0x80), blocked);
	}
}

// GameInstance의 프레임 입력 갱신이다. 이전 키 snapshot과 현재 snapshot을 비교할 정보를 함께 유지한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Begin_InputFrame
void CInput_Device::Update(void)
{
	const bool_t focused = Has_InputFocus();

	// 판단 1. focus를 잃으면 한 번 Unacquire하고 snapshot을 비운다. 복귀 후 계속 눌린 입력은 아래 release 조건을 거친다.
	if (!focused)
	{
		if (m_bWindowFocused)
		{
			m_pKeyBoard->Unacquire();
			m_pMouse->Unacquire();
		}

		m_bWindowFocused = false;
		m_bKeyboardStateReady = false;
		m_bMouseStateReady = false;
		ZeroMemory(m_byKeyState, sizeof(m_byKeyState));
		ZeroMemory(m_byPreviousKeyState, sizeof(m_byPreviousKeyState));
		m_tMouseState = {};
		return;
	}

	m_bWindowFocused = true;

	// 판단 2. keyboardState는 지역 후보라 읽기 실패가 이전 키 bytes를 남기지 않는다.
	CopyMemory(m_byPreviousKeyState, m_byKeyState, sizeof(m_byKeyState));
	int8_t keyboardState[256]{};
	const bool_t keyboardReady = Read_ForegroundDeviceState(m_pKeyBoard.Get(), sizeof(keyboardState), keyboardState);

	for (uint32_t key = 0u; key < 256u; ++key)
	{
		const bool_t down = keyboardReady && 0 != (keyboardState[key] & 0x80);

		// 판단 2-1. 이전 읽기가 준비되지 않았거나 기존 release 대기라면 계속 누르는 동안 숨긴다. 뗀 snapshot에서 대기를 끝낸다.
		m_KeyFocusReleaseRequired[key] = down && (!m_bKeyboardStateReady || m_KeyFocusReleaseRequired[key]);
		m_byKeyState[key] = m_KeyFocusReleaseRequired[key] ? 0 : keyboardState[key];
	}

	if (!keyboardReady)
	{
		ZeroMemory(m_byKeyState, sizeof(m_byKeyState));
		ZeroMemory(m_byPreviousKeyState, sizeof(m_byPreviousKeyState));
	}

	m_bKeyboardStateReady = keyboardReady;

	// 마우스는 상대 이동을 DirectInput으로 읽고 버튼의 focus 복구 상태는 Win32 현재 눌림으로 판단한다.
	DIMOUSESTATE mouseState{};
	const bool_t mouseReady = Read_ForegroundDeviceState(m_pMouse.Get(), sizeof(mouseState), &mouseState);

	// DIM 순서와 Win32 버튼을 맞춘다. DirectInput 읽기 준비와 실제 버튼 눌림을 함께 확인한다.
	constexpr int mouseKeys[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
	static_assert(sizeof(mouseKeys) / sizeof(mouseKeys[0]) == ETOUI(DIM::END));

	for (uint32_t index = 0u; index < ETOUI(DIM::END); ++index)
	{
		const bool_t down = mouseReady && 0 != (GetAsyncKeyState(mouseKeys[index]) & 0x8000);

		m_FrameMouseDown[index] = down;
		m_MouseFocusReleaseRequired[index] = down && (!m_bMouseStateReady || m_MouseFocusReleaseRequired[index]);
	}

	// 판단 3. focus/장치 복구 첫 읽기의 누적 이동은 버린다. 읽기 실패 시에는 버튼과 이동을 모두 비운다.
	if (mouseReady && !m_bMouseStateReady)
	{
		mouseState.lX = mouseState.lY = mouseState.lZ = 0;
	}

	m_tMouseState = mouseReady ? mouseState : DIMOUSESTATE{};
	m_bMouseStateReady = mouseReady;
}

// 준비 실패를 nullptr로 전달한다. 후보가 가진 부분 초기화 COM 장치도 지역 unique_ptr와 함께 해제된다.
// 대표 호출 위치 · GameInstance.cpp의 CGameInstance::Initialize_Engine
unique_ptr<CInput_Device> CInput_Device::Create(HINSTANCE hInst, HWND hWnd)
{
	auto pInstance = unique_ptr<CInput_Device>(new CInput_Device());

	// 판단 1. 준비 실패를 nullptr로 전달한다. 후보가 가진 부분 초기화 COM 장치도 지역 unique_ptr와 함께 해제된다.
	if (FAILED(pInstance->Initialize(hInst, hWnd)))
	{
		MSG_BOX("Failed to Created : CInput_Device");
		return nullptr;
	}

	return pInstance;
}

NS_END
