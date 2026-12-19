#include "InventoryView.h"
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

NS_BEGIN(Client)

// 생성 위치 · CPlayerWindowSet::Initialize_Inventory(PlayerWindowLifecycle.cpp)에서 이 형식의 소유 객체를 생성한다.
CInventoryView::CInventoryView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pBackgroundView{std::make_unique<CUILayoutRuntime>(
		  pDevice, pContext, ETOUI(LEVEL::STATIC), TEXT("Layer_UI"), L"UI/Inventory/InventoryUI.json")}
{
	// 슬롯 그리기·텍스트 가림·포인터 우선순위가 같은 창 순서를 사용한다.
	m_pBackgroundView->Set_UISortLayer(UI_TEXT_LAYER::WINDOW_INVENTORY);
	// LEVEL::STATIC 슬롯은 로비와 로딩에서도 살아 있고 저작 색상 [1,1,1,1]은 불투명하다. 첫 Update 전에 생성자가 전체 슬롯을 한 번 숨긴다.
	Hide();
}

CInventoryView::~CInventoryView()
{
}

void CInventoryView::Cancel_Interaction()
{
	m_iDragFromSlot = -1;
	m_bDraggingPanel = false;
	m_bHasPendingItemDrop = m_bHasPendingItemPick = false;
	m_strPendingEquipItemId.clear();
	m_ePendingUnequipSlot = LostArk::Shared::EQUIPMENT_SLOT::NONE;
	m_strPendingDropItemId.clear();
	m_strPendingPickItemId.clear();
	m_strPendingPickIconPath.clear();
}

