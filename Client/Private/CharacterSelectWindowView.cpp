#include "CharacterSelectWindowView.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include <DirectXColors.h>
#include "ActorCatalog.h"
#include "Character.h"
#include "CustomizingView.h"
#include "CharacterCatalog.h"
#include "CharacterPortraitRenderer.h"
#include "CharacterRoster.h"
#include "CharacterSelectionState.h"
#include "EquipmentPresentationCatalog.h"
#include "EquipmentPresentationService.h"
#include "GameInstance.h"
#include "ImGuiLayer.h"
#include "ItemCatalog.h"
#include "LevelTransitionService.h"
#include "UISoundPlayer.h"
#include "Network/PacketMessages.h"
#include "Loading_Character.h"
#include "PlayerSkillCatalog.h"
#include "UIInputRouter.h"
#include "UILabelFont.h"
#include "UILayoutRuntime.h"
#include <cstdio>

/* Every slot in CharacterSelectWindow_Layout.json that carries real art, in document
   order. The *TextBox / *LabelBox markers (authored tint alpha 0) stay out -- RenderText
   only reads their rects. */
static constexpr const char* MAIN_ART_SLOTS[] = {
	"CharSel_Wallpaper",
	"CharSel_FooterBg",
	"CharSel_CardSlot_0",
	"CharSel_CardSlot_1",
	"CharSel_CardSlot_2",
	"CharSel_CardSlot_3",
	"CharSel_CardSlot_4",
	"CharSel_CardSlot_5",
	"CharSel_StartButton",
	"CharSel_ServerBackIcon",
	"CharSel_RenameIcon",
	"CharSel_OptionIcon",
};
static constexpr const char* CARD_ICON_SLOTS[] = {
	"CharSel_CardIcon_0",
	"CharSel_CardIcon_1",
	"CharSel_CardIcon_2",
	"CharSel_CardIcon_3",
	"CharSel_CardIcon_4",
	"CharSel_CardIcon_5",
};
static constexpr const char* RENAME_DIALOG_SLOTS[] = {
	"CharSel_RenamePanel",
	"CharSel_RenameTextBox",
	"CharSel_RenameConfirm",
	"CharSel_RenameCancel",
};

static constexpr int32_t CARD_COUNT = 6;
static constexpr f32_t STAGE_SCALE = 2.f / 3.f;

/* The seated characters, one portrait slot per card (CharSel_StagePortrait_N sit between the
   wallpaper and the footer, so the footer gradient fades their feet into the card bar). */
static constexpr const char* STAGE_PORTRAIT_SLOTS[] = {
	"CharSel_StagePortrait_0",
	"CharSel_StagePortrait_1",
	"CharSel_StagePortrait_2",
	"CharSel_StagePortrait_3",
	"CharSel_StagePortrait_4",
	"CharSel_StagePortrait_5",
};
static const wstring_t STAGE_LAYER_TAG = TEXT("Layer_CharacterSelectStage");
/* Full-body framing: a level camera at chest height, 4 m out with a 30 degree FOV, covers
   about 2.15 m of height, so the feet land on the slot's bottom edge. */
static constexpr f32_t STAGE_CAMERA_METRES = 4.f;
static constexpr f32_t STAGE_CAMERA_HEIGHT = 1.f;
static constexpr f32_t STAGE_FOV_DEGREES = 30.f;
/* Once one card is picked the others step back into the shade. */
static const float4_t STAGE_UNSELECTED_TINT{0.55f, 0.55f, 0.55f, 1.f};

/* Stage events go to Client/Default/CharacterSelectStage.user.log beside the startup log, so a
   card that never shows its character says why without a debugger attached. */
// 대표 호출 위치 · CCharacterSelectWindowView::Update_Stage
// 0u 값이 iLength와 같은 경우 또는 iLength 값이 MAX_PATH 이상인 경우 이 단계에서 반환한다.
static void Write_StageLog(const string& strLine)
{
	OutputDebugStringA(("[CharacterSelectWindow] " + strLine + "\n").c_str());
	wchar_t szModule[MAX_PATH] = {};
	const DWORD iLength = GetModuleFileNameW(nullptr, szModule, MAX_PATH);

	if (0u == iLength || iLength >= MAX_PATH)
	{
		return;
	}

	const std::filesystem::path Path = std::filesystem::path(szModule).parent_path().parent_path().parent_path() /
									   L"Default" / L"CharacterSelectStage.user.log";
	ofstream Output(Path, std::ios::binary | std::ios::app);

	if (!Output)
	{
		return;
	}

	SYSTEMTIME Time{};

	GetLocalTime(&Time);
	char_t szStamp[32] = {};
	(void)sprintf_s(szStamp, "%02u:%02u:%02u ", Time.wHour, Time.wMinute, Time.wSecond);
	Output << szStamp << strLine << "\n";
}

// 대표 호출 위치 · CCharacterSelectWindowView::Update_Stage
// HRESULT를 8자리 16진수 문자열로 변환해 실패 코드를 그대로 확인하게 한다.
static string Hr_Text(const HRESULT hResult)
{
	char_t szText[16] = {};
	(void)sprintf_s(szText, "0x%08lX", static_cast<unsigned long>(hResult));

	return szText;
}

/* The stance a freshly admitted character stands in, as Model View resolves it: without it
   the stance classes keep no idle of their own. */
// 호출 위치 · CCharacterSelectWindowView::Spawn_StageCharacter (eClass에 Desc.eCharacterClass 전달)
// eClass가 CHARACTER_CLASS_ID::LANCE_MASTER인 분기에서는 PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR를 반환한다. CHARACTER_CLASS_ID::WARLORD 분기의 결과는 PLAYER_STANCE_ID::WARLORD_NORMAL다.
static LostArk::Shared::PLAYER_STANCE_ID Stage_Stance(const CHARACTER_CLASS_ID eClass)
{
	switch (eClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
	case CHARACTER_CLASS_ID::WARLORD:
		return PLAYER_STANCE_ID::WARLORD_NORMAL;
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN;
	default:
		return PLAYER_STANCE_ID::NONE;
	}
}

/* "game start" with no seated card selected: the source's disabled state is a darker plate
   of the same art. */
static const float4_t START_DISABLED_TINT{0.45f, 0.45f, 0.45f, 1.f};
static const float4_t TINT_NORMAL{1.f, 1.f, 1.f, 1.f};

/* Gold class symbol per card class (the retail card's ClassIcon_gold, same family). */
// 호출 위치 · CCharacterSelectWindowView::Update_Cards
// 열거값을 CHARACTER_CLASS_ID::WARLORD → "UI/CharacterInfo/class_warlord.png", CHARACTER_CLASS_ID::LANCE_MASTER → "UI/CharacterInfo/class_lancemaster.png" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
static const char* Class_IconPath(const CHARACTER_CLASS_ID eClass)
{
	// 판단 1. eClass의 각 값에 대응하는 문자열을 여기서 선택한다. CHARACTER_CLASS_ID::WARLORD에는
	// "UI/CharacterInfo/class_warlord.png"이 대응한다.
	switch (eClass)
	{
	case CHARACTER_CLASS_ID::WARLORD:
		return "UI/CharacterInfo/class_warlord.png";
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "UI/CharacterInfo/class_lancemaster.png";
	case CHARACTER_CLASS_ID::ARTIST:
		return "UI/CharacterInfo/class_artist.png";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "UI/ClassSelect/GuardianKnight/IdentitySymbol.png";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "UI/CharacterInfo/class_dimensionmaster.png";
	case CHARACTER_CLASS_ID::SLAYER:
		return "UI/CharacterInfo/class_slayer.png";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "UI/CharacterInfo/class_gunslinger.png";
	default:
		return "UI/Common/White1x1.png";
	}
}

