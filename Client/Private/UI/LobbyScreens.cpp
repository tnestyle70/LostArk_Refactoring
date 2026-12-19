#include "LobbyScreens.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"
#include "UITextConversion.h"
#include "CharacterRoster.h"
#include "CharacterSelectionState.h"
#include "CharacterSelectWindowView.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "Level_Lobby.h"
#include "Profiler.h"
#include "ProjectDataRoot.h"
#include "SystemOptionWindowView.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include "UISoundPlayer.h"
#include <DirectXColors.h>

// Lobby_Layout.json의 1280×720 슬롯에 접속(서버 선택)·종료·환경설정을 배치한다.
// 서버 이름·상태·인원은 LobbyServers.json의 표시 데이터이며 계정 서버 응답이 아니다.
static constexpr size_t LOBBY_SERVER_ROW_COUNT = 8;
// 37장 로고 도입부를 20fps로 재생한 뒤 Logo_Final 정지 그림으로 넘기는 초 단위 길이다.
static constexpr f32_t LOBBY_LOGO_INTRO_SECONDS = 37.f / 20.f;

// LobbyScreens.cpp의 CLobbyScreens::Render_LobbyText에서 fY 값을 읽는다.
struct LOBBY_PRODUCT_RECT final
{
	f32_t fX = 0.f;
	f32_t fY = 0.f;
	f32_t fWidth = 0.f;
	f32_t fHeight = 0.f;
};

// 좌표와 크기가 finite이고 너비·높이가 양수인지 확인한다. viewport 내부 여부까지 제한하지는 않는다.
// 호출 위치 · Get_LobbySlotRect
static bool_t Is_ValidProductRect(const LOBBY_PRODUCT_RECT& Rect)
{
	return std::isfinite(Rect.fX) && std::isfinite(Rect.fY) && std::isfinite(Rect.fWidth) &&
		   std::isfinite(Rect.fHeight) && Rect.fWidth > 0.f && Rect.fHeight > 0.f;
}

// UI view에서 받은 rect를 검증한다. false여도 view가 출력 성분을 이미 채웠을 수 있으므로 호출자는 반환값을 먼저 확인한다.
// 대표 호출 위치 · CLobbyScreens::Render_LobbyText
static bool_t Get_LobbySlotRect(Client::CUILayoutRuntime* pView, const char* pSlotId, LOBBY_PRODUCT_RECT& outRect)
{
	return nullptr != pView && pView->Get_SlotRect(pSlotId, outRect.fX, outRect.fY, outRect.fWidth, outRect.fHeight) &&
		   Is_ValidProductRect(outRect);
}

NS_BEGIN(Client)
// CLobbyScreens의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CLobbyScreens::CLobbyScreens() = default;

CLobbyScreens::~CLobbyScreens() = default;
NS_END
CLobbyScreens& CLobbyScreens::operator=(CLobbyScreens&&) noexcept = default;

NS_BEGIN(Client)
// STATIC 창은 레벨 교체 뒤에도 남는다.
// 직접 호출 · CClientUIManager::Update_ProductInput(ClientUIFrame.cpp)
void CLobbyScreens::Update(const bool_t inLobby, const f32_t delta, CSystemOptionWindowView* options)
{
	// 판단 1. 로딩 소유 stage를 보호하고 취소한 worker는 종료까지 회수한다.
	if (!inLobby)
	{
		if (m_bLobbyWasActive || Is_SelectionOpen())
		{
			Close_ForLoading();
		}

		if (m_pCharacterSelectWindowView && !m_pCharacterSelectWindowView->Is_PreparingEntry() &&
			m_pCharacterSelectWindowView->Has_StageToRelease())
		{
			m_pCharacterSelectWindowView->Release_Stage();
		}

		return;
	}

	if (!Is_SelectionOpen())
	{
		Update_LobbyButtons(delta);
	}

	if (m_pCharacterSelectWindowView &&
		(Is_SelectionOpen() || m_bOpenCharacterSelectOnLobby || m_pCharacterSelectWindowView->Has_StageWork()))
	{
		Update_CharacterSelectWindow(delta, options);
	}

	if (m_bTitleVisible && Is_SelectionOpen())
	{
		m_pLobbyBackgroundView->Set_AllSlotsVisible(false);
		m_bTitleVisible = false;
	}
}

