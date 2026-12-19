#include "RaidGateProgressView.h"
#include "Client_StdDefines.h"

// HUD·확인창 문구의 White/Orange/Yellow 색상을 사용한다.
#include <DirectXColors.h>

// viewport와 글자 높이를 조회한다.
#include "GameInstance.h"
// 버튼 클릭 및 투표 요청 효과음을 재생한다.
#include "UISoundPlayer.h"
// 버튼 hit test와 모달의 gameplay 포인터 차단을 처리한다.
#include "UIInputRouter.h"
// 화면 픽셀 기준의 중앙 정렬 글자를 그린다.
#include "UILabelFont.h"
// 패널·투표창 슬롯의 이미지·rect·표시 상태를 갱신한다.
#include "UILayoutRuntime.h"
// HUD와 MODAL 글자 계층 및 배경 가림 영역을 등록한다.
#include "UITextOcclusion.h"

// 관문 수 상한과 알림 잔여 시간 하한을 적용한다.

// 아이콘 크기 차이, 유한 시간 검사와 초 올림을 처리한다.
#include <cmath>

// 1920×1080 원본 픽셀을 1280×720 UI 기준 좌표로 바꾸는 배율이다.
static constexpr f32_t STAGE_TO_REF = 2.f / 3.f;
// 원본 패널 내부의 이름·난이도·버튼 문구 위치와 크기를 기준 좌표로 환산한다.
static constexpr f32_t NAME_PX = 16.f * STAGE_TO_REF;
static constexpr f32_t NAME_X = 141.f * STAGE_TO_REF;
static constexpr f32_t NAME_Y = 28.f * STAGE_TO_REF;
static constexpr f32_t DIFFICULTY_PX = 13.f * STAGE_TO_REF;
static constexpr f32_t DIFFICULTY_Y = 52.f * STAGE_TO_REF;
static constexpr f32_t BUTTON_PX = 16.f * STAGE_TO_REF;
// 현재 관문은 일반 아이콘보다 큰 glow 이미지를 같은 중심에 놓는다.
static constexpr f32_t ICON_W = 59.f * STAGE_TO_REF;
static constexpr f32_t ICON_H = 65.f * STAGE_TO_REF;
static constexpr f32_t GLOW_W = 92.f * STAGE_TO_REF;
static constexpr f32_t GLOW_H = 88.f * STAGE_TO_REF;
static constexpr f32_t PROMPT_TITLE_PX = 16.8f;
static constexpr f32_t PROMPT_DESC_PX = 12.6f;
static constexpr f32_t PROMPT_BUTTON_PX = 12.f;
static constexpr f32_t NOTICE_PX = 18.f;

static constexpr const char* ART_ICON_CHECK = "UI/RaidGateProgress/GateIcon_Check.png";
static constexpr const char* ART_ICON_ACTIVE = "UI/RaidGateProgress/GateIcon_Active.png";
static constexpr const char* ART_ICON_INACTIVE = "UI/RaidGateProgress/GateIcon_Inactive.png";
static constexpr const char* ART_WIDGET_BUTTON = "UI/RaidGateProgress/GateProgress_Btn_Normal.png";
static constexpr const char* ART_WIDGET_BUTTON_HOVER = "UI/RaidGateProgress/GateProgress_Btn_Over.png";
static constexpr const char* ART_BUTTON = "UI/ClassSelect/Common/NormalButton.png";
static constexpr const char* ART_BUTTON_HOVER = "UI/ClassSelect/Common/NormalButtonHover.png";
static constexpr const char* SLOT_BUTTON = "RGP_Button";
static constexpr const char* PROMPT_SLOTS[] = {"RGV_Panel", "RGV_ConfirmButton", "RGV_CancelButton"};

// 진행·재시작·퇴장·투표 GameMsg 문구를 wide escape로 보관한다.
static constexpr const wchar_t* TEXT_PROGRESS = L"\xB358\xC804 \xC9C4\xD589";
static constexpr const wchar_t* TEXT_RESTART = L"\xC7AC\xC2DC\xC791";
static constexpr const wchar_t* TEXT_ENTER_GATE3 = L"3\xAD00\xBB38 \xC785\xC7A5";
static constexpr const wchar_t* TEXT_ENTER_BINGO = L"\xBE59\xACE0 \xC785\xC7A5";
static constexpr const wchar_t* TEXT_ASK_ENTER_BINGO =
	L"\xBE59\xACE0\xC5D0 \xC785\xC7A5\xD558\xC2DC\xACA0\xC2B5\xB2C8\xAE4C?";