bool_t CInventoryView::Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const
{
	// 판단 1. m_pBackgroundView의 멤버 Get_SlotRect에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Is_Open() || nullptr == m_pBackgroundView)
	{
		return false;
	}

	f32_t fRefX = 0.f, fRefY = 0.f, fRefWidth = 0.f, fRefHeight = 0.f;

	// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
	if (!m_pBackgroundView->Get_SlotRect("Inventory_PanelBg", fRefX, fRefY, fRefWidth, fRefHeight))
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

void CInventoryView::Toggle()
{
	m_bOpen = !m_bOpen;
}

void CInventoryView::Close()
{
	m_bOpen = false;
}

void CInventoryView::Update(const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items)
{
	// 이 범위 안의 클릭은 소지품 창 소유다. 위쪽 창이 소비한 눌림을 현재 창에서 다시 쓰지 않는다.
	CUIPointerScope PointerScope(this);

	// 판단 1. m_pBackgroundView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBackgroundView)
	{
		return;
	}

	if (!m_bOpen)
	{
		// 닫혀 있어도 STATIC 슬롯은 마지막 표시 상태를 유지한다. 닫히는 프레임에 숨김을 반영하고 이후 프레임은 슬롯 순회를 건너뛴다.
		Hide();
		return;
	}

	m_bSlotsHidden = false;
	m_pBackgroundView->Set_SlotVisible("Inventory_PanelBg", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_TopDeco", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_Title", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_CloseBtn", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_AutoSortBtn", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_SearchBtn", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_Button1", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_CraftingButton", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_GemButton", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_SilverIcon", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_GoldIcon", true);
	m_pBackgroundView->Set_SlotVisible("Inventory_BottomBars", true);

	for (int32_t iSlotIndex = 0;; ++iSlotIndex)
	{
		const string strBgId = "Inventory_Slot_" + std::to_string(iSlotIndex);
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(strBgId, fX, fY, fWidth, fHeight))
		{
			break;
		}

		m_pBackgroundView->Set_SlotVisible(strBgId, true);
	}

	Update_Drag();
	Update_CloseButton();

	if (!m_bOpen)
	{
		Hide();
		return;
	}

	Update_CategoryTabs();
	Update_Items(items);

	// 패널에 닿은 입력을 이번 프레임 UI가 점유한다. CPlayerController가 같은 클릭으로 이동이나 기본 공격을 보내는 일을 막는다.
	{
		f32_t fPanelX = 0.f, fPanelY = 0.f, fPanelWidth = 0.f, fPanelHeight = 0.f;

		if (m_pBackgroundView->Get_SlotRect("Inventory_PanelBg", fPanelX, fPanelY, fPanelWidth, fPanelHeight) &&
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
}

void CInventoryView::Render_Text()
{
	if (!m_bOpen || nullptr == m_pBackgroundView)
	{
		return;
	}

	// 판단 1. 플레이어 표본을 잃은 전환 프레임에는 창이 열려 있어도 제목과 수량을 그리지 않는다.
	if (!CCombatHUDViewModel::Get().Get_Player().isValid)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	f32_t fTitleX = 0.f, fTitleY = 0.f, fTitleWidth = 0.f, fTitleHeight = 0.f;

	if (!m_pBackgroundView->Get_SlotRect("Inventory_Title", fTitleX, fTitleY, fTitleWidth, fTitleHeight))
	{
		return;
	}

	const wstring strTitle = L"\xC18C\xC9C0\xD488"; // "소지품"
	// 텍스트의 실제 측정 높이로 제목 슬롯 높이의 58.5%에 맞춘다. 측정에 실패하면 원래 배율을 사용한다.
	const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG760"), strTitle.c_str());

	constexpr f32_t TITLE_HEIGHT_FRACTION = 0.585f;
	const f32_t fScale = (vMeasured.y > 0.f) ? (fTitleHeight * TITLE_HEIGHT_FRACTION / vMeasured.y) : 1.f;

	// 스프라이트 뒤에 글자를 따로 제출하므로 전경 창에 가려지는 위치인지 먼저 확인한다.
	const float2_t vTitlePos((fTitleX + fTitleWidth * 0.5f) * textScaleX, (fTitleY + fTitleHeight * 0.5f) * textScaleY);

	if (!CUIInputRouter::Get().Is_UnderTopWindow(vTitlePos.x, vTitlePos.y))
	{
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YG760"),
			strTitle.c_str(),
			vTitlePos,
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
	}

	// 원본의 costMc(실링)·currencyMc(골드)처럼 금액을 천 단위로 묶고 동전 왼쪽에 오른쪽 정렬한다.
	{
		const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& Purse = CCombatHUDViewModel::Get().Get_Inventory();

		const auto DrawAmount = [&](const char* pCoinSlot, const uint32_t iAmount)
		{
			f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

			if (!m_pBackgroundView->Get_SlotRect(pCoinSlot, fX, fY, fWidth, fHeight))
			{
				return;
			}

			wstring strAmount = std::to_wstring(iAmount);

			for (int32_t iAt = static_cast<int32_t>(strAmount.size()) - 3; iAt > 0; iAt -= 3)
			{
				strAmount.insert(static_cast<size_t>(iAt), L",");
			}

			// 원본은 폭 1920에서 16픽셀이다. 이 레이아웃은 원본 크기의 2/3를 사용한다.
			f32_t fTextScale = 1.f;
			const wstring_t strFont =
				UILabelFont::Resolve(TEXT("Font_YG760"), 16.f * (2.f / 3.f) * textUiScale, fTextScale);
			const float2_t vAmountSize = CGameInstance::Get().Measure_Text(strFont, strAmount.c_str());

			const float2_t vAmountPos(
				std::round((fX - 2.f) * textScaleX - vAmountSize.x * fTextScale),
				std::round((fY + fHeight * 0.5f) * textScaleY - vAmountSize.y * fTextScale * 0.5f));

			if (!CUIInputRouter::Get().Is_UnderTopWindow(vAmountPos.x, vAmountPos.y))
			{
				CGameInstance::Get().Draw_Text(
					strFont,
					strAmount.c_str(),
					vAmountPos,
					Colors::White,
					0.f,
					float2_t(0.f, 0.f),
					fTextScale);
			}
		};

		DrawAmount("Inventory_SilverIcon", Purse.iSilver);
		DrawAmount("Inventory_GoldIcon", Purse.iGold);
	}

	// Update_Items와 같은 분류·표시 순서에서 수량과 이름을 얻어, 탭을 바꾸거나 아이템을 옮겨도 해당 칸의 아이콘과 일치시킨다.
	const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& Items = CCombatHUDViewModel::Get().Get_Inventory().Items;

	const vector<size_t> filteredIndices = Build_FilteredIndices(Items);

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();
	const ITEM_DEFINITION* pHoveredDefinition = nullptr;
	uint32_t iHoveredQuantity = 0u;
	f32_t fHoveredX = 0.f, fHoveredY = 0.f;

	for (int32_t iSlotIndex = 0;; ++iSlotIndex)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect("Inventory_Slot_" + std::to_string(iSlotIndex), fX, fY, fWidth, fHeight))
		{
			break;
		}

		const bool_t bHasDisplayEntry = static_cast<size_t>(iSlotIndex) < m_DisplayOrder.size();
		const size_t iFilteredIndex = bHasDisplayEntry ? m_DisplayOrder[iSlotIndex] : filteredIndices.size();

		// 판단 3. iFilteredIndex를 filteredIndices의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (!bHasDisplayEntry || iFilteredIndex >= filteredIndices.size() ||
			filteredIndices[iFilteredIndex] >= Items.size())
		{
			continue;
		}

		const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& Item = Items[filteredIndices[iFilteredIndex]];
		const ITEM_DEFINITION* pDefinition = CItemCatalog::Find_ById(Item.strItemId);

		if (Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight) && nullptr != pDefinition)
		{
			pHoveredDefinition = pDefinition;
			iHoveredQuantity = Item.iQuantity;
			fHoveredX = fX;
			fHoveredY = fY;
		}

		// 수량이 하나면 아이콘만으로 충분하므로 숫자를 생략한다.
		if (Item.iQuantity <= 1u)
		{
			continue;
		}

		const wstring strQuantity = std::to_wstring(Item.iQuantity);
		const float2_t vQuantityMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG330"), strQuantity.c_str());

		// 판단 4. vQuantityMeasured.y는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
		if (vQuantityMeasured.y <= 0.f)
		{
			continue;
		}

		const f32_t fQuantityScale = (11.f / vQuantityMeasured.y) * textUiScale;

		// 수량을 칸 오른쪽 아래에 놓고 1픽셀 어두운 그림자를 더해 아이콘 위에서도 읽히게 한다.
		const float2_t vQuantityPos((fX + fWidth - 3.f) * textScaleX, (fY + fHeight - 3.f) * textScaleY);

		if (Router.Is_UnderTopWindow(vQuantityPos.x, vQuantityPos.y))
		{
			continue;
		}

		CGameInstance::Get().Draw_Text(
			TEXT("Font_YG330"),
			strQuantity.c_str(),
			float2_t(vQuantityPos.x + 1.f, vQuantityPos.y + 1.f),
			XMVectorSet(0.f, 0.f, 0.f, 220.f / 255.f),
			0.f,
			float2_t(1.f, 1.f),
			fQuantityScale);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YG330"),
			strQuantity.c_str(),
			vQuantityPos,
			Colors::White,
			0.f,
			float2_t(1.f, 1.f),
			fQuantityScale);
	}

	// 포인터가 올라간 칸 바로 위에 엔진 글꼴로 아이템 이름과 수량을 표시한다.
	// 판단 5. pHoveredDefinition의 참조를 얻은 경우에만 멤버 strDisplayName에 접근한다.
	if (nullptr != pHoveredDefinition)
	{
		wstring strTooltip;
		const string strLabel = pHoveredDefinition->strDisplayName + " x" + std::to_string(iHoveredQuantity);
		const int32_t iLength = ::MultiByteToWideChar(CP_UTF8, 0, strLabel.c_str(), -1, nullptr, 0);

		if (iLength > 1)
		{
			strTooltip.assign(static_cast<size_t>(iLength - 1), L'\0');
			::MultiByteToWideChar(CP_UTF8, 0, strLabel.c_str(), -1, strTooltip.data(), iLength);

			const float2_t vTooltipMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG330"), strTooltip.c_str());

			const float2_t vTooltipPos(fHoveredX * textScaleX, (fHoveredY - 4.f) * textScaleY);

			if (vTooltipMeasured.y > 0.f && !Router.Is_UnderTopWindow(vTooltipPos.x, vTooltipPos.y))
			{
				const f32_t fTooltipScale = (12.f / vTooltipMeasured.y) * textUiScale;
				CGameInstance::Get().Draw_Text(
					TEXT("Font_YG330"),
					strTooltip.c_str(),
					float2_t(vTooltipPos.x + 1.f, vTooltipPos.y + 1.f),
					XMVectorSet(0.f, 0.f, 0.f, 230.f / 255.f),
					0.f,
					float2_t(0.f, 1.f),
					fTooltipScale);
				CGameInstance::Get().Draw_Text(
					TEXT("Font_YG330"),
					strTooltip.c_str(),
					vTooltipPos,
					Colors::White,
					0.f,
					float2_t(0.f, 1.f),
					fTooltipScale);
			}
		}
	}
}