void CLobbyScreens::Render_SelectionPortraits()
{
	// 판단 1. 현재 레벨이 로비이고 선택창 뷰가 존재할 때 캐릭터 선택 초상들을 렌더한다.
	if (nullptr != m_pCharacterSelectWindowView && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::LOBBY))
	{
		m_pCharacterSelectWindowView->Render_Portraits();
	}
}

// Render의 텍스트 단계에서 서버 목록과 로비 버튼의 글자를 출력한다.
// 이미지 슬롯의 기준 rect를 조회하고 현재 viewport에 맞춰 위치·배율을 계산한다.
void CLobbyScreens::Render_LobbyText()
{
	if (ETOUI(LEVEL::LOBBY) != CGameInstance::Get().Get_CurrentLevelID())
	{
		return;
	}

	if (nullptr == m_pLobbyBackgroundView)
	{
		return;
	}

	// 캐릭터 선택 창이 열렸으면 로비 sprite와 함께 서버 목록의 글자도 그리지 않는다.
	if (nullptr != m_pCharacterSelectWindowView && m_pCharacterSelectWindowView->Is_Open())
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	// 위치는 1280×720 기준 좌표에서 viewport 축별로 변환하고 글자 크기는 두 축 중 작은 배율을 사용한다.
	// fAlign은 0=왼쪽, 0.5=가운데, 1=오른쪽 기준이며, 최대 폭을 넘으면 글자 배율을 줄인다.
	const auto DrawAt = [&](const wchar_t* pText,
							const wstring& strFont,
							f32_t fFontPx,
							f32_t fX,
							f32_t fCenterY,
							f32_t fAlign,
							f32_t fMaxWidth,
							fvector_t vColor)
	{
		// 판단 1. Draw_Text 호출에 필요한 pText의 조건을 먼저 확인한다. nullptr == pText || 0 == pText[0]인 경우에는 이 호출을 끝낸다.
		if (nullptr == pText || 0 == pText[0])
		{
			return;
		}

		const float2_t vMeasured = CGameInstance::Get().Measure_Text(strFont, pText);

		f32_t fScale = (vMeasured.y > 0.f) ? (fFontPx / vMeasured.y) : 1.f;

		if (fMaxWidth > 0.f && vMeasured.x * fScale > fMaxWidth)
		{
			fScale = fMaxWidth / vMeasured.x;
		}

		CGameInstance::Get().Draw_Text(
			strFont,
			pText,
			float2_t(fX * textScaleX, fCenterY * textScaleY),
			vColor,
			0.f,
			float2_t(fAlign, 0.5f),
			fScale * textUiScale);
	};

	// 슬롯의 rect가 없는 글자는 생략한다. 위치·최대 폭은 해당 슬롯을 사용하고 가운데 정렬로 그린다.
	const auto DrawInSlot =
		[&](const char* pSlotId, const wchar_t* pText, const wstring& strFont, f32_t fFontPx, fvector_t vColor)
	{
		LOBBY_PRODUCT_RECT Rect{};

		if (!Get_LobbySlotRect(m_pLobbyBackgroundView.get(), pSlotId, Rect))
		{
			return;
		}

		DrawAt(
			pText,
			strFont,
			fFontPx,
			Rect.fX + Rect.fWidth * 0.5f,
			Rect.fY + Rect.fHeight * 0.5f,
			0.5f,
			Rect.fWidth,
			vColor);
	};
	const auto Rgb = [](uint32_t iHex)
	{
		return XMVectorSet(((iHex >> 16) & 0xFF) / 255.f, ((iHex >> 8) & 0xFF) / 255.f, (iHex & 0xFF) / 255.f, 1.f);
	};
	const wstring strYoon = TEXT("Font_YoonGasiIIM");
	const wstring strYG760 = TEXT("Font_YG760");

	// 서버 / 상태 / 캐릭터 제목은 각 저작 텍스트 슬롯의 가운데에 맞춘다.
	DrawInSlot("Lobby_ServerTitleText", L"\xC11C\xBC84 \xC120\xD0DD", strYoon, 20.f, Rgb(0xfff7e2));
	DrawInSlot("Lobby_ServerHeaderName", L"\xC11C\xBC84", strYoon, 18.f, Rgb(0xd5ac66));
	DrawInSlot("Lobby_ServerHeaderState", L"\xC0C1\xD0DC", strYoon, 18.f, Rgb(0xd5ac66));
	DrawInSlot("Lobby_ServerHeaderChar", L"\xCE90\xB9AD\xD130", strYoon, 18.f, Rgb(0xd5ac66));

	// 서버 행 rect에 tag·이름·상태를 배치하고 생성 가능 여부에 따라 인원수 또는 생성 불가 문구를 고른다.
	// 신규·추천 tag와 원활·보통·혼잡 상태는 각각 아래 색을 사용한다.
	const size_t iRowCount = (std::min)(m_LobbyServers.size(), LOBBY_SERVER_ROW_COUNT);

	for (size_t i = 0; i < iRowCount; ++i)
	{
		const LOBBY_SERVER_ENTRY& Entry = m_LobbyServers[i];
		LOBBY_PRODUCT_RECT Rect{};

		if (!Get_LobbySlotRect(m_pLobbyBackgroundView.get(), ("Lobby_ServerRow_" + std::to_string(i)).c_str(), Rect))
		{
			continue;
		}

		const f32_t fCenterY = Rect.fY + 12.333f;

		if (!Entry.strTag.empty())
		{
			const fvector_t vTagColor = Entry.strTag == L"\xC2E0\xADDC"   ? Rgb(0xffd43e)
										: Entry.strTag == L"\xCD94\xCC9C" ? Rgb(0x00aeff)
																		  : Rgb(0x22facf);

			DrawAt(Entry.strTag.c_str(), strYoon, 16.f, Rect.fX + 6.667f, fCenterY, 0.f, 52.f, vTagColor);
		}

		DrawAt(
			Entry.strName.c_str(),
			strYG760,
			16.f,
			Rect.fX + 41.333f + 79.333f,
			fCenterY,
			0.5f,
			158.667f,
			Colors::White);

		const fvector_t vStateColor = Entry.strState == L"\xC6D0\xD65C"   ? Rgb(0x7ed957)
									  : Entry.strState == L"\xBCF4\xD1B5" ? Rgb(0xffd43e)
									  : Entry.strState == L"\xD63C\xC7A1" ? Rgb(0xff6a5a)
																		  : Colors::White;

		DrawAt(
			Entry.strState.c_str(),
			strYG760,
			16.f,
			Rect.fX + 209.333f + 45.667f,
			fCenterY,
			0.5f,
			91.333f,
			vStateColor);

		// 판단 2. Entry.bCreatable에 따라 실행 대상이 갈린다. 이 조건이면 Get_CharacterCount 호출로 진행하고 반대쪽은 DrawAt 호출을 수행한다.
		if (Entry.bCreatable)
		{
			// 현재 process roster를 세도록 지정한 행만 세션 캐릭터 수를 표시하고, 나머지는 JSON의 수를 표시한다.
			const uint32_t iShownCount = Entry.bCountsSavedCharacters
											 ? static_cast<uint32_t>(CCharacterRoster::Get_CharacterCount())
											 : Entry.iCharacterCount;
			const wstring strCount = std::to_wstring(iShownCount);

			DrawAt(strCount.c_str(), strYG760, 16.f, Rect.fX + 365.333f, fCenterY, 0.f, 33.333f, Colors::White);
		}
		else
		{
			DrawAt(
				L"\xC0DD\xC131 \xBD88\xAC00",
				strYG760,
				16.f,
				Rect.fX + 317.333f + 41.333f,
				fCenterY,
				0.5f,
				82.667f,
				Rgb(0xb0b0b0));
		}
	}

	// 접속(서버 선택)·종료·환경설정 글자를 저작 슬롯에 맞춘다. 버튼 활성 색은 선택 index를 보고 실제 클릭 허용은 Update_LobbyButtons가 판단한다.
	{
		LOBBY_PRODUCT_RECT Rect{};

		if (Get_LobbySlotRect(m_pLobbyBackgroundView.get(), "Lobby_JoinButton", Rect))
		{
			const bool_t bEnabled = m_iLobbySelectedServer >= 0;

			DrawAt(
				L"\xC11C\xBC84 \xC120\xD0DD",
				strYG760,
				13.6f,
				Rect.fX + Rect.fWidth * 0.5f,
				Rect.fY + 16.2f,
				0.5f,
				Rect.fWidth - 8.f,
				bEnabled ? Colors::White : Rgb(0x787878));
		}
	}
	// CLobbyScreens::Render_LobbyText의 IconCaptions에서 pSlotId, pLabel를 함께 보관한다.
	struct LOBBY_ICON_CAPTION
	{
		const char* pSlotId;
		const wchar_t* pLabel;
		f32_t fCenterX;
	};
	const LOBBY_ICON_CAPTION IconCaptions[2] = {
		{"Lobby_ExitIcon", L"\xC885\xB8CC", 54.667f},
		{"Lobby_OptionIcon", L"\xD658\xACBD\xC124\xC815", 1226.667f},
	};

	// 판단 3. IconCaptions에는 개별 적용 대상이 들어 있다. DrawAt 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const LOBBY_ICON_CAPTION& Caption : IconCaptions)
	{
		LOBBY_PRODUCT_RECT Rect{};

		if (!Get_LobbySlotRect(m_pLobbyBackgroundView.get(), Caption.pSlotId, Rect))
		{
			continue;
		}

		DrawAt(Caption.pLabel, strYG760, 9.333f, Caption.fCenterX, 672.f, 0.5f, 100.f, Colors::White);
	}

	DrawAt(L"(C) Smilegate RPG, Inc. All rights reserved.", strYG760, 9.333f, 640.f, 711.f, 0.5f, 800.f, Rgb(0xeeeeee));
}