static constexpr const wchar_t* TEXT_APPLIED_ENTER_BINGO =
	L"\xB2D8\xC774 \xBE59\xACE0 \xC785\xC7A5\xC744 \xC2E0\xCCAD\xD558\xC600\xC2B5\xB2C8\xB2E4.";
static constexpr const wchar_t* TEXT_ASK_ENTER_GATE3 =
	L"3\xAD00\xBB38\xC5D0 \xC785\xC7A5\xD558\xC2DC\xACA0\xC2B5\xB2C8\xAE4C?";
static constexpr const wchar_t* TEXT_APPLIED_ENTER_GATE3 =
	L"\xB2D8\xC774 3\xAD00\xBB38 \xC785\xC7A5\xC744 \xC2E0\xCCAD\xD558\xC600\xC2B5\xB2C8\xB2E4.";
static constexpr const wchar_t* TEXT_RESTART_VOTE = L"\xC7AC\xC2DC\xC791 \xD22C\xD45C";
static constexpr const wchar_t* TEXT_EXIT = L"\xB098\xAC00\xAE30";
static constexpr const wchar_t* TEXT_EXIT_VOTE = L"\xB098\xAC00\xAE30 \xD22C\xD45C";
static constexpr const wchar_t* TEXT_ASK_EXIT = L"\xB358\xC804\xC5D0\xC11C \xB098\xAC00\xC2DC\xACA0\xC2B5\xB2C8\xAE4C?";
static constexpr const wchar_t* TEXT_APPLIED_EXIT =
	L"\xB2D8\xC774 \xB098\xAC00\xAE30 \xD22C\xD45C\xB97C \xC2E0\xCCAD\xD558\xC600\xC2B5\xB2C8\xB2E4.";
static constexpr const wchar_t* TEXT_CONFIRM = L"\xD655\xC778";
static constexpr const wchar_t* TEXT_CANCEL = L"\xCDE8\xC18C";
static constexpr const wchar_t* TEXT_ACCEPT = L"\xC218\xB77D";
static constexpr const wchar_t* TEXT_DECLINE = L"\xAC70\xC808";
static constexpr const wchar_t* TEXT_ASK_ADVANCE =
	L"\xB358\xC804\xC744 \xACC4\xC18D \xC9C4\xD589\xD558\xC2DC\xACA0\xC2B5\xB2C8\xAE4C?";
static constexpr const wchar_t* TEXT_ASK_RESTART =
	L"\xB358\xC804\xC744 \xC7AC\xC2DC\xC791\xD558\xC2DC\xACA0\xC2B5\xB2C8\xAE4C?";
static constexpr const wchar_t* TEXT_APPLIED_ADVANCE =
	L"\xB2D8\xC774 \xB358\xC804 \xC9C4\xD589\xC744 \xC2E0\xCCAD\xD558\xC600\xC2B5\xB2C8\xB2E4.";
static constexpr const wchar_t* TEXT_APPLIED_RESTART =
	L"\xB2D8\xC774 \xC7AC\xC2DC\xC791 \xD22C\xD45C\xB97C \xC2E0\xCCAD\xD558\xC600\xC2B5\xB2C8\xB2E4.";

static const wstring_t FONT_YOON = TEXT("Font_YoonGasiIIM");

static const fvector_t COLOR_DIFFICULTY = DirectX::XMVectorSet(1.f, 0.82f, 0.f, 1.f); // 난이도 문구의 노란색이다.

// 대표 호출 위치 · CRaidGateProgressView::Render_Text
// PROMPT::CONFIRM_RESTART 값이 ePrompt와 같은 경우 또는 PROMPT::VOTE_RESTART 값이 ePrompt와 같은 경우 true를 반환한다.
static bool_t Is_RestartPrompt(const Client::CRaidGateProgressView::PROMPT ePrompt)
{
	using PROMPT = Client::CRaidGateProgressView::PROMPT;
	return PROMPT::CONFIRM_RESTART == ePrompt || PROMPT::VOTE_RESTART == ePrompt;
}

