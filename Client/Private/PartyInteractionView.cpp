#include "PartyInteractionView.h"
#include "Client_StdDefines.h"
#include <DirectXColors.h>
#include "UILabelFont.h"
#include "UITextOcclusion.h"
#include "Character.h"
#include "GameInstance.h"
#include "UISoundPlayer.h"
#include "PlayerCommandSink.h"
#include "PlayerController.h"
#include "PartyTransferNotice.h"
#include "RuntimeAssetRoot.h"
#include "Transform.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include <cfloat>

using namespace LostArk::Shared;

// Matches Start_Guide admission in GameRoom_Guide.cpp (horizontal world meters).
static constexpr float GUIDE_START_DISTANCE_M = 10.f;

// 대표 호출 위치 · CPartyInteractionView::Update_ContextMenuTrigger (target에 player.iNetEntityId 전달)
static bool Can_Recruit(
	const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& match,
	const vector<Client::REPLICATED_PLAYER_VIEW>& players,
	const LostArk::Shared::NET_ENTITY_ID target)
{
	// 판단 1. players에서 iNetEntityId 값이 target와 일치하는 항목을 찾는다.
	if (!match.iMatchId || match.ePhase != COLOSSEUM_MATCH_PHASE::RECRUITING)
	{
		return false;
	}

	const auto local = std::find_if(
		players.begin(),
		players.end(),
		[](const auto& player)
		{
			return player.isLocal;
		});
	const auto mercenary = std::find_if(
		players.begin(),
		players.end(),
		[target](const auto& player)
		{
			return player.iNetEntityId == target;
		});

	if (local == players.end() || mercenary == players.end() ||
		mercenary->eControlKind != PLAYER_CONTROL_KIND::COLOSSEUM_MERCENARY_AI)
	{
		return false;
	}

	const auto own = std::find_if(
		match.Players.begin(),
		match.Players.end(),
		[&](const auto& row)
		{
			return row.iNetEntityId == local->iNetEntityId;
		});
	const auto candidate = std::find_if(
		match.Players.begin(),
		match.Players.end(),
		[target](const auto& row)
		{
			return row.iNetEntityId == target;
		});

	if (own == match.Players.end() || candidate == match.Players.end() || !own->bParticipant ||
		candidate->bParticipant || candidate->iTeam != own->iTeam)
	{
		return false;
	}

	return std::count_if(
			   match.Players.begin(),
			   match.Players.end(),
			   [&](const auto& row)
			   {
				   return row.iTeam == own->iTeam && row.bParticipant;
			   }) < 4;
}

/* Same MultiByteToWideChar pattern as Level_ValtanArena.cpp's own file-local
	   ConvertUtf8ToWide (this project already has that conversion duplicated per-file rather
	   than shared, e.g. WorldPlayerNameplateView.cpp's own Try_ConvertUtf8) -- for
	   m_strContextMenuTargetNickname (real player nickname, UTF-8) since
	   CGameInstance::Draw_Text needs a wide string. */
// 호출 위치 · CPartyInteractionView::Render_ContextMenuText
// staged의 값을 출력 참조 outWide로 옮긴다.
static bool_t Convert_NicknameToWide(const string& strUtf8, wstring& outWide)
{
	outWide.clear();

	// 판단 1. strUtf8에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (strUtf8.empty())
	{
		return false;
	}

	const int iRequiredLength = MultiByteToWideChar(
		CP_UTF8,
		MB_ERR_INVALID_CHARS,
		strUtf8.data(),
		static_cast<int>(strUtf8.size()),
		nullptr,
		0);

	if (iRequiredLength <= 0)
	{
		return false;
	}

	wstring staged(static_cast<size_t>(iRequiredLength), L'\0');

	if (iRequiredLength != MultiByteToWideChar(
							   CP_UTF8,
							   MB_ERR_INVALID_CHARS,
							   strUtf8.data(),
							   static_cast<int>(strUtf8.size()),
							   staged.data(),
							   iRequiredLength))
	{
		return false;
	}

	outWide = std::move(staged);

	return true;
}

