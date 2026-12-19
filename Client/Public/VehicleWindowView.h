#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "UIWindowDrag.h"

NS_BEGIN(Client)

class CCharacter;
class CUILayoutRuntime;
struct HUD_PLAYER_STATE;

/* One VehicleUiCatalog.json skills[] row: the key the Server binds it to, its id, the
cooldown the Server applies (for the HUD pie) and the retail icon cut for it. */
// VehicleWindowView.cpp의 CVehicleWindowView::Load_Catalog에서 iCooldownMs·iSkillId 필드에 값을 기록한다.
// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_VehicleHud에서 strIconAsset 값을 읽는다.
struct VEHICLE_SKILL_UI
{
	string strSlot;
	uint32_t iSkillId = 0u;
	uint32_t iCooldownMs = 0u;
	string strIconAsset;
};

/* Retail vehicle window (vehicle.gfx vehicleWnd) rebuilt as CUI_Sprite slots
(Data/UI/Vehicle/Vehicle_Layout.json, written by Tools/LpkPipeline/build_vehicle_ui.py) under
LEVEL::STATIC, the same construction as CCharacterInfoWindowView.

Scope is the project's catalog vehicles: one VehicleListItem row each (icon, name,
description, move speed, the "(mounted)" ribbon), the confirmBtn (mount / dismount) and the
closeBtnDummy, X / Esc to close. The retail tabs, search, sort, bookmarks and summon-motion panel
are not placed. Rows come from Data/UI/Vehicle/VehicleUiCatalog.json (names, descriptions, icons
from the retail tables) joined to CActorCatalog::Get_Vehicles(); a row whose vehicle has no
riding pose for the local class shows the disabled button, the same rule CPlayerController's H
key applies.

The window only decides *what* to ask for: Take_RidingRequest hands the vehicle id (0 = dismount)
to CPlayerWindowSet, which submits it through CPlayerController::Request_VehicleRiding so the Server
round trip, pending sequence and result logging stay in one place. Selecting a row also becomes
the H key's preferred vehicle. */
class CVehicleWindowView final
{
public:
	/* Cancel transient gestures without closing or moving the window. */
public:
	CVehicleWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CVehicleWindowView();

	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	// m_bIconPicked를 false로 되돌린다.
	void Cancel_Interaction();

public:
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Get_ScreenRect
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bOpen;
	}
	/* Screen-pixel rect of the panel while open: CUITextOcclusion clips the labels of the windows drawn
	underneath out of it, so no text ever shows through a window on top. */
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Register_UITextOccluders
	bool_t Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const;
	/* N key: the vehicle list (never the ship list). Closes the ship list too. */
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_RuntimeWindowShortcuts
	void Toggle();
	/* Ship NPC: opens the same retail window listing only the ships (catalog "ship": true). */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Open_ShipWindow
	void Open_Ships();
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update_Chrome
	// m_bOpen를 false로 되돌린다.
	void Close();

	/* Per frame from Update_CombatHUD while its level/player gate passes. Hover / selected
	skins, button art, clicks, Esc. No-op (hides) while closed. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	void Update(f32_t fTimeDelta, const shared_ptr<CCharacter>& pLocalCharacter, const HUD_PLAYER_STATE& Player);
	/* LOA-font text pass -- after CImGuiLayer::EndFrame() like the other runtime windows. */
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_Text();
	/* Forces every owned sprite invisible without touching m_bOpen. */
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update
	void Hide();
	/* True once per mount / dismount click; outVehicleId is the catalog vehicle to ride, 0 to
	dismount. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	bool_t Take_RidingRequest(uint32_t& outVehicleId);
	/* One-shot: true once after a click on a row's icon -- the vehicle is picked up for the
	click-to-carry quick-slot binding (CQuickSlotDragView); the row is selected as well. */
	// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_QuickSlotDrag
	bool_t Take_IconPick(uint32_t& outVehicleId, string& outIconPath);
	/* Catalog icon asset for a vehicle (nullptr when the catalog has no row) -- the 5..0 quick
	slots show it. */
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Take_IconPick (반환값을 pIcon에 저장)
	const string* Find_IconAsset(uint32_t iVehicleId) const;
	/* The vehicle's Server-contract skills (VehicleProfiles.json SPACE/Q/W/E) with their icons
	and cooldowns, for the mounted HUD (nullptr when the catalog has no row). */
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_VehicleHud
	const vector<VEHICLE_SKILL_UI>* Find_Skills(uint32_t iVehicleId) const;