/* Class names as the card's class_txt shows them (EFTable_GameMsg class names). */
// 호출 위치 · CCharacterSelectWindowView::RenderText (eClass에 Entry.eCharacterClass 전달)
// 선택한 직업 열거값을 표시용 와이드 문자열로 바꾼다.
static const wchar_t* Class_Name(const CHARACTER_CLASS_ID eClass)
{
	// 판단 1. 대응 항목이 없으면 빈 문자열이다.

	switch (eClass)
	{
	case CHARACTER_CLASS_ID::WARLORD:
		return L"\xC6CC\xB85C\xB4DC";
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return L"\xCC3D\xC220\xC0AC";
	case CHARACTER_CLASS_ID::ARTIST:
		return L"\xB3C4\xD654\xAC00";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return L"\xAC00\xB514\xC5B8\xB098\xC774\xD2B8";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return L"\xCC28\xC6D0\xC220\xC0AC";
	case CHARACTER_CLASS_ID::SLAYER:
		return L"\xC2AC\xB808\xC774\xC5B4";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return L"\xAC74\xC2AC\xB9C1\xC5B4";
	default:
		return L"";
	}
}

// 대표 호출 위치 · CCharacterSelectWindowView::RenderText (strUtf8에 Entry.strNickname 전달)
// CP_UTF8 코드 페이지 기준으로 입력을 UTF-16으로 변환한다. 먼저 필요한 출력 길이를 구한 뒤 같은 변환기로 버퍼를 채운다.
static wstring Utf8_ToWide(const string& strUtf8)
{
	// 판단 1. strUtf8에서 처리할 원소가 하나도 없을 때 반환할 값은 {}이다. 이 경우 순회를 시작할 필요가 없다.
	if (strUtf8.empty())
	{
		return {};
	}

	const int iLength = MultiByteToWideChar(
		CP_UTF8,
		MB_ERR_INVALID_CHARS,
		strUtf8.data(),
		static_cast<int>(strUtf8.size()),
		nullptr,
		0);

	if (iLength <= 0)
	{
		return {};
	}

	wstring strWide(static_cast<size_t>(iLength), L' ');

	if (iLength != MultiByteToWideChar(
					   CP_UTF8,
					   MB_ERR_INVALID_CHARS,
					   strUtf8.data(),
					   static_cast<int>(strUtf8.size()),
					   strWide.data(),
					   iLength))
	{
		return {};
	}

	return strWide;
}

// 호출 위치 · CCharacterSelectWindowView::Update_RenameDialog
// CP_UTF8 코드 페이지 기준으로 입력을 바이트 문자열로 변환한다. 먼저 필요한 출력 길이를 구한 뒤 같은 변환기로 버퍼를 채운다.
static string Wide_ToUtf8(const wstring& strWide)
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 {}를 돌려준다.
	if (strWide.empty())
	{
		return {};
	}

	const int iLength = WideCharToMultiByte(
		CP_UTF8,
		WC_ERR_INVALID_CHARS,
		strWide.data(),
		static_cast<int>(strWide.size()),
		nullptr,
		0,
		nullptr,
		nullptr);

	if (iLength <= 0)
	{
		return {};
	}

	string strUtf8(static_cast<size_t>(iLength), ' ');

	if (iLength != WideCharToMultiByte(
					   CP_UTF8,
					   WC_ERR_INVALID_CHARS,
					   strWide.data(),
					   static_cast<int>(strWide.size()),
					   strUtf8.data(),
					   iLength,
					   nullptr,
					   nullptr))
	{
		return {};
	}

	return strUtf8;
}

// 대표 호출 위치 · CCharacterSelectWindowView::RenderText
// 카드 순번을 CharSel_CardSlot_ 형식의 레이아웃 슬롯 ID에 붙여 선택창 카드를 식별한다.
static string Card_SlotId(const int32_t iCard)
{
	char_t szSlot[64] = {};
	(void)sprintf_s(szSlot, "CharSel_CardSlot_%d", iCard);

	return szSlot;
}

NS_BEGIN(Client)
// 생성 직후 선택창의 슬롯을 전부 숨긴다. 이후 실제 로스터에 해당하는 슬롯만 표시할 수 있다.
// 생성 위치 · CLobbyScreens::Initialize(LobbyScreens.cpp)에서 이 형식의 소유 객체를 생성한다.
CCharacterSelectWindowView::CCharacterSelectWindowView(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iOwnerLevelIndex)
	: m_pDevice(pDevice), m_pContext(pContext), m_pView(
													std::make_unique<CUILayoutRuntime>(
														pDevice,
														pContext,
														iOwnerLevelIndex,
														TEXT("Layer_UI"),
														L"UI/CharacterSelect/CharacterSelectWindow_Layout.json"))
{
	/* A CUI_Sprite is visible from construction; this window starts closed. */
	Hide_AllSlots();
}

CCharacterSelectWindowView::~CCharacterSelectWindowView() = default;

// true 값을 m_isOpen에 기록한다. CCharacterSelectionState가 관리하는 상태의 조회를 Get_ActiveCharacterId에 맡긴다.
void CCharacterSelectWindowView::Open()
{
	m_isOpen = true;
	m_bStageRequested = true;
	m_hasJustOpened = true;
	m_eIntent = INTENT::NONE;

	const string activeId = CCharacterSelectionState::Get_ActiveCharacterId();
	const auto& roster = CCharacterRoster::Get_Entries();

	for (size_t slot = 0; !activeId.empty() && slot < roster.size(); ++slot)
	{
		if (roster[slot].strCharacterId == activeId)
		{
			m_iSelectedCard = static_cast<int32_t>(slot);
			break;
		}
	}
}

// m_hasJustOpened를 false로 되돌린다.
void CCharacterSelectWindowView::Close()
{
	Close_RenameDialog();
	m_isOpen = false;
	m_hasJustOpened = false;
	m_iHoveredCard = -1;
	Hide_AllSlots();
}

// INTENT::NONE 값을 m_eIntent에 기록한다.
CCharacterSelectWindowView::INTENT CCharacterSelectWindowView::Consume_Intent()
{
	const INTENT eIntent = m_eIntent;

	m_eIntent = INTENT::NONE;

	return eIntent;
}

// 선택된 로스터 슬롯의 직업·닉네임·외형과 캐릭터 ID를 출력한다.
void CCharacterSelectWindowView::Get_StartCharacter(
	CHARACTER_CLASS_ID& outClass, string& outNickname, string& outAppearanceJson, string& outCharacterId) const
{
	// 판단 1. 선택이 없거나 빈 슬롯이면 출력값을 초기화한다.
	const vector<CHARACTER_ROSTER_ENTRY>& Roster = CCharacterRoster::Get_Entries();

	if (m_iSelectedCard < 0 || !CCharacterRoster::Is_Occupied(static_cast<size_t>(m_iSelectedCard)))
	{
		outClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
		outNickname.clear();
		outAppearanceJson.clear();
		outCharacterId.clear();
		return;
	}

	outClass = Roster[static_cast<size_t>(m_iSelectedCard)].eCharacterClass;
	outNickname = Roster[static_cast<size_t>(m_iSelectedCard)].strNickname;
	outAppearanceJson = Roster[static_cast<size_t>(m_iSelectedCard)].strAppearanceJson;
	outCharacterId = Roster[static_cast<size_t>(m_iSelectedCard)].strCharacterId;
}