// Render의 텍스트 단계에서 로비 선택창에 글자 출력을 위임한다. 열린 상태와 실제 표시 자료는 view가 검사한다.
void CLobbyScreens::Render_SelectionText()
{
	// 판단 1. m_pCharacterSelectWindowView의 멤버 RenderText에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCharacterSelectWindowView)
	{
		return;
	}

	if (ETOUI(LEVEL::LOBBY) != CGameInstance::Get().Get_CurrentLevelID())
	{
		return;
	}

	m_pCharacterSelectWindowView->RenderText();
}

// m_bLobbyWasActive를 false로 되돌린다.
void CLobbyScreens::Close_ForLoading()
{
	if (m_bTitleVisible && m_pLobbyBackgroundView)
	{
		m_pLobbyBackgroundView->Set_AllSlotsVisible(false);
	}

	m_bTitleVisible = false;
	m_bLobbyWasActive = false;

	if (Is_SelectionOpen())
	{
		m_pCharacterSelectWindowView->Close();
	}
}

// 로비의 캐릭터 선택 뷰가 준비돼 있고 그 창이 현재 열려 있는지 조회한다.
bool_t CLobbyScreens::Is_SelectionOpen() const
{
	return m_pCharacterSelectWindowView && m_pCharacterSelectWindowView->Is_Open();
}

