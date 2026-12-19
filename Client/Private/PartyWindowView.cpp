#include "PartyWindowView.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "UITextOcclusion.h"
#include <DirectXColors.h>
#include "GameInstance.h"
#include "ReplicatedPlayerHealth.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"

/* Same six playable classes CLASS_LIST_ENTRIES in Level_CharacterSelect.cpp maps to their
UI/ClassSelect/<Class>/ folder -- kept as its own small table here rather than reusing that
file's anonymous-namespace helper, since this is the only thing this view needs from it. */
// 호출 위치 · CPartyWindowView::Sync_From_Roster (characterClass에 Member.eCharacterClass 전달)
// 열거값을 CHARACTER_CLASS_ID::LANCE_MASTER → "LanceMaster", CHARACTER_CLASS_ID::GUNSLINGER → "Gunslinger" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
static const char_t* Get_ClassSelectFolderName(const CHARACTER_CLASS_ID characterClass)
{
	switch (characterClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "LanceMaster";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "Gunslinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "DimensionMaster";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "GuardianKnight";
	default:
		return nullptr;
	}
}

// 대표 호출 위치 · CPartyWindowView::Update (반환값을 strSymbol에 저장)
// 행의 접두사와 번호를 결합해 파티 목록의 해당 행 슬롯을 찾을 ID를 만든다.
static string Row_SlotId(const char_t* pPrefix, const size_t iRow)
{
	return string(pPrefix) + std::to_string(iRow);
}

// 호출 위치 · CPartyWindowView::RenderText
// strUtf8가 비어 있는 경우 false를 반환한다.
static bool_t Convert_NicknameToWide(const string& strUtf8, wstring_t& outWide)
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

// 파티 창 레이아웃의 슬롯 ID를 읽어 둔다. 로스터가 도착하기 전에는 모든 파티 행을 숨긴다.
// 생성 위치 · CPlayerWindowSet::Initialize_PartyAndCharacterWindows(PlayerWindowLifecycle.cpp)에서 이 형식의 소유 객체를 생성한다.
CPartyWindowView::CPartyWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pView{make_unique<CUILayoutRuntime>(
		  pDevice, pContext, ETOUI(LEVEL::STATIC), TEXT("Layer_UI"), L"UI/Party/PartyWindow_Layout.json")}
	  // "161기 최후의 4인"
	  ,
	  m_strPartyTitle{"161\xea\xb8\xb0 \xec\xb5\x9c\xed\x9b\x84\xec\x9d\x98 4\xec\x9d\xb8"}
{
	m_SlotIds = m_pView->Get_SlotIds();
	/* A CUI_Sprite is visible from construction, unlike the old drawlist path that simply drew
	nothing while the roster was empty. */
	Hide_AllRows();
}

CPartyWindowView::~CPartyWindowView()
{
}

void CPartyWindowView::Cancel_Interaction()
{
	m_Drag.Reset();
}

// m_pView가 null인 경우 또는 m_Members가 비어 있는 경우 이 단계에서 반환한다. Occlusion.Add_SlotOccluder에 UI_TEXT_LAYER::HUD, "PartyWindow_TitleBg"를 인자로 전달한다.
void CPartyWindowView::Register_TextOccluders() const
{
	if (nullptr == m_pView || m_Members.empty())
	{
		return;
	}

	CUITextOcclusion& Occlusion = CUITextOcclusion::Get();
	Occlusion.Add_SlotOccluder(UI_TEXT_LAYER::HUD, *m_pView, "PartyWindow_TitleBg");

	for (size_t iRow = 0; iRow < m_Members.size() && iRow < MAX_ROWS; ++iRow)
	{
		Occlusion.Add_SlotOccluder(UI_TEXT_LAYER::HUD, *m_pView, Row_SlotId("PartyWindow_Symbol_", iRow).c_str());
		Occlusion.Add_SlotOccluder(UI_TEXT_LAYER::HUD, *m_pView, Row_SlotId("PartyWindow_HpBg_", iRow).c_str());
	}
}

// m_Members에 보관한 항목을 비운다. Get_ClassSelectFolderName에 Member.eCharacterClass를 인자로 전달한다.
void CPartyWindowView::Sync_From_Roster(
	const LostArk::Shared::S2C_PARTY_ROSTER& Roster, const CReplicatedPlayerHealth& Health)
{
	m_Members.clear();
	m_Members.reserve(Roster.Members.size());

	for (size_t index = 0; index < Roster.Members.size(); ++index)
	{
		const LostArk::Shared::PARTY_ROSTER_MEMBER& Member = Roster.Members[index];
		const char_t* pFolderName = Get_ClassSelectFolderName(Member.eCharacterClass);
		const REPLICATED_PLAYER_HEALTH health = Health.Find(Member.iNetEntityId);

		m_Members.push_back(
			PARTY_MEMBER{
				Member.strNickname,
				nullptr != pFolderName ? string("UI/ClassSelect/") + pFolderName + "/IdentitySymbol.png" : string{},
				health.Get_Ratio(),
				health.hasSnapshot,
				0 == index});
	}

	if (Roster.GuideCompanion)
	{
		const auto& guide = *Roster.GuideCompanion;
		const char_t* folder = Get_ClassSelectFolderName(guide.eCharacterClass);
		const auto health = Health.Find(guide.iNetEntityId);

		m_Members.push_back(
			PARTY_MEMBER{
				guide.strNickname + " (Guide)",
				folder ? string("UI/ClassSelect/") + folder + "/IdentitySymbol.png" : string{},
				health.Get_Ratio(),
				health.hasSnapshot,
				false,
				true});
	}
}