// 직접 호출 · CLobbyScreens::Update_CharacterSelectWindow(LobbyScreens.cpp)
// m_pView가 null인 경우 이 단계에서 반환한다. bInputBlocked 값을 m_wasInputBlocked에 기록한다. Update_Cards에 bAcceptClicks를 인자로 전달한다.
void CCharacterSelectWindowView::Update(f32_t fTimeDelta, const bool_t bInputBlocked)
{
	(void)fTimeDelta;

	if (nullptr == m_pView)
	{
		return;
	}

	/* Open or the explicit return Loading requests preparation. A closed initial Lobby
	   remains cheap; an already-started window job can still settle after Close. */
	Update_Stage();

	if (!m_isOpen)
	{
		return;
	}

	/* Modal semantics: the pointer belongs to this window for the whole frame it is
	   open (its wallpaper covers the screen), so the Lobby buttons underneath never
	   see hover or click. */
	CUIInputRouter& Router = CUIInputRouter::Get();
	Router.Claim_Mouse_This_Frame();

	const bool_t wasJustOpened = m_hasJustOpened;

	m_hasJustOpened = false;

	/* ESC returns to the Lobby (the server-select screen), mirroring the source's own exit
	   gesture. The rename dialog reads its own ESC from the typed-character stream. */
	const bool_t isEscapeDown = GetForegroundWindow() == g_hWnd && CUIInputRouter::Get().Is_ShortcutKeyDown(VK_ESCAPE);

	const bool_t escapePressed = isEscapeDown && !m_wasEscapeDown;

	m_wasEscapeDown = isEscapeDown;

	/* The options window updates first, so the press that closes it arrives here with the
	block already lifted; last frame's block keeps that same press from closing this too. */
	const bool_t bBlockedRecently = bInputBlocked || m_wasInputBlocked;

	m_wasInputBlocked = bInputBlocked;

	if (escapePressed && !bBlockedRecently && !m_isRenameOpen)
	{
		m_eIntent = INTENT::CLOSE;
		return;
	}

	// 판단 1. MAIN_ART_SLOTS에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const char* pSlotId : MAIN_ART_SLOTS)
	{
		m_pView->Set_SlotVisible(pSlotId, true);
	}

	const bool_t bAcceptClicks = !bInputBlocked && !wasJustOpened && !m_isRenameOpen;

	Update_Cards(bAcceptClicks);
	Update_IconButtons(bAcceptClicks);
	Update_RenameDialog();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();

	/* "game start": live once a seated card is selected; dimmed and inert otherwise. */
	{
		const bool_t bEnabled = m_iSelectedCard >= 0;
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;
		const bool_t isHovered = bEnabled && bAcceptClicks &&
								 m_pView->Get_SlotRect("CharSel_StartButton", fX, fY, fW, fH) &&
								 Router.Is_Hovered(fX, fY, fW, fH, fRefWidth, fRefHeight);

		m_pView->Set_SlotTintMultiplier("CharSel_StartButton", bEnabled ? TINT_NORMAL : START_DISABLED_TINT);
		m_pView->Set_SlotTexture(
			"CharSel_StartButton",
			isHovered ? "UI/CharacterSelect/charsel_start_btn_hover.png" : "");

		if (isHovered && Router.Is_Clicked(fX, fY, fW, fH, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			m_eIntent = INTENT::START_CHARACTER;
		}
	}

	/* Server select (back). */
	{
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

		if (m_pView->Get_SlotRect("CharSel_ServerBackIcon", fX, fY, fW, fH))
		{
			/* The label under the icon clicks too -- one merged hit rect covering both. */
			f32_t fLX = fX, fLY = fY, fLW = fW, fLH = fH;
			f32_t fBX = 0.f, fBY = 0.f, fBW = 0.f, fBH = 0.f;

			if (m_pView->Get_SlotRect("CharSel_ServerBackLabelBox", fBX, fBY, fBW, fBH))
			{
				fLX = (std::min)(fX, fBX);
				fLY = (std::min)(fY, fBY);
				fLW = (std::max)(fX + fW, fBX + fBW) - fLX;
				fLH = (std::max)(fY + fH, fBY + fBH) - fLY;
			}

			const bool_t isHovered = bAcceptClicks && Router.Is_Hovered(fLX, fLY, fLW, fLH, fRefWidth, fRefHeight);

			m_pView->Set_SlotTexture(
				"CharSel_ServerBackIcon",
				isHovered ? "UI/CharacterSelect/charsel_server_back_icon_hover.png" : "");

			if (isHovered && Router.Is_Clicked(fLX, fLY, fLW, fLH, fRefWidth, fRefHeight))
			{
				Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
				m_eIntent = INTENT::CLOSE;
			}
		}
	}
}

// m_isOpen 조건이 꺼진 경우 또는 m_pView가 null인 경우 이 단계에서 반환한다. m_pView->Set_SlotRect에 pSlotId, fDrawX, fY를 인자로 전달한다.
void CCharacterSelectWindowView::Render_Portraits()
{
	if (!m_isOpen || nullptr == m_pView)
	{
		return;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();

	for (int32_t i = 0; i < STAGE_COUNT; ++i)
	{
		const char* pSlotId = STAGE_PORTRAIT_SLOTS[i];
		const shared_ptr<CCharacter> pCharacter = m_StageCharacters[i].lock();
		STAGE_RECT& Authored = m_StageSlotRects[i];

		if (!Authored.bValid)
		{
			Authored.bValid = m_pView->Get_SlotRect(pSlotId, Authored.fX, Authored.fY, Authored.fW, Authored.fH);
		}

		if (nullptr == pCharacter || !Authored.bValid)
		{
			m_pView->Set_SlotVisible(pSlotId, false);
			continue;
		}

		const f32_t fX = Authored.fX, fY = Authored.fY, fW = Authored.fW, fH = Authored.fH;

		/* The Guardian Knight's halberd reaches far to the left and would cover the card
		neighbour's character. Its portrait is cropped at its own card's left panel edge (halfway
		across the gap to the previous card); the right side is left as it is. The texture keeps
		its full width so the character does not move: only the drawn rect and UV window shrink. */
		f32_t fDrawX = fX, fDrawW = fW, fCropU = 0.f;
		const vector<CHARACTER_ROSTER_ENTRY>& Roster = CCharacterRoster::Get_Entries();
		f32_t fCardX = 0.f, fCardY = 0.f, fCardW = 0.f, fCardH = 0.f;
		f32_t fPrevX = 0.f, fPrevY = 0.f, fPrevW = 0.f, fPrevH = 0.f;

		if (i > 0 && static_cast<size_t>(i) < Roster.size() &&
			LostArk::Shared::CHARACTER_CLASS_ID::GUARDIANKNIGHT == Roster[static_cast<size_t>(i)].eCharacterClass &&
			m_pView->Get_SlotRect(Card_SlotId(i), fCardX, fCardY, fCardW, fCardH) &&
			m_pView->Get_SlotRect(Card_SlotId(i - 1), fPrevX, fPrevY, fPrevW, fPrevH))
		{
			const f32_t fBoundary = fCardX - (fCardX - (fPrevX + fPrevW)) * 0.5f;

			if (fBoundary > fX && fBoundary < fX + fW)
			{
				fCropU = (fBoundary - fX) / fW;
				fDrawX = fBoundary;
				fDrawW = fX + fW - fBoundary;
			}
		}

		/* The target is the slot in real pixels, so nothing is stretched. */
		const uint32_t iWidth = static_cast<uint32_t>(fW * vViewport.x / fRefWidth);
		const uint32_t iHeight = static_cast<uint32_t>(fH * vViewport.y / fRefHeight);

		if (nullptr == m_pStagePortraits[i])
		{
			m_pStagePortraits[i] = std::make_unique<CCharacterPortraitRenderer>(m_pDevice, m_pContext);
		}

		CCharacterPortraitRenderer::CAMERA Camera{};
		Camera.fDistance = STAGE_CAMERA_METRES;
		Camera.fEyeHeight = STAGE_CAMERA_HEIGHT;
		Camera.fLookHeight = STAGE_CAMERA_HEIGHT;
		Camera.fFovDegrees = STAGE_FOV_DEGREES;

		// 판단 1. Set_SlotRect 호출에 필요한 m_pStagePortraits의 조건을 먼저 확인한다. S_OK !=
		// m_pStagePortraits[i]->Render(pCharacter, iWidth, iHeight, Camera, 0u, 0u)인 경우에는 다음 항목으로 넘어간다.
		if (S_OK != m_pStagePortraits[i]->Render(pCharacter, iWidth, iHeight, Camera, 0u, 0u))
		{
			m_pView->Set_SlotVisible(pSlotId, false);
			continue;
		}

		m_pView->Set_SlotRect(pSlotId, fDrawX, fY, fDrawW, fH);
		m_pView->Set_SlotUVWindow(pSlotId, fCropU, 0.f, 1.f - fCropU, 1.f);
		m_pView->Set_SlotTextureSRV(pSlotId, m_pStagePortraits[i]->Get_SRV());
		m_pView->Set_SlotTintMultiplier(
			pSlotId,
			(m_iSelectedCard < 0 || m_iSelectedCard == i) ? TINT_NORMAL : STAGE_UNSELECTED_TINT);
		m_pView->Set_SlotVisible(pSlotId, true);
	}
}

void CCharacterSelectWindowView::Release_Stage()
{
	if (nullptr != m_pStageAssets && m_pStageAssets->Is_Preparing())
	{
		m_pStageAssets->Cancel_AsyncPreparation();
		HRESULT hResult = S_OK;
		string strStatus;
		(void)m_pStageAssets->Poll_AsyncPreparation(false, hResult, strStatus);
	}

	m_iStagePreparingIndex = -1;
	m_bStageRequested = false;
	m_bStageCatalogsReady = false;

	// 판단 1. m_pStageEquipmentPresentation, m_pStageEquipmentCatalog의 참조를 해제한다. m_bStageFailed[i]를 false로 되돌린다.
	if (m_pStageEquipmentPresentation)
	{
		m_pStageEquipmentPresentation->On_LevelChanged();
	}

	m_pStageEquipmentPresentation.reset();
	m_pStageEquipmentCatalog.reset();
	m_bStageEquipmentCatalogLoadAttempted = false;

	for (int32_t i = 0; i < STAGE_COUNT; ++i)
	{
		if (const auto character = m_StageCharacters[i].lock())
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(ETOUI(LEVEL::LOBBY), STAGE_LAYER_TAG, character);
		}

		m_StageCharacters[i].reset();
		m_bStageFailed[i] = false;
	}
}

bool CCharacterSelectWindowView::Has_StageWork() const
{
	if (m_pStageAssets && m_pStageAssets->Is_Preparing())
	{
		return true;
	}

	// 판단 1. m_bStageRequested 조건이 꺼진 경우 또는 CLevelTransitionService::Is_Pending 검사를 통과한 경우 false를 반환한다.
	if (!m_bStageRequested || CLevelTransitionService::Is_Pending())
	{
		return false;
	}

	for (int32_t slot = 0; slot < STAGE_COUNT; ++slot)
	{
		if (CCharacterRoster::Is_Occupied(static_cast<size_t>(slot)) && !m_bStageFailed[slot] &&
			m_StageCharacters[slot].expired())
		{
			return true;
		}
	}

	return false;
}

// 캐릭터 선택 무대가 이미 요청됐거나 무대 에셋을 준비 중이면 선택창을 닫을 때 해제할 작업이 있다고 판단한다.
bool CCharacterSelectWindowView::Has_StageToRelease() const
{
	return m_bStageRequested || (m_pStageAssets && m_pStageAssets->Is_Preparing());
}

// pOwner 값을 m_pEntryPreparationOwner에 기록한다.
void CCharacterSelectWindowView::Begin_EntryPreparation(const CLevel_Loading* pOwner)
{
	Close();
	Release_Stage();
	m_pEntryPreparationOwner = pOwner;
	m_bStageRequested = true;
	m_iEntryPreparationStartedMs = GetTickCount64();
}

HRESULT CCharacterSelectWindowView::Advance_EntryPreparation(string& outStatus, f32_t& outProgress)
{
	// 판단 1. outStatus를 증가시키고 순환해 0이 되면 한 번 더 증가시켜 유효한 세대 번호를 유지한다.
	if (!m_pEntryPreparationOwner)
	{
		outStatus = "Character selection preparation was not started.";
		return E_UNEXPECTED;
	}

	if (GetTickCount64() - m_iEntryPreparationStartedMs >= 300000u)
	{
		outStatus = "Character selection preparation timed out; saved slots are preserved.";
		return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
	}

	Update_Stage();
	size_t ready = 0u;
	const auto& roster = CCharacterRoster::Get_Entries();

	for (size_t slot = 0; slot < roster.size() && slot < STAGE_COUNT; ++slot)
	{
		if (!CCharacterRoster::Is_Occupied(slot))
		{
			continue;
		}

		if (m_bStageFailed[slot])
		{
			outStatus = "Character selection card " + std::to_string(slot) +
						" could not prepare its saved appearance; saved slots are preserved.";
			return E_FAIL;
		}

		if (!m_StageCharacters[slot].expired())
		{
			++ready;
		}
	}

	const size_t total = CCharacterRoster::Get_CharacterCount();
	outProgress = total == 0u ? 1.f : static_cast<f32_t>(ready) / static_cast<f32_t>(total);
	outStatus = "Character selection models and avatars: " + std::to_string(ready) + "/" + std::to_string(total);

	return ready == total ? S_OK : E_PENDING;
}

// 직접 호출 · CLevel_Loading::Recover_FromFailure(Level_Loading.cpp)
// m_pEntryPreparationOwner 값이 pOwner와 다른 경우 이 단계에서 반환한다. m_pStageAssets를 초기화해 이 객체가 보유한 값을 해제한다.
void CCharacterSelectWindowView::End_EntryPreparation(const CLevel_Loading* pOwner, const bool_t succeeded)
{
	// A Retry creates its next Loading before the old one is destroyed. Only the
	// exact owner may end the job, so the old destructor cannot cancel its successor.
	// 판단 1. m_pEntryPreparationOwner 갱신에 필요한 m_pEntryPreparationOwner의 조건을 먼저 확인한다.
	// m_pEntryPreparationOwner != pOwner인 경우에는 이 호출을 끝낸다.
	if (m_pEntryPreparationOwner != pOwner)
	{
		return;
	}

	m_pEntryPreparationOwner = nullptr;

	if (!succeeded)
	{
		// The existing service cancels I/O and bounds its join before target resources
		// are rolled back. No worker may commit into the recovery attempt's Lobby.
		m_pStageAssets.reset();
		Release_Stage();
	}
}

// m_isOpen 조건이 꺼진 경우 또는 m_pView가 null인 경우 이 단계에서 반환한다. DrawCentered에 L"\xC2E0\xADDC \xCE90\xB9AD\xD130 \xC0DD\xC131", fX, fY를 인자로 전달한다.
void CCharacterSelectWindowView::RenderText()
{
	if (!m_isOpen || nullptr == m_pView)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewportSize.x / m_pView->Get_ResolutionWidth();
	const f32_t fScaleY = vViewportSize.y / m_pView->Get_ResolutionHeight();
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	const auto DrawCentered =
		[&](const wchar_t* pText, f32_t fX, f32_t fY, f32_t fW, f32_t fH, f32_t fTextHeightRatio, FXMVECTOR vColor)
	{
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pText);

		const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fH * fTextHeightRatio / vMeasured.y) : 1.f;
		const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fW * 0.92f / vMeasured.x) : 1.f;
		const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pText,
			float2_t((fX + fW * 0.5f) * fScaleX, (fY + fH * 0.5f) * fScaleY),
			vColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * fUiScale);
	};

	/* Retail px on the 1920 stage, through the baked label font so small text stays sharp.
	   fPivotX 0 draws from fX, 0.5 centres on it; fY is the text's top. */
	const auto DrawLabel = [&](const wchar_t* pText,
							   const wstring_t& strFamily,
							   const f32_t fRetailPx,
							   const f32_t fX,
							   const f32_t fY,
							   const f32_t fPivotX,
							   FXMVECTOR vColor)
	{
		f32_t fTextScale = 1.f;
		const wstring_t strFont = UILabelFont::Resolve(strFamily, fRetailPx * STAGE_SCALE * fUiScale, fTextScale);
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(strFont, pText);
		CGameInstance::Get().Draw_Text(
			strFont,
			pText,
			float2_t(std::round(fX * fScaleX - vMeasured.x * fTextScale * fPivotX), std::round(fY * fScaleY)),
			vColor,
			0.f,
			float2_t(0.f, 0.f),
			fTextScale);
	};

	f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;
	const vector<CHARACTER_ROSTER_ENTRY>& Roster = CCharacterRoster::Get_Entries();

	for (int32_t i = 0; i < CARD_COUNT; ++i)
	{
		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(Card_SlotId(i), fX, fY, fW, fH))
		{
			continue;
		}

		if (CCharacterRoster::Is_Occupied(static_cast<size_t>(i)))
		{
			/* CharacterSelectListRenderer: class_txt $YG760 12 #969696 at (55,0), name_txt
			   $YoonGasiIIM 16 #ffffff at (55,19), in card stage px. */
			const CHARACTER_ROSTER_ENTRY& Entry = Roster[static_cast<size_t>(i)];

			DrawLabel(
				Class_Name(Entry.eCharacterClass),
				TEXT("Font_YG760"),
				12.f,
				fX + 55.f * STAGE_SCALE,
				fY + 3.f * STAGE_SCALE,
				0.f,
				XMVectorSet(150.f / 255.f, 150.f / 255.f, 150.f / 255.f, 1.f));

			const wstring strName = Utf8_ToWide(Entry.strNickname);

			DrawLabel(
				strName.c_str(),
				TEXT("Font_YoonGasiIIM"),
				16.f,
				fX + 55.f * STAGE_SCALE,
				fY + 21.f * STAGE_SCALE,
				0.f,
				Colors::White);
			continue;
		}

		// "new character" on every empty card -- new_txt is plain white ($YoonGasiIIM 18px) in
		// every renderer state; only the plate glows on hover.
		const bool_t isHovered = (i == m_iHoveredCard);

		DrawCentered(
			L"\xC2E0\xADDC \xCE90\xB9AD\xD130 \xC0DD\xC131",
			fX,
			fY,
			fW,
			fH,
			0.30f,
			isHovered ? XMVectorSet(1.f, 235.f / 255.f, 170.f / 255.f, 1.f)
					  : XMVectorSet(200.f / 255.f, 200.f / 255.f, 205.f / 255.f, 1.f));
	}

	// "game start" -- dimmed with its disabled plate until a seated card is selected.
	if (m_pView->Get_SlotRect("CharSel_StartButton", fX, fY, fW, fH))
	{
		DrawCentered(
			L"\xAC8C\xC784 \xC2DC\xC791",
			fX,
			fY,
			fW,
			fH,
			0.42f,
			m_iSelectedCard >= 0 ? XMVectorSet(1.f, 1.f, 1.f, 1.f)
								 : XMVectorSet(150.f / 255.f, 140.f / 255.f, 120.f / 255.f, 1.f));
	}

	// "server select" under the back arrow.
	if (m_pView->Get_SlotRect("CharSel_ServerBackLabelBox", fX, fY, fW, fH))
	{
		DrawCentered(
			L"\xC11C\xBC84 \xC120\xD0DD",
			fX,
			fY,
			fW,
			fH,
			0.75f,
			XMVectorSet(220.f / 255.f, 220.f / 255.f, 225.f / 255.f, 1.f));
	}

	// Seated count at the card bar's right edge, like the reference's "5 / 6".
	if (m_pView->Get_SlotRect("CharSel_SlotCountTextBox", fX, fY, fW, fH))
	{
		const wstring strCount = std::to_wstring(CCharacterRoster::Get_CharacterCount()) + L" / 6";

		DrawCentered(
			strCount.c_str(),
			fX,
			fY,
			fW,
			fH,
			0.75f,
			XMVectorSet(190.f / 255.f, 190.f / 255.f, 195.f / 255.f, 1.f));
	}

	/* Icon captions: $YG760 14 centred in the button's 100 px caption box; #7b7b7b while
	   disabled (pcselect.button_change_name, characterselect.fla_preference). */
	if (m_pView->Get_SlotRect("CharSel_RenameLabelBox", fX, fY, fW, fH))
	{
		DrawLabel(
			L"\xCE90\xB9AD\xD130\xBA85 \xBCC0\xACBD",
			TEXT("Font_YG760"),
			14.f,
			fX + fW * 0.5f,
			fY,
			0.5f,
			m_iSelectedCard >= 0 ? (m_bRenameHovered ? XMVectorSet(1.f, 235.f / 255.f, 170.f / 255.f, 1.f)
													 : XMVectorSet(1.f, 1.f, 1.f, 1.f))
								 : XMVectorSet(123.f / 255.f, 123.f / 255.f, 123.f / 255.f, 1.f));
	}

	if (m_pView->Get_SlotRect("CharSel_OptionLabelBox", fX, fY, fW, fH))
	{
		DrawLabel(
			L"\xD658\xACBD\xC124\xC815",
			TEXT("Font_YG760"),
			14.f,
			fX + fW * 0.5f,
			fY,
			0.5f,
			m_bOptionHovered ? XMVectorSet(1.f, 235.f / 255.f, 170.f / 255.f, 1.f) : XMVectorSet(1.f, 1.f, 1.f, 1.f));
	}

	if (m_isRenameOpen)
	{
		Render_RenameDialogText(fScaleX, fScaleY, fUiScale);
	}
}