NS_BEGIN(Client)
// 직접 호출 · CLevel_Bern::Update_InteractionsAndController(Level_Bern.cpp)
bool_t CPartyInteractionView::Update(
	CClientReplication& Replication,
	const shared_ptr<IPlayerCommandSink>& pCommandSink,
	const vector<REPLICATED_PLAYER_VIEW>& OtherPlayers,
	const INPUT_MODE inputMode)
{
	Update_TransferNotice(Replication);

	LostArk::Shared::S2C_PARTY_INVITE_RECEIVED received{};

	if (Replication.Try_Consume_PartyInviteReceived(received))
	{
		m_PendingInvite = received;
		m_isInvitePopupOpen = true;
		m_hasInvitePopupJustOpened = true;

		Client::Play_UISound(Client::UI_SOUND_CUE::POPUP_REQUEST);
	}

	const auto& match = Replication.Get_ColosseumMatchState();

	if (m_hasContextMenuTarget && m_bContextMercenary &&
		(m_iContextMatchId != match.iMatchId || !Can_Recruit(match, OtherPlayers, m_iContextMenuTargetNetEntityId)))
	{
		m_hasContextMenuTarget = false;
		m_pContextMenuView->Set_SlotVisible("PartyContextMenu_Panel", false);
		m_pContextMenuView->Set_SlotVisible("PartyContextMenu_HoverHighlight", false);
	}

	const bool_t acceptsPointer = inputMode != INPUT_MODE::SUSPENDED && GetForegroundWindow() == g_hWnd &&
								  !CUIInputRouter::Get().Is_CinematicSuppressed();

	(void)Update_ContextMenuTrigger(
		OtherPlayers,
		Replication.Get_PartyRoster(),
		match,
		acceptsPointer && inputMode == INPUT_MODE::WORLD_AND_POPUPS);
	m_bGuideStatusKnown = m_bGuideBusy = m_bGuideOwned = m_bGuideStartInRange = false;

	if (m_hasContextMenuTarget && m_bContextGuide)
	{
		const auto* state = Replication.Get_GuideState();
		const auto local = std::find_if(
			OtherPlayers.begin(),
			OtherPlayers.end(),
			[](const REPLICATED_PLAYER_VIEW& player)
			{
				return player.isLocal;
			});

		m_bGuideStatusKnown = state && state->iGuideNetEntityId == m_iContextMenuTargetNetEntityId;

		if (m_bGuideStatusKnown)
		{
			m_bGuideBusy = state->iOwnerNetEntityId != LostArk::Shared::INVALID_NET_ENTITY_ID;
			m_bGuideOwned =
				m_bGuideBusy && local != OtherPlayers.end() && state->iOwnerNetEntityId == local->iNetEntityId;
		}

		const auto target = std::find_if(
			OtherPlayers.begin(),
			OtherPlayers.end(),
			[this](const REPLICATED_PLAYER_VIEW& player)
			{
				return player.iNetEntityId == m_iContextMenuTargetNetEntityId;
			});

		if (local != OtherPlayers.end() && target != OtherPlayers.end())
		{
			const auto ownerBody = local->pCharacter.lock();
			const auto guideBody = target->pCharacter.lock();
			const auto ownerTransform = ownerBody ? ownerBody->Get_Transform() : nullptr;
			const auto guideTransform = guideBody ? guideBody->Get_Transform() : nullptr;

			if (ownerTransform && guideTransform)
			{
				const vector_t delta = XMVectorSetY(
					XMVectorSubtract(
						ownerTransform->Get_State(STATE::POSITION),
						guideTransform->Get_State(STATE::POSITION)),
					0.f);

				m_bGuideStartInRange =
					XMVectorGetX(XMVector3LengthSq(delta)) <= GUIDE_START_DISTANCE_M * GUIDE_START_DISTANCE_M;
			}
		}
	}

	// 닫기·수락으로 창 상태가 바뀌어도 이 물리 클릭은 아래 캐릭터에 넘기지 않는다.
	const bool_t ownsMouse = m_hasContextMenuTarget || m_isInvitePopupOpen;

	if (acceptsPointer && ownsMouse)
	{
		auto& router = CUIInputRouter::Get();
		router.Claim_ModalMouse_This_Frame();

		// 판단 1. m_isInvitePopupOpen에 따라 실행 대상이 갈린다. 이 조건이면 Update_InviteInput 호출로 진행하고 반대쪽은
		// Update_ContextMenuInput 호출을 수행한다.
		if (m_isInvitePopupOpen)
		{
			Update_InviteInput(pCommandSink);
		}
		else
		{
			Update_ContextMenuInput(pCommandSink);
		}

		const auto viewport = CGameInstance::Get().Get_ViewportSize();
		(void)router.Is_Clicked(0.f, 0.f, viewport.x, viewport.y, viewport.x, viewport.y);
	}

	return ownsMouse;
}

void CPartyInteractionView::Update_TransferNotice(CClientReplication& Replication)
{
	// 판단 1. 복제기에 도착한 파티 이동 결과를 한 번 소비하고 실패 사유에 대응하는 안내 문구와 표시 만료 시각을 설정한다.
	LostArk::Shared::S2C_PARTY_TRANSFER_RESULT transferResult{};

	if (Replication.Try_Consume_PartyTransferResult(transferResult))
	{
		const wchar_t* notice = Get_PartyTransferFailureText(transferResult.eResult);

		m_strTransferFailureNotice = nullptr != notice ? notice : L"";
		m_TransferNoticeExpiresAt = std::chrono::steady_clock::now() + std::chrono::seconds(8);
	}
}