// 대표 호출 위치 · CRaidGateProgressView::Render_Text
// PROMPT::CONFIRM_EXIT 값이 ePrompt와 같은 경우 또는 PROMPT::VOTE_EXIT 값이 ePrompt와 같은 경우 true를 반환한다.
static bool_t Is_ExitPrompt(const Client::CRaidGateProgressView::PROMPT ePrompt)
{
	using PROMPT = Client::CRaidGateProgressView::PROMPT;
	return PROMPT::CONFIRM_EXIT == ePrompt || PROMPT::VOTE_EXIT == ePrompt;
}

// 대표 호출 위치 · CRaidGateProgressView::Open_Prompt
// 관문 프롬프트가 다음 관문 진행·재도전·퇴장·3관문 진입 중 하나의 투표 응답을 받아야 하는 종류인지 검사한다.
static bool_t Is_VotePrompt(const Client::CRaidGateProgressView::PROMPT ePrompt)
{
	using PROMPT = Client::CRaidGateProgressView::PROMPT;
	return PROMPT::VOTE_ADVANCE == ePrompt || PROMPT::VOTE_RESTART == ePrompt || PROMPT::VOTE_EXIT == ePrompt ||
		   PROMPT::VOTE_ENTER_GATE3 == ePrompt;
}

// 호출 위치 · CRaidGateProgressView::Render_Text
static void Draw_Centered(
	const wstring_t& strFont,
	const wchar_t* pText,
	const f32_t fRefX,
	const f32_t fRefY,
	const f32_t fRefPx,
	const fvector_t vColor)
{
	// 기준 좌표를 화면 픽셀로 변환하고 UILabelFont가 맞는 크기·픽셀 정렬을 선택한다.
	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	if (vViewport.x <= 0.f || vViewport.y <= 0.f)
	{
		return;
	}

	const f32_t fScaleY = vViewport.y / 720.f;
	(void)UILabelFont::Draw_Centered(
		strFont,
		pText,
		fRefX * vViewport.x / 1280.f,
		fRefY * fScaleY,
		fRefPx * fScaleY,
		vColor);
}

NS_BEGIN(Client)
// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
void CRaidGateProgressView::Set_Raid(const wstring_t& strName, const wstring_t& strDifficulty, const uint8_t iGateCount)
{
	m_strName = strName;
	// 난이도 문구는 catalog가 제공한 대괄호까지 그대로 사용한다.
	m_strDifficulty = strDifficulty;
	m_iGateCount = (std::min<uint8_t>)(iGateCount, 3u);
	Set_Progress(m_iCurrentGate, m_iClearedMask);
}

// Level이 전달한 현재 관문과 완료 mask를 저장하고 대응 이미지·크기를 바꾼다.
// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
void CRaidGateProgressView::Set_Progress(const uint8_t iCurrentGate, const uint8_t iClearedMask)
{
	m_iCurrentGate = iCurrentGate;
	m_iClearedMask = iClearedMask;

	// 판단 1. m_pWidget의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pWidget)
	{
		return;
	}

	// 두 관문은 가운데 슬롯을 비우고 바깥쪽 두 슬롯을 사용한다.
	uint8_t iSlotOfGate[3] = {0u, 1u, 2u};

	if (m_iGateCount < 3u)
	{
		iSlotOfGate[1] = 2u;
	}

	bool_t bSlotUsed[3] = {false, false, false};

	for (uint8_t i = 0u; i < m_iGateCount && i < 3u; ++i)
	{
		bSlotUsed[iSlotOfGate[i]] = true;
	}

	for (uint8_t iSlot = 0u; iSlot < 3u; ++iSlot)
	{
		m_pWidget->Set_SlotVisible("RGP_Icon" + std::to_string(iSlot), bSlotUsed[iSlot]);
	}

	for (uint8_t i = 0u; i < 3u; ++i)
	{
		const string strSlot = "RGP_Icon" + std::to_string(iSlotOfGate[i]);
		const bool_t bShown = i < m_iGateCount;

		if (!bShown)
		{
			continue;
		}

		const bool_t bCleared = 0u != (m_iClearedMask & (1u << i));
		const bool_t bCurrent = !bCleared && m_iCurrentGate == i + 1u;

		m_pWidget->Set_SlotTexture(
			strSlot,
			bCleared ? ART_ICON_CHECK : (bCurrent ? ART_ICON_ACTIVE : ART_ICON_INACTIVE));

		// 현재 슬롯의 중심을 유지하면서 일반 아이콘/glow 크기를 교체한다.
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

		// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pWidget->Get_SlotRect(strSlot, fX, fY, fW, fH))
		{
			continue;
		}

		const f32_t fCenterX = fX + fW * 0.5f;
		const f32_t fCenterY = fY + fH * 0.5f;
		const f32_t fNewW = bCurrent ? GLOW_W : ICON_W;
		const f32_t fNewH = bCurrent ? GLOW_H : ICON_H;

		if (std::abs(fW - fNewW) > 0.01f || std::abs(fH - fNewH) > 0.01f)
		{
			m_pWidget->Set_SlotRect(strSlot, fCenterX - fNewW * 0.5f, fCenterY - fNewH * 0.5f, fNewW, fNewH);
		}
	}
}

