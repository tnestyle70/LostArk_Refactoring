#include "ShopWindowView.h"
#include "Client_StdDefines.h"
#include <DirectXColors.h>
#include "CombatHUDViewModel.h"
#include "GameInstance.h"
#include "ItemCatalog.h"
#include "UISoundPlayer.h"
#include "UIInputRouter.h"
#include "UILabelFont.h"
#include "UITextOcclusion.h"
#include "UILayoutRuntime.h"
#include <cstdio>

/* Retail authors this window on a 1920-wide stage; the layout reference is 1280. Matches
Tools/LpkPipeline/build_shop_ui.py, which converted the rects. */
static constexpr f32_t STAGE_SCALE = 2.f / 3.f;
/* Same readability boost CRepairWindowView and CHonorTitleWindowView carry. */
static constexpr f32_t TEXT_BOOST = 1.15f;

static constexpr const char* PANEL_ID = "Shop_PanelBg";
static constexpr const char* TITLE_ID = "Shop_Title";
static constexpr const char* CLOSE_ID = "Shop_CloseBtn";
static constexpr const char* BUY_AMOUNT_ID = "Shop_BuyAmount";
static constexpr const char* BALANCE_ID = "Shop_Balance";
static constexpr const char* JUNK_BUTTON_ID = "Shop_JunkBtn";
static constexpr const char* BUY_BUTTON_ID = "Shop_BuyBtn";
static constexpr const char* EMPTY_BUTTON_ID = "Shop_EmptyBtn";
static constexpr const char* PAGE_PREV_ID = "Shop_PageBg_0";
static constexpr const char* PAGE_NEXT_ID = "Shop_PageBg_1";

static constexpr uint32_t CELL_COUNT = 10;
static constexpr uint32_t BASKET_COUNT = 10;

/* Text anchors: retail draws no plate behind the title or the two money lines. */
static constexpr const char* TEXT_ANCHOR_IDS[] = {TITLE_ID, BUY_AMOUNT_ID, BALANCE_ID};

/* Strings are EFTable_GameMsg sys.store.*; escapes because this file is compiled as ASCII:
title, fla_button_junk/buy/empty_basket, fla_buy_amount, fla_buy_amount_balance. */
static const wchar_t* TITLE_TEXT = L"\xC0C1\xC810";
static const wchar_t* JUNK_TEXT = L"\xC7A1\xB3D9\xC0AC\xB2C8";
static const wchar_t* BUY_TEXT = L"\xAD6C\xB9E4";
static const wchar_t* EMPTY_TEXT = L"\xBE44\xC6B0\xAE30";
static const wchar_t* BUY_AMOUNT_TEXT = L"\xAD6C\xB9E4 \xAE08\xC561";
static const wchar_t* BALANCE_TEXT = L"\xAD6C\xB9E4 \xD6C4 \xC794\xC561";
/* Page plates: prev / next page; the page counter goes on the title line. */
static const wchar_t* PAGE_PREV_TEXT = L"< \xC774\xC804 \xD398\xC774\xC9C0";
static const wchar_t* PAGE_NEXT_TEXT = L"\xB2E4\xC74C \xD398\xC774\xC9C0 >";

/* Item grade colours as GameMsg writes them (same table as Level_ValtanArena's
Item_GradeRgb): rare #00B5FF, uncommon #91FE02 and so on; white for no grade. */
// 호출 위치 · CShopWindowView::Render_Text
// strGrade가 "ancient"인 분기에서는 iRgb에 0xe3c7a1u를 기록한다.
static float4_t Grade_Color(const string& strGrade)
{
	uint32_t iRgb = 0xffffffu;

	// 판단 1. 아이템 등급은 저장 문자열이지만 UI는 색을 사용한다. 같은 등급을 그릴 때마다 같은 색이 선택되도록 이 대응을 한 곳에 둔다.
	if ("ancient" == strGrade)
	{
		iRgb = 0xe3c7a1u;
	}
	else if ("relic" == strGrade)
	{
		iRgb = 0xff6000u;
	}
	else if ("legend" == strGrade)
	{
		iRgb = 0xfe9600u;
	}
	else if ("epic" == strGrade)
	{
		iRgb = 0xce43fcu;
	}
	else if ("rare" == strGrade)
	{
		iRgb = 0x00b5ffu;
	}
	else if ("uncommon" == strGrade)
	{
		iRgb = 0x91fe02u;
	}

	return float4_t(((iRgb >> 16) & 0xffu) / 255.f, ((iRgb >> 8) & 0xffu) / 255.f, (iRgb & 0xffu) / 255.f, 1.f);
}

