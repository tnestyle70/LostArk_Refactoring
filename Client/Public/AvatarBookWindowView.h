#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "CharacterSpec.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CCharacter;
class CCharacterInfoWindowView;
class CCharacterPortraitRenderer;
class CUILayoutRuntime;
struct HUD_PLAYER_STATE;
struct ITEM_DEFINITION;

/* Retail avatar book (avatarbook.gfx AvatarBookWindowContent 1532x800) rebuilt as
CUI_Sprite slots (Data/UI/AvatarBook/AvatarBook_Layout.json) under LEVEL::STATIC, opened from the
character info window's avatar-page button. Same construction as CCharacterInfoWindowView: every
rect is the retail placement scaled by 2/3 around the AB_WinBg origin, the text pass works in
retail px and converts once, and the live mannequin is a CCharacterPortraitRenderer target shown
through the AB_Preview slot.

Try-on model (the retail flow): the grid lists the avatar items the catalog has for the current
class (grade "avatar"); clicking one puts it on the mannequin, the preview slots' eye toggles take
it off again, all as a preview mask on the portrait only. Revert resets the preview to what the
character really wears, auto-equip wears everything, save commits the preview to the world
character; a double click on a grid avatar equips it and a double click on a worn mannequin slot
unequips it -- CCharacter::Set_AvatarPartVisible is the only path that changes the real character.
Collections/favorites/shop/craft/tint/auction have no Server data yet and are press feedback. */
class CAvatarBookWindowView final
{
public:
	/* Cancel transient gestures without closing or moving the window. */
public:
	CAvatarBookWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CAvatarBookWindowView();

	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	// m_bDraggingPortrait를 false로 되돌린다.
	void Cancel_Interaction();

public:
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Get_ScreenRect
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bOpen;
	}
	/* Screen-pixel rect of the panel while open: CUITextOcclusion clips the labels of the windows drawn
	underneath out of it, so no text ever shows through a window on top. */
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Register_UITextOccluders
	bool_t Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const;
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	void Open();
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update_Chrome
	// m_bOpen를 false로 되돌린다.
	void Close();

	/* Per frame while the combat HUD's own level/player gate passes (after the character info
	window's Update, which owns the slot-index/item-id data this window shares). */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	void Update(
		f32_t fTimeDelta,
		const shared_ptr<CCharacter>& pLocalCharacter,
		const HUD_PLAYER_STATE& Player,
		const CCharacterInfoWindowView& InfoView);
	/* Inside the frame after Render_Begin and before CGameInstance::Render (see the portrait
	renderer). */
	// 호출 위치 · PlayerWindowLifecycle.cpp의 CPlayerWindowSet::Render_PlayerPortraits
	HRESULT Render_Portrait();
	/* LOA-font text pass, after CImGuiLayer::EndFrame(). */
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Render_CharacterAndAvatarText
	void Render_Text();
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Hide();
	/* A double click in the book asks the Server to wear / take off a bought avatar; CPlayerUIInput
	sends it the same way it sends the bag's request. */
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_Inventory
	// m_strPendingEquipItemId의 값을 출력 참조 outItemId로 옮긴다.
	bool_t Try_Consume_EquipRequest(string& outItemId);
	// 호출 위치 · PlayerWindowServices.cpp의 CPlayerWindowSet::Update_Inventory
	bool_t Try_Consume_UnequipRequest(LostArk::Shared::EQUIPMENT_SLOT& outSlot);