void CPartyInteractionView::Render_TransferNoticeText()
{
	// 판단 1. 파티 이동 실패 문구가 있고 만료 전일 때 현재 뷰포트의 가로 중앙·높이 20% 위치에 주황색 알림을 그린다.
	if (!m_strTransferFailureNotice.empty() && std::chrono::steady_clock::now() < m_TransferNoticeExpiresAt)
	{
		const float2_t viewport = CGameInstance::Get().Get_ViewportSize();
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			m_strTransferFailureNotice.c_str(),
			float2_t(viewport.x * 0.5f, viewport.y * 0.2f),
			Colors::Orange,
			0.f,
			float2_t(0.5f, 0.5f),
			viewport.y / 1080.f);
	}
}

void CPartyInteractionView::Render_InvitePopupText()
{
	Render_TransferNoticeText();

	if (!m_isInvitePopupOpen || m_hasInvitePopupJustOpened || nullptr == m_pInviteView)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t textScaleX = vViewportSize.x / 1280.f;
	const f32_t textScaleY = vViewportSize.y / 720.f;
	const f32_t textUiScale = (std::min)(textScaleX, textScaleY);
	const auto Fn_DrawCentered = [&](f32_t fCenterX,
									 f32_t fCenterY,
									 const wchar_t* pLabel,
									 f32_t fTargetHeight,
									 const fvector_t& vColor,
									 f32_t fMaxWidth = 0.f)
	{
		/* Baked size at 1:1 on whole pixels (UILabelFont), shrunk only when it would not fit. */
		(void)UILabelFont::Draw_Centered(
			TEXT("Font_YoonGasiIIM"),
			pLabel,
			fCenterX * textScaleX,
			fCenterY * textScaleY,
			fTargetHeight * textUiScale,
			vColor,
			fMaxWidth * textScaleX);
	};

	f32_t fTitleX = 0.f, fTitleY = 0.f, fTitleW = 0.f, fTitleH = 0.f;

	if (m_pInviteView->Get_SlotRect("PartyInvite_TitleTextBox", fTitleX, fTitleY, fTitleW, fTitleH))
	{
		// "파티초대"
		Fn_DrawCentered(
			fTitleX + fTitleW * 0.5f,
			fTitleY + fTitleH * 0.5f,
			L"\xD30C\xD2F0\xCD08\xB300",
			16.8f,
			Colors::White);
	}

	f32_t fDescX = 0.f, fDescY = 0.f, fDescW = 0.f, fDescH = 0.f;

	if (m_pInviteView->Get_SlotRect("PartyInvite_DescTextBox", fDescX, fDescY, fDescW, fDescH))
	{
		// "161기의 마지막 여정을 함께 하시겠습니까?"
		Fn_DrawCentered(
			fDescX + fDescW * 0.5f,
			fDescY + fDescH * 0.5f,
			L"161\xAE30\xC758 \xB9C8\xC9C0\xB9C9 \xC5EC\xC815\xC744 \xD568\xAED8 "
			L"\xD558\xC2DC\xACA0\xC2B5\xB2C8\xAE4C?",
			12.6f,
			Colors::White,
			fDescW);
	}

	// CPartyInteractionView::Render_InvitePopupText의 BUTTON_LABELS에서 pButtonSlotId, pIconSlotId를 함께 보관한다.
	struct MODAL_BUTTON_LABEL
	{
		const char_t* pButtonSlotId;
		const char_t* pIconSlotId;
		const wchar_t* pLabel;
	};
	const MODAL_BUTTON_LABEL BUTTON_LABELS[] = {
		{"PartyInvite_ConfirmButton", "PartyInvite_AcceptIcon", L"\xC218\xB77D"}, // "수락"
		{"PartyInvite_CancelButton", "PartyInvite_DeclineIcon", L"\xAC70\xC808"}, // "거절"
	};

	for (const MODAL_BUTTON_LABEL& Label : BUTTON_LABELS)
	{
		f32_t fButtonX = 0.f, fButtonY = 0.f, fButtonW = 0.f, fButtonH = 0.f;
		f32_t fIconX = 0.f, fIconY = 0.f, fIconW = 0.f, fIconH = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pInviteView->Get_SlotRect(Label.pButtonSlotId, fButtonX, fButtonY, fButtonW, fButtonH) ||
			!m_pInviteView->Get_SlotRect(Label.pIconSlotId, fIconX, fIconY, fIconW, fIconH))
		{
			continue;
		}

		const f32_t fIconRight = fIconX + fIconW;
		const f32_t fButtonRight = fButtonX + fButtonW;

		Fn_DrawCentered(
			(fIconRight + fButtonRight) * 0.5f,
			fButtonY + fButtonH * 0.5f,
			Label.pLabel,
			fButtonH * 0.48f,
			Colors::White);
	}
}