/* Retail's shortage red (#C24B46, sys.store.buy_count_over). */
static const float4_t COLOR_SHORTAGE(194.f / 255.f, 75.f / 255.f, 70.f / 255.f, 1.f);
static const float4_t COLOR_WHITE(1.f, 1.f, 1.f, 1.f);

// 대표 호출 위치 · CShopWindowView::Render_Text
// 상점 UI의 접두사와 항목 인덱스로 해당 슬롯에 사용할 ID를 만든다.
static string Make_Id(const char* pPrefix, const uint32_t iIndex)
{
	char szId[48] = {};
	std::snprintf(szId, sizeof(szId), "%s%u", pPrefix, iIndex);

	return szId;
}

/* Convert catalog display names from UTF-8 for the shop text pass. */
// 호출 위치 · CShopWindowView::Render_Text (strUtf8에 pItem->strDisplayName 전달)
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

	wstring strWide(static_cast<size_t>(iLength), L'\0');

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

/* 1234567 -> "1,234,567", the way ARKMoneyLabel groups figures. */
// 호출 위치 · CShopWindowView::Render_Text (iValue에 Stock.iPrice 전달)
// iValue 값이 0 미만인 경우 L"-" + strDigits를 반환한다. 그 밖에는 strDigits를 반환한다.
static wstring Format_Money(const int64_t iValue)
{
	const uint64_t iMagnitude = iValue < 0 ? static_cast<uint64_t>(-iValue) : static_cast<uint64_t>(iValue);
	wstring strDigits = std::to_wstring(iMagnitude);

	for (int32_t iAt = static_cast<int32_t>(strDigits.size()) - 3; iAt > 0; iAt -= 3)
	{
		strDigits.insert(static_cast<size_t>(iAt), L",");
	}

	return iValue < 0 ? L"-" + strDigits : strDigits;
}

// 호출 위치 · CShopWindowView::Refresh_Icons
// "GOLD" == strCurrencyId 조건을 만족하는 경우 "UI/Common/Money_Gold.png"를 반환한다. 그 밖에는 "UI/Common/Money_Silver.png"를 반환한다.
static const char* Currency_IconPath(const string& strCurrencyId)
{
	return "GOLD" == strCurrencyId ? "UI/Common/Money_Gold.png" : "UI/Common/Money_Silver.png";
}

/* A shop template is one icon for every class; the Server grants the buyer's own class
   variant. True when the bag already holds that granted item, worn or not. */
// 호출 위치 · CShopWindowView::Update_Stock
// Items의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
static bool_t Owns_ShopItem(const string& strItemId)
{
	const Client::ITEM_DEFINITION* pItem = Client::CItemCatalog::Find_ById(strItemId);
	string strGranted = strItemId;

	if (nullptr != pItem && !pItem->ClassVariants.empty())
	{
		const char* pClassKey = nullptr;

		switch (CCombatHUDViewModel::Get().Get_Player().eCharacterClass)
		{
		case LostArk::Shared::CHARACTER_CLASS_ID::LANCE_MASTER:
			pClassKey = "LanceMaster";
			break;
		case LostArk::Shared::CHARACTER_CLASS_ID::ARTIST:
			pClassKey = "Artist";
			break;
		case LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER:
			pClassKey = "DimensionMaster";
			break;
		case LostArk::Shared::CHARACTER_CLASS_ID::WARLORD:
			pClassKey = "Warlord";
			break;
		case LostArk::Shared::CHARACTER_CLASS_ID::GUARDIANKNIGHT:
			pClassKey = "GuardianKnight";
			break;
		default:
			break;
		}

		if (nullptr == pClassKey)
		{
			return false;
		}

		const auto Variant = pItem->ClassVariants.find(pClassKey);

		// 판단 1. pItem->ClassVariants의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (pItem->ClassVariants.end() == Variant)
		{
			return false;
		}

		strGranted = Variant->second;
	}

	const auto& Items = CCombatHUDViewModel::Get().Get_Inventory().Items;

	return std::any_of(
		Items.begin(),
		Items.end(),
		[&strGranted](const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& Owned)
		{
			return Owned.strItemId == strGranted;
		});
}

NS_BEGIN(Client)
// 상점 UI 레이아웃에 상점용 텍스트 정렬 레이어를 지정하고 처음에는 창을 숨긴다.
// 생성 위치 · CPlayerWindowSet::Initialize_ServiceWindows(PlayerWindowServices.cpp)에서 이 형식의 소유 객체를 생성한다.
CShopWindowView::CShopWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pBackgroundView{std::make_unique<CUILayoutRuntime>(
		  pDevice, pContext, ETOUI(LEVEL::STATIC), TEXT("Layer_UI"), L"UI/Shop/ShopUI.json")}
{
	m_pBackgroundView->Set_UISortLayer(UI_TEXT_LAYER::WINDOW_SHOP);
	Hide();
}

