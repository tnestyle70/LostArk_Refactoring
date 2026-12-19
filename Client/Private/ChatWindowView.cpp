#include "ChatWindowView.h"
#include "Client_StdDefines.h"
#include <DirectXColors.h>
#include "GameInstance.h"
#include "ImGuiLayer.h"
#include "Network/PacketType.h"
#include "PlayerCommandSink.h"
#include "RuntimeAssetRoot.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <imm.h>

#pragma comment(lib, "imm32.lib")

/* Queries the real OS IME conversion mode for the game window instead of tracking a local
toggle, so the icon always matches whatever the user actually has active (including
switching mid-sentence). IME_CMODE_NATIVE means Hangul composition is active; its absence
means direct alphanumeric input. */
// 호출 위치 · CChatWindowView::Update
// g_hWnd가 null인 경우 false를 반환한다.
static bool_t Is_KoreanInputActive()
{
	if (nullptr == g_hWnd)
	{
		return false;
	}

	HIMC hImc = ImmGetContext(g_hWnd);

	if (nullptr == hImc)
	{
		return false;
	}

	DWORD conversion = 0, sentence = 0;
	const BOOL result = ImmGetConversionStatus(hImc, &conversion, &sentence);

	ImmReleaseContext(g_hWnd, hImc);

	return result && (0 != (conversion & IME_CMODE_NATIVE));
}

/* Every drawn piece of the retail widget (Tools/LpkPipeline/build_chat_ui.py): the 20% black
log panel, its two scroll buttons, the channel combobox arrow, the tab strip and the three
title buttons. The text boxes are markers the text pass draws into. */
static constexpr const char_t* CHAT_SLOTS[] = {
	"Chat_LogPanel",
	"Chat_LogPanelArt",
	"Chat_ScrollUp",
	"Chat_ScrollUpArrow",
	"Chat_ScrollDown",
	"Chat_ScrollDownArrow",
	"Chat_ComboBg",
	"Chat_ComboArrow",
	"Chat_InputBoxOuter",
	"Chat_InputBoxInner",
	"Chat_LockButton",
	"Chat_OptionButton",
	"Chat_MinimizeButton",
	"Chat_Tab0",
	"Chat_TabAdd",
	"Chat_TabAddPlus",
	"Chat_LangIcon",
};

/* chattingControl's textField is YG760 14 px on the 1920x1080 stage. The panel itself is
authored larger than retail (build_chat_ui.py's WIDGET_SCALE), so the lines follow it by the
same factor -- otherwise small text would float in a bigger box. */
static constexpr f32_t WIDGET_SCALE = 1.25f;
static constexpr f32_t CHAT_TEXT_STAGE_PX = 14.f * WIDGET_SCALE;
static constexpr f32_t STAGE_TO_REF = 2.f / 3.f;
/* textField [86] is fontHeight 280 with leading 40, i.e. a 16 stage px line. */
static constexpr f32_t LOG_LINE_HEIGHT = 16.f * WIDGET_SCALE * STAGE_TO_REF;

// 대표 호출 위치 · CChatWindowView::RenderText (strUtf8에 Line.strSpeaker 전달)
// strUtf8가 비어 있는 경우 false를 반환한다.
static bool_t Convert_Utf8ToWide(const string& strUtf8, wstring_t& outWide)
{
	if (strUtf8.empty())
	{
		return false;
	}

	const int32_t iLength = ::MultiByteToWideChar(CP_UTF8, 0, strUtf8.c_str(), -1, nullptr, 0);

	if (iLength <= 1)
	{
		return false;
	}

	outWide.assign(static_cast<size_t>(iLength - 1), L'\0');
	::MultiByteToWideChar(CP_UTF8, 0, strUtf8.c_str(), -1, outWide.data(), iLength);

	return true;
}

NS_BEGIN(Client)

// 채팅 레이아웃에서 슬롯 ID를 읽고 처음에는 모두 숨겨 둔다.
// 생성 위치 · CPlayerUIInput::Initialize_Chat(PlayerUIInput.cpp)에서 이 형식의 소유 객체를 생성한다.
CChatWindowView::CChatWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pView{make_unique<CUILayoutRuntime>(
		  pDevice, pContext, ETOUI(LEVEL::STATIC), TEXT("Layer_UI"), L"UI/Chat/ChatWindow_Layout.json")}
{
	m_SlotIds = m_pView->Get_SlotIds();
	/* A CUI_Sprite is visible from construction; this window starts faded out. */
	Hide_AllSlots();
}