bool_t CInventoryView::Try_Consume_ItemDrop(string& outItemId, float& outMouseX, float& outMouseY)
{
	if (!m_bHasPendingItemDrop)
	{
		return false;
	}

	outItemId = m_strPendingDropItemId;
	outMouseX = m_fPendingDropMouseX;
	outMouseY = m_fPendingDropMouseY;
	m_bHasPendingItemDrop = false;
	m_strPendingDropItemId.clear();

	return true;
}

bool_t CInventoryView::Try_Consume_ItemPick(string& outItemId, string& outIconPath)
{
	if (!m_bHasPendingItemPick)
	{
		return false;
	}

	outItemId = m_strPendingPickItemId;
	outIconPath = m_strPendingPickIconPath;
	m_bHasPendingItemPick = false;
	m_strPendingPickItemId.clear();
	m_strPendingPickIconPath.clear();

	return true;
}

bool_t CInventoryView::Try_Consume_EquipRequest(string& outItemId)
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (m_strPendingEquipItemId.empty())
	{
		return false;
	}

	outItemId = std::move(m_strPendingEquipItemId);
	m_strPendingEquipItemId.clear();

	return true;
}

bool_t CInventoryView::Try_Consume_UnequipRequest(LostArk::Shared::EQUIPMENT_SLOT& outSlot)
{
	// 판단 1. outSlot 갱신에 필요한 m_ePendingUnequipSlot의 조건을 먼저 확인한다. LostArk::Shared::EQUIPMENT_SLOT::NONE ==
	// m_ePendingUnequipSlot인 경우에는 false를 반환한다.
	if (LostArk::Shared::EQUIPMENT_SLOT::NONE == m_ePendingUnequipSlot)
	{
		return false;
	}

	outSlot = m_ePendingUnequipSlot;
	m_ePendingUnequipSlot = LostArk::Shared::EQUIPMENT_SLOT::NONE;

	return true;
}