CShopWindowView::~CShopWindowView()
{
}

// pShop가 null인 경우 이 단계에서 반환한다. strNpcPlacementId 값을 m_strNpcPlacementId에 기록한다. 입력 strNpcPlacementId를 CItemCatalog::Find_ShopByNpc에 전달한다.
void CShopWindowView::Open(const string& strNpcPlacementId)
{
	const SHOP_DEFINITION* pShop = CItemCatalog::Find_ShopByNpc(strNpcPlacementId);

	if (nullptr == pShop)
	{
		return;
	}

	if (pShop != m_pShop)
	{
		m_Basket.clear();
	}

	m_pShop = pShop;
	m_strNpcPlacementId = strNpcPlacementId;
	m_iPage = 0;
	m_bIconsDirty = true;
	m_bOpen = true;
}

// m_Basket에 보관한 항목을 비운다. m_bIconsDirty를 true로 되돌린다.
void CShopWindowView::Close()
{
	m_bOpen = false;
	m_bDraggingPanel = false;
	m_Basket.clear();
	m_bIconsDirty = true;
}

void CShopWindowView::Cancel_Interaction()
{
	m_bDraggingPanel = false;
	m_bHasPendingBuy = false;
}

// Is_Open 검사를 통과하지 못한 경우 또는 m_pBackgroundView가 null인 경우 false를 반환한다. m_pBackgroundView->Get_SlotRect에 PANEL_ID, fRefX, fRefY를 인자로 전달한다.
bool_t CShopWindowView::Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const
{
	// 판단 1. m_pBackgroundView의 멤버 Get_SlotRect에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Is_Open() || nullptr == m_pBackgroundView)
	{
		return false;
	}

	f32_t fRefX = 0.f, fRefY = 0.f, fRefWidth = 0.f, fRefHeight = 0.f;

	// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
	if (!m_pBackgroundView->Get_SlotRect(PANEL_ID, fRefX, fRefY, fRefWidth, fRefHeight))
	{
		return false;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewport.x / m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fScaleY = vViewport.y / m_pBackgroundView->Get_ResolutionHeight();
	fX = fRefX * fScaleX;
	fY = fRefY * fScaleY;
	fWidth = fRefWidth * fScaleX;
	fHeight = fRefHeight * fScaleY;

	return true;
}

// m_pBackgroundView가 null인 경우 이 단계에서 반환한다.
void CShopWindowView::Update()
{
	CUIPointerScope PointerScope(this);

	// 판단 1. m_pBackgroundView의 멤버 Get_SlotRect에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBackgroundView)
	{
		return;
	}

	if (!m_bOpen || nullptr == m_pShop)
	{
		Hide();
		return;
	}

	Update_Drag();
	Update_Buttons();

	if (!m_bOpen)
	{
		Hide();
		return;
	}

	Update_Stock();
	Update_Basket();
	Refresh_Icons();
	Apply_Visibility();

	f32_t fPanelX = 0.f, fPanelY = 0.f, fPanelWidth = 0.f, fPanelHeight = 0.f;

	if (m_pBackgroundView->Get_SlotRect(PANEL_ID, fPanelX, fPanelY, fPanelWidth, fPanelHeight) &&
		CUIInputRouter::Get().Is_Hovered(
			fPanelX,
			fPanelY,
			fPanelWidth,
			fPanelHeight,
			m_pBackgroundView->Get_ResolutionWidth(),
			m_pBackgroundView->Get_ResolutionHeight()))
	{
		CUIInputRouter::Get().Claim_Mouse_This_Frame();
	}
}

// DrawLabel에 TITLE_ID, TITLE_TEXT, 18.f를 인자로 전달한다.
void CShopWindowView::Render_Text()
{
	if (!m_bOpen || nullptr == m_pBackgroundView || nullptr == m_pShop)
	{
		return;
	}

	if (!CCombatHUDViewModel::Get().Get_Player().isValid)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewportSize.x / 1280.f;
	const f32_t fScaleY = vViewportSize.y / 720.f;
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);
	CUIInputRouter& Router = CUIInputRouter::Get();

	/* Draws one label inside a reference-space box: fPivotX 0 left, 0.5 centre, 1 right;
	vertically centred. Rounded to whole pixels so the baked UILabelFont stays sharp. */
	const auto DrawInBox = [&](const f32_t fX,
							   const f32_t fY,
							   const f32_t fWidth,
							   const f32_t fHeight,
							   const wchar_t* pText,
							   const wstring_t& strFamily,
							   const f32_t fAuthoredPx,
							   const f32_t fPivotX,
							   const float4_t& vColor)
	{
		f32_t fTextScale = 1.f;
		const wstring_t strFont =
			UILabelFont::Resolve(strFamily, fAuthoredPx * STAGE_SCALE * fUiScale * TEXT_BOOST, fTextScale);
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(strFont, pText);

		const float2_t vPosition(
			std::round((fX + fWidth * fPivotX) * fScaleX - vMeasured.x * fTextScale * fPivotX),
			std::round((fY + fHeight * 0.5f) * fScaleY - vMeasured.y * fTextScale * 0.5f));

		if (Router.Is_UnderTopWindow(vPosition.x, vPosition.y))
		{
			return;
		}

		CGameInstance::Get()
			.Draw_Text(strFont, pText, vPosition, XMLoadFloat4(&vColor), 0.f, float2_t(0.f, 0.f), fTextScale);
	};

	const auto DrawLabel = [&](const string& strSlotId,
							   const wchar_t* pText,
							   const wstring_t& strFamily,
							   const f32_t fAuthoredPx,
							   const f32_t fPivotX,
							   const float4_t& vColor)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (m_pBackgroundView->Get_SlotRect(strSlotId, fX, fY, fWidth, fHeight))
		{
			DrawInBox(fX, fY, fWidth, fHeight, pText, strFamily, fAuthoredPx, fPivotX, vColor);
		}
	};

	/* Sizes are the source's own: title YoonGasiIIM 18, buttons 16, list name and
	price YG760 14, money lines YG760 14. */
	DrawLabel(TITLE_ID, TITLE_TEXT, TEXT("Font_YoonGasiIIM"), 18.f, 0.5f, COLOR_WHITE);

	/* MarketListItem: nameTF at (56,5) 194x23, moneyTF right-aligned at (179,54) 140x22 so
	the figure ends against the coin at x 316. */
	for (uint32_t iCell = 0; iCell < CELL_COUNT; ++iCell)
	{
		const size_t iStock = Get_StockIndex(iCell);

		if (SIZE_MAX == iStock)
		{
			break;
		}

		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(Make_Id("Shop_Cell_", iCell), fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const SHOP_ITEM_DEFINITION& Stock = m_pShop->Items[iStock];
		const ITEM_DEFINITION* pItem = CItemCatalog::Find_ById(Stock.strItemId);

		// 판단 2. pItem의 참조를 얻은 경우에만 멤버 strDisplayName에 접근한다.
		if (nullptr != pItem)
		{
			const wstring strName = Utf8_ToWide(pItem->strDisplayName);

			DrawInBox(
				fX + 56.f * STAGE_SCALE,
				fY + 5.f * STAGE_SCALE,
				194.f * STAGE_SCALE,
				23.f * STAGE_SCALE,
				strName.c_str(),
				TEXT("Font_YG760"),
				14.f,
				0.f,
				Grade_Color(pItem->strGrade));
		}

		const wstring strPrice = Format_Money(Stock.iPrice);

		DrawInBox(
			fX + 179.f * STAGE_SCALE,
			fY + 54.f * STAGE_SCALE,
			134.f * STAGE_SCALE,
			22.f * STAGE_SCALE,
			strPrice.c_str(),
			TEXT("Font_YG760"),
			14.f,
			1.f,
			COLOR_WHITE);
	}

	/* Basket counts in the slot's lower right, like the inventory's stack count. */
	for (uint32_t iSlot = 0; iSlot < m_Basket.size(); ++iSlot)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pBackgroundView->Get_SlotRect(Make_Id("Shop_BasketSlot_", iSlot), fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const wstring strCount = std::to_wstring(m_Basket[iSlot].iQuantity);

		DrawInBox(
			fX,
			fY + fHeight * 0.55f,
			fWidth - 3.f,
			fHeight * 0.45f,
			strCount.c_str(),
			TEXT("Font_YG760"),
			12.f,
			1.f,
			COLOR_WHITE);
	}

	/* Money lines: the label on the left, the figure right-aligned against its coin. */
	const uint64_t iTotal = Get_BasketTotal();
	const int64_t iBalance = static_cast<int64_t>(Get_PurseAmount()) - static_cast<int64_t>(iTotal);

	DrawLabel(BUY_AMOUNT_ID, BUY_AMOUNT_TEXT, TEXT("Font_YG760"), 14.f, 0.f, COLOR_WHITE);
	DrawLabel(BALANCE_ID, BALANCE_TEXT, TEXT("Font_YG760"), 14.f, 0.f, COLOR_WHITE);

	const wstring strTotal = Format_Money(static_cast<int64_t>(iTotal));
	const wstring strBalance = Format_Money(iBalance);

	DrawLabel(BUY_AMOUNT_ID, strTotal.c_str(), TEXT("Font_YG760"), 14.f, 1.f, COLOR_WHITE);
	DrawLabel(
		BALANCE_ID,
		strBalance.c_str(),
		TEXT("Font_YG760"),
		14.f,
		1.f,
		iBalance < 0 ? COLOR_SHORTAGE : COLOR_WHITE);

	DrawLabel(JUNK_BUTTON_ID, JUNK_TEXT, TEXT("Font_YG760"), 16.f, 0.5f, float4_t(0.6f, 0.6f, 0.6f, 1.f));
	DrawLabel(BUY_BUTTON_ID, BUY_TEXT, TEXT("Font_YG760"), 16.f, 0.5f, COLOR_WHITE);
	DrawLabel(EMPTY_BUTTON_ID, EMPTY_TEXT, TEXT("Font_YG760"), 16.f, 0.5f, COLOR_WHITE);

	if (Get_PageCount() > 1u)
	{
		const wstring strPage = std::to_wstring(m_iPage + 1u) + L" / " + std::to_wstring(Get_PageCount());

		DrawLabel(
			PAGE_PREV_ID,
			PAGE_PREV_TEXT,
			TEXT("Font_YG760"),
			14.f,
			0.5f,
			m_iPage > 0u ? COLOR_WHITE : float4_t(0.6f, 0.6f, 0.6f, 1.f));
		DrawLabel(
			PAGE_NEXT_ID,
			PAGE_NEXT_TEXT,
			TEXT("Font_YG760"),
			14.f,
			0.5f,
			m_iPage + 1u < Get_PageCount() ? COLOR_WHITE : float4_t(0.6f, 0.6f, 0.6f, 1.f));
		DrawLabel(TITLE_ID, strPage.c_str(), TEXT("Font_YG760"), 14.f, 1.f, COLOR_WHITE);
	}
}