// m_pView가 null인 경우 이 단계에서 반환한다. m_pView->Set_SlotVisible에 pSlotId, false를 인자로 전달한다.
void CCharacterSelectWindowView::Hide_AllSlots()
{
	// 판단 1. m_pView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pView)
	{
		return;
	}

	for (const char* pSlotId : MAIN_ART_SLOTS)
	{
		m_pView->Set_SlotVisible(pSlotId, false);
	}

	for (const char* pSlotId : CARD_ICON_SLOTS)
	{
		m_pView->Set_SlotVisible(pSlotId, false);
	}

	for (const char* pSlotId : RENAME_DIALOG_SLOTS)
	{
		m_pView->Set_SlotVisible(pSlotId, false);
	}

	for (const char* pSlotId : STAGE_PORTRAIT_SLOTS)
	{
		m_pView->Set_SlotVisible(pSlotId, false);
	}
}

// 호출 위치 · CCharacterSelectWindowView::Update
void CCharacterSelectWindowView::Update_Cards(const bool_t bAcceptClicks)
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	const vector<CHARACTER_ROSTER_ENTRY>& Roster = CCharacterRoster::Get_Entries();

	/* 캐릭터가 있는 슬롯은 bgMc의 2번 프레임을 사용한다. 포인터를 올리면 강조하고, 클릭하면 선택
	   표시를 유지한다. 빈 슬롯은 addSlotMc를 사용하며 포인터를 올리면 강조하고 클릭하면
	   원본의 RequestNewCharacter에 해당하는 생성 요청을 낸다. */
	m_iHoveredCard = -1;

	for (int32_t i = 0; i < CARD_COUNT; ++i)
	{
		const string strSlot = Card_SlotId(i);
		const bool_t bSeated = CCharacterRoster::Is_Occupied(static_cast<size_t>(i));
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(strSlot, fX, fY, fW, fH))
		{
			continue;
		}

		const bool_t isHovered = bAcceptClicks && Router.Is_Hovered(fX, fY, fW, fH, fRefWidth, fRefHeight);

		if (bSeated)
		{
			const bool_t bSelected = i == m_iSelectedCard;

			m_pView->Set_SlotTexture(
				strSlot,
				bSelected ? "UI/CharacterSelect/charsel_card_filled_selected.png"
						  : (isHovered ? "UI/CharacterSelect/charsel_card_filled_hover.png"
									   : "UI/CharacterSelect/charsel_card_filled.png"));
			m_pView->Set_SlotVisible(CARD_ICON_SLOTS[i], true);
			m_pView->Set_SlotTexture(
				CARD_ICON_SLOTS[i],
				Class_IconPath(Roster[static_cast<size_t>(i)].eCharacterClass));
		}
		else
		{
			m_pView->Set_SlotTexture(strSlot, isHovered ? "UI/CharacterSelect/charsel_card_new_hover.png" : "");
			m_pView->Set_SlotVisible(CARD_ICON_SLOTS[i], false);
		}

		if (!isHovered)
		{
			continue;
		}

		m_iHoveredCard = i;

		// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
		if (Router.Is_Clicked(fX, fY, fW, fH, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);

			if (bSeated)
			{
				m_iSelectedCard = i;
			}
			else
			{
				m_iCreationSlot = i;
				m_eIntent = INTENT::NEW_CHARACTER;
			}
		}
	}
}

