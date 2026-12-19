#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CUILayoutRuntime;
struct SHOP_DEFINITION;

/* Retail's NPC shop window (interactionmarket.gfx, sys.store.title), drawn as real CUI_Sprite
GameObjects from Data/UI/Shop/ShopUI.json through CUILayoutRuntime, the same path
CRepairWindowView uses.

A shop NPC opens it with its placement ID; the stock is that NPC's shop in
Data/Items/ItemCatalog.json "shops". Clicking a stock cell adds one to the basket, clicking a
basket slot takes that line out, Empty clears it and Buy hands the basket to CPlayerWindowSet; CPlayerUIInput
sends C2S_BUY_ITEMS. The Server prices and applies the purchase; the purse figures shown here
are read from the replicated purse. Only buying exists: retail's buy / repurchase / sell tabs are
not built, and junk sale is not implemented. */
class CShopWindowView final
{
public:
	CShopWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CShopWindowView();

public:
	// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Get_ScreenRect
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bOpen;
	}
	/* Opens the shop the NPC placement runs. No-op for an NPC without a shop. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Open_ShopWindow
	void Open(const string& strNpcPlacementId);
	// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update_Buttons
	void Close();
	/* Cancel transient gestures without closing or moving the window. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Cancel_ServiceWindowInteractions
	// m_bHasPendingBuy를 false로 되돌린다.
	void Cancel_Interaction();

	/* Screen-pixel rect of the panel while open, for CUITextOcclusion. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Register_ServiceWindowOccluders
	bool_t Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const;

	/* No-op while closed, except that it hides every owned sprite. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_ServiceWindows
	void Update();
	/* LOA-font labels; call after CImGuiLayer::EndFrame() like the other window text. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Render_ServiceWindowText
	void Render_Text();
	/* Forces every owned sprite invisible without touching m_bOpen. */
	// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update
	void Hide();

	/* One-shot: true once after Buy was pressed on an affordable basket. The basket is
	emptied as it is handed over; the Server's inventory answer shows the result. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_ServiceWindows
	// m_PendingEntries의 값을 출력 참조 outEntries로 옮긴다.
	bool_t Try_Consume_BuyRequest(string& outNpcPlacementId, vector<LostArk::Shared::SHOP_BASKET_ENTRY>& outEntries);

private:
	// ShopWindowView.cpp의 CShopWindowView::Update_Stock에서 strItemId 값을 읽는다.
	struct BASKET_LINE
	{
		string strItemId;
		uint32_t iQuantity = 0;
		uint32_t iPrice = 0;
	};

private:
	/* Press on the title bar moves the whole window. */
	// 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update
	void Update_Drag();
	/* Shifts every slot this view owns. */
	// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update_Drag
	void Move_Panel(f32_t fDeltaX, f32_t fDeltaY);
	/* Keeps the window inside the reference resolution after a drag. */
	// 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update_Drag
	void Clamp_ToScreen();
	/* Close button and the bottom buttons. */
	// 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update
	void Update_Buttons();
	/* Stock cells add to the basket; basket slots take a line out. */
	// 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update
	void Update_Stock();
	// 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update
	void Update_Basket();
	// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Render_Text
	uint32_t Get_PageCount() const;
	/* Absolute stock index the cell shows on the current page, or SIZE_MAX past the end. */
	// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Render_Text (반환값을 iStock에 저장)
	size_t Get_StockIndex(uint32_t iCell) const;
	/* Pushes the stock and basket icons to their slots; only when either changes. */
	// 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update
	void Refresh_Icons();
	/* Shown and hidden per frame: empty cells and basket slots draw no icon or coin. */
	// 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update
	void Apply_Visibility();

	// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Render_Text (반환값을 iTotal에 저장)
	uint64_t Get_BasketTotal() const;
	/* The bag's stack of the shop's currency item. */
	// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Render_Text
	uint64_t Get_PurseAmount() const;
	// 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Update_Drag
	bool_t Is_CloseHovered() const;

private:
	unique_ptr<CUILayoutRuntime> m_pBackgroundView;

	bool_t m_bOpen = false;
	string m_strNpcPlacementId;
	const SHOP_DEFINITION* m_pShop = nullptr;
	vector<BASKET_LINE> m_Basket;
	bool_t m_bIconsDirty = true;
	/* Ten stock lines per page; the two page plates under the list are prev/next. */
	uint32_t m_iPage = 0;

	bool_t m_bDraggingPanel = false;
	f32_t m_fLastDragMouseX = 0.f;
	f32_t m_fLastDragMouseY = 0.f;

	bool_t m_bHasPendingBuy = false;
	vector<LostArk::Shared::SHOP_BASKET_ENTRY> m_PendingEntries;

};

NS_END
