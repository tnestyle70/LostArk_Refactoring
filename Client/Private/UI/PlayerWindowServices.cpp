#include "PlayerWindowSet.h"
#include "Client_StdDefines.h"
#include "PlayerUIInput.h"
#include "AvatarBookWindowView.h"
#include "InventoryView.h"
#include "ItemCatalog.h"
#include "RepairWindowView.h"
#include "ShopWindowView.h"
#include "SystemOptionWindowView.h"
#include "VehicleWindowView.h"
#include "UISoundPlayer.h"
#include "UITextOcclusion.h"

NS_BEGIN(Client)
void CPlayerWindowSet::Release_ServiceAndOptionWindows()
{
	m_pSystemOptions.reset();
	m_pVehicleWindow.reset();
	m_pShopWindowView.reset();
	m_pRepairWindowView.reset();
}

void CPlayerWindowSet::Initialize_ServiceWindows(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	// 인벤토리 직후에 수리 → 상점 순서로 STATIC sprite를 생성한다. 이 순서는 겹치는 창의 표시 기준이다.
	m_pRepairWindowView = std::make_unique<CRepairWindowView>(device, context);
	m_pShopWindowView = std::make_unique<CShopWindowView>(device, context);
}

// m_pVehicleWindow에 CVehicleWindowView를 만들어 단독 소유한다.
void CPlayerWindowSet::Initialize_VehicleWindow(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	m_pVehicleWindow = std::make_unique<CVehicleWindowView>(device, context);
}

// m_pSystemOptions에 CSystemOptionWindowView를 만들어 단독 소유한다.
void CPlayerWindowSet::Initialize_SystemOptionWindow(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	m_pSystemOptions = std::make_unique<CSystemOptionWindowView>(device, context);
}

void CPlayerWindowSet::Open_ShipWindow()
{
	// 판단 1. 탑승물 창이 준비돼 있으면 선박 목록을 연다.
	if (m_pVehicleWindow)
	{
		m_pVehicleWindow->Open_Ships();
	}
}

void CPlayerWindowSet::Open_SystemOptionsWindow()
{
	// 판단 1. 시스템 옵션 창이 생성돼 있고 닫혀 있을 때만 연다.
	if (m_pSystemOptions && !m_pSystemOptions->Is_Open())
	{
		m_pSystemOptions->Open();
	}
}

void CPlayerWindowSet::Open_RepairWindow()
{
	// 판단 1. 수리 뷰가 준비돼 있으면 제품 수리 창을 연다.
	if (m_pRepairWindowView)
	{
		m_pRepairWindowView->Open();
	}
}

// 입력 npcPlacementId를 m_pShopWindowView->Open에 전달한다. m_pShopWindowView에 Open를 호출해 화면이나 편집 세션을 연다. 입력에는 npcPlacementId를 사용한다.
void CPlayerWindowSet::Open_ShopWindow(const string& npcPlacementId)
{
	if (m_pShopWindowView)
	{
		m_pShopWindowView->Open(npcPlacementId);
	}
}

// m_pRepairWindowView에 Close를 호출해 화면이나 편집 세션을 닫는다.
void CPlayerWindowSet::Close_RepairWindow()
{
	if (m_pRepairWindowView)
	{
		m_pRepairWindowView->Close();
	}
}

// 플레이어의 수리 창이 생성돼 열려 있는지 서비스 창 관리자에서 조회한다.
bool_t CPlayerWindowSet::Is_RepairWindowOpen() const
{
	return m_pRepairWindowView && m_pRepairWindowView->Is_Open();
}

// m_pRepairWindowView 값이 nullptr와 다른지 확인한다.
bool_t CPlayerWindowSet::Has_RepairWindow() const
{
	return m_pRepairWindowView != nullptr;
}

// 수리와 상점의 텍스트를 각 제품 창에 대응하는 글자 레이어에서 그린다.
void CPlayerWindowSet::Render_ServiceWindowText()
{
	if (m_pRepairWindowView)
	{
		CUITextLayerScope layer(UI_TEXT_LAYER::WINDOW_REPAIR);

		m_pRepairWindowView->Render_Text();
	}

	if (m_pShopWindowView)
	{
		CUITextLayerScope layer(UI_TEXT_LAYER::WINDOW_SHOP);

		m_pShopWindowView->Render_Text();
	}
}

// m_pShopWindowView에 Close를 호출해 화면이나 편집 세션을 닫는다.
void CPlayerWindowSet::Close_ShopWindow()
{
	if (m_pShopWindowView)
	{
		m_pShopWindowView->Close();
	}
}

// 플레이어의 상점 창이 생성돼 열려 있는지 서비스 창 관리자에서 조회한다.
bool_t CPlayerWindowSet::Is_ShopWindowOpen() const
{
	return m_pShopWindowView && m_pShopWindowView->Is_Open();
}

void CPlayerWindowSet::Cancel_ServiceWindowInteractions()
{
	// 판단 1. 수리창과 상점창의 대기 중인 포인터 조작을 각각 취소해 다른 UI가 입력을 넘겨받을 수 있게 한다.
	if (m_pRepairWindowView)
	{
		m_pRepairWindowView->Cancel_Interaction();
	}

	if (m_pShopWindowView)
	{
		m_pShopWindowView->Cancel_Interaction();
	}
}

