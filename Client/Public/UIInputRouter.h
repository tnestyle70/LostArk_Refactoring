#pragma once

// Client의 창 handle과 Engine의 bool_t·좌표·문자열 타입을 사용한다.
#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// UI 클릭을 창 하나에 전달하고 게임 입력을 막는다. UI 객체의 생성·삭제는 담당하지 않는다.
class CUIInputRouter final
{
private:
	// 외부의 기본 생성을 제한한다. Get의 지역 static은 정상 종료 때 자동 소멸하며 CBase 참조 계수를 쓰지 않는다.
	CUIInputRouter() = default;

public:
	// 포인터 소유권과 이번 프레임의 입력 소비 기록은 모든 UI가 같은 라우터에서 조회한다.
	CUIInputRouter(const CUIInputRouter&) = delete;
	CUIInputRouter& operator=(const CUIInputRouter&) = delete;

public:
	// 객체 없이 호출하는 static 함수다. 내부 static 객체 하나를 참조로 돌려준다.
	static CUIInputRouter& Get();

public:
	// ClientUIFrame.cpp의 CClientUIManager::Begin_InputFrame이 수신 월드 세대를 넘긴다. 세대가 바뀌면 이전 창의 점유를 버리고, 누른 채 넘어온 왼쪽 버튼은 해제까지 기다린다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Begin_InputFrame
	void Begin_Frame(uint64_t worldGeneration);
	// 제품·도구 단축키는 같은 프레임의 물리 키를 읽고, 창별 점유·해제 판정은 호출자가 유지한다.
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update
	bool_t Is_ShortcutKeyDown(unsigned int key) const
	{
		return key < 256u && m_FrameShortcutKeys[key];
	}

	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	void Set_CinematicSuppressed(bool_t suppressed);
	// 대표 호출 위치 · UI_Sprite.cpp의 CUI_Sprite::Render
	bool_t Is_CinematicSuppressed() const
	{
		return m_bCinematicSuppressed;
	}

	// 문서 기준 사각형에 현재 커서가 들어왔는지 검사한다.
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update
	bool_t Is_Hovered(f32_t fX, f32_t fY, f32_t fWidth, f32_t fHeight, f32_t fRefWidth, f32_t fRefHeight) const;

	// 앞 창과 중복 소비를 검사해 왼쪽 눌림 한 번을 위젯 하나에 전달한다.
	// 대표 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update (fWidth에 viewport.x 전달)
	bool_t Is_Clicked(f32_t fX, f32_t fY, f32_t fWidth, f32_t fHeight, f32_t fRefWidth, f32_t fRefHeight);

	// 현재·이전 프레임 버튼 상태로 새 눌림을 읽는다. 영역이나 중복 소비는 검사하지 않는다.
	// 대표 호출 위치 · UIInputRouter.cpp의 CUIInputRouter::Is_Clicked
	bool_t Is_LeftClickEdge() const;

	// 메뉴 바깥 우클릭 검사 등에 쓰는 오른쪽 버튼의 새 눌림이다.
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Items
	bool_t Is_RightClickEdge() const;

	// 드래그가 유지·종료를 판별할 때 쓰는 버튼 상태다. 컷신·해제 대기 중에는 false다.
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Drag
	bool_t Is_LeftDown() const
	{
		return !Is_PointerInputSuppressed() && !m_bLeftAwaitRelease && m_Pointer.leftDown;
	}

	// 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Items (반환값을 bMouseReleased에 저장)
	bool_t Is_LeftReleaseEdge() const
	{
		return !Is_PointerInputSuppressed() && !m_bLeftAwaitRelease && !m_Pointer.leftDown &&
			   m_PreviousPointer.leftDown;
	}

	// 문서 기준 좌표와 Client 픽셀 좌표를 각각 제공한다. 조회 실패는 출력값을 보존한다.
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Drag
	bool_t Get_MousePosition(f32_t fRefWidth, f32_t fRefHeight, f32_t& outX, f32_t& outY) const;

	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Items
	bool_t Get_ClientCursorPosition(f32_t& outX, f32_t& outY) const;

