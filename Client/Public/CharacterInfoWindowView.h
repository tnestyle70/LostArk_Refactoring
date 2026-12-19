#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "CharacterSpec.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CCharacter;
class CCharacterPortraitRenderer;
class CUILayoutRuntime;
struct HUD_PLAYER_STATE;

/* Retail character info window (P): the equipment tab of characterinfo.gfx rebuilt as real
CUI_Sprite slots (Data/UI/CharacterInfo/CharacterInfo_Layout.json, CHUDLayoutTool's
"Character Info" document) under LEVEL::STATIC, the same construction as CInventoryView.

Every rect in the layout is the retail 1920x1080 placement scaled by 2/3 around a window
origin, so the text pass below keeps working in retail px relative to that origin (the CI_WinBg
slot) and converts once. The live portrait is the original's CharInfoTexture render target:
the replicated local character's own parts are drawn a second time into m_pPortrait* with the
binary mesh shaders' forward ScreenCutin passes and a camera parked in front of the character,
then shown through the CI_Preview slot (CUILayoutRuntime::Set_SlotTextureSRV). Dragging the
portrait orbits that camera; nothing about the character itself changes.

What is real data: nickname (replicated CCharacter), class (HUD snapshot), max HP (HUD snapshot)
and attack power (PlayerProfiles.json via CCombatHUDViewModel). Everything the project has no
Server truth for yet (item level, combat power, the six combat stats, expedition level, guild/estate
rows, ark passive points, which equipment icons fill the slots) comes from
Data/UI/CharacterInfo/CharacterInfoDisplay.json so the numbers are editable data, not code. */
class CCharacterInfoWindowView final
{
public:
	/* Cancel transient gestures without closing or moving the window. */
public:
	CCharacterInfoWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CCharacterInfoWindowView();

	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	// m_bDraggingPortrait를 false로 되돌린다.
	void Cancel_Interaction();

public:
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Is_EscapeWindowOpen
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bOpen;
	}
	/* Screen-pixel rect of the panel while open: CUITextOcclusion clips the labels of the windows drawn
	underneath out of it, so no text ever shows through a window on top. */
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Register_UITextOccluders
	bool_t Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const;
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_RuntimeWindowShortcuts
	// m_bOpen를 반전해 다음 호출에서 반대 상태를 사용하게 한다.
	void Toggle();
	// 대표 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update_Chrome
	// m_bOpen를 false로 되돌린다.
	void Close();

	/* Per frame while the combat HUD's own level/player gate passes (Update_CombatHUD). Drives
	slot visibility, hover art, clicks, title-bar drag and the portrait orbit; remembers the
	character for Render_Portrait. No-op (hides) while closed. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	void Update(f32_t fTimeDelta, const shared_ptr<CCharacter>& pLocalCharacter, const HUD_PLAYER_STATE& Player);
	/* Draws the live portrait into the window's own render target. Must run inside the frame
	after CGameInstance::Render_Begin and before CGameInstance::Render (the UI sprites sample the
	target during that world render); restores every pipeline binding it touches. */
	// 호출 위치 · PlayerWindowLifecycle.cpp의 CPlayerWindowSet::Render_PlayerPortraits
	HRESULT Render_Portrait();
	/* LOA-font text pass -- after CImGuiLayer::EndFrame() like CInventoryView::Render_Text. */
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Render_CharacterAndAvatarText
	void Render_Text();
	/* Forces every owned sprite invisible without touching m_bOpen (see CInventoryView::Hide). */
	// 대표 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
	void Hide();
	/* True once per click on the avatar-page bottom-left button (the retail equipAvatarBookButton);
	CPlayerWindowSet opens the avatar book with it. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	bool_t Take_AvatarBookRequest();
	/* True once per click on the title row's change-title button; CPlayerWindowSet toggles the honor title
	window with it. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	bool_t Take_HonorTitleWindowRequest();
	/* True once per right-click on a worn equipment slot (retail unequips on right-click);
	CPlayerUIInput asks the Server to move it to the bag. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	bool_t Take_UnequipRequest(LostArk::Shared::EQUIPMENT_SLOT& outSlot);
	/* While another runtime window (the avatar book) is drawn over this one: this window stops
	registering itself as the router's top window and its own labels skip the covered area. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	// bCovered 값을 m_bCovered에 보관한다.
	void Set_Covered(bool_t bCovered);
	/* CharacterInfoDisplay.json data the avatar book shares: which avatar-page slot is the head /
	outfit slot (-1 = none) and the catalog item id worn in that avatar kind per class ("" = none). */
	int32_t Get_AvatarSlotIndex(EQUIPMENT_SLOT_KIND eKind) const;
	const wstring& Get_ClassDisplayName(CHARACTER_CLASS_ID eClass) const;
	const string& Get_EquippedAvatarItemId(CHARACTER_CLASS_ID eClass, EQUIPMENT_SLOT_KIND eKind) const;