void CInventoryView::Hide()
{
	// 판단 1. Set_AllSlotsVisible 호출에 필요한 m_bSlotsHidden의 조건을 먼저 확인한다. m_bSlotsHidden인 경우에는 이 호출을 끝낸다.
	if (m_bSlotsHidden)
	{
		return;
	}

	m_pBackgroundView->Set_AllSlotsVisible(false);
	m_bSlotsHidden = true;
}

void CInventoryView::Update_CategoryTabs()
{
	// CInventoryView::Update_CategoryTabs의 CATEGORIES 표에서 한 행을 구성한다. pSlotId, pNormalPath를 같은 행에서 읽는다.
	struct CATEGORY_ART
	{
		const char* pSlotId;
		const char* pNormalPath;
		const char* pHoverPath;
	};
	constexpr CATEGORY_ART CATEGORIES[] = {
		// inventory.gfx의 itemSortingGroup에서 분류별 기본·강조 그림을 Inventory_I1 기준으로 잘라 쓴다.
		{"Inventory_Category_All", "UI/Inventory/Retail/inv_tab_all.png", "UI/Inventory/Retail/inv_tab_all_hover.png"},
		{"Inventory_Category_Combat",
		 "UI/Inventory/Retail/inv_tab_combat.png",
		 "UI/Inventory/Retail/inv_tab_combat_hover.png"},
		{"Inventory_Category_Cloth",
		 "UI/Inventory/Retail/inv_tab_cloth.png",
		 "UI/Inventory/Retail/inv_tab_cloth_hover.png"},
		{"Inventory_Category_Use", "UI/Inventory/Retail/inv_tab_use.png", "UI/Inventory/Retail/inv_tab_use_hover.png"},
		{"Inventory_Category_Gem", "UI/Inventory/Retail/inv_tab_gem.png", "UI/Inventory/Retail/inv_tab_gem_hover.png"},
		{"Inventory_Category_Card",
		 "UI/Inventory/Retail/inv_tab_card.png",
		 "UI/Inventory/Retail/inv_tab_card_hover.png"},
		{"Inventory_Category_Etc", "UI/Inventory/Retail/inv_tab_etc.png", "UI/Inventory/Retail/inv_tab_etc_hover.png"},
	};

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();

	for (const CATEGORY_ART& Category : CATEGORIES)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(Category.pSlotId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		// Hide가 탭도 함께 숨긴다. 탭 표시를 소유하는 이 루프에서 각 탭을 복원한 뒤 선택·호버 그림을 적용한다.
		m_pBackgroundView->Set_SlotVisible(Category.pSlotId, true);

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);
		const bool_t bSelected = m_strSelectedCategoryId == Category.pSlotId;

		if (bHovered)
		{
			Router.Claim_Mouse_This_Frame();

			// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
			if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
			{
				Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
				m_strSelectedCategoryId = bSelected ? string{} : Category.pSlotId;
			}
		}

		const char* pPath = (bHovered || bSelected) ? Category.pHoverPath : Category.pNormalPath;

		m_pBackgroundView->Set_SlotTexture(Category.pSlotId, pPath);
	}
}