private:
	// AvatarBookWindowView.cpp의 CAvatarBookWindowView::Rebuild_Entries에서 bServerAvatar·eKind 필드에 값을 기록한다.
	// AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update_Grid에서 eKind·pItem 값을 읽는다.
	struct AVATAR_ENTRY
	{
		const ITEM_DEFINITION* pItem = nullptr;
		EQUIPMENT_SLOT_KIND eKind = EQUIPMENT_SLOT_KIND::DEFAULT;
		int32_t iPreviewSlot = -1; /* mannequin slot index (AB_SlotBg_k), -1 = none */
		int32_t iShowCheck = -1;   /* eye toggle beside that slot (AB_ShowCheck_k), -1 = none */
		/* A bought avatar (has a visual set): worn state is the Server's, not the preview mask. */
		bool_t bServerAvatar = false;
	};

	// AvatarBookWindowView.cpp의 CAvatarBookWindowView::Render_Portrait에서 fPortraitDistance·fPortraitEyeHeight 값을 읽는다.
	struct DISPLAY_DATA
	{
		vector<wstring> TabNames;
		wstring strCategoryCombo;
		wstring strAlignCombo;
		wstring strSearchPlaceholder;
		wstring strFavoriteCount;
		wstring strAvatarPoint;
		f32_t fPortraitDistance = 3.4f;
		f32_t fPortraitEyeHeight = 1.05f;
		f32_t fPortraitLookHeight = 0.95f;
		f32_t fPortraitFovDegrees = 35.f;
		f32_t fPortraitYawDegrees = 0.f;
		int32_t iSlotHead = -1;
		int32_t iSlotOutfit = -1;
		int32_t iShowCheckHead = -1;
		int32_t iShowCheckOutfit = -1;
	};

private:
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::CAvatarBookWindowView
	void Load_DisplayData();
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Rebuild_Entries(
		const shared_ptr<CCharacter>& pLocalCharacter,
		CHARACTER_CLASS_ID eClass,
		const CCharacterInfoWindowView& InfoView);
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Reset_PreviewToReal(const shared_ptr<CCharacter>& pLocalCharacter);
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update_Grid
	bool_t Is_EntryWorn(const AVATAR_ENTRY& Entry) const;
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Update_Visibility();
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Update_PanelDrag();
	/* Keeps the whole window inside the reference resolution (a title-bar drag could otherwise
	park it off screen, where it toggles with P but is never seen). */
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update_PanelDrag
	void Clamp_ToScreen();
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Update_Chrome();
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Update_Tabs();
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Update_Grid();
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Update_PreviewSlots(const shared_ptr<CCharacter>& pLocalCharacter);
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Update_Buttons(const shared_ptr<CCharacter>& pLocalCharacter);
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update
	void Update_PortraitDrag();
	/* True when this click on strId is the second within DOUBLE_CLICK_SECONDS. */
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Update_Grid
	bool_t Register_Click(const string& strId);
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Ref_X
	bool_t Get_WindowOrigin(f32_t& fX, f32_t& fY) const;
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Draw_Label
	f32_t Ref_X(f32_t fRetailX) const;
	// 대표 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Draw_Label
	f32_t Ref_Y(f32_t fRetailY) const;
	// 호출 위치 · AvatarBookWindowView.cpp의 CAvatarBookWindowView::Render_Text (strText에 m_Display.strFavoriteCount 전달)
	void Draw_Label(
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
	DISPLAY_DATA m_Display;
	unique_ptr<CCharacterPortraitRenderer> m_pPortrait;

	bool_t m_bOpen = false;
	bool_t m_bJustOpened = false;
	/* Bag size the entries were built for; a purchase changes it and rebuilds the list. */
	size_t m_iOwnedItemCount = 0;
	bool_t m_bDraggingPanel = false;
	bool_t m_bDraggingPortrait = false;
	f32_t m_fLastDragMouseX = 0.f;
	f32_t m_fLastDragMouseY = 0.f;
	f32_t m_fPortraitYawDegrees = 0.f;
	int32_t m_iSelectedTab = 0;
	int32_t m_iSelectedCell = -1;
	int32_t m_iSelectedCamera = 0;
	/* Bit (1 << ETOUI(EQUIPMENT_SLOT_KIND)) per avatar kind the mannequin draws without. */
	uint32_t m_iPreviewHiddenAvatarKinds = 0u;
	string m_strPendingEquipItemId;
	LostArk::Shared::EQUIPMENT_SLOT m_ePendingUnequipSlot = LostArk::Shared::EQUIPMENT_SLOT::NONE;

	vector<AVATAR_ENTRY> m_Entries;
	std::chrono::steady_clock::time_point m_LastClickTime{};
	string m_strLastClickId;
	weak_ptr<CCharacter> m_pPortraitCharacter;
	CHARACTER_CLASS_ID m_eClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	wstring m_strClassName;
	wstring m_strNickName;
	bool_t m_bPortraitValid = false;

};

NS_END