// 상점 배경 레이아웃이 있으면 소유한 슬롯을 모두 숨겨 닫힌 창의 콘텐츠를 정리한다.
void CShopWindowView::Hide()
{
	// 판단 1. m_pBackgroundView의 참조를 얻은 경우에만 멤버 Set_AllSlotsVisible에 접근한다.
	if (nullptr != m_pBackgroundView)
	{
		m_pBackgroundView->Set_AllSlotsVisible(false);
	}
}

bool_t CShopWindowView::Try_Consume_BuyRequest(
	string& outNpcPlacementId, vector<LostArk::Shared::SHOP_BASKET_ENTRY>& outEntries)
{
	if (!m_bHasPendingBuy)
	{
		return false;
	}

	m_bHasPendingBuy = false;
	outNpcPlacementId = m_strNpcPlacementId;
	outEntries = std::move(m_PendingEntries);
	m_PendingEntries.clear();

	return true;
}

// 0.f 값이 fDeltaX와 같은 경우 그리고 0.f 값이 fDeltaY와 같은 경우 이 단계에서 반환한다. Router.Get_MousePosition에 fRefWidth, fRefHeight, fMouseX를 인자로 전달한다.
void CShopWindowView::Update_Drag()
{
	Clamp_ToScreen();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();
	CUIInputRouter& Router = CUIInputRouter::Get();

	f32_t fMouseX = 0.f, fMouseY = 0.f;

	// 판단 1. m_fLastDragMouseX 갱신에 필요한 fRefWidth의 조건을 먼저 확인한다. !Router.Get_MousePosition(fRefWidth,
	// fRefHeight, fMouseX, fMouseY)인 경우에는 이 호출을 끝낸다.
	if (!Router.Get_MousePosition(fRefWidth, fRefHeight, fMouseX, fMouseY))
	{
		return;
	}

	if (!m_bDraggingPanel)
	{
		/* The close button sits inside the title bar; a press on it is the button's. */
		if (Is_CloseHovered())
		{
			return;
		}

		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pBackgroundView->Get_SlotRect(TITLE_ID, fX, fY, fWidth, fHeight))
		{
			return;
		}

		if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			m_bDraggingPanel = true;
			m_fLastDragMouseX = fMouseX;
			m_fLastDragMouseY = fMouseY;
		}

		return;
	}

	Router.Claim_Mouse_This_Frame();

	if (!Router.Is_LeftDown())
	{
		m_bDraggingPanel = false;
		return;
	}

	const f32_t fDeltaX = fMouseX - m_fLastDragMouseX;
	const f32_t fDeltaY = fMouseY - m_fLastDragMouseY;

	m_fLastDragMouseX = fMouseX;
	m_fLastDragMouseY = fMouseY;

	if (0.f == fDeltaX && 0.f == fDeltaY)
	{
		return;
	}

	Move_Panel(fDeltaX, fDeltaY);
}