CChatWindowView::~CChatWindowView()
{
}

void CChatWindowView::Cancel_Interaction()
{
	m_Drag.Reset();
}

void CChatWindowView::Open_Input()
{
	m_bInputOpen = true;
	m_bSwallowOpenEnter = true;
	m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;
	/* Takes the WM_CHAR stream for this field -- the same capture the Create Character
	nickname box uses, replacing what ImGui::SetKeyboardFocusHere/InputText did. */
	CUIInputRouter::Get().Start_TextInput();
}

// m_InputDraftW에 보관한 항목을 비운다.
void CChatWindowView::Close_Input()
{
	Suspend_Input();
	m_InputBuffer[0] = '\0';
	m_InputDraftW.clear();
}

void CChatWindowView::Suspend_Input()
{
	if (m_bInputOpen)
	{
		CUIInputRouter::Get().Stop_TextInput();
	}

	m_bInputOpen = false;
	m_bSwallowOpenEnter = false;
}

// strText가 비어 있는 경우 이 단계에서 반환한다. m_pView->Get_SlotRect에 "Chat_LogTextBox", x, y를 인자로 전달한다.
void CChatWindowView::Append_ReceivedLine(const string& strNickname, const string& strText)
{
	if (strText.empty())
	{
		return;
	}

	const time_t rawTime = time(nullptr);
	tm localTime{};

	localtime_s(&localTime, &rawTime);
	char_t strTimestamp[8];

	snprintf(strTimestamp, sizeof(strTimestamp), "%02d:%02d", localTime.tm_hour, localTime.tm_min);

	// Stored guide segments may exceed the player's input limit. Wrap on UTF-8
	// boundaries before appending, so the existing line scrollback shows every word.
	f32_t x = 0.f, y = 0.f, width = 320.f, height = 0.f;

	if (m_pView)
	{
		(void)m_pView->Get_SlotRect("Chat_LogTextBox", x, y, width, height);
	}

	const auto measure = [](const string& value)
	{
		wstring wide;

		if (!Convert_Utf8ToWide(value, wide))
		{
			return 0.f;
		}

		const auto size = CGameInstance::Get().Measure_Text(TEXT("Font_YG760"), wide.c_str());

		return size.y > 0.f ? size.x * (CHAT_TEXT_STAGE_PX * STAGE_TO_REF / size.y) : 0.f;
	};

	const f32_t available = (std::max)(40.f, width - 16.f - measure(string("[") + strTimestamp + "] "));
	string line;
	bool first = true;
	f32_t lineWidth = measure(strNickname + " : ");
	const auto append = [&]()
	{
		m_LogLines.push_back(CHAT_LOG_LINE{strTimestamp, first ? strNickname : string{}, line});

		// 판단 1. 수신 로그를 무한히 보관하면 채팅이 길어질수록 메모리가 늘어난다. 최대 줄 수를 넘을 때 오래된 줄을 비운다.
		if (m_LogLines.size() > MAX_LOG_LINES)
		{
			m_LogLines.erase(m_LogLines.begin());
		}

		first = false;
		line.clear();
		lineWidth = 0.f;
	};

	for (size_t offset = 0; offset < strText.size();)
	{
		const auto lead = static_cast<unsigned char>(strText[offset]);
		const size_t length = lead < 0x80u ? 1u : lead < 0xe0u ? 2u : lead < 0xf0u ? 3u : 4u;

		if (offset + length > strText.size())
		{
			break;
		}

		const string glyph = strText.substr(offset, length);
		offset += length;

		if (glyph == "\n")
		{
			append();
			continue;
		}

		const f32_t advance = measure(glyph);

		if (!line.empty() && lineWidth + advance > available)
		{
			append();
		}

		line += glyph;
		lineWidth += advance;
	}

	if (!line.empty() || first)
	{
		append();
	}

	/* A new line pins the view back to the bottom, as the retail list does, and keeps the
	window on screen so an arriving message is actually readable. */
	m_iLogScrollBack = 0u;
	m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;
}