void CInventoryView::Update_Items(const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items)
{
	const vector<size_t> filteredIndices = Build_FilteredIndices(items);

	Sync_DisplayOrder(filteredIndices.size());

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();

	const bool_t bMouseDown = Router.Is_LeftDown();
	const bool_t bMouseReleased = Router.Is_LeftReleaseEdge();

	int32_t iSlotIndex = 0;
	int32_t iHoveredSlot = -1;

	for (;; ++iSlotIndex)
	{
		const string strBgId = "Inventory_Slot_" + std::to_string(iSlotIndex);
		const string strIconId = "Inventory_ItemIcon_" + std::to_string(iSlotIndex);
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(strBgId, fX, fY, fWidth, fHeight))
		{
			break;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		if (bHovered)
		{
			iHoveredSlot = iSlotIndex;
		}

		const bool_t bHasDisplayEntry = static_cast<size_t>(iSlotIndex) < m_DisplayOrder.size();
		const size_t iFilteredIndex = bHasDisplayEntry ? m_DisplayOrder[iSlotIndex] : filteredIndices.size();
		const bool_t bHasItem = bHasDisplayEntry && iFilteredIndex < filteredIndices.size() &&
								filteredIndices[iFilteredIndex] < items.size();

		if (!bHasItem)
		{
			m_pBackgroundView->Set_SlotVisible(strIconId, false);
			continue;
		}

		const size_t iItemIndex = filteredIndices[iFilteredIndex];
		const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& Item = items[iItemIndex];
		const ITEM_DEFINITION* pDefinition = CItemCatalog::Find_ById(Item.strItemId);

		if (nullptr != pDefinition && !pDefinition->strIconPath.empty())
		{
			m_pBackgroundView->Set_SlotTexture(strIconId, pDefinition->strIconPath);
			m_pBackgroundView->Set_SlotVisible(strIconId, true);
		}
		else
		{
			m_pBackgroundView->Set_SlotVisible(strIconId, false);
		}

		// 아이콘은 여기서 갱신한다. 수량·툴팁은 EndFrame 뒤 Render_Text에서 같은 슬롯 좌표에 제출한다.
	}

	// 판단 2. 우클릭한 아이템으로 장착 요청을 준비한다. 이미 장착한 아바타 칸이면 해제할 장착 칸을 기록한다.
	if (Router.Is_RightClickEdge() && iHoveredSlot >= 0 && static_cast<size_t>(iHoveredSlot) < m_DisplayOrder.size() &&
		m_DisplayOrder[iHoveredSlot] < filteredIndices.size() &&
		filteredIndices[m_DisplayOrder[iHoveredSlot]] < items.size())
	{
		const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& Item = items[filteredIndices[m_DisplayOrder[iHoveredSlot]]];

		if (LostArk::Shared::EQUIPMENT_SLOT::NONE != Item.eEquippedSlot)
		{
			m_ePendingUnequipSlot = Item.eEquippedSlot;
		}
		else
		{
			const ITEM_DEFINITION* pEquip = CItemCatalog::Find_ById(Item.strItemId);

			if (nullptr != pEquip && !pEquip->strEquipSlot.empty())
			{
				m_strPendingEquipItemId = Item.strItemId;
			}
		}
	}

	// 판단 3. 채워진 칸에서 누른 뒤 다른 가방 칸에 놓으면 화면 표시 순서만 바꾼다. 칸 밖에 놓으면 아이템과 좌표를 전달해 HUD가 퀵슬롯 목적지를 검사한다.
	if (bMouseDown && -1 == m_iDragFromSlot && iHoveredSlot >= 0 &&
		static_cast<size_t>(iHoveredSlot) < m_DisplayOrder.size() &&
		m_DisplayOrder[iHoveredSlot] < filteredIndices.size())
	{
		m_iDragFromSlot = iHoveredSlot;
	}

	if (bMouseReleased && m_iDragFromSlot >= 0)
	{
		if (iHoveredSlot >= 0 && iHoveredSlot != m_iDragFromSlot &&
			static_cast<size_t>(iHoveredSlot) < m_DisplayOrder.size() &&
			static_cast<size_t>(m_iDragFromSlot) < m_DisplayOrder.size())
		{
			std::swap(m_DisplayOrder[iHoveredSlot], m_DisplayOrder[m_iDragFromSlot]);
		}
		else if (
			iHoveredSlot == m_iDragFromSlot && static_cast<size_t>(m_iDragFromSlot) < m_DisplayOrder.size() &&
			m_DisplayOrder[m_iDragFromSlot] < filteredIndices.size() &&
			filteredIndices[m_DisplayOrder[m_iDragFromSlot]] < items.size())
		{
			// 누른 칸에서 그대로 놓으면 클릭 운반용 아이템과 아이콘 경로를 넘긴다.
			const string& strPickedId = items[filteredIndices[m_DisplayOrder[m_iDragFromSlot]]].strItemId;
			const ITEM_DEFINITION* pPicked = CItemCatalog::Find_ById(strPickedId);

			m_bHasPendingItemPick = true;
			m_strPendingPickItemId = strPickedId;
			m_strPendingPickIconPath = nullptr != pPicked ? pPicked->strIconPath : string();
		}
		else if (
			-1 == iHoveredSlot && static_cast<size_t>(m_iDragFromSlot) < m_DisplayOrder.size() &&
			m_DisplayOrder[m_iDragFromSlot] < filteredIndices.size() &&
			filteredIndices[m_DisplayOrder[m_iDragFromSlot]] < items.size())
		{
			f32_t fDropScreenX = 0.f, fDropScreenY = 0.f;

			if (Router.Get_ClientCursorPosition(fDropScreenX, fDropScreenY))
			{
				m_bHasPendingItemDrop = true;
				m_strPendingDropItemId = items[filteredIndices[m_DisplayOrder[m_iDragFromSlot]]].strItemId;
				m_fPendingDropMouseX = fDropScreenX;
				m_fPendingDropMouseY = fDropScreenY;
			}
		}

		m_iDragFromSlot = -1;
	}
}