// 호출 위치 · CCharacterSelectWindowView::Update
// 캐릭터 선택창의 이름 변경·옵션 아이콘에서 호버 이미지와 강조를 갱신하고 클릭이 허용된 프레임에만 해당 조작을 처리한다.
void CCharacterSelectWindowView::Update_IconButtons(const bool_t bAcceptClicks)
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();

	/* The button is the icon plus its caption underneath, like the retail 110x80 button. */
	const auto HitRect =
		[this](const char* pIconSlot, const char* pLabelSlot, f32_t& fX, f32_t& fY, f32_t& fW, f32_t& fH)
	{
		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(pIconSlot, fX, fY, fW, fH))
		{
			return false;
		}

		f32_t fLX = 0.f, fLY = 0.f, fLW = 0.f, fLH = 0.f;

		if (m_pView->Get_SlotRect(pLabelSlot, fLX, fLY, fLW, fLH))
		{
			const f32_t fRight = (std::max)(fX + fW, fLX + fLW);
			const f32_t fBottom = (std::max)(fY + fH, fLY + fLH);
			fX = (std::min)(fX, fLX);
			fY = (std::min)(fY, fLY);
			fW = fRight - fX;
			fH = fBottom - fY;
		}

		return true;
	};

	/* Rename works on the selected seated card; with none selected it shows its disabled
	   state (the grey icon's tint) and ignores clicks. */
	f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;
	const bool_t bRenameEnabled = m_iSelectedCard >= 0;

	m_bRenameHovered = bRenameEnabled && bAcceptClicks &&
					   HitRect("CharSel_RenameIcon", "CharSel_RenameLabelBox", fX, fY, fW, fH) &&
					   Router.Is_Hovered(fX, fY, fW, fH, fRefWidth, fRefHeight);
	m_pView->Set_SlotTexture(
		"CharSel_RenameIcon",
		m_bRenameHovered ? "UI/CharacterSelect/charsel_icon_rename_hover.png" : "");
	m_pView->Set_SlotTintMultiplier("CharSel_RenameIcon", bRenameEnabled ? TINT_NORMAL : START_DISABLED_TINT);

	// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
	if (m_bRenameHovered && Router.Is_Clicked(fX, fY, fW, fH, fRefWidth, fRefHeight))
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		Open_RenameDialog();
	}

	m_bOptionHovered = bAcceptClicks && HitRect("CharSel_OptionIcon", "CharSel_OptionLabelBox", fX, fY, fW, fH) &&
					   Router.Is_Hovered(fX, fY, fW, fH, fRefWidth, fRefHeight);
	m_pView->Set_SlotTexture(
		"CharSel_OptionIcon",
		m_bOptionHovered ? "UI/CharacterSelect/charsel_icon_option_hover.png" : "");

	if (m_bOptionHovered && Router.Is_Clicked(fX, fY, fW, fH, fRefWidth, fRefHeight))
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		m_eIntent = INTENT::OPEN_OPTIONS;
	}
}

