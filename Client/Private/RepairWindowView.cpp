#include "RepairWindowView.h"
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

/* Retail authors this window on a 1920-wide stage; the layout reference is 1280, so an
authored point size is this much smaller in reference pixels. Matches the same constant in
Tools/LpkPipeline/build_repair_ui.py, which converted the rects. */
static constexpr f32_t STAGE_SCALE = 2.f / 3.f;
/* The authored sizes land at 9-12 px on a 1280-wide client, which is faithful but hard to
read. CHonorTitleWindowView carries the same constant for the same reason. */
static constexpr f32_t TEXT_BOOST = 1.15f;

static constexpr const char* PANEL_ID = "Repair_PanelBg";
static constexpr const char* TITLE_ID = "Repair_Title";
static constexpr const char* CLOSE_ID = "Repair_CloseBtn";
static constexpr const char* EQUIP_LABEL_ID = "Repair_EquipLabel";
static constexpr const char* INVENTORY_LABEL_ID = "Repair_InventoryLabel";
static constexpr const char* MONEY_BAR_ID = "Repair_MoneyBar";
static constexpr const char* EQUIP_BUTTON_ID = "Repair_EquipButton";
static constexpr const char* ALL_BUTTON_ID = "Repair_AllButton";
static constexpr const char* EQUIP_COST_BAR_ID = "Repair_EquipCostBar";
static constexpr const char* ALL_COST_BAR_ID = "Repair_AllCostBar";
static constexpr uint32_t EQUIP_SLOT_COUNT = 16;
static constexpr uint32_t BAG_SLOT_COUNT = 24;

// 호출 위치 · CRepairWindowView::Render_Text (반환값을 strEquipCost에 저장)
// 수리 비용의 실링 값을 천 단위 구분 기호가 있는 문자열로 바꾼다.
static wstring Format_Silver(const uint32_t iValue)
{
	wstring strDigits = std::to_wstring(iValue);

	for (int32_t iAt = static_cast<int32_t>(strDigits.size()) - 3; iAt > 0; iAt -= 3)
	{
		strDigits.insert(static_cast<size_t>(iAt), L",");
	}

	return strDigits;
}

/* Text anchors: the document needs a rect for each label, but retail draws no plate behind
the title or the two section headings, so these slots exist only to be measured. */
static constexpr const char* TEXT_ANCHOR_IDS[] = {TITLE_ID, EQUIP_LABEL_ID, INVENTORY_LABEL_ID};

/* 아이템 수리 / 착용 장비 / 소지 장비 / 착용 장비 수리 / 모든 장비 수리 / 소지금.
Source strings are EFTable_GameMsg sys.repair.*; written as escapes because this file is
compiled as ASCII (a CP949 lead byte in a comment eats the next newline under MSVC). */
static const wchar_t* TITLE_TEXT = L"\xC544\xC774\xD15C \xC218\xB9AC";
static const wchar_t* EQUIP_TEXT = L"\xCC29\xC6A9 \xC7A5\xBE44";
static const wchar_t* INVENTORY_TEXT = L"\xC18C\xC9C0 \xC7A5\xBE44";
static const wchar_t* EQUIP_BUTTON_TEXT = L"\xCC29\xC6A9 \xC7A5\xBE44 \xC218\xB9AC";
static const wchar_t* ALL_BUTTON_TEXT = L"\xBAA8\xB4E0 \xC7A5\xBE44 \xC218\xB9AC";
static const wchar_t* MONEY_TEXT = L"\xC18C\xC9C0\xAE08";

NS_BEGIN(Client)

// 수리 창 레이아웃을 만들고 수리 창 텍스트 정렬 레이어를 지정한 뒤 처음에는 숨긴다.
// 생성 위치 · CPlayerWindowSet::Initialize_ServiceWindows(PlayerWindowServices.cpp)에서 이 형식의 소유 객체를 생성한다.
CRepairWindowView::CRepairWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pBackgroundView{std::make_unique<CUILayoutRuntime>(
		  pDevice, pContext, ETOUI(LEVEL::STATIC), TEXT("Layer_UI"), L"UI/Repair/RepairUI.json")}
{
	m_pBackgroundView->Set_UISortLayer(UI_TEXT_LAYER::WINDOW_REPAIR);
	/* Authored tint is opaque, and these GameObjects live under LEVEL::STATIC, so without this
	every slot would be on screen from construction until the first Update(). */
	Hide();
}