void CPartyInteractionView::Render_ContextMenuText()
{
	// 판단 1. Get_ViewportSize 호출에 필요한 m_pContextMenuView의 조건을 먼저 확인한다. !m_hasContextMenuTarget || nullptr
	// == m_pContextMenuView인 경우에는 이 호출을 끝낸다.
	if (!m_hasContextMenuTarget || nullptr == m_pContextMenuView)
	{
		return;
	}

	f32_t fPanelX = 0.f, fPanelY = 0.f, fPanelW = 0.f, fPanelH = 0.f;
	f32_t fButtonX = 0.f, fButtonY = 0.f, fButtonW = 0.f, fButtonH = 0.f;

	// 판단 2. Get_ViewportSize 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pContextMenuView->Get_SlotRect("PartyContextMenu_Panel", fPanelX, fPanelY, fPanelW, fPanelH) ||
		!m_pContextMenuView->Get_SlotRect("PartyContextMenu_HoverHighlight", fButtonX, fButtonY, fButtonW, fButtonH))
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fResolutionWidth = m_pContextMenuView->Get_ResolutionWidth();
	const f32_t fResolutionHeight = m_pContextMenuView->Get_ResolutionHeight();

	if (fResolutionWidth <= 0.f || fResolutionHeight <= 0.f)
	{
		return;
	}

	const f32_t textScaleX = vViewportSize.x / fResolutionWidth;
	const f32_t textScaleY = vViewportSize.y / fResolutionHeight;
	const f32_t textUiScale = (std::min)(textScaleX, textScaleY);

	wstring strNickname;

	if (Convert_NicknameToWide(m_strContextMenuTargetNickname, strNickname))
	{
		/* A long nickname shrinks to the name box instead of running out of it. Same
		   IM_COL32(255,255,0,255) yellow the old ImGui draw used. */
		(void)UILabelFont::Draw_Centered(
			TEXT("Font_YoonGasiIIM"),
			strNickname.c_str(),
			(fPanelX + fPanelW * 0.5f) * textScaleX,
			(fPanelY + fPanelH * 0.5f) * textScaleY,
			fPanelH * 0.5f * textUiScale,
			XMVectorSet(1.f, 1.f, 0.f, 1.f),
			(fPanelW - 12.f) * textScaleX);
	}

	// "파티초대"
	const wchar_t* INVITE_LABEL =
		m_bContextGuide
			? (!m_bGuideStatusKnown ? L"\uAC00\uC774\uB4DC - \uC0C1\uD0DC \uD655\uC778 \uC911"
			   : m_bGuideOwned      ? L"\uAC00\uC774\uB4DC - \uC548\uB0B4 \uC885\uB8CC"
			   : m_bGuideBusy       ? L"\uAC00\uC774\uB4DC - \uB2E4\uB978 \uD50C\uB808\uC774\uC5B4 \uC548\uB0B4 \uC911"
			   : !m_bGuideStartInRange ? L"\uAC00\uC774\uB4DC - \uAC00\uAE4C\uC774 \uAC00\uC11C \uC2DC\uC791"
									   : L"\uAC00\uC774\uB4DC - \uCC28\uC6D0\uC220\uC0AC \uC548\uB0B4 \uC2DC\uC791")
		: m_bContextMercenary ? L"\xC6A9\xBCD1 \xCD08\xB300"
							  : L"\xD30C\xD2F0\xCD08\xB300";

	(void)UILabelFont::Draw_Centered(
		TEXT("Font_YoonGasiIIM"),
		INVITE_LABEL,
		(fButtonX + fButtonW * 0.5f) * textScaleX,
		(fButtonY + fButtonH * 0.5f) * textScaleY,
		fButtonH * 0.5f * textUiScale,
		Colors::White,
		(fButtonW - 12.f) * textScaleX);
}

// 현재 열린 파티 컨텍스트 메뉴 등 텍스트를 가리는 UI가 있을 때 그 영역을 가림 목록에 등록한다.
void CPartyInteractionView::Register_TextOccluders() const
{
	if (m_hasContextMenuTarget && nullptr != m_pContextMenuView)
	{
		CUITextOcclusion::Get().Add_SlotOccluder(UI_TEXT_LAYER::MODAL, *m_pContextMenuView, "PartyContextMenu_Panel");
	}

	if (m_isInvitePopupOpen && nullptr != m_pInviteView)
	{
		CUITextOcclusion::Get().Add_SlotOccluder(UI_TEXT_LAYER::MODAL, *m_pInviteView, "PartyInvite_Panel");
	}
}