void CPlayerWindowSet::Hide_ServiceWindows()
{
	// 판단 1. m_pRepairWindowView의 화면 표시를 숨긴다.
	if (m_pRepairWindowView)
	{
		m_pRepairWindowView->Hide();
	}

	if (m_pShopWindowView)
	{
		m_pShopWindowView->Hide();
	}
}

// occlusion.Add_Occluder에 UI_TEXT_LAYER::WINDOW_REPAIR, x, y를 인자로 전달한다.
void CPlayerWindowSet::Register_ServiceWindowOccluders()
{
	CUITextOcclusion& occlusion = CUITextOcclusion::Get();

	f32_t x{}, y{}, width{}, height{};

	if (m_pRepairWindowView && m_pRepairWindowView->Get_ScreenRect(x, y, width, height))
	{
		occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_REPAIR, x, y, width, height);
	}

	if (m_pShopWindowView && m_pShopWindowView->Get_ScreenRect(x, y, width, height))
	{
		occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_SHOP, x, y, width, height);
	}
}

void CPlayerWindowSet::Update_ServiceWindows()
{
	// 판단 1. m_pRepairWindowView의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pRepairWindowView)
	{
		m_pRepairWindowView->Update();
		bool_t bRepairAllSlots = false;

		if (m_pRepairWindowView->Try_Consume_RepairRequest(bRepairAllSlots))
		{
			// 수리는 Server에 요청하며 실제 복구된 내구도는 돌아오는 인벤토리 snapshot으로 표시된다.
			Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);
			m_Input.Request_Repair(bRepairAllSlots);
		}
	}

	if (nullptr != m_pShopWindowView)
	{
		m_pShopWindowView->Update();

		// 구매 가격·잔액·아이템 적용은 Server가 판정한다. UI는 NPC ID와 장바구니 값만 요청한다.
		string strShopNpcId;
		vector<LostArk::Shared::SHOP_BASKET_ENTRY> BasketEntries;

		if (m_pShopWindowView->Try_Consume_BuyRequest(strShopNpcId, BasketEntries))
		{
			m_Input.Request_Purchase(strShopNpcId, BasketEntries);
		}
	}
}

void CPlayerWindowSet::Update_Inventory(CInventoryView& inventory, CAvatarBookWindowView* avatarBook)
{
	inventory.Update(CCombatHUDViewModel::Get().Get_Inventory().Items);

	// 장비 종류에 맞는 슬롯 중 첫 빈자리를 우선하고 모두 사용 중이면 첫 슬롯을 고른다.
	// 실제 종류·class·장착 가능 여부는 Server가 검증한다.
	string strEquipItemId;
	bool_t bEquipRequested = inventory.Try_Consume_EquipRequest(strEquipItemId);

	if (!bEquipRequested && nullptr != avatarBook)
	{
		bEquipRequested = avatarBook->Try_Consume_EquipRequest(strEquipItemId);
	}

	if (bEquipRequested)
	{
		using LostArk::Shared::EQUIPMENT_SLOT;
		const ITEM_DEFINITION* pEquip = CItemCatalog::Find_ById(strEquipItemId);
		EQUIPMENT_SLOT eTarget = EQUIPMENT_SLOT::NONE;

		for (uint32_t iSlot = ETOUI(EQUIPMENT_SLOT::HELMET); nullptr != pEquip && iSlot < ETOUI(EQUIPMENT_SLOT::END);
			 ++iSlot)
		{
			const EQUIPMENT_SLOT eSlot = static_cast<EQUIPMENT_SLOT>(iSlot);
			const char* pKind = LostArk::Shared::Equipment_SlotKind(eSlot);

			// 판단 1. 이번 순회가 찾는 슬롯은 pKind다. pEquip->strEquipSlot가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (nullptr == pKind || pEquip->strEquipSlot != pKind)
			{
				continue;
			}

			bool_t bWorn = false;

			for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& Item :
				 CCombatHUDViewModel::Get().Get_Inventory().Items)
			{
				bWorn = bWorn || Item.eEquippedSlot == eSlot;
			}

			if (EQUIPMENT_SLOT::NONE == eTarget)
			{
				eTarget = eSlot;
			}

			if (!bWorn)
			{
				eTarget = eSlot;
				break;
			}
		}

		if (EQUIPMENT_SLOT::NONE != eTarget)
		{
			m_Input.Request_Equipment(eTarget, true, strEquipItemId);
		}
	}

	LostArk::Shared::EQUIPMENT_SLOT eAvatarUnequipSlot = LostArk::Shared::EQUIPMENT_SLOT::NONE;
	bool_t bUnequipRequested = inventory.Try_Consume_UnequipRequest(eAvatarUnequipSlot);

	if (!bUnequipRequested && nullptr != avatarBook)
	{
		bUnequipRequested = avatarBook->Try_Consume_UnequipRequest(eAvatarUnequipSlot);
	}

	if (bUnequipRequested)
	{
		m_Input.Request_Equipment(eAvatarUnequipSlot, false, {});
	}
}
NS_END