CRepairWindowView::~CRepairWindowView()
{
}

void CRepairWindowView::Open()
{
	m_bOpen = true;
}

void CRepairWindowView::Close()
{
	m_bOpen = false;
}

void CRepairWindowView::Toggle()
{
	m_bOpen = !m_bOpen;
}

void CRepairWindowView::Cancel_Interaction()
{
	m_bDraggingPanel = false;
	m_bHasPendingRepair = false;
}

// Is_Open 검사를 통과하지 못한 경우 또는 m_pBackgroundView가 null인 경우 false를 반환한다. m_pBackgroundView->Get_SlotRect에 PANEL_ID, fRefX, fRefY를 인자로 전달한다.
bool_t CRepairWindowView::Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const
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

// m_pBackgroundView가 null인 경우 이 단계에서 반환한다. m_pBackgroundView->Set_AllSlotsVisible에 true를 인자로 전달한다.
void CRepairWindowView::Update()
{
	/* Hit tests below belong to this window; the router refuses a press that lands on the
	window in front and lets only one widget take any one press. */
	CUIPointerScope PointerScope(this);

	// 판단 1. m_pBackgroundView의 멤버 Set_AllSlotsVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBackgroundView)
	{
		return;
	}

	if (!m_bOpen)
	{
		Hide();
		return;
	}

	m_pBackgroundView->Set_AllSlotsVisible(true);

	for (const char* pAnchorId : TEXT_ANCHOR_IDS)
	{
		m_pBackgroundView->Set_SlotVisible(pAnchorId, false);
	}

	Refresh_DamagedGear();

	/* The damaged pieces fill the slot frames from the first one; the rest stay empty frames. */
	const auto FillIcons = [this](const char* pIconPrefix, const vector<GEAR_ENTRY>& Entries, const uint32_t iSlotCount)
	{
		for (uint32_t iSlot = 0; iSlot < iSlotCount; ++iSlot)
		{
			const string strIconId = string(pIconPrefix) + std::to_string(iSlot);
			const ITEM_DEFINITION* pItem =
				iSlot < Entries.size() ? CItemCatalog::Find_ById(Entries[iSlot].strItemId) : nullptr;

			if (nullptr != pItem && !pItem->strIconPath.empty())
			{
				m_pBackgroundView->Set_SlotTexture(strIconId, pItem->strIconPath);
				m_pBackgroundView->Set_SlotVisible(strIconId, true);
			}
			else
			{
				m_pBackgroundView->Set_SlotVisible(strIconId, false);
			}
		}
	};

	FillIcons("Repair_EquipIcon_", m_EquippedGear, EQUIP_SLOT_COUNT);
	FillIcons("Repair_InventoryIcon_", m_BagGear, BAG_SLOT_COUNT);

	Update_Drag();
	Update_Buttons();

	/* Anything over the panel belongs to the panel -- a click on it must not fall through to
	CPlayerController as a move order. */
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

// m_bOpen 조건이 꺼진 경우 또는 m_pBackgroundView가 null인 경우 이 단계에서 반환한다. DrawLabel에 TITLE_ID, TITLE_TEXT, 18.f를 인자로 전달한다.
void CRepairWindowView::Render_Text()
{
	if (!m_bOpen || nullptr == m_pBackgroundView)
	{
		return;
	}

	/* m_bOpen has no level-change reset of its own, so a window left open into a loading
	transition would otherwise keep drawing its labels over the loading screen. */
	if (!CCombatHUDViewModel::Get().Get_Player().isValid)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewportSize.x / 1280.f;
	const f32_t fScaleY = vViewportSize.y / 720.f;
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);
	CUIInputRouter& Router = CUIInputRouter::Get();

	/* Draws one label centred vertically in its slot's box at the size the source authored,
	through UILabelFont so a 32-42 px sprite font is not bilinearly shrunk to 11 px -- that
	resampling is what makes small window text look broken. fPivotX 0 is left-aligned inside
	the box, 0.5 centred. */
	const auto DrawLabel = [&](const char* pSlotId,
							   const wchar_t* pText,
							   const wstring_t& strFamily,
							   const f32_t fAuthoredPx,
							   const f32_t fPivotX)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. Resolve 호출에 필요한 fWidth의 조건을 먼저 확인한다. !m_pBackgroundView->Get_SlotRect(pSlotId, fX, fY,
		// fWidth, fHeight)인 경우에는 이 호출을 끝낸다.
		if (!m_pBackgroundView->Get_SlotRect(pSlotId, fX, fY, fWidth, fHeight))
		{
			return;
		}

		f32_t fTextScale = 1.f;
		const wstring_t strFont =
			UILabelFont::Resolve(strFamily, fAuthoredPx * STAGE_SCALE * fUiScale * TEXT_BOOST, fTextScale);
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(strFont, pText);

		/* Rounded to whole pixels for the same reason the font is picked by size: a half-pixel
		origin reintroduces the sampling blur the baked variant exists to avoid. */
		const float2_t vPosition(
			std::round((fX + fWidth * fPivotX) * fScaleX - vMeasured.x * fTextScale * fPivotX),
			std::round((fY + fHeight * 0.5f) * fScaleY - vMeasured.y * fTextScale * 0.5f));

		if (Router.Is_UnderTopWindow(vPosition.x, vPosition.y))
		{
			return;
		}

		CGameInstance::Get().Draw_Text(strFont, pText, vPosition, Colors::White, 0.f, float2_t(0.f, 0.f), fTextScale);
	};

	/* Sizes are the source's own: the window title is YoonGasiIIM 18, the section labels are
	SimpleLabel size 16 and the money/cost row is ARKMoneyLabel fontSize 14. */
	DrawLabel(TITLE_ID, TITLE_TEXT, TEXT("Font_YoonGasiIIM"), 18.f, 0.5f);
	DrawLabel(EQUIP_LABEL_ID, EQUIP_TEXT, TEXT("Font_YG760"), 16.f, 0.f);
	DrawLabel(INVENTORY_LABEL_ID, INVENTORY_TEXT, TEXT("Font_YG760"), 16.f, 0.f);
	DrawLabel(EQUIP_BUTTON_ID, EQUIP_BUTTON_TEXT, TEXT("Font_YG760"), 16.f, 0.5f);
	DrawLabel(ALL_BUTTON_ID, ALL_BUTTON_TEXT, TEXT("Font_YG760"), 16.f, 0.5f);
	DrawLabel(MONEY_BAR_ID, MONEY_TEXT, TEXT("Font_YG760"), 14.f, 0.f);

	/* The two bills and the purse, right-aligned in their bars. */
	const wstring strEquipCost = Format_Silver(m_iEquippedCost);
	const wstring strAllCost = Format_Silver(m_iAllCost);
	const wstring strSilver = Format_Silver(CCombatHUDViewModel::Get().Get_Inventory().iSilver);

	DrawLabel(EQUIP_COST_BAR_ID, strEquipCost.c_str(), TEXT("Font_YG760"), 14.f, 1.f);
	DrawLabel(ALL_COST_BAR_ID, strAllCost.c_str(), TEXT("Font_YG760"), 14.f, 1.f);
	DrawLabel(MONEY_BAR_ID, strSilver.c_str(), TEXT("Font_YG760"), 14.f, 1.f);
}