// 호출 위치 · CShopWindowView::Update_Drag
void CShopWindowView::Move_Panel(const f32_t fDeltaX, const f32_t fDeltaY)
{
	// 판단 1. 상점 레이아웃의 모든 슬롯을 현재 위치에서 지정한 화면 이동량만큼 옮긴다.
	for (const string& strId : m_pBackgroundView->Get_SlotIds())
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (m_pBackgroundView->Get_SlotRect(strId, fX, fY, fWidth, fHeight))
		{
			m_pBackgroundView->Set_SlotPosition(strId, fX + fDeltaX, fY + fDeltaY);
		}
	}
}

// m_pBackgroundView->Get_SlotRect에 PANEL_ID, fX, fY를 인자로 전달한다.
void CShopWindowView::Clamp_ToScreen()
{
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ResolutionWidth 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pBackgroundView->Get_SlotRect(PANEL_ID, fX, fY, fWidth, fHeight))
	{
		return;
	}

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();
	f32_t fDeltaX = 0.f, fDeltaY = 0.f;

	if (fX < 0.f)
	{
		fDeltaX = -fX;
	}
	else if (fX + fWidth > fRefWidth)
	{
		fDeltaX = fRefWidth - (fX + fWidth);
	}

	if (fY < 0.f)
	{
		fDeltaY = -fY;
	}
	else if (fY + fHeight > fRefHeight)
	{
		fDeltaY = fRefHeight - (fY + fHeight);
	}

	if (0.f != fDeltaX || 0.f != fDeltaY)
	{
		Move_Panel(fDeltaX, fDeltaY);
	}
}