// 호출 위치 · CInventoryView::Update_Items
// m_DisplayOrder.size() 값이 itemCount와 같은 경우 이 단계에서 반환한다. m_DisplayOrder의 원소 수를 itemCount로 조정한다. m_DisplayOrder에 size를 전달한다.
void CInventoryView::Sync_DisplayOrder(const size_t itemCount)
{
	if (m_DisplayOrder.size() == itemCount)
	{
		return;
	}

	m_DisplayOrder.resize(itemCount);

	for (size_t i = 0; i < itemCount; ++i)
	{
		m_DisplayOrder[i] = i;
	}
}

vector<size_t> CInventoryView::Build_FilteredIndices(
	const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items) const
{
	// 전체 탭 또는 선택 해제 상태는 모든 분류를 허용한다. 다른 탭에는 카탈로그 분류가 일치하는 아이템만 남기며 일치 항목이 없으면 빈 그리드를 표시한다.
	const bool_t bShowAll = m_strSelectedCategoryId.empty() || m_strSelectedCategoryId == "Inventory_Category_All";
	string strCategoryFilter;

	if (!bShowAll)
	{
		static const pair<const char*, const char*> CATEGORY_BY_SLOT[] = {
			{"Inventory_Category_Combat", "combat"},
			{"Inventory_Category_Cloth", "cloth"},
			{"Inventory_Category_Use", "use"},
			{"Inventory_Category_Gem", "gem"},
			{"Inventory_Category_Card", "card"},
			{"Inventory_Category_Etc", "etc"},
		};

		for (const auto& [pSlotId, pCategory] : CATEGORY_BY_SLOT)
		{
			if (m_strSelectedCategoryId == pSlotId)
			{
				strCategoryFilter = pCategory;
				break;
			}
		}
	}

	vector<size_t> filteredIndices;
	filteredIndices.reserve(items.size());

	for (size_t i = 0; i < items.size(); ++i)
	{
		// 판단 1. 장착 장비는 캐릭터 창이 표시한다. 아바타 장착 칸은 다음 카탈로그 등급 검사까지 넘긴다.
		if (LostArk::Shared::EQUIPMENT_SLOT::NONE != items[i].eEquippedSlot &&
			LostArk::Shared::EQUIPMENT_SLOT::AVATAR_HEAD != items[i].eEquippedSlot &&
			LostArk::Shared::EQUIPMENT_SLOT::AVATAR_OUTFIT != items[i].eEquippedSlot)
		{
			continue;
		}

		// 카탈로그에서 아바타 등급으로 식별된 아이템은 아바타 보관함이 표시하므로 소지품 분류에서 제외한다.
		const ITEM_DEFINITION* pAvatarCheck = CItemCatalog::Find_ById(items[i].strItemId);

		if (nullptr != pAvatarCheck && "avatar" == pAvatarCheck->strGrade)
		{
			continue;
		}

		if (bShowAll)
		{
			filteredIndices.push_back(i);
			continue;
		}

		const ITEM_DEFINITION* pFilterDefinition = CItemCatalog::Find_ById(items[i].strItemId);

		if (nullptr != pFilterDefinition && pFilterDefinition->strCategory == strCategoryFilter)
		{
			filteredIndices.push_back(i);
		}
	}

	return filteredIndices;
}