// 대표 호출 위치 · CRaidGateProgressView::Initialize
// m_pWidget가 null인 경우 이 단계에서 반환한다. eButton 값을 m_eButton에 기록한다. m_pWidget->Set_SlotVisible에 SLOT_BUTTON를 인자로 전달한다.
void CRaidGateProgressView::Set_Button(const BUTTON eButton, const bool_t bEnabled)
{
	m_eButton = eButton;
	m_bButtonEnabled = bEnabled;

	// 판단 1. m_pWidget의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pWidget)
	{
		return;
	}

	m_pWidget->Set_SlotVisible(SLOT_BUTTON, BUTTON::NONE != eButton);

	if (!bEnabled || BUTTON::NONE == eButton)
	{
		m_bButtonHovered = false;
		m_pWidget->Set_SlotTexture(SLOT_BUTTON, ART_WIDGET_BUTTON);
	}
}

// 대표 호출 위치 · CRaidGateProgressView::Update_Button
void CRaidGateProgressView::Open_Prompt(const PROMPT eKind, const wstring_t& strProposerName)
{
	// 판단 1. 투표창이 아닌 상태에서 투표창으로 들어갈 때만 요청 효과음을 재생한다.
	if (Is_VotePrompt(eKind) && !Is_VotePrompt(m_ePrompt))
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::POPUP_REQUEST);
	}

	m_ePrompt = eKind;
	m_strProposer = strProposerName;
	Set_PromptVisible(PROMPT::NONE != eKind);
}

// 대표 호출 위치 · CRaidGateProgressView::Update_Prompt
void CRaidGateProgressView::Close_Prompt()
{
	m_ePrompt = PROMPT::NONE;
	Set_PromptVisible(false);
}

// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_EntryAssembly
// strText 값을 m_strNotice에 기록한다.
void CRaidGateProgressView::Show_Notice(const wstring_t& strText, const f32_t fSeconds)
{
	m_strNotice = strText;
	m_fNoticeSeconds = fSeconds;
}

// 알림 시간을 줄이고 가림 영역을 등록한다.
// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_EntryAssembly
Client::CRaidGateProgressView::INTENT CRaidGateProgressView::Update(const f32_t fTimeDelta)
{
	// 판단 1. 확인창이 열렸으면 패널 버튼보다 먼저 처리한다.
	if (m_fNoticeSeconds > 0.f)
	{
		m_fNoticeSeconds = (std::max)(0.f, m_fNoticeSeconds - fTimeDelta);
	}

	// 패널과 확인창을 각각 HUD·MODAL 텍스트 가림 영역으로 등록한다.
	if (nullptr != m_pWidget)
	{
		CUITextOcclusion::Get().Add_SlotOccluder(UI_TEXT_LAYER::HUD, *m_pWidget, "RGP_Bg");
	}

	if (PROMPT::NONE != m_ePrompt && nullptr != m_pPrompt)
	{
		CUITextOcclusion::Get().Add_SlotOccluder(UI_TEXT_LAYER::MODAL, *m_pPrompt, "RGV_Panel");
	}

	if (PROMPT::NONE != m_ePrompt)
	{
		return Update_Prompt();
	}

	return Update_Button();
}

// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Render
void CRaidGateProgressView::Render_Text() const
{
	// 판단 1. m_pWidget의 참조를 얻은 경우에만 멤버 Get_SlotRect에 접근한다.
	if (nullptr != m_pWidget)
	{
		CUITextLayerScope HudText(UI_TEXT_LAYER::HUD);
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

		if (m_pWidget->Get_SlotRect("RGP_Bg", fX, fY, fW, fH))
		{
			Draw_Centered(FONT_YOON, m_strName.c_str(), fX + NAME_X, fY + NAME_Y, NAME_PX, DirectX::Colors::White);
			Draw_Centered(
				FONT_YOON,
				m_strDifficulty.c_str(),
				fX + NAME_X,
				fY + DIFFICULTY_Y,
				DIFFICULTY_PX,
				COLOR_DIFFICULTY);
		}

		if (BUTTON::NONE != m_eButton && m_pWidget->Get_SlotRect(SLOT_BUTTON, fX, fY, fW, fH))
		{
			Draw_Centered(FONT_YOON, Button_Text(), fX + fW * 0.5f, fY + fH * 0.5f, BUTTON_PX, DirectX::Colors::White);
		}
	}

	if (m_fNoticeSeconds > 0.f)
	{
		CUITextLayerScope HudText(UI_TEXT_LAYER::HUD);

		Draw_Centered(FONT_YOON, m_strNotice.c_str(), 640.f, 144.f, NOTICE_PX, DirectX::Colors::Orange);
	}

	if (PROMPT::NONE == m_ePrompt || nullptr == m_pPrompt)
	{
		return;
	}

	CUITextLayerScope ModalText(UI_TEXT_LAYER::MODAL);

	const bool_t bRestart = Is_RestartPrompt(m_ePrompt);
	const bool_t bExit = Is_ExitPrompt(m_ePrompt);
	const bool_t bEntry = m_ePrompt == PROMPT::CONFIRM_ENTER_GATE3 || m_ePrompt == PROMPT::VOTE_ENTER_GATE3;
	const bool_t bBingoEntry = !bRestart && !bExit && m_eButton == BUTTON::ENTER_BINGO;
	const bool_t bVote = Is_VotePrompt(m_ePrompt);
	f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

	if (m_pPrompt->Get_SlotRect("RGV_Panel", fX, fY, fW, fH))
	{
		// 패널의 제목·설명 영역에 확인 또는 투표 문구를 배치한다.
		Draw_Centered(
			FONT_YOON,
			bEntry        ? TEXT_ENTER_GATE3
			: bBingoEntry ? TEXT_ENTER_BINGO
			: bExit       ? TEXT_EXIT_VOTE
			: bRestart    ? TEXT_RESTART_VOTE
						  : TEXT_PROGRESS,
			fX + fW * 0.5f,
			fY + 23.f,
			PROMPT_TITLE_PX,
			DirectX::Colors::White);

		const wchar_t* pAsk = bEntry        ? TEXT_ASK_ENTER_GATE3
							  : bBingoEntry ? TEXT_ASK_ENTER_BINGO
							  : bExit       ? TEXT_ASK_EXIT
							  : bRestart    ? TEXT_ASK_RESTART
											: TEXT_ASK_ADVANCE;

		if (!bVote)
		{
			Draw_Centered(FONT_YOON, pAsk, fX + fW * 0.5f, fY + 66.f, PROMPT_DESC_PX, DirectX::Colors::White);
		}
		else
		{
			const wstring_t strApplied = m_strProposer + (bEntry        ? TEXT_APPLIED_ENTER_GATE3
														  : bBingoEntry ? TEXT_APPLIED_ENTER_BINGO
														  : bExit       ? TEXT_APPLIED_EXIT
														  : bRestart    ? TEXT_APPLIED_RESTART
																		: TEXT_APPLIED_ADVANCE);

			Draw_Centered(
				FONT_YOON,
				strApplied.c_str(),
				fX + fW * 0.5f,
				fY + 56.f,
				PROMPT_DESC_PX,
				DirectX::Colors::White);
			Draw_Centered(FONT_YOON, pAsk, fX + fW * 0.5f, fY + 74.f, PROMPT_DESC_PX, DirectX::Colors::White);
		}
	}

	const wchar_t* pConfirm = bVote ? TEXT_ACCEPT : TEXT_CONFIRM;
	const wchar_t* pCancel = bVote ? TEXT_DECLINE : TEXT_CANCEL;

	if (m_pPrompt->Get_SlotRect("RGV_ConfirmButton", fX, fY, fW, fH))
	{
		Draw_Centered(FONT_YOON, pConfirm, fX + fW * 0.5f, fY + fH * 0.5f, PROMPT_BUTTON_PX, DirectX::Colors::White);
	}

	if (m_pPrompt->Get_SlotRect("RGV_CancelButton", fX, fY, fW, fH))
	{
		Draw_Centered(FONT_YOON, pCancel, fX + fW * 0.5f, fY + fH * 0.5f, PROMPT_BUTTON_PX, DirectX::Colors::White);
	}
}

// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Render
// secondsLeft가 유한하지 않은 경우 또는 secondsLeft 값이 0.f 이하인 경우 이 단계에서 반환한다. UILabelFont::Draw_Centered에 FONT_YOON, DirectX::Colors::White를 인자로 전달한다.
void CRaidGateProgressView::Render_AssemblyCountdown(const f32_t secondsLeft, const wchar_t* message)
{
	if (!std::isfinite(secondsLeft) || secondsLeft <= 0.f)
	{
		return;
	}

	const float2_t viewport = CGameInstance::Get().Get_ViewportSize();

	if (viewport.x <= 0.f || viewport.y <= 0.f)
	{
		return;
	}

	CUITextLayerScope HudText(UI_TEXT_LAYER::HUD);
	const f32_t scale = (std::min)(viewport.x / 1280.f, viewport.y / 720.f);
	const f32_t lineSpacing = CGameInstance::Get().Measure_Text(FONT_YOON, L"0").y;
	UILabelFont::Draw_Centered(
		FONT_YOON,
		message ? message
				: L"\uC7A0\uC2DC \uD6C4 \uB2E4\uC74C \uC9C0\uC810\uC73C\uB85C \uC774\uB3D9\uB429\uB2C8\uB2E4.",
		viewport.x * 0.5f,
		viewport.y * 0.72f,
		lineSpacing * scale * 0.625f,
		DirectX::Colors::White);

	const wstring countdown = std::to_wstring(static_cast<int>(std::ceil(secondsLeft))) + L"\uCD08";
	UILabelFont::Draw_Centered(
		FONT_YOON,
		countdown.c_str(),
		viewport.x * 0.5f,
		viewport.y * 0.755f,
		lineSpacing * scale * 0.7f,
		DirectX::Colors::Yellow);
}

// 대표 호출 위치 · CRaidGateProgressView::Initialize
// m_pPrompt가 null인 경우 이 단계에서 반환한다. m_pPrompt에 Set_SlotVisible를 전달한다. 이 단계에 사용하는 인자는 pSlot, bVisible이다.
void CRaidGateProgressView::Set_PromptVisible(const bool_t bVisible)
{
	// 판단 1. m_pPrompt의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pPrompt)
	{
		return;
	}

	for (const char* pSlot : PROMPT_SLOTS)
	{
		m_pPrompt->Set_SlotVisible(pSlot, bVisible);
	}
}