private:
	// VehicleWindowView.cpp의 CVehicleWindowView::Load_Catalog에서 iVehicleId·strIconAsset 필드에 값을 기록한다.
	// VehicleWindowView.cpp의 CVehicleWindowView::Find_Skills에서 Skills 값을 읽는다.
	struct VEHICLE_ROW
	{
		uint32_t iVehicleId = 0u;
		string strIconAsset;
		wstring strName;
		wstring strDescription;
		/* strDescription cut to the row's text column with a trailing ellipsis, for the
		viewport size it was measured at (m_vFitViewport). */
		wstring strDescriptionFit;
		/* Mounted HUD actions (catalog `skills[]`: SPACE dash, Q/W/E). */
		vector<VEHICLE_SKILL_UI> Skills;
	};

private:
	// 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::CVehicleWindowView
	void Load_Catalog();
	/* m_Rows = the rows the list currently shows: one catalog kind (vehicles or ships) starting at
	m_iScroll, at most one layout page. m_AllRows keeps every catalog row. */
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update
	void Rebuild_VisibleRows();
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Toggle
	void Set_ShipMode(bool_t bShip);
	// 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update
	void Update_Rows(const shared_ptr<CCharacter>& pLocalCharacter, const HUD_PLAYER_STATE& Player);
	// 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update
	void Update_Buttons(const HUD_PLAYER_STATE& Player);
	// 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update
	void Update_Chrome();
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Ref_X
	bool_t Get_WindowOrigin(f32_t& fX, f32_t& fY) const;
	/* Retail px relative to the window origin -> reference-resolution px. */
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update
	f32_t Ref_X(f32_t fRetailX) const;
	// 대표 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Update
	f32_t Ref_Y(f32_t fRetailY) const;
	/* strText, or its longest prefix plus "..." that draws within fMaxRetailWidth at fRetailPx. */
	// 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Refit_Descriptions (strText에 Row.strDescription 전달)
	wstring Fit_Label(const wstring_t& strFont, const wstring& strText, f32_t fRetailPx, f32_t fMaxRetailWidth) const;
	// 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Render_Text
	void Refit_Descriptions();
	/* Draws one label and returns its on-screen width in retail px (for the mounted suffix). */
	// 호출 위치 · VehicleWindowView.cpp의 CVehicleWindowView::Render_Text (strText에 Row.strName 전달)
	f32_t Draw_Label(
		const wstring_t& strFont,
		const wstring& strText,
		f32_t fRetailX,
		f32_t fRetailY,
		f32_t fRetailPx,
		fvector_t vColor,
		const float2_t& vOrigin);

private:
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	unique_ptr<CUILayoutRuntime> m_pView;
	vector<string> m_SlotIds;
	vector<VEHICLE_ROW> m_Rows;
	vector<VEHICLE_ROW> m_AllRows;
	int32_t m_iScroll = 0;
	bool_t m_bShipMode = false;
	wstring m_strShipTitle;
	wstring m_strShipHint;
	int32_t m_iLayoutRowCount = 0;
	/* Retail px -> reference px, read back from the VH_WinBg slot (the layout document owns
	how large the window is drawn). */
	f32_t m_fRetailScale = 2.f / 3.f;
	float2_t m_vFitViewport = {0.f, 0.f};
	/* Title-band drag (the retail window moves by its header). */
	CUIWindowDrag m_Drag;

	wstring m_strTitle;
	wstring m_strMount;
	wstring m_strDismount;
	wstring m_strClose;
	wstring m_strMountedSuffix;
	wstring m_strHint;

	bool_t m_bOpen = false;
	int32_t m_iSelectedRow = 0;
	int32_t m_iHoveredRow = -1;
	/* Button state this frame, for the label pass: false = the selected vehicle has no riding
	pose for the local class (or no row at all). */
	bool_t m_bMountEnabled = false;
	bool_t m_bSelectedIsMounted = false;
	/* Player.iVehicleId as of the last Update, for the label pass. */
	uint32_t m_iMountedVehicleId = 0u;
	bool_t m_bRidingRequested = false;
	uint32_t m_iRequestedVehicleId = 0u;
	bool_t m_bIconPicked = false;
	uint32_t m_iPickedVehicleId = 0u;

};

NS_END