	// 이번 프레임의 완성된 120단위 휠 눈금이다. 나머지 증분은 다음 프레임에 남긴다.
	// 대표 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update (반환값을 iNotches에 저장)
	int32_t Get_MouseWheelNotches() const
	{
		return Is_PointerInputSuppressed() ? 0 : m_iWheelNotchesThisFrame;
	}
	// Client.cpp의 WndProc이 WM_MOUSEWHEEL 값을 전달한다.
	// 호출 위치 · Client.cpp의 WndProc
	void On_MouseWheel(int32_t iWheelDelta);

	// 위젯이 포인터를 점유했음을 기록한다. CDevTool_Manager::Update_FrameInput과 End_Frame이 이를 엔진 입력 차단에 반영한다.
	// 대표 호출 위치 · UIWindowDrag.cpp의 CUIWindowDrag::Update
	void Claim_Mouse_This_Frame();
	// 레이드·파티 모달이 닫힌 프레임까지 뒤쪽 창의 드래그·휠 입력도 가린다.
	// 대표 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update
	void Claim_ModalMouse_This_Frame();
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update
	bool_t Is_ModalMouseClaimedThisFrame() const
	{
		return m_Pointer.modal;
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	bool_t Is_MouseClaimedThisFrame() const
	{
		return m_bCinematicSuppressed || m_bLeftAwaitRelease || m_Pointer.claimed;
	}

	// Begin_Frame에서 옮긴 직전 프레임의 점유다. Update_FrameInput과 월드 저작 도구가 현재 점유와 함께 검사한다.
	// 대표 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput
	bool_t Was_MouseClaimedLastFrame() const
	{
		return m_PreviousPointer.claimed;
	}

	// 앞 창의 Client 픽셀 영역을 기록한다. 다음 Begin_Frame이 중재용으로 복사한 뒤 비운다.
	// 대표 호출 위치 · RaidEntryPreviewView.cpp의 CRaidEntryPreviewView::Update (fScreenWidth에 viewport.x 전달)
	void Set_TopWindowRect(const void* pOwner, f32_t fScreenX, f32_t fScreenY, f32_t fScreenWidth, f32_t fScreenHeight);
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::RenderText (fScreenX에 vNormalPos.x 전달)
	bool_t Is_UnderTopWindow(f32_t fScreenX, f32_t fScreenY) const;

	// 입력을 검사하는 창의 주소 표식이다. 가리키는 객체를 보유하거나 역참조하지 않는다.
	// 대표 호출 위치 · CUIPointerScope::CUIPointerScope
	void Set_PointerScope(const void* pScope);
	// 호출 위치 · CUIPointerScope::CUIPointerScope
	const void* Get_PointerScope() const
	{
		return m_pPointerScope;
	}

	// 닉네임·채팅창이 문자 수신을 켜고 끈다. WndProc에서 받은 문자는 Take_TypedChars로 가져간다.
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Open_Input
	void Start_TextInput();
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Suspend_Input
	void Stop_TextInput();
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	bool_t Is_TextInputActive() const
	{
		return m_bTextInputActive;
	}

	// 활성 입력창의 확정 UTF-16 코드 단위를 최대 256개 보관한다. 제어 문자는 소비자가 해석한다.
	// 호출 위치 · Client.cpp의 WndProc
	void On_Char(wchar_t ch);

	// 입력창에 문자열을 이동하고 큐를 비워 같은 입력을 다시 전달하지 않는다.
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update (반환값을 typed에 저장)
	wstring_t Take_TypedChars();

	// Render의 성공·실패 경계에서 엔진 차단과 텍스트 클립을 정리한다.
	// 호출 위치 · MainApp.cpp의 CMainApp::Render_End
	void End_Frame();

private:
	// scope만 컷신 입력 소유자를 임시로 바꾸고 복원할 수 있다.
	friend class CUIPointerScope;
	// 대표 호출 위치 · UIInputRouter.cpp의 CUIInputRouter::Is_Hovered
	bool_t Is_PointerInputSuppressed() const
	{
		return m_bCinematicSuppressed && (!m_pCinematicPointerOwner || m_pPointerScope != m_pCinematicPointerOwner);
	}

private:
	// Set_TopWindowRect가 등록한 창 표식과 클라이언트 픽셀 영역이다. Is_Clicked는 직전 프레임의 이 영역으로 뒤 창의 클릭을 거른다.
	// UIInputRouter.cpp의 CUIInputRouter::Is_Clicked에서 지역 선언에 쓰는 형식이다.
	struct TOP_WINDOW
	{
		// 대표 호출 위치 · UIInputRouter.cpp의 CUIInputRouter::Is_Clicked
		bool_t Contains(f32_t cursorX, f32_t cursorY) const;
		const void* owner = nullptr; // 비교용 표식이며 창을 소유하거나 역참조하지 않는다.
		f32_t x{}, y{}, width{}, height{};
		bool_t registered = false;
	};
	// Begin_Frame이 현재 표본을 이전 표본으로 옮긴 뒤 새로 채운다. 버튼 두 표본은 눌림 경계에, 창 사각형과 점유는 겹친 UI의 입력 중재에 쓴다.
	struct POINTER_FRAME
	{
		TOP_WINDOW topWindow;
		bool_t leftDown = false;
		bool_t rightDown = false;
		bool_t claimed = false;
		bool_t modal = false;
	};
	// 직전 전경 창의 주소 표식은 등록한 월드 안에서만 유효하다.
	uint64_t m_WorldGeneration = 0u;
	POINTER_FRAME m_PreviousPointer;
	POINTER_FRAME m_Pointer;
	bool_t m_bCinematicSuppressed = false;
	bool_t m_bLeftAwaitRelease = false;
	// 입력 검사 중인 창과 컷신 허용 창의 주소 표식이다. 소유·역참조하지 않는다.
	const void* m_pPointerScope = nullptr;
	const void* m_pCinematicPointerOwner = nullptr;
	// Is_Clicked가 한 번 승인한 왼쪽 눌림을 같은 프레임의 다른 위젯이 재사용하지 못하게 한다.
	bool_t m_bLeftClickConsumed = false;
	bool_t m_bTextInputActive = false;
	::POINT m_FrameCursor{};
	bool_t m_bCursorValid = false;
	bool_t m_FrameShortcutKeys[256]{};
	int32_t m_iWheelDeltaPending = 0;
	int32_t m_iWheelNotchesThisFrame = 0;
	// WndProc과 입력창이 같은 메인 스레드 흐름에서 전달하는 확정 문자 큐다.
	wstring_t m_TypedChars;

};

// 입력 검사 블록 동안 창 표식을 바꾸고 소멸할 때 이전 표식으로 복원한다.
class CUIPointerScope final
{
private:
	const void* m_pPrevious = nullptr;
	const void* m_pPreviousCinematicOwner = nullptr;

public:
	CUIPointerScope& operator=(const CUIPointerScope&) = delete;
	CUIPointerScope(const CUIPointerScope&) = delete;

public:
	explicit CUIPointerScope(const void* pOwner, bool_t allowCinematicInput = false)
		: m_pPrevious(CUIInputRouter::Get().Get_PointerScope()),
		  m_pPreviousCinematicOwner(CUIInputRouter::Get().m_pCinematicPointerOwner)
	{
		// 컷신 전용 조작만 입력을 허용하며 일반 창과 게임 입력 차단은 유지한다.
		CUIInputRouter::Get().m_pCinematicPointerOwner = allowCinematicInput ? pOwner : nullptr;
		CUIInputRouter::Get().Set_PointerScope(pOwner);
	}
	// 블록을 나가면 이전 창을 복원한다. 저장한 주소의 객체를 삭제하지 않는다.
	~CUIPointerScope()
	{
		CUIInputRouter::Get().Set_PointerScope(m_pPrevious);
		CUIInputRouter::Get().m_pCinematicPointerOwner = m_pPreviousCinematicOwner;
	}
};

NS_END