void CChatWindowView::Claim_GameplayPointer() const
{
	if (!m_pView || !Is_Visible() || GetForegroundWindow() != g_hWnd)
	{
		return;
	}

	auto& router = CUIInputRouter::Get();

	const auto hovered = [&](const char* slot)
	{
		f32_t x{}, y{}, width{}, height{};

		return m_pView->Get_SlotRect(slot, x, y, width, height) &&
			   router.Is_Hovered(x, y, width, height, m_pView->Get_ResolutionWidth(), m_pView->Get_ResolutionHeight());
	};

	if (m_Drag.Is_Dragging() || hovered("Chat_LockButton") || hovered("Chat_MinimizeButton") ||
		(!m_bMinimised && (hovered("Chat_ScrollUp") || hovered("Chat_ScrollDown") ||
						   ((m_bInputOpen || !m_bLocked) && hovered("Chat_LogPanel")))) ||
		(m_bInputOpen && hovered("Chat_InputTextBox")))
	{
		router.Claim_Mouse_This_Frame();
	}
}

void CChatWindowView::Update(const shared_ptr<IPlayerCommandSink>& pCommandSink)
{
	if (nullptr == m_pView)
	{
		return;
	}

	/* The whole window (log + input bar) disappears once nothing has kept it alive for
	HIDE_AFTER -- a submitted message, opening the input, or having it actively focused all
	push the deadline back out. */
	if (!Is_Visible())
	{
		Hide_AllSlots();

		if (m_bInputOpen)
		{
			Close_Input();
		}

		m_Drag.Reset();
		return;
	}

	const bool_t acceptsPointer =
		!CUIInputRouter::Get().Is_ModalMouseClaimedThisFrame() && GetForegroundWindow() == g_hWnd;

	if (!acceptsPointer)
	{
		m_Drag.Reset();
	}

	/* Drag by the log panel whenever the window is shown (focused or not); a drag keeps the
	window alive the same way typing does. */
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (acceptsPointer && !m_bLocked && !m_bMinimised &&
			m_pView->Get_SlotRect("Chat_LogPanel", fX, fY, fWidth, fHeight) &&
			m_Drag.Update(*m_pView, m_SlotIds, fX, fY, fWidth, fHeight))
		{
			m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;
		}
	}

	m_bPanelVisible = true;

	for (const char_t* pSlotId : CHAT_SLOTS)
	{
		m_pView->Set_SlotVisible(pSlotId, true);
	}

	/* One channel ("일반") means one tab and no filter window, so the add-tab and option
	buttons have nothing to open. */
	for (const char_t* pSlotId : {"Chat_TabAdd", "Chat_TabAddPlus", "Chat_OptionButton"})
	{
		m_pView->Set_SlotVisible(pSlotId, false);
	}

	/* languageIcon_mc: frame 2 is the Korean glyph, frame 1 is an empty box, so Latin input
	shows nothing at all in retail. The field has to own input for either to mean anything. */
	m_pView->Set_SlotVisible("Chat_LangIcon", m_bInputOpen && Is_KoreanInputActive());

	/* The input row's own art only belongs on screen while the field is open. */
	for (const char_t* pSlotId : {"Chat_InputBoxOuter", "Chat_InputBoxInner"})
	{
		m_pView->Set_SlotVisible(pSlotId, m_bInputOpen);
	}

	Update_TitleButtons(acceptsPointer);

	if (acceptsPointer && !m_bMinimised)
	{
		Update_LogScroll();
	}

	if (!m_bInputOpen)
	{
		return;
	}

	// 키보드 점유는 Update_ProductInput이 정하고, 초점이 유지되는 동안 숨김 시각만 연장한다.
	m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;

	/* Committed text arrives as ordinary WM_CHAR units -- Hangul included, via the IME's own
	GCS_RESULTSTR -> WM_IME_CHAR -> WM_CHAR chain -- so no IME handling is needed for it here;
	the still-composing string is drawn separately in RenderText. Backspace/Enter/Escape ride
	the same stream ('\b'/'\r'/27), the classic Win32 edit loop. */
	const auto Fn_EraseLastCodePoint = [this]()
	{
		// 판단 1. m_InputDraftW에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (m_InputDraftW.empty())
		{
			return;
		}

		size_t iErase = 1;

		/* A supplementary-plane character is two UTF-16 units -- erase the whole pair, or the
		leftover half re-encodes as garbage. */
		if (m_InputDraftW.size() >= 2 && m_InputDraftW.back() >= 0xDC00 && m_InputDraftW.back() <= 0xDFFF &&
			m_InputDraftW[m_InputDraftW.size() - 2] >= 0xD800 && m_InputDraftW[m_InputDraftW.size() - 2] <= 0xDBFF)
		{
			iErase = 2;
		}

		m_InputDraftW.resize(m_InputDraftW.size() - iErase);
	};

	bool_t submitted = false;
	bool_t escaped = false;
	bool_t textChanged = false;
	const wstring_t typed = CUIInputRouter::Get().Take_TypedChars();

	// 판단 2. m_InputDraftW에 넣을 값은 typed의 각 항목에서 가져온다.
	for (const wchar_t ch : typed)
	{
		if (L'\r' == ch || L'\n' == ch)
		{
			/* The keystroke that opens the field also delivers its own WM_CHAR, and the capture
			is already live when that message is pumped. Submitting it would close the empty line
			again a frame later, which is what made Enter feel like it toggled at random -- the
			field looked open, the next key went to gameplay. The opening Enter is eaten once. */
			if (!m_bSwallowOpenEnter)
			{
				submitted = true;
				m_bSwallowOpenEnter = true;
			}
		}
		else if (L'\x1b' == ch)
		{
			escaped = true;
		}
		else if (L'\b' == ch)
		{
			if (!m_InputDraftW.empty())
			{
				Fn_EraseLastCodePoint();
				textChanged = true;
			}
		}
		else if (ch >= L' ' && L'\x7f' != ch)
		{
			/* C2S_CHAT carries at most MAX_CHAT_TEXT_BYTES of UTF-8, so the field stops there
			instead of letting a line grow into a message the Server would reject. */
			m_InputDraftW.push_back(ch);

			const int32_t iBytes = ::WideCharToMultiByte(
				CP_UTF8,
				0,
				m_InputDraftW.c_str(),
				static_cast<int32_t>(m_InputDraftW.size()),
				nullptr,
				0,
				nullptr,
				nullptr);

			if (iBytes > static_cast<int32_t>(LostArk::Shared::MAX_CHAT_TEXT_BYTES))
			{
				m_InputDraftW.pop_back();
			}
			else
			{
				textChanged = true;
			}
		}
	}

	// 판단 3. 길게 누른 Enter의 WM_CHAR 반복은 같은 전송이다. 물리 키가 올라가야 다음 전송을 받는다.
	if (!CUIInputRouter::Get().Is_ShortcutKeyDown(VK_RETURN))
	{
		m_bSwallowOpenEnter = false;
	}

	if (textChanged)
	{
		/* Re-encode into the UTF-8 buffer the send path and the log lines use. If the draft
		outgrew the buffer, drop the newest code point(s) until it fits -- the same hard stop
		InputText's fixed byte buffer imposed at the same size. */
		for (;;)
		{
			if (m_InputDraftW.empty())
			{
				m_InputBuffer[0] = '\0';
				break;
			}

			char_t utf8[INPUT_BUFFER_SIZE]{};
			const int32_t iBytes = ::WideCharToMultiByte(
				CP_UTF8,
				WC_ERR_INVALID_CHARS,
				m_InputDraftW.c_str(),
				-1,
				utf8,
				static_cast<int32_t>(std::size(utf8)),
				nullptr,
				nullptr);

			if (iBytes > 0)
			{
				memcpy(m_InputBuffer, utf8, sizeof(utf8));
				break;
			}

			/* Doesn't fit (or a stray lone surrogate slipped in) -- trim and retry. */
			Fn_EraseLastCodePoint();
		}
	}

	/* Escape drops focus without hiding the window early, exactly as before. */
	if (escaped)
	{
		Close_Input();
		return;
	}

	if (!submitted)
	{
		return;
	}

	const string strLine(m_InputBuffer);

	if (strLine.empty())
	{
		Close_Input();
		return;
	}

	const filesystem::path soundPath =
		CRuntimeAssetRoot::Resolve(L"Sound/UI/System/sys_chat_text_enter1__926892930.wav");

	CGameInstance::Get().Play_Sound(soundPath.wstring(), 1.f);

	// 판단 4. pCommandSink의 참조를 얻은 경우에만 멤버 Request_SendChat에 접근한다.
	if (nullptr != pCommandSink)
	{
		pCommandSink->Request_SendChat(strLine);
	}

	/* No local echo: the room broadcasts the line back to its sender too, and that broadcast
	carries the Server's nickname, so the log gets it through Append_ReceivedLine with the same
	"<name> : <text>" shape as everyone else's. Focus stays so a chat session can send several
	lines without re-pressing Enter each time. */
	m_InputBuffer[0] = '\0';
	m_InputDraftW.clear();
	m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;
}