// m_pView가 null인 경우 이 단계에서 반환한다. m_Drag에 Reset를 호출해 내부 상태를 초기화한다.
void CPartyWindowView::Update()
{
	// 판단 1. m_pView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pView)
	{
		return;
	}

	if (m_Members.empty())
	{
		Hide_AllRows();
		m_Drag.Reset();
		return;
	}

	m_pView->Set_SlotVisible("PartyWindow_TitleBg", true);
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (CUIInputRouter::Get().Is_ModalMouseClaimedThisFrame() || GetForegroundWindow() != g_hWnd)
		{
			m_Drag.Reset();
		}
		else if (m_pView->Get_SlotRect("PartyWindow_TitleBg", fX, fY, fWidth, fHeight))
		{
			m_Drag.Update(*m_pView, m_SlotIds, fX, fY, fWidth, fHeight);
		}
	}

	for (size_t iRow = 0; iRow < MAX_ROWS; ++iRow)
	{
		const string strSymbol = Row_SlotId("PartyWindow_Symbol_", iRow);
		const string strHpBg = Row_SlotId("PartyWindow_HpBg_", iRow);
		const string strHpFill = Row_SlotId("PartyWindow_HpFill_", iRow);
		const string strNumber = Row_SlotId("PartyWindow_Number_", iRow);
		const string strLeader = Row_SlotId("PartyWindow_LeaderMark_", iRow);

		// 판단 2. iRow를 m_Members의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (iRow >= m_Members.size())
		{
			m_pView->Set_SlotVisible(strSymbol, false);
			m_pView->Set_SlotVisible(strHpBg, false);
			m_pView->Set_SlotVisible(strHpFill, false);
			m_pView->Set_SlotVisible(strNumber, false);
			m_pView->Set_SlotVisible(strLeader, false);
			continue;
		}

		const PARTY_MEMBER& Member = m_Members[iRow];

		/* A class with no symbol art keeps its row (bar/number/nickname) but shows no symbol,
		matching the old path's own empty-path check. */
		if (Member.strClassSymbolPath.empty())
		{
			m_pView->Set_SlotVisible(strSymbol, false);
		}
		else
		{
			m_pView->Set_SlotVisible(strSymbol, true);
			m_pView->Set_SlotTexture(strSymbol, Member.strClassSymbolPath);
		}

		m_pView->Set_SlotVisible(strHpBg, true);
		m_pView->Set_SlotVisible(strNumber, !Member.isGuide);

		/* Before the accepted world snapshot (or outside the replicated world) there is no HP
		to show, so the fill stays hidden over its own background art. */
		if (Member.hasHealthSnapshot)
		{
			const f32_t fHpRatio = std::clamp(Member.fHpRatio, 0.f, 1.f);

			m_pView->Set_SlotVisible(strHpFill, true);
			m_pView->Set_SlotFillRatio(strHpFill, fHpRatio);
		}
		else
		{
			m_pView->Set_SlotVisible(strHpFill, false);
		}

		m_pView->Set_SlotVisible(strLeader, Member.isLeader);
	}

	/* The cursor over the roster (title bar down to the last member's bar) belongs to the
	roster, not to CPlayerController -- CMainApp folds the claim into its gameplay mouse block
	(last frame's, since this runs after its Update). */
	{
		f32_t fLeft = 0.f, fTop = 0.f, fRight = 0.f, fBottom = 0.f;
		bool_t bHasRect = false;
		const auto Fn_Union = [&](const string& strId)
		{
			f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

			if (!m_pView->Get_SlotRect(strId, fX, fY, fWidth, fHeight))
			{
				return;
			}

			if (!bHasRect)
			{
				fLeft = fX;
				fTop = fY;
				fRight = fX + fWidth;
				fBottom = fY + fHeight;
				bHasRect = true;
				return;
			}

			fLeft = (std::min)(fLeft, fX);
			fTop = (std::min)(fTop, fY);
			fRight = (std::max)(fRight, fX + fWidth);
			fBottom = (std::max)(fBottom, fY + fHeight);
		};

		Fn_Union("PartyWindow_TitleBg");

		for (size_t iRow = 0; iRow < m_Members.size() && iRow < MAX_ROWS; ++iRow)
		{
			Fn_Union(Row_SlotId("PartyWindow_Symbol_", iRow));
			Fn_Union(Row_SlotId("PartyWindow_HpBg_", iRow));
		}

		if (bHasRect && CUIInputRouter::Get().Is_Hovered(
							fLeft,
							fTop,
							fRight - fLeft,
							fBottom - fTop,
							m_pView->Get_ResolutionWidth(),
							m_pView->Get_ResolutionHeight()))
		{
			CUIInputRouter::Get().Claim_Mouse_This_Frame();
		}
	}
}