// 클릭을 INTENT로만 반환한다. 실제 Server 투표·복귀 요청은 호출 Level이 처리한다.
// 호출 위치 · CRaidGateProgressView::Update
Client::CRaidGateProgressView::INTENT CRaidGateProgressView::Update_Prompt()
{
	// 판단 1. m_pPrompt의 멤버 Get_ResolutionWidth에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pPrompt)
	{
		return INTENT::NONE;
	}

	// 확인창이 열려 있으면 gameplay 마우스를 해당 프레임에서 차단한다.
	CUIInputRouter& Router = CUIInputRouter::Get();
	Router.Claim_Mouse_This_Frame();

	const f32_t fRefWidth = m_pPrompt->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pPrompt->Get_ResolutionHeight();
	INTENT eIntent = INTENT::NONE;
	bool_t bPressed = false;

	for (const char* pSlot : {"RGV_ConfirmButton", "RGV_CancelButton"})
	{
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

		// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pPrompt->Get_SlotRect(pSlot, fX, fY, fW, fH))
		{
			continue;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fW, fH, fRefWidth, fRefHeight);

		m_pPrompt->Set_SlotTexture(pSlot, bHovered ? ART_BUTTON_HOVER : ART_BUTTON);

		if (bHovered && Router.Is_Clicked(fX, fY, fW, fH, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			bPressed = true;

			const bool_t bConfirm = 0 == strcmp(pSlot, "RGV_ConfirmButton");

			if (Is_VotePrompt(m_ePrompt))
			{
				eIntent = bConfirm ? INTENT::ACCEPT : INTENT::DECLINE;
			}
			else if (bConfirm)
			{
				eIntent = m_ePrompt == PROMPT::CONFIRM_ENTER_GATE3 ? INTENT::PROPOSE_ENTER_GATE3
						  : Is_ExitPrompt(m_ePrompt)               ? INTENT::PROPOSE_EXIT
						  : Is_RestartPrompt(m_ePrompt)            ? INTENT::PROPOSE_RESTART
																   : INTENT::PROPOSE_ADVANCE;
			}
		}
	}

	if (bPressed)
	{
		Close_Prompt();
	}

	return eIntent;
}

// 호출 위치 · CRaidGateProgressView::Update
Client::CRaidGateProgressView::INTENT CRaidGateProgressView::Update_Button()
{
	// 판단 1. m_pWidget의 멤버 Get_SlotRect에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pWidget || BUTTON::NONE == m_eButton || !m_bButtonEnabled)
	{
		return INTENT::NONE;
	}

	f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

	// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
	if (!m_pWidget->Get_SlotRect(SLOT_BUTTON, fX, fY, fW, fH))
	{
		return INTENT::NONE;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pWidget->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pWidget->Get_ResolutionHeight();
	const bool_t bHovered = Router.Is_Hovered(fX, fY, fW, fH, fRefWidth, fRefHeight);

	if (bHovered != m_bButtonHovered)
	{
		m_bButtonHovered = bHovered;
		m_pWidget->Set_SlotTexture(SLOT_BUTTON, bHovered ? ART_WIDGET_BUTTON_HOVER : ART_WIDGET_BUTTON);
	}

	if (!bHovered)
	{
		return INTENT::NONE;
	}

	Router.Claim_Mouse_This_Frame();

	if (!Router.Is_Clicked(fX, fY, fW, fH, fRefWidth, fRefHeight))
	{
		return INTENT::NONE;
	}

	Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);

	switch (m_eButton)
	{
	case BUTTON::ENTER_GATE3:
		Open_Prompt(PROMPT::CONFIRM_ENTER_GATE3, wstring_t());
		return INTENT::NONE;
	case BUTTON::RESTART:
		Open_Prompt(PROMPT::CONFIRM_RESTART, wstring_t());
		return INTENT::NONE;
	case BUTTON::LEAVE:
		Open_Prompt(PROMPT::CONFIRM_EXIT, wstring_t());
		return INTENT::NONE;
	case BUTTON::ENTER_BINGO:
	case BUTTON::PROGRESS:
		Open_Prompt(PROMPT::CONFIRM_ADVANCE, wstring_t());
		return INTENT::NONE;
	case BUTTON::EXIT:
		return INTENT::EXIT;
	default:
		return INTENT::NONE;
	}
}

// 호출 위치 · CRaidGateProgressView::Render_Text
// m_eButton의 BUTTON::ENTER_GATE3 분기는 TEXT_ENTER_GATE3로 대응한다.
const wchar_t* CRaidGateProgressView::Button_Text() const
{
	// 판단 1. 별도 분기가 없는 값은 L""를 반환한다.
	switch (m_eButton)
	{
	case BUTTON::ENTER_GATE3:
		return TEXT_ENTER_GATE3;
	case BUTTON::ENTER_BINGO:
		return TEXT_ENTER_BINGO;
	case BUTTON::RESTART:
		return TEXT_RESTART;
	case BUTTON::LEAVE:
		return TEXT_EXIT;
	case BUTTON::PROGRESS:
		return TEXT_PROGRESS;
	case BUTTON::EXIT:
		return TEXT_EXIT;
	default:
		return L"";
	}
}

// 소유 Level의 Layer_UI에 두 레이아웃을 준비하고 처음에는 투표창·버튼을 감춘다.
// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
void CRaidGateProgressView::Initialize(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const uint32_t iOwnerLevelIndex)
{
	m_pWidget = std::make_unique<CUILayoutRuntime>(
		pDevice,
		pContext,
		iOwnerLevelIndex,
		TEXT("Layer_UI"),
		L"UI/RaidGateProgress/RaidGateProgress_Layout.json");
	m_pPrompt = std::make_unique<CUILayoutRuntime>(
		pDevice,
		pContext,
		iOwnerLevelIndex,
		TEXT("Layer_UI"),
		L"UI/RaidGateProgress/RaidGateVote_Layout.json");
	Set_PromptVisible(false);
	Set_Progress(0u, 0u);
	Set_Button(BUTTON::NONE, false);
}
NS_END