// 직접 호출 · CClientUIManager::Find_LobbyReturnStage(ClientUIFrame.cpp)
// m_bOpenCharacterSelectOnLobby 조건이 켜진 경우 m_pCharacterSelectWindowView.get()를 선택하고 그 밖에는 nullptr를 반환한다.
CCharacterSelectWindowView* CLobbyScreens::Get_ReturnStage() const
{
	return m_bOpenCharacterSelectOnLobby ? m_pCharacterSelectWindowView.get() : nullptr;
}

void CLobbyScreens::Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	m_pLobbyBackgroundView = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		ETOUI(LEVEL::STATIC),
		TEXT("Layer_UI"),
		L"UI/Lobby/Lobby_Layout.json");
	// 로비가 활성화될 때까지 배경을 숨긴다. 엔진 sprite이므로 ImGui 창보다 먼저 그려진다.
	m_pLobbyBackgroundView->Set_AllSlotsVisible(false);
	Load_LobbyServers();
	// 캐릭터 선택 창은 로비 뒤에 생성해 로비 배경·버튼 위에 표시한다. 창 생성자가 초기 슬롯을 숨긴다.
	m_pCharacterSelectWindowView = std::make_unique<CCharacterSelectWindowView>(device, context, ETOUI(LEVEL::STATIC));
}