// 실제 드래그는 레벨 모달을 처리한 뒤 Update 한 곳에서만 시작한다.
void CPartyWindowView::Claim_GameplayPointer() const
{
	if (!m_pView || m_Members.empty() || GetForegroundWindow() != g_hWnd)
	{
		return;
	}

	auto& router = CUIInputRouter::Get();

	f32_t x{}, y{}, width{}, height{};

	if (m_Drag.Is_Dragging() ||
		(m_pView->Get_SlotRect("PartyWindow_TitleBg", x, y, width, height) &&
		 router.Is_Hovered(x, y, width, height, m_pView->Get_ResolutionWidth(), m_pView->Get_ResolutionHeight())))
	{
		router.Claim_Mouse_This_Frame();
	}
}

// m_pView가 null인 경우 또는 m_Members가 비어 있는 경우 이 단계에서 반환한다. m_pView->Get_SlotRect에 "PartyWindow_TitleBg", fTitleX, fTitleY를 인자로 전달한다.
void CPartyWindowView::RenderText()
{
	if (nullptr == m_pView || m_Members.empty())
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

	/* Left-anchored, vertically centered on the given reference-resolution point -- the same
	placement the old drawlist computed by hand from CalcTextSize. */
	const auto Fn_DrawLeft =
		[&](f32_t fX, f32_t fCenterY, const wchar_t* pText, f32_t fTargetHeight, const fvector_t& vColor)
	{
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pText);

		if (vMeasured.y <= 0.f)
		{
			return;
		}

		/* Under the character info window (drawn over this roster) the glyph is skipped --
		this text pass runs after every sprite. */
		if (CUIInputRouter::Get().Is_UnderTopWindow(fX * fScaleX, fCenterY * fScaleY))
		{
			return;
		}

		const f32_t fScale = (fTargetHeight / vMeasured.y) * fUiScale;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pText,
			float2_t(fX * fScaleX, fCenterY * fScaleY),
			vColor,
			0.f,
			float2_t(0.f, 0.5f),
			fScale);
	};

	f32_t fTitleX = 0.f, fTitleY = 0.f, fTitleW = 0.f, fTitleH = 0.f;

	if (m_pView->Get_SlotRect("PartyWindow_TitleBg", fTitleX, fTitleY, fTitleW, fTitleH))
	{
		wstring_t strTitle;

		if (Convert_NicknameToWide(m_strPartyTitle, strTitle))
		{
			Fn_DrawLeft(fTitleX + 10.f, fTitleY + fTitleH * 0.5f, strTitle.c_str(), 13.f, Colors::White);
		}
	}

	for (size_t iRow = 0; iRow < MAX_ROWS && iRow < m_Members.size(); ++iRow)
	{
		f32_t fBarX = 0.f, fBarY = 0.f, fBarW = 0.f, fBarH = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(Row_SlotId("PartyWindow_HpBg_", iRow), fBarX, fBarY, fBarW, fBarH))
		{
			continue;
		}

		/* Nickname starts just past the join-order digit art, exactly as before -- the digit's
		own slot rect supplies the width instead of a hardcoded per-digit table. */
		f32_t fNumberX = 0.f, fNumberY = 0.f, fNumberW = 0.f, fNumberH = 0.f;
		const f32_t fNameX = !m_Members[iRow].isGuide && m_pView->Get_SlotRect(
															 Row_SlotId("PartyWindow_Number_", iRow),
															 fNumberX,
															 fNumberY,
															 fNumberW,
															 fNumberH)
								 ? fNumberX + fNumberW + 4.f
								 : fBarX + 6.f;

		wstring_t strNickname;

		if (!Convert_NicknameToWide(m_Members[iRow].strNickname, strNickname))
		{
			continue;
		}

		Fn_DrawLeft(fNameX, fBarY + fBarH * 0.5f, strNickname.c_str(), 13.f, Colors::White);
	}
}

// m_pView가 null인 경우 이 단계에서 반환한다. m_pView에 Set_SlotVisible를 전달한다. 이 단계에 사용하는 인자는 "PartyWindow_TitleBg", false이다.
void CPartyWindowView::Hide_AllRows()
{
	// 판단 1. m_pView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pView)
	{
		return;
	}

	m_pView->Set_SlotVisible("PartyWindow_TitleBg", false);

	for (size_t iRow = 0; iRow < MAX_ROWS; ++iRow)
	{
		m_pView->Set_SlotVisible(Row_SlotId("PartyWindow_Symbol_", iRow), false);
		m_pView->Set_SlotVisible(Row_SlotId("PartyWindow_HpBg_", iRow), false);
		m_pView->Set_SlotVisible(Row_SlotId("PartyWindow_HpFill_", iRow), false);
		m_pView->Set_SlotVisible(Row_SlotId("PartyWindow_Number_", iRow), false);
		m_pView->Set_SlotVisible(Row_SlotId("PartyWindow_LeaderMark_", iRow), false);
	}
}

NS_END