void CChatWindowView::RenderText()
{
	if (!m_pView || !m_bPanelVisible)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();

	if (fRefWidth <= 0.f || fRefHeight <= 0.f)
	{
		return;
	}

	const f32_t fScaleX = vViewportSize.x / fRefWidth;
	const f32_t fScaleY = vViewportSize.y / fRefHeight;
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	/* chatting.gfx draws every chat line, the channel label and the typed text with YG760 at
	14 stage px, which is this on the 1280x720 reference. */
	constexpr f32_t TEXT_HEIGHT = CHAT_TEXT_STAGE_PX * STAGE_TO_REF;

	/* Returns the drawn advance in screen pixels so a following piece starts where this one
	ended -- position and advance both live in screen space, since fScaleX and fUiScale differ
	on a non-16:9 viewport and mixing the two would drift. */
	const auto Fn_DrawLeft = [&](f32_t fScreenX,
								 f32_t fScreenCenterY,
								 const wchar_t* pText,
								 f32_t fTargetHeight,
								 const fvector_t& vColor) -> f32_t
	{
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG760"), pText);

		// 판단 1. vMeasured.y는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
		if (vMeasured.y <= 0.f)
		{
			return 0.f;
		}

		const f32_t fScale = (fTargetHeight / vMeasured.y) * fUiScale;

		/* Under the character info window (drawn over this panel) the piece is skipped but
		still advances -- this text pass runs after every sprite. */
		if (!CUIInputRouter::Get().Is_UnderTopWindow(fScreenX, fScreenCenterY))
		{
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YG760"),
				pText,
				float2_t(fScreenX, fScreenCenterY),
				vColor,
				0.f,
				float2_t(0.f, 0.5f),
				fScale);
		}

		return vMeasured.x * fScale;
	};

	/* Scrollback log -- oldest at the top, newest at the bottom edge of the panel, which is
	what the old auto-scrolled child window showed. */
	f32_t fLogX = 0.f, fLogY = 0.f, fLogW = 0.f, fLogH = 0.f;

	if (!m_bMinimised && m_pView->Get_SlotRect("Chat_LogTextBox", fLogX, fLogY, fLogW, fLogH) && !m_LogLines.empty())
	{
		constexpr f32_t LINE_HEIGHT = LOG_LINE_HEIGHT;
		const size_t iMaxLines = fLogH > 0.f ? static_cast<size_t>(fLogH / LINE_HEIGHT) : 0u;

		/* Update_LogScroll's offset counts lines back from the newest. */
		const size_t iEnd = m_LogLines.size() - (std::min)(m_iLogScrollBack, m_LogLines.size());
		const size_t iFirst = (iMaxLines > 0u && iEnd > iMaxLines) ? iEnd - iMaxLines : 0u;
		f32_t fLineY = fLogY + 6.f + LINE_HEIGHT * 0.5f;

		for (size_t i = iFirst; i < iEnd; ++i)
		{
			const CHAT_LOG_LINE& Line = m_LogLines[i];
			f32_t fScreenX = (fLogX + 6.f) * fScaleX;
			const f32_t fScreenY = fLineY * fScaleY;

			const wstring_t strStamp = L"[" + wstring_t(Line.strTimestamp.begin(), Line.strTimestamp.end()) + L"] ";
			fScreenX +=
				Fn_DrawLeft(fScreenX, fScreenY, strStamp.c_str(), TEXT_HEIGHT, XMVectorSet(0.62f, 0.65f, 0.7f, 1.f));

			/* "<name> : <text>", the name in the channel's own colour like the retail log. */
			wstring_t strSpeaker;

			if (!Line.strSpeaker.empty() && Convert_Utf8ToWide(Line.strSpeaker, strSpeaker))
			{
				strSpeaker += L" : ";
				fScreenX += Fn_DrawLeft(
					fScreenX,
					fScreenY,
					strSpeaker.c_str(),
					TEXT_HEIGHT,
					XMVectorSet(0.85f, 0.88f, 0.93f, 1.f));
			}

			wstring_t strText;

			if (Convert_Utf8ToWide(Line.strText, strText))
			{
				Fn_DrawLeft(fScreenX, fScreenY, strText.c_str(), TEXT_HEIGHT, Colors::White);
			}

			fLineY += LINE_HEIGHT;
		}
	}

	/* The one tab is the one channel: ChattingTabButton's own label is YoonGasiIIM 16 stage px
	in #919ca6, which is this on the reference. */
	f32_t fTabX = 0.f, fTabY = 0.f, fTabW = 0.f, fTabH = 0.f;

	if (!m_bMinimised && m_pView->Get_SlotRect("Chat_Tab0TextBox", fTabX, fTabY, fTabW, fTabH))
	{
		constexpr const wchar_t* TAB_LABEL = L"\xC77C\xBC18";
		const float2_t vTabMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), TAB_LABEL);

		if (vTabMeasured.y > 0.f)
		{
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YoonGasiIIM"),
				TAB_LABEL,
				float2_t((fTabX + fTabW * 0.5f) * fScaleX, (fTabY + fTabH * 0.5f) * fScaleY),
				XMVectorSet(145.f / 255.f, 156.f / 255.f, 166.f / 255.f, 1.f),
				0.f,
				float2_t(0.5f, 0.5f),
				(16.f * WIDGET_SCALE * STAGE_TO_REF / vTabMeasured.y) * fUiScale);
		}
	}

	// "일반" channel label, centered on its own bar.
	f32_t fNormalX = 0.f, fNormalY = 0.f, fNormalW = 0.f, fNormalH = 0.f;

	if (m_pView->Get_SlotRect("Chat_ChannelTextBox", fNormalX, fNormalY, fNormalW, fNormalH))
	{
		constexpr const wchar_t* NORMAL_LABEL = L"\xC77C\xBC18";
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG760"), NORMAL_LABEL);

		const float2_t vNormalPos((fNormalX + fNormalW * 0.5f) * fScaleX, (fNormalY + fNormalH * 0.5f) * fScaleY);

		if (vMeasured.y > 0.f && !CUIInputRouter::Get().Is_UnderTopWindow(vNormalPos.x, vNormalPos.y))
		{
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YG760"),
				NORMAL_LABEL,
				vNormalPos,
				Colors::White,
				0.f,
				float2_t(0.5f, 0.5f),
				(TEXT_HEIGHT / vMeasured.y) * fUiScale);
		}
	}

	/* Typed text + the IME's still-composing syllable + a blinking caret, over the input bar.
	Only while the field owns input -- the bar itself stays visible between messages. */
	f32_t fInputX = 0.f, fInputY = 0.f, fInputW = 0.f, fInputH = 0.f;

	if (!m_bInputOpen || !m_pView->Get_SlotRect("Chat_InputTextBox", fInputX, fInputY, fInputW, fInputH))
	{
		return;
	}

	const f32_t fCenterScreenY = (fInputY + fInputH * 0.5f) * fScaleY;
	f32_t fCursorScreenX = (fInputX + 6.f) * fScaleX;

	if (!m_InputDraftW.empty())
	{
		fCursorScreenX +=
			Fn_DrawLeft(fCursorScreenX, fCenterScreenY, m_InputDraftW.c_str(), TEXT_HEIGHT, Colors::White);
	}

	/* In-progress (uncommitted) Hangul straight from the OS IME, gold so it reads as
	not-yet-committed -- the inline preview the old InputText overlay drew. */
	const wchar_t* pComposition = Engine::CImGuiLayer::Get_ImeCompositionString();

	if (nullptr != pComposition && L'\0' != pComposition[0])
	{
		fCursorScreenX += Fn_DrawLeft(fCursorScreenX, fCenterScreenY, pComposition, TEXT_HEIGHT, Colors::Gold);
	}

	const int64_t iHalfSeconds =
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
			.count() /
		500;

	if (0 == (iHalfSeconds % 2))
	{
		Fn_DrawLeft(fCursorScreenX + 1.f, fCenterScreenY, L"|", TEXT_HEIGHT, Colors::White);
	}
}