// 직접 호출 · CLevel_Bern::Initialize(Level_Bern.cpp)
void CPartyInteractionView::Initialize(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const uint32_t iOwnerLevelIndex)
{
	m_pInviteView = std::make_unique<CUILayoutRuntime>(
		pDevice,
		pContext,
		iOwnerLevelIndex,
		TEXT("Layer_UI"),
		L"UI/Party/PartyInviteConfirm_Layout.json");
	m_pInviteView->Set_SlotVisible("PartyInvite_Panel", false);
	m_pInviteView->Set_SlotVisible("PartyInvite_ConfirmButton", false);
	m_pInviteView->Set_SlotVisible("PartyInvite_CancelButton", false);
	m_pInviteView->Set_SlotVisible("PartyInvite_TitleTextBox", false);
	m_pInviteView->Set_SlotVisible("PartyInvite_DescTextBox", false);
	m_pInviteView->Set_SlotVisible("PartyInvite_AcceptIcon", false);
	m_pInviteView->Set_SlotVisible("PartyInvite_DeclineIcon", false);

	/* Migrated off CHUDRuntimeView/ImGui -- real CUI_Sprite GameObjects on the calling Level's
	   own "Layer_UI" (see .md/TJ/08-31/2026-08-31_ImGui_런타임UI_전환_PLAN.md). Hidden at
	   construction since a CUI_Sprite defaults to fully visible/opaque, unlike the old ImGui
	   path which simply never drew anything outside BeginPopupModal. */
	m_pContextMenuView = std::make_unique<CUILayoutRuntime>(
		pDevice,
		pContext,
		iOwnerLevelIndex,
		TEXT("Layer_UI"),
		L"UI/Party/PartyContextMenu_Layout.json");
	m_pContextMenuView->Set_SlotVisible("PartyContextMenu_Panel", false);
	m_pContextMenuView->Set_SlotVisible("PartyContextMenu_HoverHighlight", false);

	/* Captured once, before either slot ever moves -- see this member's own declaration
	   comment for why re-reading this at open time would be wrong after the first open. */
	f32_t fPanelX = 0.f, fPanelY = 0.f, fPanelW = 0.f, fPanelH = 0.f;
	f32_t fHighlightX = 0.f, fHighlightY = 0.f, fHighlightW = 0.f, fHighlightH = 0.f;

	if (m_pContextMenuView->Get_SlotRect("PartyContextMenu_Panel", fPanelX, fPanelY, fPanelW, fPanelH) &&
		m_pContextMenuView
			->Get_SlotRect("PartyContextMenu_HoverHighlight", fHighlightX, fHighlightY, fHighlightW, fHighlightH))
	{
		m_fContextMenuHighlightOffsetX = fHighlightX - fPanelX;
		m_fContextMenuHighlightOffsetY = fHighlightY - fPanelY;
		m_ContextPanelSize = {fPanelW, fPanelH};
		m_ContextButtonSize = {fHighlightW, fHighlightH};
	}

	/* Same first-draw-invisible issue CLevel_Bern's Valtan-entry popup had --
	   see Level_Bern::Initialize's own warm-up comment. A bare space doesn't
	   actually warm anything (DirectXTK's SpriteFont::DrawString skips the
	   SpriteBatch::Draw() call for a whitespace glyph, so Begin()/End() ran
	   with nothing queued) -- a real non-degenerate glyph is required. */
	CGameInstance::Get().Draw_Text(
		TEXT("Font_YoonGasiIIM"),
		L"\xD30C\xD2F0\xCD08\xB300",
		float2_t(-1000.f, -1000.f),
		Colors::White,
		0.f,
		float2_t(0.5f, 0.5f),
		1.f);
}