void CInventoryView::Update_Drag()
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
		// 닫기 버튼도 제목 표시줄 안에 있다. 버튼 영역에서 누른 입력으로 창 드래그를 시작하지 않는다.
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (Get_CloseHitRect(fX, fY, fWidth, fHeight) &&
			Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			return;
		}

		if (!m_pBackgroundView->Get_SlotRect("Inventory_Title", fX, fY, fWidth, fHeight))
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

void CInventoryView::Update_CloseButton()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Set_SlotTintMultiplier 호출에 필요한 fWidth의 조건을 먼저 확인한다. !Get_CloseHitRect(fX, fY, fWidth,
	// fHeight)인 경우에는 이 호출을 끝낸다.
	if (!Get_CloseHitRect(fX, fY, fWidth, fHeight))
	{
		return;
	}

	const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

	m_pBackgroundView->Set_SlotTintMultiplier(
		"Inventory_CloseBtn",
		bHovered ? float4_t(1.4f, 1.4f, 1.4f, 1.f) : float4_t(1.f, 1.f, 1.f, 1.f));

	if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		Close();
	}
}

bool_t CInventoryView::Get_CloseHitRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const
{
	// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
	if (!m_pBackgroundView->Get_SlotRect("Inventory_CloseBtn", fX, fY, fWidth, fHeight))
	{
		return false;
	}

	// 13×10픽셀 도상의 사방에 4픽셀씩 여유를 두어 작은 닫기 버튼을 쉽게 누를 수 있게 한다.
	constexpr f32_t PAD = 4.f;
	fX -= PAD;
	fY -= PAD;
	fWidth += PAD * 2.f;
	fHeight += PAD * 2.f;

	return true;
}