// 로비 화면 묶음을 기본 상태로 대입해 보관하고 있던 창과 실행 상태를 정리한다.
void CLobbyScreens::Shutdown()
{
	*this = CLobbyScreens{};
}

// 일반 UI가 허용된 Update에서 로비의 버튼 입력·서버 선택·로고 표시를 갱신한다.
// 서버 목록은 표시용 값이며 이 함수가 네트워크 endpoint를 교체하거나 접속을 시작하지는 않는다.
// 호출 위치 · CLobbyScreens::Update
void CLobbyScreens::Update_LobbyButtons(const f32_t fTimeDelta)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.LobbyButtons.Update");
	// 판단 1. m_pLobbyBackgroundView의 멤버 Restart_Animation에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pLobbyBackgroundView)
	{
		return;
	}

	// 로비가 비활성이었다가 다시 갱신될 때 로고 등장 시간을 초기화한다.
	// 선택 창을 닫는 것만으로는 m_bLobbyWasActive를 초기화하지 않으므로 로고를 다시 시작하지 않는다.
	if (!m_bLobbyWasActive)
	{
		m_bLobbyWasActive = true;
		m_fLobbyLogoIntroElapsed = 0.f;
		m_pLobbyBackgroundView->Restart_Animation("Lobby_LogoIntro");
	}

	m_fLobbyLogoIntroElapsed += fTimeDelta;

	const bool_t bLogoIntroDone = m_fLobbyLogoIntroElapsed >= LOBBY_LOGO_INTRO_SECONDS;

	m_pLobbyBackgroundView->Set_AllSlotsVisible(true);
	m_bTitleVisible = true;
	m_pLobbyBackgroundView->Set_SlotVisible("Lobby_LogoIntro", !bLogoIntroDone);
	m_pLobbyBackgroundView->Set_SlotVisible("Lobby_Logo", bLogoIntroDone);

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pLobbyBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pLobbyBackgroundView->Get_ResolutionHeight();

	// view 기준 해상도의 rect를 router에 전달한다. 포인터가 올라오면 이번 프레임 마우스를 점유하고 클릭 여부를 별도로 반환한다.
	const auto HoverAndClick = [&](const LOBBY_PRODUCT_RECT& Rect, bool_t& outClicked)
	{
		outClicked = false;

		const bool_t bHovered = Router.Is_Hovered(Rect.fX, Rect.fY, Rect.fWidth, Rect.fHeight, fRefWidth, fRefHeight);

		if (bHovered)
		{
			Router.Claim_Mouse_This_Frame();
			outClicked = Router.Is_Clicked(Rect.fX, Rect.fY, Rect.fWidth, Rect.fHeight, fRefWidth, fRefHeight);
		}

		return bHovered;
	};

	// 저작된 서버 목록 크기와 표시 행 상한 중 작은 개수만 표시한다. 선택 행·포인터 행의 문양을 구분하고 나머지 행은 숨긴다.
	const size_t iRowCount = (std::min)(m_LobbyServers.size(), LOBBY_SERVER_ROW_COUNT);

	if (m_iLobbySelectedServer >= static_cast<int32_t>(iRowCount))
	{
		m_iLobbySelectedServer = iRowCount > 0 ? 0 : -1;
	}

	for (size_t i = 0; i < LOBBY_SERVER_ROW_COUNT; ++i)
	{
		const string strRowId = "Lobby_ServerRow_" + std::to_string(i);
		const string strCountId = "Lobby_ServerRowCount_" + std::to_string(i);

		if (i >= iRowCount)
		{
			m_pLobbyBackgroundView->Set_SlotVisible(strRowId, false);
			m_pLobbyBackgroundView->Set_SlotVisible(strCountId, false);
			continue;
		}

		LOBBY_PRODUCT_RECT Rect{};
		bool_t bClicked = false;
		const bool_t bHovered =
			Get_LobbySlotRect(m_pLobbyBackgroundView.get(), strRowId.c_str(), Rect) && HoverAndClick(Rect, bClicked);

		if (bClicked)
		{
			m_iLobbySelectedServer = static_cast<int32_t>(i);
			Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);
		}

		const bool_t bSelected = static_cast<int32_t>(i) == m_iLobbySelectedServer;

		m_pLobbyBackgroundView->Set_SlotTexture(
			strRowId,
			bSelected  ? "UI/Lobby/ServerSelect/row_selected.png"
			: bHovered ? "UI/Lobby/ServerSelect/row_over.png"
					   : "");
		// 생성 가능한 서버 행에는 인원 아이콘을, 불가능한 행에는 텍스트 단계에서 "생성 불가" 상태를 표시한다.
		m_pLobbyBackgroundView->Set_SlotVisible(strCountId, m_LobbyServers[i].bCreatable);
	}

	// 접속(서버 선택)은 선택 창만 연다. 선택 창의 intent를 받아 실제 월드 입장 명령을 제출하는 곳은 Update_CharacterSelectWindow다.
	{
		LOBBY_PRODUCT_RECT Rect{};
		bool_t bClicked = false;
		const bool_t bHovered =
			Get_LobbySlotRect(m_pLobbyBackgroundView.get(), "Lobby_JoinButton", Rect) && HoverAndClick(Rect, bClicked);
		const bool_t bEnabled = m_iLobbySelectedServer >= 0 && nullptr != m_pCharacterSelectWindowView &&
								CLevel_Lobby::Can_SubmitProductCommand();

		m_pLobbyBackgroundView->Set_SlotTexture(
			"Lobby_JoinButton",
			bHovered && bEnabled ? "UI/Lobby/ServerSelect/btn_join_over.png" : "");

		if (bClicked && bEnabled)
		{
			m_pCharacterSelectWindowView->Open();
			Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);
		}
	}

	// 종료 아이콘은 WM_CLOSE를 보내 기존 창 종료 흐름을 따른다. 로비의 환경설정 아이콘은 현재 hover 그림만 바꾼다.
	struct LOBBY_ICON_BUTTON
	{
		const char* pSlotId;
		const char* pOverTexture;
		bool_t bExit;
	};
	constexpr LOBBY_ICON_BUTTON IconButtons[2] = {
		{"Lobby_ExitIcon", "UI/Lobby/ServerSelect/btn_exit_over.png", true},
		{"Lobby_OptionIcon", "UI/Lobby/ServerSelect/btn_option_over.png", false},
	};

	for (const LOBBY_ICON_BUTTON& Icon : IconButtons)
	{
		LOBBY_PRODUCT_RECT Rect{};

		if (!Get_LobbySlotRect(m_pLobbyBackgroundView.get(), Icon.pSlotId, Rect))
		{
			continue;
		}

		// 아이콘보다 넓은 입력 사각형을 별도로 만든다. 현재 폭은 원래 폭+52, 높이는 54이며 위치를 왼쪽26·위6만큼 옮긴다.
		const LOBBY_PRODUCT_RECT HitRect{Rect.fX - 26.f, Rect.fY - 6.f, Rect.fWidth + 52.f, 54.f};
		bool_t bClicked = false;
		const bool_t bHovered = HoverAndClick(HitRect, bClicked);

		m_pLobbyBackgroundView->Set_SlotTexture(Icon.pSlotId, bHovered ? Icon.pOverTexture : "");

		if (bClicked && Icon.bExit)
		{
			Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);
			PostMessage(g_hWnd, WM_CLOSE, 0, 0);
		}
	}

	// 로비 배경 반복 flipbook과 로고 등장 animation의 표시 시간을 진행한다.
	m_pLobbyBackgroundView->Update(fTimeDelta);
}

