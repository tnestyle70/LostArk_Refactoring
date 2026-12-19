#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketType.h"

NS_BEGIN(Client)

class CCharacter;
class CCharacterPortraitRenderer;
class CEquipmentPresentationCatalog;
class CEquipmentPresentationService;
class CLevel_Loading;
class CLoading_Character;
class CUILayoutRuntime;

/* Retail-style full-screen character-select window, opened by the Lobby's
   "server select" product button and shown over the Lobby. Traced from the real client's
   characterselect.gfx: wallpaper, bottom gradient bar, the horizontal character card bar,
   the center "game start" plate, the bottom-left "server select" back button and, bottom
   right, the rename and options icon buttons.

   The first cards seat the local roster (CCharacterRoster: class + nickname, no account
   system); the remaining cards are the source's addSlotMc "new character" card. Selecting a
   seated card enables "game start", which enters Bern as that character; the rename icon
   edits the selected card's nickname in a small dialog.

   Above the card bar the seated characters stand side by side. Each is a real CCharacter on a
   LEVEL::LOBBY layer, hidden from the world pass and drawn through CCharacterPortraitRenderer
   into its CharSel_StagePortrait_N slot. World-return Loading prepares occupied cards through
   the same asynchronous class service before the window opens. Ordinary first-open preparation
   also uses this path; a closed initial Lobby does not preload class models.

   Same ownership pattern as CRaidEntryPreviewView: every slot is a real CUI_Sprite on
   LEVEL::STATIC's Layer_UI via CUILayoutRuntime, and this view only reports the user's
   intent -- CLobbyScreens consumes it and submits the matching Lobby command (the view never
   touches CLobbyCommandService or sockets itself). */
class CCharacterSelectWindowView
{
public:
	CCharacterSelectWindowView(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iOwnerLevelIndex);
	~CCharacterSelectWindowView();

public:
	// 대표 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update_LobbyButtons
	void Open();
	// 대표 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Close_ForLoading
	void Close();
	// 대표 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Is_SelectionOpen
	// 현재 m_isOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_isOpen;
	}

	/* This frame's intent, taken once by CLobbyScreens through Consume_Intent.
	   NEW_CHARACTER = an empty card (enter character creation), START_CHARACTER = "game start"
	   on a seated card (Get_StartCharacter names it), OPEN_OPTIONS = the options icon,
	   CLOSE = server select / ESC. */
	enum class INTENT
	{
		NONE,
		NEW_CHARACTER,
		START_CHARACTER,
		OPEN_OPTIONS,
		CLOSE
	};
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update_CharacterSelectWindow
	INTENT Consume_Intent();
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update_CharacterSelectWindow
	// 이 객체에 저장된 m_iCreationSlot 값을 반환한다.
	int32_t Get_CreationSlot() const
	{
		return m_iCreationSlot;
	}
	/* The seated card "game start" was pressed on. */
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update_CharacterSelectWindow
	void Get_StartCharacter(
		CHARACTER_CLASS_ID& outClass, string& outNickname, string& outAppearanceJson, string& outCharacterId) const;

	/* Drives visibility, hover texture swaps and click hit-testing for one frame while
	   open (sprites themselves draw through the normal engine UI pipeline). Claims the
	   mouse for the whole frame -- the window is modal over the Lobby. bInputBlocked keeps
	   everything drawn but ignores the pointer and ESC (the options window is on top). */
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update_CharacterSelectWindow
	void Update(f32_t fTimeDelta, bool_t bInputBlocked = false);

	/* Queues this frame's stage portraits and points their slots at them. Runs between
	   CGameInstance::Render_Begin and the world render, like every other portrait. */
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Render_SelectionPortraits
	void Render_Portraits();
	/* Called every frame the Lobby is not the current level: a pending class preparation is
	   cancelled without committing, and the characters (gone with the Lobby's layers) are
	   forgotten so the next visit prepares them again. */
	// 대표 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update
	void Release_Stage();
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update
	bool Has_StageWork() const;
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update
	bool Has_StageToRelease() const;
	/* Borrowed by the world-return Loading level. E_PENDING means keep Loading visible;
	   S_OK means every occupied card owns its class model, saved look and equipped avatar.
	   Failure leaves the roster untouched. End cancels/drains before rollback on failure. */
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Initialize
	void Begin_EntryPreparation(const CLevel_Loading* pOwner);
	// 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Update_TargetPreparation
	HRESULT Advance_EntryPreparation(string& outStatus, f32_t& outProgress);
	// 대표 호출 위치 · Level_Loading.cpp의 CLevel_Loading::~CLevel_Loading
	void End_EntryPreparation(const CLevel_Loading* pOwner, bool_t succeeded);
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update
	// nullptr 값이 m_pEntryPreparationOwner와 다른지 확인한다.
	bool_t Is_PreparingEntry() const
	{
		return nullptr != m_pEntryPreparationOwner;
	}

	/* Draw_Text submits immediately (SpriteBatch), so this must run after
	   CImGuiLayer::EndFrame() -- same reasoning as every other Render_XText split. */
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Render_SelectionText
	void RenderText();

