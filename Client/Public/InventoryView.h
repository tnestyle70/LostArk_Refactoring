#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CUILayoutRuntime;

// I 키로 여는 소지품 창이다. Data/UI/Inventory/InventoryUI.json의 Inventory_Slot_N은 빈 칸 테두리를, 같은 위치의 Inventory_ItemIcon_N은 서버 S2C_INVENTORY_SNAPSHOT에서 받은 아이템을 표시한다.
// 아이콘과 수량은 같은 분류·표시 순서를 사용한다. 화면에서 칸을 바꾸면 m_DisplayOrder만 갱신한다. 수량·이름은 Render_Text가 엔진 글꼴로 그린다.
class CInventoryView final
{
public:
	CInventoryView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CInventoryView();

public:
	// 화면 점유를 잃으면 진행 중인 드래그와 아직 소비하지 않은 요청을 지운다. 창 위치와 열린 상태는 유지한다.
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	void Cancel_Interaction();

public:
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Get_ScreenRect
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bOpen;
	}
	// 열린 창의 화면 픽셀 영역을 돌려준다. CUITextOcclusion은 이 영역에 가려지는 뒤쪽 창의 글자를 제외한다.
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Register_UITextOccluders
	bool_t Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const;
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_RuntimeWindowShortcuts
	// m_bOpen를 반전해 다음 호출에서 반대 상태를 사용하게 한다.
	void Toggle();
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update_CloseButton
	// m_bOpen를 false로 되돌린다.
	void Close();

	// 닫는 프레임에 STATIC 슬롯을 숨긴 뒤, 다시 열 때까지 영역 검사와 아이템 목록 갱신을 건너뛴다.
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_Inventory
	void Update(const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items);
	// 창이 열려 있고 플레이어가 유효할 때 제목·재화·수량·툴팁을 그린다. Draw_Text는 즉시 제출하므로 ImGui의 EndFrame 뒤에서 호출한다.
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Render_AnalysisAndInventoryText
	void Render_Text();

	// Inventory_Slot_N 바깥에 놓은 아이템 ID와 화면 픽셀 좌표를 한 번 넘긴다. 이를 받은 입력 담당자가 Item_1~4 중 놓인 칸을 검사한다.
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Consume_ItemQuickSlotDrop
	bool_t Try_Consume_ItemDrop(string& outItemId, float& outMouseX, float& outMouseY);
	// 같은 칸에서 누르고 놓으면 아이템 ID와 아이콘 경로를 한 번 넘긴다. CQuickSlotDragView가 운반 상태를 표시하고 CPlayerUIInput이 목적지를 정한다.
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_QuickSlotDrag
	bool_t Try_Consume_ItemPick(string& outItemId, string& outIconPath);
	// 우클릭한 장비의 ID를 한 번 넘긴다. CPlayerWindowSet이 장착 칸을 고르고 CPlayerUIInput이 요청을 제출한다.
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_Inventory (반환값을 bEquipRequested에 저장)
	// m_strPendingEquipItemId의 값을 출력 참조 outItemId로 옮긴다.
	bool_t Try_Consume_EquipRequest(string& outItemId);
	// 장착 중인 아바타를 우클릭해 해제 요청이 만들어졌으면 해당 장착 칸을 한 번 돌려준다.
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_Inventory (반환값을 bUnequipRequested에 저장)
	bool_t Try_Consume_UnequipRequest(LostArk::Shared::EQUIPMENT_SLOT& outSlot);

	// 레벨 전환이나 컷신으로 Update 호출을 쉬어도 LEVEL::STATIC 슬롯은 계속 그려진다. 최초 Hide에서 실제 슬롯을 숨기고 다음 유효한 Update가 창 위치·분류·열림 상태에 맞춰 복원한다.
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update
	void Hide();

private:
	// 호출 위치 · InventoryView.cpp의 CInventoryView::Update
	void Update_CategoryTabs();
	// 호출 위치 · InventoryView.cpp의 CInventoryView::Update
	void Update_Items(const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items);
	// 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Items
	void Sync_DisplayOrder(size_t itemCount);
	// 현재 서버 items에서 선택한 분류에 속하는 인덱스를 구한다. Update_Items와 Render_Text가 같은 선택 결과를 읽어 아이콘과 이름을 맞춘다.
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Render_Text (반환값을 filteredIndices에 저장)
	vector<size_t> Build_FilteredIndices(const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items) const;
	// 제목 표시줄에서 누르기 시작한 경우에만 창 전체를 이전 마우스 위치와의 차이만큼 옮긴다.
	// 호출 위치 · InventoryView.cpp의 CInventoryView::Update
	void Update_Drag();
	// 닫기 버튼에 커서가 닿으면 강조하고, 눌림을 소비한 프레임에 창을 닫는다.
	// 호출 위치 · InventoryView.cpp의 CInventoryView::Update
	void Update_CloseButton();
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Drag
	bool_t Get_CloseHitRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const;
	// 패널과 탭, 각 아이템의 배경·아이콘에 같은 변위를 적용한다.
	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Drag
	void Move_Panel(f32_t fDeltaX, f32_t fDeltaY);
	// 제목 표시줄을 끌어도 창을 다시 조작할 수 있도록 기준 해상도 안으로 위치를 보정한다.
	// 호출 위치 · InventoryView.cpp의 CInventoryView::Update_Drag
	void Clamp_ToScreen();

private:
	unique_ptr<CUILayoutRuntime> m_pBackgroundView;

	bool_t m_bOpen = false;
	// 사용자 열림 의사와 구분한다. 레벨 전환으로 잠시 숨긴 뒤 같은 창을 다시 표시할 수 있다.
	bool_t m_bSlotsHidden = false;
	// 처음 열면 전체 아이템을 표시한다. 이후에는 선택한 탭 ID가 필터와 강조 표시의 기준이 된다.
	string m_strSelectedCategoryId = "Inventory_Category_All";

	// 화면 순서에서 현재 스냅샷의 아이템 인덱스를 찾는 표다. 드래그는 이 순서만 교환하고, 항목 수가 달라지면 새 목록 순서로 재구성한다.
	vector<size_t> m_DisplayOrder;
	int32_t m_iDragFromSlot = -1;

	// 제목을 끄는 동안만 이전 프레임의 포인터 위치를 유지해 이번 변위를 계산한다.
	bool_t m_bDraggingPanel = false;
	float m_fLastDragMouseX = 0.f;
	float m_fLastDragMouseY = 0.f;

	// 칸 바깥에서 놓은 프레임에 아이템·화면 위치를 기록하고 Try_Consume_ItemDrop에서 한 번 소비한다.
	bool_t m_bHasPendingItemDrop = false;
	string m_strPendingDropItemId;
	float m_fPendingDropMouseX = 0.f;
	float m_fPendingDropMouseY = 0.f;
	// 같은 칸에서 놓은 프레임에 아이템·아이콘을 기록하고 Try_Consume_ItemPick에서 한 번 소비한다.
	bool_t m_bHasPendingItemPick = false;
	string m_strPendingPickItemId;
	string m_strPendingPickIconPath;
	// 장착·해제 요청을 분리한다. 우클릭 시 결정한 ID나 장착 칸은 각 소비자가 가져가면 비운다.
	string m_strPendingEquipItemId;
	LostArk::Shared::EQUIPMENT_SLOT m_ePendingUnequipSlot = LostArk::Shared::EQUIPMENT_SLOT::NONE;

};

NS_END