// m_isRenameOpen 조건이 꺼진 경우 이 단계에서 반환한다. ch 항목을 m_strRenameDraft 끝에 추가해 수집한 순서를 보존한다.
void CCharacterSelectWindowView::Update_RenameDialog()
{
	for (const char* pSlotId : RENAME_DIALOG_SLOTS)
	{
		m_pView->Set_SlotVisible(pSlotId, m_isRenameOpen);
	}

	if (!m_isRenameOpen)
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	bool_t bConfirm = false;
	bool_t bCancel = false;
	// CCharacterSelectWindowView::Update_RenameDialog의 Buttons에서 pSlotId, pOut를 함께 보관한다.
	struct DIALOG_BUTTON
	{
		const char* pSlotId;
		bool_t* pOut;
	};
	const DIALOG_BUTTON Buttons[] = {{"CharSel_RenameConfirm", &bConfirm}, {"CharSel_RenameCancel", &bCancel}};

	for (const DIALOG_BUTTON& Button : Buttons)
	{
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(Button.pSlotId, fX, fY, fW, fH))
		{
			continue;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fW, fH, fRefWidth, fRefHeight);

		m_pView->Set_SlotTexture(Button.pSlotId, bHovered ? "UI/ClassSelect/Common/NormalButtonHover.png" : "");

		if (bHovered && Router.Is_Clicked(fX, fY, fW, fH, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			*Button.pOut = true;
		}
	}

	/* Same WM_CHAR editing loop as the creation modal: committed Hangul arrives as ordinary
	   characters, the composing syllable is drawn from the IME separately, and Backspace /
	   Enter / Escape ride the same stream. The draft is capped at the nickname's byte limit. */
	// 판단 2. m_strRenameDraft에 넣을 값은 Router.Take_TypedChars()의 각 항목에서 가져온다.
	for (const wchar_t ch : Router.Take_TypedChars())
	{
		if (L'\r' == ch || L'\n' == ch)
		{
			bConfirm = true;
		}
		else if (L'\x1b' == ch)
		{
			bCancel = true;
		}
		else if (L'\b' == ch)
		{
			// 판단 2-1. m_strRenameDraft에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (!m_strRenameDraft.empty())
			{
				const bool_t bPair = m_strRenameDraft.size() >= 2 && m_strRenameDraft.back() >= 0xDC00 &&
									 m_strRenameDraft.back() <= 0xDFFF;

				m_strRenameDraft.resize(m_strRenameDraft.size() - (bPair ? 2u : 1u));
			}
		}
		else if (ch >= L' ' && L'\x7f' != ch)
		{
			m_strRenameDraft.push_back(ch);

			if (Wide_ToUtf8(m_strRenameDraft).size() > LostArk::Shared::MAX_NICKNAME_BYTES)
			{
				m_strRenameDraft.pop_back();
			}
		}
	}

	if (bCancel)
	{
		Close_RenameDialog();
		return;
	}

	if (bConfirm)
	{
		string strStatus;

		if (CCharacterRoster::Rename(static_cast<size_t>(m_iSelectedCard), Wide_ToUtf8(m_strRenameDraft), strStatus))
		{
			Close_RenameDialog();
		}
		else
		{
			m_strRenameStatus = std::move(strStatus);
		}
	}
}

// true 값을 m_isRenameOpen에 기록한다. CCharacterRoster가 관리하는 상태의 조회를 Get_Entries에 맡긴다.
void CCharacterSelectWindowView::Open_RenameDialog()
{
	const vector<CHARACTER_ROSTER_ENTRY>& Roster = CCharacterRoster::Get_Entries();

	if (m_iSelectedCard < 0 || !CCharacterRoster::Is_Occupied(static_cast<size_t>(m_iSelectedCard)))
	{
		return;
	}

	m_strRenameDraft = Utf8_ToWide(Roster[static_cast<size_t>(m_iSelectedCard)].strNickname);
	m_strRenameStatus.clear();
	m_isRenameOpen = true;
	CUIInputRouter::Get().Start_TextInput();
}