// 호출 위치 · CInventoryView::Update_Drag
// 기존 슬롯 좌표에 fDeltaX·fDeltaY를 더해 인벤토리 배경과 버튼·아이템 영역을 창 드래그와 함께 이동한다.
void CInventoryView::Move_Panel(const f32_t fDeltaX, const f32_t fDeltaY)
{
	constexpr const char* STATIC_SLOT_IDS[] = {
		"Inventory_PanelBg",      "Inventory_TopDeco",         "Inventory_Title",          "Inventory_CloseBtn",
		"Inventory_SilverIcon",   "Inventory_GoldIcon",        "Inventory_AutoSortBtn",    "Inventory_SearchBtn",
		"Inventory_Button1",      "Inventory_CraftingButton",  "Inventory_GemButton",      "Inventory_BottomBars",
		"Inventory_Category_All", "Inventory_Category_Combat", "Inventory_Category_Cloth", "Inventory_Category_Use",
		"Inventory_Category_Gem", "Inventory_Category_Card",   "Inventory_Category_Etc",
	};

	for (const char* pId : STATIC_SLOT_IDS)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (m_pBackgroundView->Get_SlotRect(pId, fX, fY, fWidth, fHeight))
		{
			m_pBackgroundView->Set_SlotPosition(pId, fX + fDeltaX, fY + fDeltaY);
		}
	}

	for (int32_t iSlotIndex = 0;; ++iSlotIndex)
	{
		const string strBgId = "Inventory_Slot_" + std::to_string(iSlotIndex);
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(strBgId, fX, fY, fWidth, fHeight))
		{
			break;
		}

		m_pBackgroundView->Set_SlotPosition(strBgId, fX + fDeltaX, fY + fDeltaY);

		const string strIconId = "Inventory_ItemIcon_" + std::to_string(iSlotIndex);
		f32_t fIconX = 0.f, fIconY = 0.f, fIconWidth = 0.f, fIconHeight = 0.f;

		if (m_pBackgroundView->Get_SlotRect(strIconId, fIconX, fIconY, fIconWidth, fIconHeight))
		{
			m_pBackgroundView->Set_SlotPosition(strIconId, fIconX + fDeltaX, fIconY + fDeltaY);
		}
	}
}

void CInventoryView::Clamp_ToScreen()
{
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ResolutionWidth 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pBackgroundView->Get_SlotRect("Inventory_PanelBg", fX, fY, fWidth, fHeight))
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
NS_END
