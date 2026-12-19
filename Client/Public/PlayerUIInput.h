#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(LostArk::Shared)
enum class EQUIPMENT_SLOT : uint8_t;
struct SHOP_BASKET_ENTRY;
NS_END

NS_BEGIN(Client)
class CChatWindowView;
class CQuickSlotDragView;
class CInventoryView;
class CVehicleWindowView;
class CPlayerController;
class CCombatHUDPresenter;

// 플레이어 한 명의 키 edge·채팅·퀵슬롯 운반과 아이템 요청 순번을 소유한다. HUD 레이아웃은 슬롯을 표시할 때만 차용한다.
class CPlayerUIInput final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CPlayerUIInput& operator=(const CPlayerUIInput&) = delete;
	explicit CPlayerUIInput(CCombatHUDPresenter& combatHUD);
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CPlayerUIInput(const CPlayerUIInput&) = delete;
	~CPlayerUIInput();

	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Shutdown
	void Shutdown_Input();
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Shutdown
	// 다음 아이템 사용 요청에 부여할 시퀀스를 첫 유효값인 1로 되돌린다.
	void Reset_ItemRequestSequence()
	{
		m_iNextUseItemSequence = 1u;
	}
	// 대표 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_Inventory
	void Request_Equipment(LostArk::Shared::EQUIPMENT_SLOT slot, bool equip, const string& itemId);
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_ServiceWindows
	void Request_Repair(bool allSlots);
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_ServiceWindows
	void Request_Purchase(const string& npcId, const vector<LostArk::Shared::SHOP_BASKET_ENTRY>& basket);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_Chat(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_QuickSlotDrag(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

	// HUD가 이번 프레임의 슬롯을 정한 뒤 제품 키와 채팅을 한 차례 소비한다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Update_Input();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Sync_SuppressedInput(bool_t focused, bool_t escapeDown);
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	void Consume_ItemQuickSlotDrop(CInventoryView* inventory);
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	void Update_QuickSlotPresentation(CInventoryView* inventory, const CVehicleWindowView* vehicles);
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	void Update_QuickSlotDrag(CInventoryView* inventory, CVehicleWindowView* vehicles);
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Is_EscapeOwnedElsewhere
	bool_t Is_CarryingQuickSlot() const;
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	void Cancel_QuickSlotDrag();
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Prepare_CombatHUDSlots
	void Hide_QuickSlotDrag();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_CooldownText(bool_t skillWindowOpen);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_HUDProjection
	void Update_Chat();
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Is_AnyRuntimeWindowOpen
	bool_t Is_ChatOpen() const;
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_ChatText();
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	void Cancel_ChatInteraction();
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Close_RuntimeWindowsForLoading
	void Close_AndHideChat();
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap (반환값을 pController에 저장)
	static CPlayerController* Find_ActivePlayerController();

private:
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_ItemQuickSlotInput
	void Request_UseItem(CPlayerController* controller, const string& itemId);
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_Input
	void Update_ItemQuickSlotInput();
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_Input
	void Update_VehicleQuickSlotInput();
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_Input
	void Update_ChatWindowInput();
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_QuickSlotPresentation
	void Update_ItemQuickSlots(CInventoryView* inventory);
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_QuickSlotPresentation
	void Update_SpecialQuickSlots(const CVehicleWindowView* vehicles);
	inline static constexpr const char* ITEM_SLOT_IDS[4] = {"Item_1", "Item_2", "Item_3", "Item_4"};

	CCombatHUDPresenter& m_CombatHUD;
	uint32_t m_iNextUseItemSequence = 1u;
	// 모든 runtime 창 뒤에 생성해 위에 표시하는 운반 아이콘이다.
	// 아이템은 1..4, 탈것은 5..0에 연결하며 등록은 Client 표시 상태다.
	unique_ptr<CQuickSlotDragView> m_pQuickSlotDragView = {nullptr};
	uint32_t m_iSpecialQuickSlotVehicle[6] = {};
	bool_t m_bSpecialKeyDown[6] = {};
	// 각 Item_1..4의 item ID 연결은 Client 로컬 상태다. Server에는 인벤토리 item ID로 사용을 요청한다.
	// 이 연결 자체를 별도 quick slot 프로토콜이나 영구 저장 데이터로 보내지 않는다.
	string m_strItemQuickSlot[4];
	bool_t m_bItemKeyDown[4] = {};
	// Release에서도 Enter로 여는 채팅 입력 창이다.
	unique_ptr<CChatWindowView> m_pChatWindowView = {nullptr};
	bool_t m_bEnterDown = false;
	bool_t m_bEscapeDown = false;

};
NS_END
