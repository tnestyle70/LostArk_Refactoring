#include "Engine_StdDefines.h"
#include <Windows.h>
#include "Engine_Macro.h"
#include "EngineErrorMode.h"

// 대표 호출 위치 · GameInstance.cpp의 Set_NonInteractiveErrorMode
// 프로세스의 오류 표시 방식을 담은 정적 atomic 변수를 반환한다. 초기화와 오류 처리 경로가 하나의 플래그를 공유한다.

NS_BEGIN(Engine)

atomic_bool& ErrorDisplay::NonInteractiveMode() noexcept
{
	static atomic_bool enabled{false};

	return enabled;
}

// 호출 위치 · GameInstance.cpp의 CGameInstance::Initialize_Engine
// 장치 초기화 전 isEnabled를 공개해 이후 오류 처리 스레드가 대화상자를 열어야 하는지 알 수 있게 한다.
void Set_NonInteractiveErrorMode(const bool isEnabled)
{
	ErrorDisplay::NonInteractiveMode().store(isEnabled, std::memory_order_release);
}

// 호출 위치 · GameInstance.cpp의 Show_EngineMessage
// 현재 오류 표시 플래그를 acquire로 읽어 Show_EngineMessage가 디버그 출력과 메시지 창 중 맞는 경로를 고르게 한다.
bool Is_NonInteractiveErrorMode()
{
	return ErrorDisplay::NonInteractiveMode().load(std::memory_order_acquire);
}

// Engine_Macro.h의 MSG_BOX 등 오류 매크로가 pMessage를 전달한다. 비대화식 실행은 디버그 출력으로 보내고 일반 실행은 메시지 창의 결과를 반환한다.
NS_BEGIN(ErrorDisplay)
// 부모·자식 worker는 다른 TLS를 쓴다. 배치 생성자는 표시 억제 여부만 자식에 전달한다.
static thread_local CScopedEngineMessages* currentScope = nullptr;
NS_END

CScopedEngineMessages::CScopedEngineMessages(bool enabled) noexcept : m_pPrevious(ErrorDisplay::currentScope)
{
	if (enabled)
	{
		ErrorDisplay::currentScope = this;
	}
}

CScopedEngineMessages::~CScopedEngineMessages()
{
	ErrorDisplay::currentScope = m_pPrevious;
}

bool CScopedEngineMessages::Is_Active() noexcept
{
	return ErrorDisplay::currentScope != nullptr;
}

void CScopedEngineMessages::Show_Last() const
{
	if (m_LastMessage[0] != L'\0')
	{
		Dispatch(m_LastMessage, m_pPrevious);
	}
}

int Show_EngineMessage(const wchar_t* pMessage)
{
	return CScopedEngineMessages::Dispatch(pMessage, ErrorDisplay::currentScope);
}

int CScopedEngineMessages::Dispatch(const wchar_t* pMessage, CScopedEngineMessages* pScope)
{
	const wchar_t* text = pMessage ? pMessage : L"Engine error";

	// 판단 1. 활성 오류 범위가 있으면 우선 그 범위에 메시지를 전달한다. 비대화식 실행에서는 제품 메시지 상자가 자동 검증을 멈추지 않게 한다.
	if (pScope)
	{
		wcsncpy_s(pScope->m_LastMessage, text, _TRUNCATE);
		return IDOK;
	}

	if (Is_NonInteractiveErrorMode())
	{
		OutputDebugStringW(text);
		OutputDebugStringW(L"\n");
		return IDOK;
	}

	return MessageBoxW(nullptr, text, L"System Message", MB_OK);
}
NS_END