// m_strRenameDraft, m_strRenameStatus에 보관한 항목을 비운다. m_isRenameOpen를 false로 되돌린다.
void CCharacterSelectWindowView::Close_RenameDialog()
{
	if (m_isRenameOpen)
	{
		CUIInputRouter::Get().Stop_TextInput();
	}

	m_isRenameOpen = false;
	m_strRenameDraft.clear();
	m_strRenameStatus.clear();
}

// 호출 위치 · CCharacterSelectWindowView::RenderText
// DrawCenteredAt에 fCenterX, L"\xCE90\xB9AD\xD130\xBA85 \xBCC0\xACBD", 22.f를 인자로 전달한다.
void CCharacterSelectWindowView::Render_RenameDialogText(const f32_t fScaleX, const f32_t fScaleY, const f32_t fUiScale)
{
	const auto DrawCenteredAt = [&](const f32_t fCenterX,
									const f32_t fCenterY,
									const wchar_t* pText,
									const f32_t fTargetHeight,
									FXMVECTOR vColor)
	{
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pText);

		const f32_t fScale = vMeasured.y > 0.f ? fTargetHeight / vMeasured.y : 1.f;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pText,
			float2_t(fCenterX * fScaleX, fCenterY * fScaleY),
			vColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * fUiScale);
	};

	f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

	if (m_pView->Get_SlotRect("CharSel_RenamePanel", fX, fY, fW, fH))
	{
		/* pcselect.character_name_change; the same divider line position as the creation
		   modal (43/131 of the panel art). */
		const f32_t fCenterX = fX + fW * 0.5f;
		const f32_t fLineY = fY + fH * (43.f / 131.f);

		DrawCenteredAt(fCenterX, fY - 20.f, L"\xCE90\xB9AD\xD130\xBA85 \xBCC0\xACBD", 22.f, Colors::White);

		const wstring strStatus =
			m_strRenameStatus.empty()
				? wstring(L"\xD55C\xAE00, \xC601\xBB38, \xC22B\xC790 12\xC790\xAE4C\xC9C0 \xC785\xB825 \xAC00\xB2A5")
				: Utf8_ToWide(m_strRenameStatus);

		DrawCenteredAt(
			fCenterX,
			fLineY - 15.f,
			strStatus.c_str(),
			15.f,
			m_strRenameStatus.empty() ? Colors::Gold : Colors::OrangeRed);
	}

	const struct
	{
		const char* pSlotId;
		const wchar_t* pLabel;
	} Labels[] = {{"CharSel_RenameConfirm", L"\xD655\xC778"}, {"CharSel_RenameCancel", L"\xCDE8\xC18C"}};

	for (const auto& Label : Labels)
	{
		if (m_pView->Get_SlotRect(Label.pSlotId, fX, fY, fW, fH))
		{
			DrawCenteredAt(fX + fW * 0.5f, fY + fH * 0.5f, Label.pLabel, fH * 0.32f, Colors::White);
		}
	}

	if (!m_pView->Get_SlotRect("CharSel_RenameTextBox", fX, fY, fW, fH))
	{
		return;
	}

	constexpr f32_t TEXT_HEIGHT = 18.f;
	const f32_t fCenterScreenY = (fY + fH * 0.5f) * fScaleY;
	const auto DrawLeft = [&](const f32_t fScreenX, const wchar_t* pText, FXMVECTOR vColor) -> f32_t
	{
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG330"), pText);

		// 판단 1. vMeasured.y는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
		if (vMeasured.y <= 0.f)
		{
			return 0.f;
		}

		const f32_t fScale = (TEXT_HEIGHT / vMeasured.y) * fUiScale;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YG330"),
			pText,
			float2_t(fScreenX, fCenterScreenY),
			vColor,
			0.f,
			float2_t(0.f, 0.5f),
			fScale);
		return vMeasured.x * fScale;
	};

	f32_t fCursorScreenX = (fX + 12.f) * fScaleX;

	if (!m_strRenameDraft.empty())
	{
		fCursorScreenX += DrawLeft(fCursorScreenX, m_strRenameDraft.c_str(), Colors::White);
	}

	const wchar_t* pComposition = Engine::CImGuiLayer::Get_ImeCompositionString();

	if (nullptr != pComposition && L'\0' != pComposition[0])
	{
		fCursorScreenX += DrawLeft(fCursorScreenX, pComposition, Colors::Gold);
	}

	const int64_t iHalfSeconds =
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
			.count() /
		500;

	if (0 == (iHalfSeconds % 2))
	{
		DrawLeft(fCursorScreenX + 1.f, L"|", Colors::White);
	}
}

// m_bStageRequested 조건이 꺼진 경우 또는 CLevelTransitionService::Is_Pending 검사를 통과한 경우 이 단계에서 반환한다. CActorCatalog에 Initialize를 호출해 초기화를 요청한다.
void CCharacterSelectWindowView::Update_Stage()
{
	const uint32_t iLobby = ETOUI(LEVEL::LOBBY);

	/* A preparation in flight: its commit lands in the Lobby and the character stands up. One
	   let go by Release_Stage (index -1) is only drained, never committed. */
	if (nullptr != m_pStageAssets && m_pStageAssets->Is_Preparing())
	{
		HRESULT hResult = S_OK;
		string strStatus;

		// 판단 1. m_iStagePreparingIndex 갱신에 필요한 m_iStagePreparingIndex의 조건을 먼저 확인한다.
		// !m_pStageAssets->Poll_AsyncPreparation(m_iStagePreparingIndex >= 0, hResult, strStatus)인 경우에는 이
		// 호출을 끝낸다.
		if (!m_pStageAssets->Poll_AsyncPreparation(m_iStagePreparingIndex >= 0, hResult, strStatus))
		{
			return;
		}

		const int32_t iIndex = m_iStagePreparingIndex;

		m_iStagePreparingIndex = -1;

		if (iIndex < 0)
		{
			return;
		}

		if (FAILED(hResult))
		{
			m_bStageFailed[iIndex] = true;
			Write_StageLog(
				"card " + std::to_string(iIndex) + " preparation failed hr=" + Hr_Text(hResult) + " " + strStatus);
			return;
		}

		Write_StageLog("card " + std::to_string(iIndex) + " preparation done hr=" + Hr_Text(hResult));
		Spawn_StageCharacter(iIndex);
		return;
	}

	if (!m_bStageRequested || CLevelTransitionService::Is_Pending())
	{
		return;
	}

	/* The next seated card without a character, one class per step. */
	const vector<CHARACTER_ROSTER_ENTRY>& Roster = CCharacterRoster::Get_Entries();

	for (int32_t i = 0; i < STAGE_COUNT && static_cast<size_t>(i) < Roster.size(); ++i)
	{
		if (!CCharacterRoster::Is_Occupied(static_cast<size_t>(i)) || m_bStageFailed[i] ||
			!m_StageCharacters[i].expired())
		{
			continue;
		}

		/* The Lobby loader skips the actor and skill catalogs every other level loads before
		   admitting a class; the preparation reads both. */
		if (!m_bStageCatalogsReady)
		{
			string strStatus;

			m_bStageCatalogsReady = CActorCatalog::Initialize() && (!CPlayerSkillCatalog::Get_Skills().empty() ||
																	CPlayerSkillCatalog::Load(strStatus));

			if (!m_bStageCatalogsReady)
			{
				for (bool_t& bFailed : m_bStageFailed)
				{
					bFailed = true;
				}

				Write_StageLog("catalogs unavailable: " + CActorCatalog::Get_Status() + " " + strStatus);
				return;
			}
		}

		const CHARACTER_CLASS_ID eClass = Roster[static_cast<size_t>(i)].eCharacterClass;

		if (CLoading_Character::Is_Ready(iLobby, eClass))
		{
			Spawn_StageCharacter(i);
			return;
		}

		if (nullptr == m_pStageAssets)
		{
			m_pStageAssets = std::make_unique<CLoading_Character>();
		}

		const HRESULT hStarted = m_pStageAssets->Begin_AsyncPreparation(m_pDevice, m_pContext, iLobby, eClass);

		Write_StageLog("card " + std::to_string(i) + " preparation start hr=" + Hr_Text(hStarted));

		if (S_OK == hStarted)
		{
			m_iStagePreparingIndex = i;
		}
		else if (S_FALSE == hStarted)
		{
			Spawn_StageCharacter(i);
		}
		else
		{
			m_bStageFailed[i] = true;
		}

		return;
	}
}