// 수리창의 배경 레이아웃이 있으면 그 안의 모든 슬롯을 숨긴다.
void CRepairWindowView::Hide()
{
	// 판단 1. m_pBackgroundView의 참조를 얻은 경우에만 멤버 Set_AllSlotsVisible에 접근한다.
	if (nullptr != m_pBackgroundView)
	{
		m_pBackgroundView->Set_AllSlotsVisible(false);
	}
}

bool_t CRepairWindowView::Try_Consume_RepairRequest(bool_t& bAllSlots)
{
	// 판단 1. m_bHasPendingRepair 조건이 꺼진 경우 false를 반환한다. m_bPendingRepairAllSlots 값을 인자 bAllSlots에 기록한다.
	if (!m_bHasPendingRepair)
	{
		return false;
	}

	bAllSlots = m_bPendingRepairAllSlots;
	m_bHasPendingRepair = false;

	return true;
}

// 0.f 값이 fDeltaX와 같은 경우 그리고 0.f 값이 fDeltaY와 같은 경우 이 단계에서 반환한다. Router.Get_MousePosition에 fRefWidth, fRefHeight, fMouseX를 인자로 전달한다.
void CRepairWindowView::Update_Drag()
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
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (m_pBackgroundView->Get_SlotRect(CLOSE_ID, fX, fY, fWidth, fHeight) &&
			Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			return;
		}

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