// m_bPanelVisible를 false로 되돌린다.
void CChatWindowView::Hide_AllSlots()
{
	if (!m_pView || !m_bPanelVisible)
	{
		return;
	}

	m_bPanelVisible = false;

	// 판단 1. CHAT_SLOTS에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const char_t* pSlotId : CHAT_SLOTS)
	{
		m_pView->Set_SlotVisible(pSlotId, false);
	}
}

// m_pView가 null인 경우 이 단계에서 반환한다. m_pView->Get_SlotRect에 "Chat_LogPanel", fX, fY를 인자로 전달한다.
void CChatWindowView::Update_LogScroll()
{
	// 판단 1. m_pView의 멤버 Get_ResolutionWidth에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pView)
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefW = m_pView->Get_ResolutionWidth();
	const f32_t fRefH = m_pView->Get_ResolutionHeight();
	int32_t iLines = 0;
	f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

	if (m_pView->Get_SlotRect("Chat_LogPanel", fX, fY, fW, fH) && Router.Is_Hovered(fX, fY, fW, fH, fRefW, fRefH))
	{
		iLines += Router.Get_MouseWheelNotches();
	}

	if (m_pView->Get_SlotRect("Chat_ScrollUp", fX, fY, fW, fH) && Router.Is_Clicked(fX, fY, fW, fH, fRefW, fRefH))
	{
		++iLines;
	}

	if (m_pView->Get_SlotRect("Chat_ScrollDown", fX, fY, fW, fH) && Router.Is_Clicked(fX, fY, fW, fH, fRefW, fRefH))
	{
		--iLines;
	}

	if (0 == iLines)
	{
		return;
	}

	/* Only the lines that do not fit can be scrolled to. */
	f32_t fTextX = 0.f, fTextY = 0.f, fTextW = 0.f, fTextH = 0.f;
	size_t iVisible = m_LogLines.size();

	if (m_pView->Get_SlotRect("Chat_LogTextBox", fTextX, fTextY, fTextW, fTextH) && fTextH > 0.f)
	{
		iVisible = static_cast<size_t>(fTextH / LOG_LINE_HEIGHT);
	}

	const size_t iMaxScroll = m_LogLines.size() > iVisible ? m_LogLines.size() - iVisible : 0u;
	const int64_t iNext = static_cast<int64_t>(m_iLogScrollBack) + iLines;

	m_iLogScrollBack =
		static_cast<size_t>((std::max<int64_t>)(0, (std::min<int64_t>)(iNext, static_cast<int64_t>(iMaxScroll))));
	m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;
}