// 로비의 선택창 intent를 기존 identity stage와 Lobby typed 명령으로 연결한다.
// 선택창은 roster 표시·입력을 소유하고 MainApp은 Level 및 다른 창과의 전환 순서를 조율한다.
// 호출 위치 · CLobbyScreens::Update
void CLobbyScreens::Update_CharacterSelectWindow(const f32_t fTimeDelta, CSystemOptionWindowView* options)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.CharacterSelectWindow.Update");
	// 판단 1. m_pCharacterSelectWindowView의 멤버 Is_Open에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCharacterSelectWindowView)
	{
		return;
	}

	// 판단 2. 월드에서 선택창 복귀를 요청한 상태라면 로비 명령 제출이 가능한 시점에 창을 열고 예약 플래그를 소비한다.
	if (m_bOpenCharacterSelectOnLobby && !m_pCharacterSelectWindowView->Is_Open() &&
		CLevel_Lobby::Can_SubmitProductCommand())
	{
		m_pCharacterSelectWindowView->Open();
		m_bOpenCharacterSelectOnLobby = false;
	}

	// 환경설정이 열려 있으면 선택창은 표시를 유지하되 입력 차단 인자를 받아 포인터·Escape 처리를 넘긴다.
	m_pCharacterSelectWindowView->Update(fTimeDelta, nullptr != options && options->Is_Open());

	switch (m_pCharacterSelectWindowView->Consume_Intent())
	{
	case CCharacterSelectWindowView::INTENT::START_CHARACTER:
	{
		// 현재 roster의 ID·class·nickname·외형과 일치하는 기존 캐릭터 입장을 pending으로 보관한 뒤 Bern 입장을 요청한다.
		// 새 캐릭터 생성으로 기록하지 않으며, 명령 제출 실패 시 pending만 취소한다. 실제 입장 확정은 이후 전환 흐름이 맡는다.
		CHARACTER_CLASS_ID eClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
		string strNickname;
		string strAppearance;
		string strCharacterId;

		m_pCharacterSelectWindowView->Get_StartCharacter(eClass, strNickname, strAppearance, strCharacterId);

		if (CCharacterSelectionState::Stage_ExistingEntry(eClass, strNickname, strAppearance, strCharacterId) &&
			!CLevel_Lobby::Submit_ProductCommand(LOBBY_STAGE::BERN))
		{
			CCharacterSelectionState::Cancel_PendingCreation();
		}

		break;
	}
	case CCharacterSelectWindowView::INTENT::OPEN_OPTIONS:
		// 판단 3. options의 참조를 얻은 경우에만 멤버 Open에 접근한다.
		if (nullptr != options)
		{
			options->Open();
		}
		break;
	case CCharacterSelectWindowView::INTENT::NEW_CHARACTER:
		// 판단 4. 빈 생성 슬롯이 아직 유효할 때 Character Select 입장 명령을 제출한다.
		// 승인 대기에는 선택창을 유지한다. 레벨이 바뀌면 상위 Update가 STATIC 창을 한 번 닫는다.
		if (CCharacterSelectionState::Select_CreationSlot(
				static_cast<size_t>(m_pCharacterSelectWindowView->Get_CreationSlot())))
		{
			(void)CLevel_Lobby::Submit_ProductCommand(LOBBY_STAGE::CHARACTER_SELECT);
		}
		break;
	case CCharacterSelectWindowView::INTENT::CLOSE:
		m_pCharacterSelectWindowView->Close();
		break;
	default:
		break;
	}
}

