#pragma once

#include "Client_Defines.h"
#include "UIWindowDrag.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CUILayoutRuntime;
class IPlayerCommandSink;

// 서버가 돌려준 대화와 입력 중인 UTF-16 초안을 보관하고 제품 스프라이트·텍스트로 표시한다.
class CChatWindowView final
{
public:
	/* Cancel transient gestures without closing or moving the window. */
public:
	CChatWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CChatWindowView();

	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Cancel_ChatInteraction
	// m_Drag가 가진 상태를 Reset으로 초기화한다.
	void Cancel_Interaction();
	/* Real CUI_Sprite GameObjects on LEVEL::STATIC's own "Layer_UI" (Data/UI/Chat/
	   ChatWindow_Layout.json); the log lines, channel label, typed text and IME composition
	   preview draw in the LOA-font text pass. Nothing here uses ImGui. */

public:
	/* True while the input line is focused for typing (not whether it is drawn -- the input
	bar itself always draws unless the whole window has faded from inactivity). */
	// 대표 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Is_ChatOpen
	// 현재 m_bInputOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bInputOpen;
	}

	// Enter edge에서 즉시 텍스트 입력을 점유한다. 다음 게임 입력 판정도 같은 포커스를 본다.
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_ChatWindowInput
	void Open_Input();

	/* Drops focus from the input line without submitting whatever was being typed. */
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update
	void Close_Input();
	// 다른 창이 포커스를 얻으면 문자 수신만 반납한다. 다시 열 때 작성 중이던 내용을 보여 준다.
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Close_Input
	void Suspend_Input();

	/* Appends one received line to the scrollback, stamped with the local clock the way the
	retail log stamps arrival. The room broadcasts a line back to its sender as well, so this
	is also how your own message reaches the log -- there is no separate local echo. */
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_Chat 내부 람다
	void Append_ReceivedLine(const string& strNickname, const string& strText);

	// 월드 컨트롤러보다 먼저 화면 점유만 등록한다. 실제 클릭은 상위 모달의 판정 뒤에 한 번 소비한다.
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_ChatWindowInput
	void Claim_GameplayPointer() const;
	// 레벨의 네트워크 수신·모달 판정 뒤에 초안, 전송, 드래그와 표시할 슬롯을 확정한다.
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_Chat 내부 람다
	void Update(const shared_ptr<IPlayerCommandSink>& pCommandSink);
	/* Log lines, the "일반" channel label, the typed text, the IME composition preview and the
	caret. Split out because CGameInstance::Draw_Text submits its SpriteBatch immediately, so it
	belongs in the post-EndFrame text pass rather than alongside the sprite state above. */
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Render_ChatText
	void RenderText();
	/* Forces every owned sprite invisible (a Level transition: the loading screen owns the
	screen and this window is only driven in the levels that have a chat). */
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update
	void Hide_AllSlots();

private:
	// ChatWindowView.cpp의 CChatWindowView::RenderText에서 지역 선언에 쓰는 형식이다.
	struct CHAT_LOG_LINE
	{
		string strTimestamp;
		/* Server-replicated nickname of whoever said it; drawn as "<name> : <text>". */
		string strSpeaker;
		string strText;
	};

private:
	static constexpr size_t MAX_LOG_LINES = 20;
	static constexpr size_t INPUT_BUFFER_SIZE = 256;
	static constexpr std::chrono::seconds HIDE_AFTER{30};

private:
	/* Mouse wheel over the log panel and the two scroll buttons move the scrollback the way
	chattingControl's own chatLogTopScroll / chatLogBottomScroll do: one line per notch, newest
	line pinned to the bottom at offset 0. */
	// 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update
	void Update_LogScroll();
	/* The title buttons the widget really owns: the lock stops the drag, the minimise button
	collapses everything above the input row (retail's minimumMode). The option button opens the
	chat filter window (chatlogfilteroption.gfx), which this project has no window for, so it
	stays hidden rather than drawn dead. */
	// 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update
	void Update_TitleButtons(bool_t acceptsPointer);
	/* True while this frame's sprites are shown -- RenderText only draws over a visible panel. */
	// 대표 호출 위치 · ChatWindowView.cpp의 CChatWindowView::Update
	bool_t Is_Visible() const;

private:
	unique_ptr<CUILayoutRuntime> m_pView;
	vector<string> m_SlotIds;
	/* The log panel is the drag handle (the retail chat window moves by its frame). */
	CUIWindowDrag m_Drag;

	bool_t m_bInputOpen = false;
	bool_t m_bPanelVisible = true; // 생성 직후 보이는 슬롯을 최초 Hide_AllSlots에서 한 번 숨긴다.
	/* Eats the character the opening Enter keystroke sends into the fresh capture. */
	bool_t m_bSwallowOpenEnter = false;
	char_t m_InputBuffer[INPUT_BUFFER_SIZE] = {};
	/* UTF-16 edit buffer the WM_CHAR stream (CUIInputRouter) appends to; re-encoded into
	m_InputBuffer, which stays the UTF-8 contract Request_SendChat and the log lines use. */
	wstring_t m_InputDraftW;
	vector<CHAT_LOG_LINE> m_LogLines;
	/* Lines scrolled back from the newest one (0 = bottom). */
	size_t m_iLogScrollBack = 0u;
	bool_t m_bLocked = false;
	bool_t m_bMinimised = false;
	std::chrono::steady_clock::time_point m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;

};

NS_END