// 장바구니 합계와 보유 재화로 구매 가능 상태를 표시하고 클릭에 따라 구매·비우기·닫기 입력을 처리한다.
void CShopWindowView::Update_Buttons()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();

	const auto HitTest = [&](const string& strId, bool_t& bHovered) -> bool_t
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;
		bHovered = false;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(strId, fX, fY, fWidth, fHeight))
		{
			return false;
		}

		bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);
		return Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);
	};
	const float4_t vNormal(1.f, 1.f, 1.f, 1.f);
	const float4_t vHover(1.25f, 1.25f, 1.25f, 1.f);
	const float4_t vDimmed(0.6f, 0.6f, 0.6f, 1.f);

	bool_t bCloseHovered = false;
	const bool_t bCloseClicked = HitTest(CLOSE_ID, bCloseHovered);

	m_pBackgroundView->Set_SlotTintMultiplier(CLOSE_ID, bCloseHovered ? float4_t(1.4f, 1.4f, 1.4f, 1.f) : vNormal);

	if (bCloseClicked)
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		Close();
		return;
	}

	/* Buy is live only for a basket the purse covers; the Server re-checks everything. */
	const bool_t bCanBuy = !m_Basket.empty() && Get_BasketTotal() <= Get_PurseAmount();
	bool_t bHovered = false;
	const bool_t bBuyClicked = HitTest(BUY_BUTTON_ID, bHovered);

	m_pBackgroundView->Set_SlotTintMultiplier(BUY_BUTTON_ID, !bCanBuy ? vDimmed : (bHovered ? vHover : vNormal));

	if (bBuyClicked && bCanBuy)
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		m_PendingEntries.clear();

		// 판단 2. m_PendingEntries에 넣을 값은 m_Basket의 각 항목에서 가져온다.
		for (const BASKET_LINE& Line : m_Basket)
		{
			m_PendingEntries.push_back({Line.strItemId, Line.iQuantity});
		}

		m_bHasPendingBuy = true;
		m_Basket.clear();
		m_bIconsDirty = true;
	}

	const bool_t bEmptyClicked = HitTest(EMPTY_BUTTON_ID, bHovered);

	m_pBackgroundView->Set_SlotTintMultiplier(EMPTY_BUTTON_ID, bHovered ? vHover : vNormal);

	if (bEmptyClicked && !m_Basket.empty())
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		m_Basket.clear();
		m_bIconsDirty = true;
	}

	/* Junk sale is not implemented, so the button only shows it is not live. */
	(void)HitTest(JUNK_BUTTON_ID, bHovered);
	m_pBackgroundView->Set_SlotTintMultiplier(JUNK_BUTTON_ID, vDimmed);
}