// 호출 위치 · CRepairWindowView::Update_Drag
void CRepairWindowView::Move_Panel(const f32_t fDeltaX, const f32_t fDeltaY)
{
	/* Every slot in this document belongs to the window, so the id list is the document's own
	rather than a second hand-kept copy. */
	// 판단 1. 수리창 레이아웃의 각 슬롯을 현재 좌표에서 지정한 화면 변위만큼 함께 이동해 창 드래그를 반영한다.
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
void CRepairWindowView::Clamp_ToScreen()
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

// 서버 인벤토리와 포인터 상태를 보고 수리 버튼의 선택 가능 여부·강조 및 클릭 요청을 갱신하고 닫기 입력을 처리한다.
void CRepairWindowView::Update_Buttons()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pBackgroundView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pBackgroundView->Get_ResolutionHeight();

	// CRepairWindowView::Update_Buttons의 Buttons에서 pId, bAllSlots를 함께 보관한다.
	struct BUTTON
	{
		const char* pId;
		bool_t bAllSlots;
	};
	const BUTTON Buttons[] = {
		{EQUIP_BUTTON_ID, false},
		{ALL_BUTTON_ID, true},
	};

	for (const BUTTON& Button : Buttons)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pBackgroundView->Get_SlotRect(Button.pId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		/* Live only with something to repair and the silver to pay for all of it. */
		const uint32_t iCost = Button.bAllSlots ? m_iAllCost : m_iEquippedCost;
		const bool_t bLive = 0u != iCost && CCombatHUDViewModel::Get().Get_Inventory().iSilver >= iCost;

		m_pBackgroundView->Set_SlotTintMultiplier(
			Button.pId,
			!bLive ? float4_t(0.55f, 0.55f, 0.55f, 1.f)
				   : (bHovered ? float4_t(1.25f, 1.25f, 1.25f, 1.f) : float4_t(1.f, 1.f, 1.f, 1.f)));

		if (bLive && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			m_bHasPendingRepair = true;
			m_bPendingRepairAllSlots = Button.bAllSlots;
		}
	}

	f32_t fCloseX = 0.f, fCloseY = 0.f, fCloseWidth = 0.f, fCloseHeight = 0.f;

	if (m_pBackgroundView->Get_SlotRect(CLOSE_ID, fCloseX, fCloseY, fCloseWidth, fCloseHeight))
	{
		const bool_t bHovered = Router.Is_Hovered(fCloseX, fCloseY, fCloseWidth, fCloseHeight, fRefWidth, fRefHeight);

		m_pBackgroundView->Set_SlotTintMultiplier(
			CLOSE_ID,
			bHovered ? float4_t(1.4f, 1.4f, 1.4f, 1.f) : float4_t(1.f, 1.f, 1.f, 1.f));

		if (Router.Is_Clicked(fCloseX, fCloseY, fCloseWidth, fCloseHeight, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			Close();
		}
	}
}

// m_EquippedGear에 보관한 항목을 비운다.
void CRepairWindowView::Refresh_DamagedGear()
{
	m_EquippedGear.clear();
	m_BagGear.clear();
	m_iEquippedCost = 0u;
	m_iAllCost = 0u;

	/* Only gear ever drops below 100, so the percent alone says what is damaged. */
	// 판단 1. CCombatHUDViewModel::Get().Get_Inventory().Items에는 개별 적용 대상이 들어 있다. m_iAllCost 갱신은 그 목록에서 꺼낸
	// 항목마다 수행한다.
	for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& Item : CCombatHUDViewModel::Get().Get_Inventory().Items)
	{
		// 판단 1-1. m_iAllCost 갱신에 필요한 iDurabilityPercent의 조건을 먼저 확인한다. Item.iDurabilityPercent >= 100u인 경우에는
		// 다음 항목으로 넘어간다.
		if (Item.iDurabilityPercent >= 100u)
		{
			continue;
		}

		const uint32_t iCost = LostArk::Shared::Repair_Silver_Cost(Item.iDurabilityPercent);

		m_iAllCost += iCost;

		if (LostArk::Shared::Is_Durable_Slot(Item.eEquippedSlot))
		{
			m_iEquippedCost += iCost;
			m_EquippedGear.push_back({Item.strItemId, Item.iDurabilityPercent});
		}
		else if (LostArk::Shared::EQUIPMENT_SLOT::NONE == Item.eEquippedSlot)
		{
			m_BagGear.push_back({Item.strItemId, Item.iDurabilityPercent});
		}
	}
}

NS_END