// 호출 위치 · CCharacterSelectWindowView::Update_Stage
// 선택창 무대에 직업별 캐릭터를 생성하고 슬롯에 저장한 외형·아바타와 스탠스를 적용한다. 필수 준비에 실패하면 생성 중인 무대 객체를 정리한다.
void CCharacterSelectWindowView::Spawn_StageCharacter(const int32_t iIndex)
{
	const vector<CHARACTER_ROSTER_ENTRY>& Roster = CCharacterRoster::Get_Entries();
	const CHARACTER_SPEC* pSpec =
		static_cast<size_t>(iIndex) < Roster.size()
			? CCharacterCatalog::Find_Spec(Roster[static_cast<size_t>(iIndex)].eCharacterClass)
			: nullptr;

	if (nullptr == pSpec)
	{
		m_bStageFailed[iIndex] = true;
		return;
	}

	CCharacter::CHARACTER_DESC Desc{};
	Desc.iPrototypeLevelIndex = ETOUI(LEVEL::LOBBY);
	Desc.pSpec = pSpec;
	Desc.eCharacterClass = Roster[static_cast<size_t>(iIndex)].eCharacterClass;
	Desc.fSpeedPerSec = 6.f;
	Desc.fRotationPerSec = 180.f;
	/* Parked 100 m below the origin: the Lobby has no world camera, so whatever view its world pass
	   uses never reaches them there, while each portrait camera follows its own subject. They stay
	   world-visible because the presentation-hidden flag also skips the portrait's own draw. */
	Desc.vPosition = float3_t(static_cast<f32_t>(iIndex) * 5.f, -100.f, 0.f);
	Desc.strNickName = Roster[static_cast<size_t>(iIndex)].strNickname;
	Desc.isLocallyControlled = false;

	shared_ptr<CGameObject> pObject;
	const HRESULT hCreated = CGameInstance::Get().Add_GameObject_to_Layer(
		ETOUI(LEVEL::LOBBY),
		TEXT("Prototype_GameObject_Character"),
		ETOUI(LEVEL::LOBBY),
		STAGE_LAYER_TAG,
		&Desc,
		&pObject);

	if (FAILED(hCreated))
	{
		m_bStageFailed[iIndex] = true;
		Write_StageLog("card " + std::to_string(iIndex) + " character create failed hr=" + Hr_Text(hCreated));
		return;
	}

	const shared_ptr<CCharacter> pCharacter = std::dynamic_pointer_cast<CCharacter>(pObject);

	// 판단 1. pCharacter의 멤버 Apply_NetworkStance에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pCharacter)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(ETOUI(LEVEL::LOBBY), STAGE_LAYER_TAG, pObject);
		m_bStageFailed[iIndex] = true;
		return;
	}

	pCharacter->Apply_NetworkStance(Stage_Stance(Desc.eCharacterClass));
	pCharacter->Set_Animation(CHARACTER_ANIM::IDLE, true);

	/* The card wears the look its character was made with. A document that does not fit (another
	class, unreadable) leaves the class default. */
	const bool_t lookReady = Roster[static_cast<size_t>(iIndex)].strAppearanceJson.empty() ||
							 CCustomizingView::Apply_SavedLook(
								 pCharacter,
								 Roster[static_cast<size_t>(iIndex)].strAppearanceJson,
								 m_pDevice,
								 m_pContext,
								 nullptr != m_pEntryPreparationOwner);
	const bool_t avatarReady = Apply_StageAvatar(iIndex, *pCharacter);

	if (m_pEntryPreparationOwner && (!lookReady || !avatarReady))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(ETOUI(LEVEL::LOBBY), STAGE_LAYER_TAG, pObject);
		m_bStageFailed[iIndex] = true;
		Write_StageLog("card " + std::to_string(iIndex) + " saved appearance preparation failed");
		return;
	}

	m_StageCharacters[iIndex] = pCharacter;
	Write_StageLog("card " + std::to_string(iIndex) + " character standing");
}

// 호출 위치 · CCharacterSelectWindowView::Spawn_StageCharacter
// 입력 character와 selected, error를 m_pStageEquipmentPresentation->Apply_Preview에 전달한다.
bool_t CCharacterSelectWindowView::Apply_StageAvatar(const int32_t iIndex, CCharacter& character)
{
	using LostArk::Shared::EQUIPMENT_SLOT;
	const auto& World = CCharacterRoster::Get_Entries()[static_cast<size_t>(iIndex)].World;

	if (!World.bValid || std::none_of(
							 World.Items.begin(),
							 World.Items.end(),
							 [](const auto& item)
							 {
								 return item.eEquippedSlot == EQUIPMENT_SLOT::AVATAR_HEAD ||
										item.eEquippedSlot == EQUIPMENT_SLOT::AVATAR_OUTFIT;
							 }))
	{
		return true;
	}

	/* A catalog or model failure keeps the customized base character on this card. */
	if (!m_bStageEquipmentCatalogLoadAttempted)
	{
		m_bStageEquipmentCatalogLoadAttempted = true;
		string error;
		auto catalog = std::make_unique<CEquipmentPresentationCatalog>();

		if ((!CItemCatalog::Get_Items().empty() || CItemCatalog::Load(error)) && catalog->Load(error))
		{
			m_pStageEquipmentCatalog = std::move(catalog);
		}
		else
		{
			Write_StageLog("avatar catalogs unavailable: " + error);
		}
	}

	if (!m_pStageEquipmentCatalog)
	{
		return false;
	}

	array<string, ETOI(EQUIPMENT_SLOT_ID::END)> selected{};

	for (const auto& item : World.Items)
	{
		EQUIPMENT_SLOT_ID slot = EQUIPMENT_SLOT_ID::END;

		if (item.eEquippedSlot == EQUIPMENT_SLOT::AVATAR_HEAD)
		{
			slot = EQUIPMENT_SLOT_ID::HEAD;
		}
		else if (item.eEquippedSlot == EQUIPMENT_SLOT::AVATAR_OUTFIT)
		{
			slot = EQUIPMENT_SLOT_ID::UPPER;
		}
		else
		{
			continue;
		}

		const ITEM_DEFINITION* definition = CItemCatalog::Find_ById(item.strItemId);

		// 판단 1. definition의 멤버 strVisualSetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!definition || item.iQuantity != 1u || definition->strVisualSetId.empty() ||
			definition->strEquipSlot != LostArk::Shared::Equipment_SlotKind(item.eEquippedSlot) ||
			!selected[ETOI(slot)].empty())
		{
			Write_StageLog("card " + std::to_string(iIndex) + " avatar item unavailable: " + item.strItemId);
			return false;
		}

		selected[ETOI(slot)] = definition->strVisualSetId;
	}

	if (!m_pStageEquipmentPresentation)
	{
		m_pStageEquipmentPresentation = std::make_unique<CEquipmentPresentationService>(m_pDevice, m_pContext);
	}

	string error;

	if (!m_pStageEquipmentPresentation->Apply_Preview(character, *m_pStageEquipmentCatalog, selected, error))
	{
		Write_StageLog("card " + std::to_string(iIndex) + " avatar presentation unavailable: " + error);
		return false;
	}

	return true;
}
NS_END