// 초기화가 UI/Lobby/LobbyServers.json의 표시용 행을 읽는다. 기존 목록·선택을 먼저 비우므로 실패하면 빈 목록이 남는다.
// 행별 타입을 확인하고 이름 없는 행을 건너뛰며, 유효한 첫 행을 기본 선택한다. 네트워크 endpoint 로더는 아니다.
void CLobbyScreens::Load_LobbyServers()
{
	m_LobbyServers.clear();
	m_iLobbySelectedServer = -1;

	const filesystem::path DataPath = CProjectDataRoot::Resolve(L"UI/Lobby/LobbyServers.json");
	ifstream Stream(DataPath, ios::binary);

	if (!Stream.is_open())
	{
		OutputDebugStringA("[Lobby] LobbyServers.json missing -- server list stays empty.\n");
		return;
	}

	const string Text((istreambuf_iterator<char>(Stream)), istreambuf_iterator<char>());
	DATA_JSON_VALUE Root;
	string Error;

	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		OutputDebugStringA(("[Lobby] LobbyServers.json parse failed: " + Error + "\n").c_str());
		return;
	}

	const DATA_JSON_VALUE* pServers = Root.Find("servers");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pServers의 JSON 형식을 먼저 확인한다.
	if (nullptr == pServers || !pServers->Is_Array())
	{
		return;
	}

	// 판단 2. m_LobbyServers에 넣을 값은 pServers->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& Value : pServers->Get_Array())
	{
		// 판단 2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!Value.Is_Object())
		{
			continue;
		}

		LOBBY_SERVER_ENTRY Entry{};

		// 문자열 필드만 UTF-8에서 wide 값으로 변환한다. 변환 성공 여부는 별도 진단하지 않고 아래 이름 검사로 빈 행을 제외한다.
		const auto ReadText = [&](const char* pKey, wstring& outText)
		{
			const DATA_JSON_VALUE* pText = Value.Find(pKey);

			// 판단 2-2. pText의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
			if (nullptr != pText && pText->Is_String())
			{
				(void)ConvertUtf8ToWide(pText->Get_String(), outText);
			}
		};

		ReadText("name", Entry.strName);
		ReadText("state", Entry.strState);
		ReadText("tag", Entry.strTag);

		if (const DATA_JSON_VALUE* pCount = Value.Find("characterCount"))
		{
			if (pCount->Is_Number() && pCount->Get_Number() >= 0.0)
			{
				Entry.iCharacterCount = static_cast<uint32_t>(pCount->Get_Number());
			}
		}

		if (const DATA_JSON_VALUE* pCounts = Value.Find("countsSavedCharacters"))
		{
			if (pCounts->Is_Boolean())
			{
				Entry.bCountsSavedCharacters = pCounts->Get_Boolean();
			}
		}

		if (const DATA_JSON_VALUE* pCreatable = Value.Find("creatable"))
		{
			if (pCreatable->Is_Boolean())
			{
				Entry.bCreatable = pCreatable->Get_Boolean();
			}
		}

		// 판단 2-3. 빈 이름로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (Entry.strName.empty())
		{
			continue;
		}

		m_LobbyServers.push_back(std::move(Entry));

		if (m_LobbyServers.size() >= LOBBY_SERVER_ROW_COUNT)
		{
			break;
		}
	}

	if (!m_LobbyServers.empty())
	{
		m_iLobbySelectedServer = 0;
	}
}
NS_END