private:
	// 대표 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Close
	void Hide_AllSlots();
	// 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Update
	void Update_Cards(bool_t bAcceptClicks);
	// 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Update
	void Update_IconButtons(bool_t bAcceptClicks);
	// 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Update
	void Update_RenameDialog();
	// 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Update_IconButtons
	void Open_RenameDialog();
	// 대표 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Close
	void Close_RenameDialog();
	// 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::RenderText
	void Render_RenameDialogText(f32_t fScaleX, f32_t fScaleY, f32_t fUiScale);
	// 대표 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Update
	void Update_Stage();
	// 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Update_Stage
	void Spawn_StageCharacter(int32_t iIndex);
	// 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Spawn_StageCharacter (반환값을 avatarReady에 저장)
	bool_t Apply_StageAvatar(int32_t iIndex, CCharacter& character);

private:
	static constexpr int32_t STAGE_COUNT = 6;

	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	unique_ptr<CUILayoutRuntime> m_pView;
	bool_t m_isOpen = false;
	/* The opening click must not also hit whatever lands under the cursor inside the
	   window on that same frame. */
	bool_t m_hasJustOpened = false;
	bool_t m_wasEscapeDown = false;
	bool_t m_wasInputBlocked = false;
	INTENT m_eIntent = INTENT::NONE;
	/* Card index the pointer is over this frame (-1 none) -- RenderText brightens that
	   card's label to match the hover art swap. */
	int32_t m_iHoveredCard = -1;
	/* Seated card picked by the last click (-1 none). */
	int32_t m_iSelectedCard = -1;
	int32_t m_iCreationSlot = -1;
	bool_t m_bRenameHovered = false;
	bool_t m_bOptionHovered = false;

	bool_t m_isRenameOpen = false;
	wstring m_strRenameDraft;
	string m_strRenameStatus;

	/* Stage characters, by card index. Preparation starts on the first open and runs one class
	at a time; a class that fails is skipped for the rest of this Lobby visit. */
	bool_t m_bStageRequested = false;
	const CLevel_Loading* m_pEntryPreparationOwner = nullptr;
	uint64_t m_iEntryPreparationStartedMs = 0u;
	bool_t m_bStageCatalogsReady = false;
	unique_ptr<CLoading_Character> m_pStageAssets;
	/* Saved equipment uses the same item/visual-set and transactional part path as world players. */
	bool_t m_bStageEquipmentCatalogLoadAttempted = false;
	unique_ptr<CEquipmentPresentationCatalog> m_pStageEquipmentCatalog;
	unique_ptr<CEquipmentPresentationService> m_pStageEquipmentPresentation;
	int32_t m_iStagePreparingIndex = -1;
	weak_ptr<CCharacter> m_StageCharacters[STAGE_COUNT];
	bool_t m_bStageFailed[STAGE_COUNT] = {};
	unique_ptr<CCharacterPortraitRenderer> m_pStagePortraits[STAGE_COUNT];
	/* The authored portrait rects, read once: Render_Portraits moves a slot's drawn rect to crop
	it, so the layout's own rect is kept here as the source of truth. */
	// CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Render_Portraits에서 bValid 필드에 값을 기록한다.
	// CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Render_Portraits에서 fH 값을 읽는다.
	struct STAGE_RECT
	{
		f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;
		bool_t bValid = false;
	};
	STAGE_RECT m_StageSlotRects[STAGE_COUNT];

};

NS_END