// 호출 위치 · CChatWindowView::Update
// m_pView가 null인 경우 이 단계에서 반환한다. m_pView->Set_SlotTint에 "Chat_LockButton"를 인자로 전달한다.
void CChatWindowView::Update_TitleButtons(const bool_t acceptsPointer)
{
	// 판단 1. m_pView의 멤버 Get_ResolutionWidth에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pView)
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefW = m_pView->Get_ResolutionWidth();
	const f32_t fRefH = m_pView->Get_ResolutionHeight();
	f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

	if (acceptsPointer && m_pView->Get_SlotRect("Chat_LockButton", fX, fY, fW, fH) &&
		Router.Is_Clicked(fX, fY, fW, fH, fRefW, fRefH))
	{
		m_bLocked = !m_bLocked;
		m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;
	}

	if (acceptsPointer && m_pView->Get_SlotRect("Chat_MinimizeButton", fX, fY, fW, fH) &&
		Router.Is_Clicked(fX, fY, fW, fH, fRefW, fRefH))
	{
		m_bMinimised = !m_bMinimised;
		m_HideDeadline = std::chrono::steady_clock::now() + HIDE_AFTER;
	}

	/* An unlocked window shows the lock dimmed, the way the retail toggle reads. */
	m_pView->Set_SlotTint("Chat_LockButton", m_bLocked ? float4_t(1.f, 1.f, 1.f, 1.f) : float4_t(1.f, 1.f, 1.f, 0.5f));

	/* Minimised: only the input row and the title buttons stay. */
	for (const char_t* pSlotId :
		 {"Chat_LogPanel",
		  "Chat_LogPanelArt",
		  "Chat_ScrollUp",
		  "Chat_ScrollUpArrow",
		  "Chat_ScrollDown",
		  "Chat_ScrollDownArrow",
		  "Chat_Tab0"})
	{
		m_pView->Set_SlotVisible(pSlotId, !m_bMinimised);
	}
}

// 단조 시계의 현재 시각이 숨김 마감 시각을 지나지 않았을 때만 계속 표시한다.
bool_t CChatWindowView::Is_Visible() const
{
	return std::chrono::steady_clock::now() < m_HideDeadline;
}
NS_END