// 호출 위치 · CPartyInteractionView::Update
bool_t CPartyInteractionView::Update_ContextMenuTrigger(
	const vector<REPLICATED_PLAYER_VIEW>& OtherPlayers,
	const LostArk::Shared::S2C_PARTY_ROSTER& Roster,
	const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& Match,
	const bool_t worldInteractionAllowed)
{
	if (!worldInteractionAllowed || !CUIInputRouter::Get().Is_RightClickEdge() || m_hasContextMenuTarget ||
		m_isInvitePopupOpen || 0 == (CGameInstance::Get().Get_DIMouseState(DIM::RB) & 0x80))
	{
		return false;
	}

	vector_t rayOrigin{}, rayDirection{};

	// 판단 1. XMVector3Normalize도 rayDirection를 사용하므로 먼저 Try_PickWorldRay의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CPlayerController::Try_PickWorldRay(rayOrigin, rayDirection))
	{
		return false;
	}

	rayDirection = XMVector3Normalize(rayDirection);

	/* Distance-independent: a player click has to work no matter how far
	   away the target is on screen, unlike the Valtan-entry NPC click which
	   is deliberately close-range only. CHARACTER_PICK_RADIUS is a generous
	   clickable capsule radius around the character's own root position. */
	constexpr f32_t CHARACTER_PICK_RADIUS = 1.2f;
	f32_t fBestRayParameter = FLT_MAX;
	const REPLICATED_PLAYER_VIEW* pHit = nullptr;

	for (const REPLICATED_PLAYER_VIEW& player : OtherPlayers)
	{
		if (player.isLocal)
		{
			continue;
		}

		if (Match.iMatchId)
		{
			if (!Can_Recruit(Match, OtherPlayers, player.iNetEntityId))
			{
				continue;
			}
		}
		else if (
			player.eControlKind != LostArk::Shared::PLAYER_CONTROL_KIND::HUMAN &&
			player.eControlKind != LostArk::Shared::PLAYER_CONTROL_KIND::GUIDE_AI)
		{
			continue;
		}

		/* The menu's only item is the invite: someone already in this party has nothing to
		   be offered, so the right-click falls through as if it hit no one. */
		const bool_t bAlreadyMember = std::any_of(
			Roster.Members.begin(),
			Roster.Members.end(),
			[&player](const LostArk::Shared::PARTY_ROSTER_MEMBER& Member)
			{
				return Member.iNetEntityId == player.iNetEntityId;
			});

		if (bAlreadyMember || (Roster.GuideCompanion && Roster.GuideCompanion->iNetEntityId == player.iNetEntityId))
		{
			continue;
		}

		const shared_ptr<CCharacter> pCharacter = player.pCharacter.lock();

		// 판단 2. pCharacter의 멤버 Get_Transform에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pCharacter)
		{
			continue;
		}

		const shared_ptr<Engine::CTransform> pTransform = pCharacter->Get_Transform();

		if (nullptr == pTransform)
		{
			continue;
		}

		const vector_t vCharacterPos = pTransform->Get_State(STATE::POSITION);
		const f32_t fRayParameter =
			XMVectorGetX(XMVector3Dot(XMVectorSubtract(vCharacterPos, rayOrigin), rayDirection));

		if (fRayParameter < 0.f)
		{
			continue;
		}

		const vector_t vClosestPoint = XMVectorAdd(rayOrigin, XMVectorScale(rayDirection, fRayParameter));
		const f32_t fDistanceSq = XMVectorGetX(XMVector3LengthSq(XMVectorSubtract(vCharacterPos, vClosestPoint)));

		if (fDistanceSq > CHARACTER_PICK_RADIUS * CHARACTER_PICK_RADIUS)
		{
			continue;
		}

		/* Nearest-to-camera hit wins when characters overlap on screen. */
		if (fRayParameter < fBestRayParameter)
		{
			fBestRayParameter = fRayParameter;
			pHit = &player;
		}
	}

	if (nullptr == pHit)
	{
		return false;
	}

	// 메뉴의 위치도 이 프레임의 우클릭과 같은 커서 표본을 문서 기준 좌표로 변환한다.
	if (!m_pContextMenuView)
	{
		return false;
	}

	const f32_t fResolutionWidth = m_pContextMenuView->Get_ResolutionWidth();
	const f32_t fResolutionHeight = m_pContextMenuView->Get_ResolutionHeight();

	if (!CUIInputRouter::Get()
			 .Get_MousePosition(fResolutionWidth, fResolutionHeight, m_fContextMenuScreenX, m_fContextMenuScreenY))
	{
		return false;
	}

	m_bContextGuide = pHit->eControlKind == LostArk::Shared::PLAYER_CONTROL_KIND::GUIDE_AI;

	const f32_t panelWidth = m_bContextGuide ? (std::max)(320.f, m_ContextPanelSize.x) : m_ContextPanelSize.x;
	const f32_t buttonWidth = m_bContextGuide ? (std::max)(320.f, m_ContextButtonSize.x) : m_ContextButtonSize.x;

	m_fContextMenuScreenX =
		(std::max)(0.f,
				   (std::min)(m_fContextMenuScreenX,
							  fResolutionWidth - (std::max)(panelWidth, buttonWidth + m_fContextMenuHighlightOffsetX)));
	m_fContextMenuScreenY =
		(std::max)(0.f,
				   (std::min)(m_fContextMenuScreenY,
							  fResolutionHeight - (std::max)(m_ContextPanelSize.y,
															 m_ContextButtonSize.y + m_fContextMenuHighlightOffsetY)));
	m_pContextMenuView->Set_SlotRect(
		"PartyContextMenu_Panel",
		m_fContextMenuScreenX,
		m_fContextMenuScreenY,
		panelWidth,
		m_ContextPanelSize.y);
	m_pContextMenuView->Set_SlotRect(
		"PartyContextMenu_HoverHighlight",
		m_fContextMenuScreenX + m_fContextMenuHighlightOffsetX,
		m_fContextMenuScreenY + m_fContextMenuHighlightOffsetY,
		buttonWidth,
		m_ContextButtonSize.y);
	m_pContextMenuView->Set_SlotVisible("PartyContextMenu_Panel", true);
	m_pContextMenuView->Set_SlotVisible("PartyContextMenu_HoverHighlight", true);

	m_iContextMenuTargetNetEntityId = pHit->iNetEntityId;
	m_strContextMenuTargetNickname = pHit->strNickname;
	m_bContextMercenary = pHit->eControlKind == LostArk::Shared::PLAYER_CONTROL_KIND::COLOSSEUM_MERCENARY_AI;
	m_iContextMatchId = m_bContextMercenary ? Match.iMatchId : 0u;
	m_hasContextMenuTarget = true;
	m_hasContextMenuJustOpened = true;

	return true;
}