// m_Basket에서 strItemId 값이 Stock.strItemId와 일치하는 항목을 찾는다.
void CShopWindowView::Update_Stock()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();

	for (uint32_t iCell = 0; iCell < CELL_COUNT; ++iCell)
	{
		const size_t iStock = Get_StockIndex(iCell);

		if (SIZE_MAX == iStock)
		{
			break;
		}

		const string strCellId = Make_Id("Shop_Cell_", iCell);
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(strCellId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		m_pBackgroundView->Set_SlotTintMultiplier(
			strCellId,
			bHovered ? float4_t(1.25f, 1.25f, 1.25f, 1.f) : float4_t(1.f, 1.f, 1.f, 1.f));

		if (!Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			continue;
		}

		/* One more of this item: an existing line grows, otherwise a free slot takes it. A
		   single-stack item (an avatar) is bought once: never twice in the basket, never again
		   once the bag holds it. */
		const SHOP_ITEM_DEFINITION& Stock = m_pShop->Items[iStock];
		const ITEM_DEFINITION* pStockItem = CItemCatalog::Find_ById(Stock.strItemId);
		const bool_t bSingleStack = nullptr != pStockItem && pStockItem->iMaxStack <= 1u;

		if (bSingleStack && Owns_ShopItem(Stock.strItemId))
		{
			continue;
		}

		auto Line = std::find_if(
			m_Basket.begin(),
			m_Basket.end(),
			[&Stock](const BASKET_LINE& Candidate)
			{
				return Candidate.strItemId == Stock.strItemId;
			});

		if (m_Basket.end() != Line)
		{
			if (!bSingleStack && Line->iQuantity < LostArk::Shared::MAX_SHOP_BASKET_QUANTITY)
			{
				++Line->iQuantity;
			}
		}
		else if (m_Basket.size() < BASKET_COUNT)
		{
			m_Basket.push_back({Stock.strItemId, 1u, Stock.iPrice});
			m_bIconsDirty = true;
		}

		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
	}

	/* Page plates: prev/next when there is more than one page. The Server sees only item ids,
	   so paging never touches the basket. */
	const uint32_t iPages = Get_PageCount();
	const float4_t vNormal(1.f, 1.f, 1.f, 1.f), vHover(1.25f, 1.25f, 1.25f, 1.f), vDimmed(0.5f, 0.5f, 0.5f, 1.f);
	const auto Page = [&](const char* pId, const bool_t bEnabled, const int32_t iDelta)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pBackgroundView->Get_SlotRect(pId, fX, fY, fWidth, fHeight))
		{
			return;
		}

		const bool_t bHovered = bEnabled && Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		m_pBackgroundView->Set_SlotTintMultiplier(pId, !bEnabled ? vDimmed : (bHovered ? vHover : vNormal));

		if (bEnabled && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			m_iPage = static_cast<uint32_t>(static_cast<int32_t>(m_iPage) + iDelta);
			m_bIconsDirty = true;
		}
	};

	Page(PAGE_PREV_ID, m_iPage > 0u, -1);
	Page(PAGE_NEXT_ID, m_iPage + 1u < iPages, 1);
}

// 장바구니 행의 클릭 영역을 화면 기준으로 검사해 선택한 항목을 지우고 남은 목록을 다시 표시할 상태로 만든다.
void CShopWindowView::Update_Basket()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();

	for (uint32_t iSlot = 0; iSlot < m_Basket.size(); ++iSlot)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(Make_Id("Shop_BasketSlot_", iSlot), fX, fY, fWidth, fHeight) ||
			!Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			continue;
		}

		m_Basket.erase(m_Basket.begin() + iSlot);
		m_bIconsDirty = true;
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		break;
	}
}

// m_pShop가 null인 경우 또는 m_pShop->Items가 비어 있는 경우 1u를 반환한다.
uint32_t CShopWindowView::Get_PageCount() const
{
	// 판단 1. m_pShop의 멤버 Items에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pShop || m_pShop->Items.empty())
	{
		return 1u;
	}

	return static_cast<uint32_t>((m_pShop->Items.size() + CELL_COUNT - 1u) / CELL_COUNT);
}

// 호출 위치 · CShopWindowView::Update_Stock
// m_pShop가 유효한 경우 그리고 iIndex 값이 m_pShop->Items.size() 미만인 경우 iIndex를 반환한다. 그 밖에는 SIZE_MAX를 반환한다.
size_t CShopWindowView::Get_StockIndex(const uint32_t iCell) const
{
	const size_t iIndex = static_cast<size_t>(m_iPage) * CELL_COUNT + iCell;

	return (nullptr != m_pShop && iIndex < m_pShop->Items.size()) ? iIndex : SIZE_MAX;
}

