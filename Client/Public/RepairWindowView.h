#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CUILayoutRuntime;

class CRepairWindowView final
{
public:
	CRepairWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CRepairWindowView();

public:
	// 대표 호출 위치 · RepairWindowView.cpp의 CRepairWindowView::Get_ScreenRect
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bOpen;
	}
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Open_RepairWindow
	// true 값을 m_bOpen에 기록한다.
	void Open();
	// 대표 호출 위치 · RepairWindowView.cpp의 CRepairWindowView::Update_Buttons
	// m_bOpen를 false로 되돌린다.
	void Close();
	// 수리 창의 열림 플래그를 뒤집어 다음 화면 갱신에서 표시 여부가 바뀌게 한다.
	void Toggle();
	/* Cancel transient gestures without closing or moving the window. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Cancel_ServiceWindowInteractions
	// m_bHasPendingRepair를 false로 되돌린다.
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
	/* Forces every owned sprite invisible without touching m_bOpen -- these live under
	LEVEL::STATIC and keep their last state across a level change unless told otherwise. */
	// 대표 호출 위치 · RepairWindowView.cpp의 CRepairWindowView::Update
	void Hide();

	/* One-shot: true exactly once the frame a live repair button was clicked. bAllSlots tells
	the all-gear button from the worn-gear button; CPlayerUIInput sends the typed repair request. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_ServiceWindows
	bool_t Try_Consume_RepairRequest(bool_t& bAllSlots);

private:
	/* Press on the title bar moves the whole window. */
	// 호출 위치 · RepairWindowView.cpp의 CRepairWindowView::Update
	void Update_Drag();
	/* Shifts every slot this view owns. */
	// 대표 호출 위치 · RepairWindowView.cpp의 CRepairWindowView::Update_Drag
	void Move_Panel(f32_t fDeltaX, f32_t fDeltaY);
	/* Keeps the window inside the reference resolution after a drag. */
	// 호출 위치 · RepairWindowView.cpp의 CRepairWindowView::Update_Drag
	void Clamp_ToScreen();
	/* Close button and the two repair buttons: hover tint and the release edge. */
	// 호출 위치 · RepairWindowView.cpp의 CRepairWindowView::Update
	void Update_Buttons();
	/* Rebuilds the worn and bag lists of damaged gear and the two bills from the snapshot. */
	// 호출 위치 · RepairWindowView.cpp의 CRepairWindowView::Update
	void Refresh_DamagedGear();

private:
	// RepairWindowView.cpp의 CRepairWindowView::Update 내부 람다에서 참조하는 자료형이다.
	struct GEAR_ENTRY
	{
		string strItemId;
		uint8_t iPercent = 100;
	};

	unique_ptr<CUILayoutRuntime> m_pBackgroundView;
	vector<GEAR_ENTRY> m_EquippedGear;
	vector<GEAR_ENTRY> m_BagGear;
	uint32_t m_iEquippedCost = 0u;
	uint32_t m_iAllCost = 0u;

	bool_t m_bOpen = false;

	bool_t m_bDraggingPanel = false;
	f32_t m_fLastDragMouseX = 0.f;
	f32_t m_fLastDragMouseY = 0.f;

	bool_t m_bHasPendingRepair = false;
	bool_t m_bPendingRepairAllSlots = false;

};

NS_END