void CPartyInteractionView::Update_ContextMenuInput(const shared_ptr<IPlayerCommandSink>& pCommandSink)
{
	// 판단 1. m_pContextMenuView의 멤버 Get_SlotRect에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pContextMenuView)
	{
		return;
	}

	/* Captured before clearing -- the outside-right-click-close check below must not fire on
	   this same frame the menu opened on (opening is also a right-click, so
	   Router.Is_RightClickEdge() would otherwise read true the instant the menu appears and
	   close it immediately). */
	const bool_t wasJustOpenedThisFrame = m_hasContextMenuJustOpened;

	m_hasContextMenuJustOpened = false;

	if (!m_hasContextMenuTarget)
	{
		return;
	}

	/* Panel (Name Box, shows the target's nickname) and Button (Black box, the actual
	   "파티초대" invite action) already sit at wherever Update_ContextMenuTrigger's
	   Set_SlotPosition calls moved them (the click point + their authored relative offset) --
	   this function only needs their current rects for hover/click, not any repositioning. */
	f32_t fPanelX = 0.f, fPanelY = 0.f, fPanelW = 0.f, fPanelH = 0.f;
	f32_t fButtonX = 0.f, fButtonY = 0.f, fButtonW = 0.f, fButtonH = 0.f;

	if (!m_pContextMenuView->Get_SlotRect("PartyContextMenu_Panel", fPanelX, fPanelY, fPanelW, fPanelH) ||
		!m_pContextMenuView->Get_SlotRect("PartyContextMenu_HoverHighlight", fButtonX, fButtonY, fButtonW, fButtonH))
	{
		m_hasContextMenuTarget = false;
		return;
	}

	const f32_t fResolutionWidth = m_pContextMenuView->Get_ResolutionWidth();
	const f32_t fResolutionHeight = m_pContextMenuView->Get_ResolutionHeight();
	CUIInputRouter& Router = CUIInputRouter::Get();

	const bool_t isButtonHovered =
		Router.Is_Hovered(fButtonX, fButtonY, fButtonW, fButtonH, fResolutionWidth, fResolutionHeight);

	/* Same darken-when-not-hovered feedback as the old IM_COL32(210,210,210,255) tint. */
	m_pContextMenuView->Set_SlotTint(
		"PartyContextMenu_HoverHighlight",
		isButtonHovered ? float4_t(1.f, 1.f, 1.f, 1.f) : float4_t(210.f / 255.f, 210.f / 255.f, 210.f / 255.f, 1.f));

	const bool guideDisabled = m_bContextGuide && (!m_bGuideStatusKnown || (m_bGuideBusy && !m_bGuideOwned) ||
												   (!m_bGuideBusy && !m_bGuideStartInRange));

	if (guideDisabled)
	{
		m_pContextMenuView->Set_SlotTint("PartyContextMenu_HoverHighlight", float4_t(.5f, .5f, .5f, 1.f));
	}

	bool_t closeMenu = false;

	if (isButtonHovered)
	{
		/* Is_Hovered(button) above already true, so this call's own internal hover check
		   claims the mouse for this frame regardless of whether the click edge fires too --
		   the menu keeps owning input while the cursor sits over its button. */
		// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
		if (!wasJustOpenedThisFrame &&
			Router.Is_Clicked(fButtonX, fButtonY, fButtonW, fButtonH, fResolutionWidth, fResolutionHeight) &&
			!guideDisabled)
		{
			// 판단 2-1. pCommandSink의 참조를 얻은 경우에만 멤버 Request_GuideControl에 접근한다.
			if (nullptr != pCommandSink)
			{
				if (m_bContextGuide)
				{
					LostArk::Shared::C2S_GUIDE_CONTROL request;
					request.iRequestSequence = m_iNextRequestSequence++;
					request.iGuideNetEntityId = m_iContextMenuTargetNetEntityId;
					request.eAction = m_bGuideOwned ? LostArk::Shared::GUIDE_CONTROL_ACTION::STOP
													: LostArk::Shared::GUIDE_CONTROL_ACTION::START;
					pCommandSink->Request_GuideControl(request);
				}
				else if (m_bContextMercenary)
				{
					pCommandSink->Request_ColosseumRecruit(
						m_iNextRequestSequence++,
						m_iContextMatchId,
						m_iContextMenuTargetNetEntityId);
				}
				else
				{
					pCommandSink->Request_PartyInvite(m_iNextRequestSequence++, m_iContextMenuTargetNetEntityId);
				}
			}

			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			closeMenu = true;
		}
	}
	else
	{
		/* Still owns the mouse while open even when hovering neither its own button nor
		   nothing at all -- matches the old BeginPopupModal's own always-capture behavior. */
		Router.Claim_Mouse_This_Frame();

		/* Right-click anywhere outside the menu's own art (Panel ∪ HoverHighlight) dismisses
		   it without sending an invite -- the real dismiss gesture, not a left click.
		   wasJustOpenedThisFrame excludes the opening right-click itself, which would
		   otherwise read as "right-click outside" on this exact frame (the cursor is over the
		   clicked character in the 3D world, not this 2D menu rect) and instantly re-close the
		   menu the same frame it opened. */
		const f32_t fMenuX = (std::min)(fPanelX, fButtonX);
		const f32_t fMenuY = (std::min)(fPanelY, fButtonY);
		const f32_t fMenuRight = (std::max)(fPanelX + fPanelW, fButtonX + fButtonW);
		const f32_t fMenuBottom = (std::max)(fPanelY + fPanelH, fButtonY + fButtonH);
		const bool_t isMenuHovered = Router.Is_Hovered(
			fMenuX,
			fMenuY,
			fMenuRight - fMenuX,
			fMenuBottom - fMenuY,
			fResolutionWidth,
			fResolutionHeight);

		if (!wasJustOpenedThisFrame && !isMenuHovered && Router.Is_RightClickEdge())
		{
			closeMenu = true;
		}
	}

	if (closeMenu)
	{
		m_hasContextMenuTarget = false;
		m_pContextMenuView->Set_SlotVisible("PartyContextMenu_Panel", false);
		m_pContextMenuView->Set_SlotVisible("PartyContextMenu_HoverHighlight", false);
	}
}