// m_bIconsDirty 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_bIconsDirty에 기록한다.
void CShopWindowView::Refresh_Icons()
{
	if (!m_bIconsDirty)
	{
		return;
	}

	m_bIconsDirty = false;

	for (uint32_t iCell = 0; iCell < CELL_COUNT; ++iCell)
	{
		const size_t iStock = Get_StockIndex(iCell);

		if (SIZE_MAX == iStock)
		{
			break;
		}

		const ITEM_DEFINITION* pItem = CItemCatalog::Find_ById(m_pShop->Items[iStock].strItemId);

		if (nullptr != pItem && !pItem->strIconPath.empty())
		{
			m_pBackgroundView->Set_SlotTexture(Make_Id("Shop_CellIcon_", iCell), pItem->strIconPath);
		}

		m_pBackgroundView->Set_SlotTexture(
			Make_Id("Shop_CellCoin_", iCell),
			Currency_IconPath(m_pShop->Items[iStock].strCurrencyId));
	}

	// 판단 1. m_pShop->Items에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_pShop->Items.empty())
	{
		/* The basket total and the balance are paid in the shop's first line's currency. */
		const char* pCoinPath = Currency_IconPath(m_pShop->Items.front().strCurrencyId);

		m_pBackgroundView->Set_SlotTexture("Shop_BuyAmountCoin", pCoinPath);
		m_pBackgroundView->Set_SlotTexture("Shop_BalanceCoin", pCoinPath);
	}

	for (uint32_t iSlot = 0; iSlot < m_Basket.size(); ++iSlot)
	{
		const ITEM_DEFINITION* pItem = CItemCatalog::Find_ById(m_Basket[iSlot].strItemId);

		if (nullptr != pItem && !pItem->strIconPath.empty())
		{
			m_pBackgroundView->Set_SlotTexture(Make_Id("Shop_BasketIcon_", iSlot), pItem->strIconPath);
		}
	}
}

// 상점 페이지에 표시할 재고 개수와 장바구니 상태를 기준으로 레이아웃 슬롯을 켜고 빈 셀 등 해당 없는 슬롯을 숨긴다.
void CShopWindowView::Apply_Visibility()
{
	m_pBackgroundView->Set_AllSlotsVisible(true);

	// 판단 1. TEXT_ANCHOR_IDS에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const char* pAnchorId : TEXT_ANCHOR_IDS)
	{
		m_pBackgroundView->Set_SlotVisible(pAnchorId, false);
	}

	const size_t iPageStart = (std::min)(m_pShop->Items.size(), static_cast<size_t>(m_iPage) * CELL_COUNT);
	const size_t iShownStock = (std::min)(m_pShop->Items.size() - iPageStart, static_cast<size_t>(CELL_COUNT));

	for (uint32_t iCell = static_cast<uint32_t>(iShownStock); iCell < CELL_COUNT; ++iCell)
	{
		m_pBackgroundView->Set_SlotVisible(Make_Id("Shop_CellIcon_", iCell), false);
		m_pBackgroundView->Set_SlotVisible(Make_Id("Shop_CellCoin_", iCell), false);
	}

	for (uint32_t iSlot = static_cast<uint32_t>(m_Basket.size()); iSlot < BASKET_COUNT; ++iSlot)
	{
		m_pBackgroundView->Set_SlotVisible(Make_Id("Shop_BasketIcon_", iSlot), false);
	}
}

// 장바구니 각 항목의 가격과 수량을 반영해 전체 구매 금액을 64비트 정수로 합산한다.
uint64_t CShopWindowView::Get_BasketTotal() const
{
	uint64_t iTotal = 0;

	for (const BASKET_LINE& Line : m_Basket)
	{
		iTotal += static_cast<uint64_t>(Line.iPrice) * Line.iQuantity;
	}

	return iTotal;
}

// m_pShop가 null인 경우 또는 m_pShop->Items가 비어 있는 경우 0을 반환한다. m_pShop->Items에 empty를 전달한다.
uint64_t CShopWindowView::Get_PurseAmount() const
{
	// 판단 1. m_pShop의 멤버 Items에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pShop || m_pShop->Items.empty())
	{
		return 0;
	}

	/* Every line of the current shops is priced in the same currency. */
	const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& Purse = CCombatHUDViewModel::Get().Get_Inventory();

	return "GOLD" == m_pShop->Items.front().strCurrencyId ? Purse.iGold : Purse.iSilver;
}

// CLOSE_ID, fX, fY를 m_pBackgroundView->Get_SlotRect에 넘긴다.
bool_t CShopWindowView::Is_CloseHovered() const
{
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	return m_pBackgroundView->Get_SlotRect(CLOSE_ID, fX, fY, fWidth, fHeight) &&
		   CUIInputRouter::Get().Is_Hovered(
			   fX,
			   fY,
			   fWidth,
			   fHeight,
			   m_pBackgroundView->Get_ResolutionWidth(),
			   m_pBackgroundView->Get_ResolutionHeight());
}

NS_END