private:
	// CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Render_Text에서 strDisplayName 값을 읽는다.
	struct CLASS_DISPLAY
	{
		wstring strDisplayName;
		string strSymbolPath;
		/* Same for the avatar page: "head" (AVATAR_HEAD) and "outfit" (AVATAR_ARMOR). The icon
		shows only when the character's spec actually carries that avatar part. */
		unordered_map<string, string> EquippedAvatarItemIds;
	};

	// CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Render_Text에서 지역 선언에 쓰는 형식이다.
	struct STAT_ROW
	{
		wstring strName;
		wstring strValue;
	};

	// CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Load_DisplayData에서 iAvatarSlotHead·iAvatarSlotOutfit 필드에 값을 기록한다.
	// CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Render_Portrait에서 fPortraitDistance·fPortraitEyeHeight 값을 읽는다.
	struct DISPLAY_DATA
	{
		bool_t isLoaded = false;
		wstring strItemLevel;
		wstring strCombatPower;
		wstring strCharacterLevel;
		wstring strExpeditionLevel;
		wstring strGuild;
		wstring strEstate;
		wstring strPresetName;
		wstring strHonor;
		vector<STAT_ROW> CombatStats;
		vector<wstring> ArkPassivePoints;
		f32_t fPortraitDistance = 3.2f;
		f32_t fPortraitEyeHeight = 1.05f;
		f32_t fPortraitLookHeight = 0.95f;
		f32_t fPortraitFovDegrees = 35.f;
		f32_t fPortraitYawDegrees = 0.f;
		/* Which of the eight avatar page slots (CI_AvatarFrame_k) is the head / outfit slot. */
		int32_t iAvatarSlotHead = -1;
		int32_t iAvatarSlotOutfit = -1;
		unordered_map<CHARACTER_CLASS_ID, CLASS_DISPLAY> Classes;
	};

private:
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::CCharacterInfoWindowView
	void Load_DisplayData();
	// 대표 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
	void Update_Visibility();
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
	void Update_Chrome();
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
	void Update_Tabs();
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
	void Update_EquipToggle();
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
	void Update_Buttons();
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update (eClass에 Player.eCharacterClass 전달)
	void Update_EquipmentIcons(CHARACTER_CLASS_ID eClass);
	/* Avatar page: icon per equipped avatar part and the retail eye toggle that hides/shows
	that part in the portrait only (m_iPreviewHiddenAvatarKinds). */
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update (eClass에 Player.eCharacterClass 전달)
	void Update_AvatarSlots(const shared_ptr<CCharacter>& pLocalCharacter, CHARACTER_CLASS_ID eClass);
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
	void Update_PortraitDrag();
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
	void Update_PanelDrag();
	/* Keeps the whole window inside the reference resolution (a title-bar drag could otherwise
	park it off screen, where it toggles with P but is never seen). */
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update_PanelDrag
	void Clamp_ToScreen();
	// 대표 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Ref_X
	bool_t Get_WindowOrigin(f32_t& fX, f32_t& fY) const;
	/* Retail px relative to the window origin -> reference-resolution px. */
	// 대표 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Draw_Label
	f32_t Ref_X(f32_t fRetailX) const;
	// 대표 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Draw_Label
	f32_t Ref_Y(f32_t fRetailY) const;
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Render_Text (strText에 m_Display.strItemLevel 전달)
	void Draw_Label(
		const wstring_t& strFont,
		const wstring& strText,
		f32_t fRetailX,
		f32_t fRetailY,
		f32_t fRetailPx,
		fvector_t vColor,
		const float2_t& vOrigin);
	// 대표 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update_Buttons (strId에 Button.pSlotId 전달)
	static void Set_HoverArt(
		CUILayoutRuntime& View, const string& strId, bool_t bHovered, const char* pNormalPath, const char* pOverPath);

private:
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	unique_ptr<CUILayoutRuntime> m_pView;
	vector<string> m_SlotIds;
	DISPLAY_DATA m_Display;

	bool_t m_bOpen = false;
	bool_t m_bCovered = false;
	bool_t m_bAvatarBookRequested = false;
	bool_t m_bHonorTitleWindowRequested = false;
	LostArk::Shared::EQUIPMENT_SLOT m_eUnequipRequest = LostArk::Shared::EQUIPMENT_SLOT::NONE;
	int32_t m_iSelectedTab = 0;
	bool_t m_bAvatarMode = false;
	bool_t m_bDraggingPanel = false;
	bool_t m_bDraggingPortrait = false;
	f32_t m_fLastDragMouseX = 0.f;
	f32_t m_fLastDragMouseY = 0.f;
	f32_t m_fPortraitYawDegrees = 0.f;
	/* Eye toggles on the avatar page: bit (1 << ETOUI(EQUIPMENT_SLOT_KIND)) per avatar kind the
	portrait draws without. Preview only (CCharacter::Render_PreviewParts); the real character
	keeps its avatar until an actual unequip. Cleared when the window closes. */
	uint32_t m_iPreviewHiddenAvatarKinds = 0u;

	weak_ptr<CCharacter> m_pPortraitCharacter;
	CHARACTER_CLASS_ID m_ePortraitClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	wstring m_strNickName;
	/* CHonorTitleCatalog name of Player.iHonorTitleId; empty without a title. */
	wstring m_strHonorTitleName;
	uint32_t m_iMaximumHp = 0;
	uint32_t m_iAttackPower = 0;
	bool_t m_bHasAttackPower = false;

	unique_ptr<CCharacterPortraitRenderer> m_pPortrait;
	bool_t m_bPortraitValid = false;

};

NS_END