// m_pInviteView가 null인 경우 이 단계에서 반환한다. m_pInviteView->Set_SlotTexture에 button.pSlotId를 인자로 전달한다.
void CPartyInteractionView::Update_InviteInput(const shared_ptr<IPlayerCommandSink>& pCommandSink)
{
	// 판단 1. m_pInviteView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pInviteView)
	{
		return;
	}

	const bool_t justOpened = m_hasInvitePopupJustOpened;

	if (justOpened)
	{
		static constexpr const char* SLOTS[7] = {
			"PartyInvite_Panel",
			"PartyInvite_ConfirmButton",
			"PartyInvite_CancelButton",
			"PartyInvite_TitleTextBox",
			"PartyInvite_DescTextBox",
			"PartyInvite_AcceptIcon",
			"PartyInvite_DeclineIcon",
		};

		for (const char* pSlotId : SLOTS)
		{
			m_pInviteView->Set_SlotVisible(pSlotId, true);
		}

		m_hasInvitePopupJustOpened = false;
	}

	if (!m_isInvitePopupOpen)
	{
		return;
	}

	const f32_t fResolutionWidth = m_pInviteView->Get_ResolutionWidth();
	const f32_t fResolutionHeight = m_pInviteView->Get_ResolutionHeight();
	CUIInputRouter& Router = CUIInputRouter::Get();
	Router.Claim_Mouse_This_Frame();

	// CPartyInteractionView::Update_InviteInput의 BUTTONS 표에서 한 행을 구성한다. pSlotId, isConfirm를 같은 행에서 읽는다.
	struct MODAL_BUTTON
	{
		const char* pSlotId;
		bool_t isConfirm;
	};
	static constexpr MODAL_BUTTON BUTTONS[2] = {
		{"PartyInvite_ConfirmButton", true},
		{"PartyInvite_CancelButton", false},
	};

	bool_t acceptClicked = false;
	bool_t declineClicked = false;

	for (const MODAL_BUTTON& button : BUTTONS)
	{
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

		// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pInviteView->Get_SlotRect(button.pSlotId, fX, fY, fW, fH))
		{
			continue;
		}

		const bool_t isHovered = Router.Is_Hovered(fX, fY, fW, fH, fResolutionWidth, fResolutionHeight);

		m_pInviteView->Set_SlotTexture(
			button.pSlotId,
			isHovered ? "UI/ClassSelect/Common/NormalButtonHover.png" : "UI/ClassSelect/Common/NormalButton.png");

		if (!justOpened && isHovered && Router.Is_Clicked(fX, fY, fW, fH, fResolutionWidth, fResolutionHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);

			if (button.isConfirm)
			{
				acceptClicked = true;
			}
			else
			{
				declineClicked = true;
			}
		}
	}

	if (acceptClicked || declineClicked)
	{
		// 판단 3. pCommandSink의 참조를 얻은 경우에만 멤버 Request_PartyInviteRespond에 접근한다.
		if (nullptr != pCommandSink)
		{
			pCommandSink->Request_PartyInviteRespond(
				m_iNextRequestSequence++,
				m_PendingInvite.iFromNetEntityId,
				acceptClicked);
		}

		if (acceptClicked)
		{
			const std::filesystem::path soundPath =
				CRuntimeAssetRoot::Resolve(L"Sound/UI/System/sys_party_request_accept1__233892976.wav");

			CGameInstance::Get().Play_Sound(soundPath.wstring(), 1.f);
		}

		m_isInvitePopupOpen = false;
		m_PendingInvite = {};
		static constexpr const char* SLOTS[7] = {
			"PartyInvite_Panel",
			"PartyInvite_ConfirmButton",
			"PartyInvite_CancelButton",
			"PartyInvite_TitleTextBox",
			"PartyInvite_DescTextBox",
			"PartyInvite_AcceptIcon",
			"PartyInvite_DeclineIcon",
		};

		for (const char* pSlotId : SLOTS)
		{
			m_pInviteView->Set_SlotVisible(pSlotId, false);
		}
	}
}
NS_END
