#include "CharacterInfoWindowView.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include <DirectXColors.h>
#include "Character.h"
#include "CharacterPortraitRenderer.h"
#include "CombatHUDViewModel.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "HonorTitleCatalog.h"
#include "ItemCatalog.h"
#include "UISoundPlayer.h"
#include "ProjectDataRoot.h"
#include "UIInputRouter.h"
#include "UILabelFont.h"
#include "UITextOcclusion.h"
#include "UILayoutRuntime.h"

/* Retail characterinfo.gfx is authored at 1920x1080; the layout document scales it by 2/3
onto the 1280x720 reference, so every retail px offset below goes through the same factor. */
static constexpr f32_t RETAIL_SCALE = 2.f / 3.f;
static constexpr f32_t WINDOW_WIDTH = 1060.f;
static constexpr f32_t TITLE_BAR_HEIGHT = 36.f;
static constexpr f32_t PORTRAIT_DRAG_DEGREES_PER_PX = 0.6f;
/* Bottom-left ARKButton (weapon effect / avatar book), enlarged from retail (13,648) 133x30 to
fill the strip between the ark passive pills and the window bottom (user request: the avatar
book entry was too easy to miss). Icon and label scale with BOTTOM_LEFT_BUTTON_SCALE. */
static constexpr f32_t BOTTOM_LEFT_BUTTON_SCALE = 1.4f;
static constexpr f32_t BOTTOM_LEFT_BUTTON_X = 13.f;
static constexpr f32_t BOTTOM_LEFT_BUTTON_Y = 637.f;
static constexpr f32_t BOTTOM_LEFT_BUTTON_W = 210.f;
static constexpr f32_t BOTTOM_LEFT_BUTTON_H = 42.f;
/* The LOA sprite fonts are baked at ~32-40 px; downscaled to the retail 13-16 px labels they
read small and soft, so every label is drawn a little larger and on whole screen pixels. */
static constexpr f32_t TEXT_BOOST = 1.15f;

static const wstring_t FONT_YOON = TEXT("Font_YoonGasiIIM");
static const wstring_t FONT_YG760 = TEXT("Font_YG760");

/* Retail strings (UTF-16 escapes keep this file ASCII). */
static const wstring TEXT_TITLE = L"\xCE90\xB9AD\xD130 \xC815\xBCF4"; // character info
static const wstring TEXT_TAB[5] = {
	L"\xC7A5\xBE44",                    // equipment
	L"\xAC01\xC778",                    // engravings
	L"\xBCF4\xC11D",                    // gems
	L"\xCE74\xB4DC",                    // cards
	L"\xC544\xD06C \xADF8\xB9AC\xB4DC", // ark grid
};
static const wstring TEXT_ITEM_LEVEL = L"\xC7A5\xCC29 \xC544\xC774\xD15C \xB808\xBCA8"; // item level
static const wstring TEXT_COMBAT_POWER = L"\xC804\xD22C\xB825";                         // combat power
static const wstring TEXT_BASIC_STATS = L"\xAE30\xBCF8 \xD2B9\xC131";                   // basic stats
static const wstring TEXT_COMBAT_STATS = L"\xC804\xD22C \xD2B9\xC131";                  // combat stats
static const wstring TEXT_ATTACK = L"\xACF5\xACA9\xB825";                               // attack
static const wstring TEXT_MAX_HP = L"\xCD5C\xB300 \xC0DD\xBA85\xB825";                  // max hp
static const wstring TEXT_SPECIAL_GEAR = L"\xD2B9\xC218\xC7A5\xBE44";                   // special gear
static const wstring TEXT_WEAPON_EFFECT = L"\xBB34\xAE30 \xC774\xD399\xD2B8";           // weapon effect
static const wstring TEXT_AVATAR_BOOK = L"\xC544\xBC14\xD0C0 \xB3C4\xAC10";             // avatar book
static const wstring TEXT_DETAIL = L"\xC0C1\xC138\xC815\xBCF4";                         // details
static const wstring TEXT_EQUIP = L"\xC7A5\xBE44";                                      // equipment
static const wstring TEXT_AVATAR = L"\xC544\xBC14\xD0C0";                               // avatar
static const wstring TEXT_HONOR = L"\xBA85\xC608";                                      // honor

static const fvector_t COLOR_WHITE = Colors::White;
static const fvector_t COLOR_MUTED = XMVectorSet(145.f / 255.f, 156.f / 255.f, 166.f / 255.f, 1.f); // #919ca6
static const fvector_t COLOR_GOLD = XMVectorSet(1.f, 210.f / 255.f, 0.f, 1.f);                      // #ffd200
static const fvector_t COLOR_CREAM = XMVectorSet(1.f, 247.f / 255.f, 226.f / 255.f, 1.f);           // #fff7e2
static const fvector_t COLOR_DIM = XMVectorSet(120.f / 255.f, 120.f / 255.f, 120.f / 255.f, 1.f);   // #787878
static const fvector_t COLOR_TITLE_BLUE = XMVectorSet(74.f / 255.f, 163.f / 255.f, 1.f, 1.f);
static const fvector_t COLOR_LEVEL_GOLD = XMVectorSet(1.f, 204.f / 255.f, 0.f, 1.f);            // #ffcc00
static const fvector_t COLOR_NAME_YELLOW = XMVectorSet(1.f, 240.f / 255.f, 176.f / 255.f, 1.f); // #fff0b0

// 대표 호출 위치 · CCharacterInfoWindowView::Update
// strUtf8가 비어 있는 경우 true를 반환한다.
static bool_t ConvertUtf8ToWide(const string& strUtf8, wstring& outWide)
{
	outWide.clear();

	if (strUtf8.empty())
	{
		return true;
	}

	const int32_t iLength = ::MultiByteToWideChar(CP_UTF8, 0, strUtf8.c_str(), -1, nullptr, 0);

	if (iLength <= 1)
	{
		return false;
	}

	outWide.assign(static_cast<size_t>(iLength - 1), L'\0');
	::MultiByteToWideChar(CP_UTF8, 0, strUtf8.c_str(), -1, outWide.data(), iLength);

	return true;
}

// 호출 위치 · CCharacterInfoWindowView::Load_DisplayData
// 열거값을 CHARACTER_CLASS_ID::LANCE_MASTER → "LanceMaster", CHARACTER_CLASS_ID::GUNSLINGER → "Gunslinger" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
static const char* Class_DisplayKey(const CHARACTER_CLASS_ID eClass)
{
	switch (eClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "LanceMaster";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "Gunslinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "DimensionMaster";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "GuardianKnight";
	default:
		return nullptr;
	}
}

// 호출 위치 · CCharacterInfoWindowView::Update_Visibility
// strId 문자열의 시작 부분이 pPrefix와 일치하는지 검사한다.
static bool_t Starts_With(const string& strId, const char* pPrefix)
{
	return 0 == strId.compare(0, strlen(pPrefix), pPrefix);
}

/* ItemCatalog "grade" -> V2gradeIconBG art (unknown/empty = legend, the project's default). */
// 호출 위치 · CCharacterInfoWindowView::Update_EquipmentIcons 내부 람다
static const char* Grade_BackgroundPath(const string& strGrade)
{
	// 판단 1. strGrade가 "relic"이면 "UI/CharacterInfo/grade_relic.png"로 대응한다.
	if (strGrade == "relic")
	{
		return "UI/CharacterInfo/grade_relic.png";
	}

	if (strGrade == "ancient")
	{
		return "UI/CharacterInfo/grade_ancient.png";
	}

	if (strGrade == "epic")
	{
		return "UI/CharacterInfo/grade_epic.png";
	}

	if (strGrade == "avatar")
	{
		return "UI/CharacterInfo/grade_avatar.png";
	}

	return "UI/CharacterInfo/grade_legend.png";
}

NS_BEGIN(Client)

// 캐릭터 정보 레이아웃의 슬롯과 표시 데이터를 불러와 초상화 회전각을 준비하고 창을 숨긴 상태로 시작한다.
// 생성 위치 · CPlayerWindowSet::Initialize_PartyAndCharacterWindows(PlayerWindowLifecycle.cpp)에서 이 형식의 소유 객체를 생성한다.
CCharacterInfoWindowView::CCharacterInfoWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pDevice{pDevice}, m_pContext{pContext},
	  m_pView{std::make_unique<CUILayoutRuntime>(
		  pDevice, pContext, ETOUI(LEVEL::STATIC), TEXT("Layer_UI"), L"UI/CharacterInfo/CharacterInfo_Layout.json")},
	  m_pPortrait{std::make_unique<CCharacterPortraitRenderer>(pDevice, pContext)}
{
	/* Draw order for this window's panel; the same number orders its labels
	(Register_UITextOccluders) and its clicks. */
	m_pView->Set_UISortLayer(UI_TEXT_LAYER::WINDOW_CHARACTER_INFO);
	m_SlotIds = m_pView->Get_SlotIds();
	Load_DisplayData();
	m_fPortraitYawDegrees = m_Display.fPortraitYawDegrees;
	/* Same reason as CInventoryView: LEVEL::STATIC sprites are visible from construction. */
	Hide();
}

CCharacterInfoWindowView::~CCharacterInfoWindowView()
{
}

void CCharacterInfoWindowView::Toggle()
{
	m_bOpen = !m_bOpen;
}

void CCharacterInfoWindowView::Close()
{
	m_bOpen = false;
}

// 직접 호출 · CPlayerWindowSet::Update_LocalPlayerWindows(PlayerHUDWindows.cpp)
// pLocalCharacter 값을 m_pPortraitCharacter에 기록한다. Player.eCharacterClass 값을 m_ePortraitClass에 대응시켜 기록한다.
void CCharacterInfoWindowView::Update(
	const f32_t fTimeDelta, const shared_ptr<CCharacter>& pLocalCharacter, const HUD_PLAYER_STATE& Player)
{
	/* Hit tests below belong to this window; the router refuses a press that lands on the
	window in front and lets only one widget take any one press. */
	CUIPointerScope PointerScope(this);
	(void)fTimeDelta;

	if (!m_bOpen)
	{
		Hide();
		m_pPortraitCharacter.reset();
		return;
	}

	m_pPortraitCharacter = pLocalCharacter;
	m_ePortraitClass = Player.eCharacterClass;

	if (const wstring* pTitle = CHonorTitleCatalog::Find_Name(Player.iHonorTitleId))
	{
		m_strHonorTitleName = *pTitle;
	}
	else
	{
		m_strHonorTitleName.clear();
	}

	m_iMaximumHp = Player.iMaximumHp;
	m_bHasAttackPower = CCombatHUDViewModel::Get().Try_Get_ProfileAttackPower(Player.eCharacterClass, m_iAttackPower);

	// 판단 1. pLocalCharacter의 참조를 얻은 경우에만 멤버 Get_NickName에 접근한다.
	if (nullptr != pLocalCharacter)
	{
		(void)ConvertUtf8ToWide(pLocalCharacter->Get_NickName(), m_strNickName);
	}
	else
	{
		m_strNickName.clear();
	}

	Update_Visibility();
	Update_PanelDrag();
	Update_Chrome();
	Update_Tabs();

	if (0 == m_iSelectedTab)
	{
		Update_EquipToggle();
		Update_Buttons();
		Update_EquipmentIcons(Player.eCharacterClass);
		Update_AvatarSlots(pLocalCharacter, Player.eCharacterClass);
		Update_PortraitDrag();
	}

	/* Anything over the window belongs to the window -- keeps a click on the panel from
	turning into a gameplay move/skill command underneath. */
	CUIInputRouter& Router = CUIInputRouter::Get();

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	if (m_pView->Get_SlotRect("CI_WinBg", fX, fY, fWidth, fHeight))
	{
		if (Router.Is_Hovered(fX, fY, fWidth, fHeight, m_pView->Get_ResolutionWidth(), m_pView->Get_ResolutionHeight()))
		{
			Router.Claim_Mouse_This_Frame();
		}

		/* This window's sprites are the topmost runtime UI unless the avatar book covers it; the
		other windows' text passes skip whatever lands under this rect. */
		const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

		if (!m_bCovered && vViewport.x > 0.f && vViewport.y > 0.f)
		{
			const f32_t fScaleX = vViewport.x / m_pView->Get_ResolutionWidth();
			const f32_t fScaleY = vViewport.y / m_pView->Get_ResolutionHeight();
			Router.Set_TopWindowRect(this, fX * fScaleX, fY * fScaleY, fWidth * fScaleX, fHeight * fScaleY);
		}
	}
}

// vViewport.x 값이 0.f 이하인 경우 또는 vViewport.y 값이 0.f 이하인 경우 S_FALSE를 반환한다. false 값을 m_bPortraitValid에 기록한다. m_pPortrait->Render에 pCharacter, iTargetWidth, iTargetHeight를 인자로 전달한다.
HRESULT CCharacterInfoWindowView::Render_Portrait()
{
	m_bPortraitValid = false;

	const shared_ptr<CCharacter> pCharacter = m_pPortraitCharacter.lock();

	if (!m_bOpen || 0 != m_iSelectedTab || nullptr == pCharacter)
	{
		m_pView->Set_SlotVisible("CI_Preview", false);
		return S_FALSE;
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
	if (!m_pView->Get_SlotRect("CI_Preview", fX, fY, fWidth, fHeight))
	{
		return S_FALSE;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	if (vViewport.x <= 0.f || vViewport.y <= 0.f)
	{
		return S_FALSE;
	}

	const uint32_t iTargetWidth =
		static_cast<uint32_t>(std::lround(fWidth * vViewport.x / m_pView->Get_ResolutionWidth()));
	const uint32_t iTargetHeight =
		static_cast<uint32_t>(std::lround(fHeight * vViewport.y / m_pView->Get_ResolutionHeight()));

	CCharacterPortraitRenderer::CAMERA Camera{};
	Camera.fDistance = m_Display.fPortraitDistance;
	Camera.fEyeHeight = m_Display.fPortraitEyeHeight;
	Camera.fLookHeight = m_Display.fPortraitLookHeight;
	Camera.fFovDegrees = m_Display.fPortraitFovDegrees;
	Camera.fYawDegrees = m_fPortraitYawDegrees;

	const HRESULT hResult = m_pPortrait->Render(
		pCharacter,
		iTargetWidth,
		iTargetHeight,
		Camera,
		m_iPreviewHiddenAvatarKinds,
		m_iPreviewHiddenAvatarKinds);

	m_bPortraitValid = S_OK == hResult;
	m_pView->Set_SlotTextureSRV("CI_Preview", m_bPortraitValid ? m_pPortrait->Get_SRV() : nullptr);
	m_pView->Set_SlotVisible("CI_Preview", m_bPortraitValid);

	return m_bPortraitValid ? S_OK : (S_FALSE == hResult ? S_FALSE : E_FAIL);
}

// m_iPreviewHiddenAvatarKinds를 0u로 되돌린다.
void CCharacterInfoWindowView::Hide()
{
	m_pView->Set_AllSlotsVisible(false);
	m_bPortraitValid = false;
	m_bDraggingPanel = false;
	m_bDraggingPortrait = false;
	m_iPreviewHiddenAvatarKinds = 0u;
}

// false 값을 m_bAvatarBookRequested에 기록한다.
bool_t CCharacterInfoWindowView::Take_AvatarBookRequest()
{
	const bool_t bRequested = m_bAvatarBookRequested;

	m_bAvatarBookRequested = false;

	return bRequested;
}

// false 값을 m_bHonorTitleWindowRequested에 기록한다.
bool_t CCharacterInfoWindowView::Take_HonorTitleWindowRequest()
{
	const bool_t bRequested = m_bHonorTitleWindowRequested;

	m_bHonorTitleWindowRequested = false;

	return bRequested;
}

// LostArk::Shared::EQUIPMENT_SLOT::NONE 값이 m_eUnequipRequest와 같은 경우 false를 반환한다. m_eUnequipRequest 값을 인자 outSlot에 기록한다.
bool_t CCharacterInfoWindowView::Take_UnequipRequest(LostArk::Shared::EQUIPMENT_SLOT& outSlot)
{
	// 판단 1. LostArk::Shared인 경우의 반환값은 false이다. 다른 상태에서 사용하는 outSlot 갱신까지 진행하지 않는다.
	if (LostArk::Shared::EQUIPMENT_SLOT::NONE == m_eUnequipRequest)
	{
		return false;
	}

	outSlot = m_eUnequipRequest;
	m_eUnequipRequest = LostArk::Shared::EQUIPMENT_SLOT::NONE;

	return true;
}

// Text를 JSON 값 Root으로 해석한다. 결과의 "combatStats", "arkPassivePoints", "portrait" 필드를 확인한다.
void CCharacterInfoWindowView::Load_DisplayData()
{
	m_Display = {};

	const filesystem::path DataPath = CProjectDataRoot::Resolve(L"UI/CharacterInfo/CharacterInfoDisplay.json");
	ifstream Stream(DataPath, ios::binary);

	if (!Stream.is_open())
	{
		OutputDebugStringA("[CharacterInfo] CharacterInfoDisplay.json missing -- labels stay empty.\n");
		return;
	}

	const string Text((istreambuf_iterator<char>(Stream)), istreambuf_iterator<char>());
	DATA_JSON_VALUE Root;
	string Error;

	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		OutputDebugStringA(("[CharacterInfo] CharacterInfoDisplay.json parse failed: " + Error + "\n").c_str());
		return;
	}

	const auto ReadText = [](const DATA_JSON_VALUE& Object, const char* pKey, wstring& outText)
	{
		const DATA_JSON_VALUE* pText = Object.Find(pKey);

		// 판단 1. pText의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
		if (nullptr != pText && pText->Is_String())
		{
			(void)ConvertUtf8ToWide(pText->Get_String(), outText);
		}
	};
	const auto ReadString = [](const DATA_JSON_VALUE& Object, const char* pKey, string& outText)
	{
		const DATA_JSON_VALUE* pText = Object.Find(pKey);

		if (nullptr != pText && pText->Is_String())
		{
			outText = pText->Get_String();
		}
	};
	const auto ReadNumber = [](const DATA_JSON_VALUE& Object, const char* pKey, f32_t& outValue)
	{
		const DATA_JSON_VALUE* pNumber = Object.Find(pKey);

		if (nullptr != pNumber && pNumber->Is_Number())
		{
			outValue = static_cast<f32_t>(pNumber->Get_Number());
		}
	};

	ReadText(Root, "itemLevel", m_Display.strItemLevel);
	ReadText(Root, "combatPower", m_Display.strCombatPower);
	ReadText(Root, "characterLevel", m_Display.strCharacterLevel);
	ReadText(Root, "expeditionLevel", m_Display.strExpeditionLevel);
	ReadText(Root, "guild", m_Display.strGuild);
	ReadText(Root, "estate", m_Display.strEstate);
	ReadText(Root, "presetName", m_Display.strPresetName);
	ReadText(Root, "honor", m_Display.strHonor);

	if (const DATA_JSON_VALUE* pStats = Root.Find("combatStats"); nullptr != pStats && pStats->Is_Array())
	{
		// 판단 2. m_Display.CombatStats에 넣을 값은 pStats->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& Value : pStats->Get_Array())
		{
			// 판단 2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!Value.Is_Object())
			{
				continue;
			}

			STAT_ROW Row{};

			ReadText(Value, "name", Row.strName);
			ReadText(Value, "value", Row.strValue);
			m_Display.CombatStats.push_back(std::move(Row));
		}
	}

	if (const DATA_JSON_VALUE* pPoints = Root.Find("arkPassivePoints"); nullptr != pPoints && pPoints->Is_Array())
	{
		for (const DATA_JSON_VALUE& Value : pPoints->Get_Array())
		{
			wstring strPoint;

			if (Value.Is_String())
			{
				(void)ConvertUtf8ToWide(Value.Get_String(), strPoint);
			}

			m_Display.ArkPassivePoints.push_back(std::move(strPoint));
		}
	}

	if (const DATA_JSON_VALUE* pPortrait = Root.Find("portrait"); nullptr != pPortrait && pPortrait->Is_Object())
	{
		ReadNumber(*pPortrait, "distance", m_Display.fPortraitDistance);
		ReadNumber(*pPortrait, "eyeHeight", m_Display.fPortraitEyeHeight);
		ReadNumber(*pPortrait, "lookHeight", m_Display.fPortraitLookHeight);
		ReadNumber(*pPortrait, "fovDegrees", m_Display.fPortraitFovDegrees);
		ReadNumber(*pPortrait, "yawDegrees", m_Display.fPortraitYawDegrees);
	}

	if (const DATA_JSON_VALUE* pSlots = Root.Find("avatarSlotIndices"); nullptr != pSlots && pSlots->Is_Object())
	{
		f32_t fHead = -1.f, fOutfit = -1.f;

		ReadNumber(*pSlots, "head", fHead);
		ReadNumber(*pSlots, "outfit", fOutfit);
		m_Display.iAvatarSlotHead = static_cast<int32_t>(fHead);
		m_Display.iAvatarSlotOutfit = static_cast<int32_t>(fOutfit);
	}

	if (const DATA_JSON_VALUE* pClasses = Root.Find("classes"); nullptr != pClasses && pClasses->Is_Object())
	{
		constexpr CHARACTER_CLASS_ID CLASSES[] = {
			CHARACTER_CLASS_ID::LANCE_MASTER,
			CHARACTER_CLASS_ID::GUNSLINGER,
			CHARACTER_CLASS_ID::SLAYER,
			CHARACTER_CLASS_ID::ARTIST,
			CHARACTER_CLASS_ID::DIMENSIONMASTER,
			CHARACTER_CLASS_ID::WARLORD,
			CHARACTER_CLASS_ID::GUARDIANKNIGHT};

		for (const CHARACTER_CLASS_ID eClass : CLASSES)
		{
			const DATA_JSON_VALUE* pClass = pClasses->Find(Class_DisplayKey(eClass));

			// 판단 3. pClass의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == pClass || !pClass->Is_Object())
			{
				continue;
			}

			CLASS_DISPLAY Display{};

			ReadText(*pClass, "displayName", Display.strDisplayName);
			ReadString(*pClass, "symbol", Display.strSymbolPath);

			if (const DATA_JSON_VALUE* pAvatarIds = pClass->Find("equippedAvatarItemIds");
				nullptr != pAvatarIds && pAvatarIds->Is_Object())
			{
				for (const char* pSlot : {"head", "outfit"})
				{
					string strItemId;

					ReadString(*pAvatarIds, pSlot, strItemId);
					Display.EquippedAvatarItemIds[pSlot] = strItemId;
				}
			}

			m_Display.Classes[eClass] = std::move(Display);
		}
	}

	m_Display.isLoaded = true;
}

// 캐릭터 정보창의 선택 탭과 장비·아바타 모드에 따라 정보 슬롯을 표시하고 공통 장식·닫기·탭은 유지한다.
void CCharacterInfoWindowView::Update_Visibility()
{
	const bool_t bEquipTab = 0 == m_iSelectedTab;

	// 판단 1. m_SlotIds에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const string& strId : m_SlotIds)
	{
		bool_t bVisible = bEquipTab;

		if (Starts_With(strId, "CI_WinBg") || Starts_With(strId, "CI_PanelBg") || Starts_With(strId, "CI_TopDeco") ||
			Starts_With(strId, "CI_Close") || Starts_With(strId, "CI_Tab_"))
		{
			bVisible = true;
		}
		else if (Starts_With(strId, "CI_Avatar"))
		{
			bVisible = bEquipTab && m_bAvatarMode;
		}
		else if (
			Starts_With(strId, "CI_Slot") || Starts_With(strId, "CI_HelmCheck") ||
			Starts_With(strId, "CI_EnhanceCheck") || Starts_With(strId, "CI_AccCheck") ||
			Starts_With(strId, "CI_AccFind") || Starts_With(strId, "CI_CombatTitleBg") ||
			Starts_With(strId, "CI_CombatHelp"))
		{
			bVisible = bEquipTab && !m_bAvatarMode;
		}
		else if (Starts_With(strId, "CI_Preview"))
		{
			/* Render_Portrait decides this one after it has (or hasn't) drawn. */
			continue;
		}

		m_pView->Set_SlotVisible(strId, bVisible);
	}
}

// 현재 해상도로 닫기 버튼의 호버·클릭을 판정해 버튼 이미지를 바꾸고 클릭하면 UI 음향과 함께 정보창을 닫는다.
void CCharacterInfoWindowView::Update_Chrome()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Set_HoverArt 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pView->Get_SlotRect("CI_Close", fX, fY, fWidth, fHeight))
	{
		return;
	}

	const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

	Set_HoverArt(
		*m_pView,
		"CI_Close",
		bHovered,
		"UI/CharacterInfo/win_close_normal.png",
		"UI/CharacterInfo/win_close_over.png");

	if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		Close();
	}
}

// 다섯 캐릭터 정보 탭의 선택 입력과 호버를 판정하고 현재 탭에 해당하는 이미지를 갱신한다.
void CCharacterInfoWindowView::Update_Tabs()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();

	for (int32_t i = 0; i < 5; ++i)
	{
		const string strId = "CI_Tab_" + std::to_string(i);
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(strId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
		if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight) && i != m_iSelectedTab)
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			m_iSelectedTab = i;
		}

		const char* pPath = (i == m_iSelectedTab)
								? "UI/CharacterInfo/tab_selected.png"
								: (bHovered ? "UI/CharacterInfo/tab_over.png" : "UI/CharacterInfo/tab_normal.png");

		m_pView->Set_SlotTexture(strId, pPath);
	}
}

// 장비와 아바타 전환 버튼의 입력을 처리해 선택 모드, 슬롯 표시, 모드별 아이콘과 배치를 함께 바꾼다.
void CCharacterInfoWindowView::Update_EquipToggle()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	// CCharacterInfoWindowView::Update_EquipToggle의 TOGGLES 표에서 한 행을 구성한다. pSlotId, pSymbolId를 같은 행에서 읽는다.
	struct TOGGLE
	{
		const char* pSlotId;
		const char* pSymbolId;
		bool_t bAvatar;
		const char* pSymbolNormal;
		const char* pSymbolSelected;
	};
	constexpr TOGGLE TOGGLES[2] = {
		{"CI_ToggleEquip",
		 "CI_ToggleEquipSym",
		 false,
		 "UI/CharacterInfo/toggle_equip_sym.png",
		 "UI/CharacterInfo/toggle_equip_sym_sel.png"},
		{"CI_ToggleAvatar",
		 "CI_ToggleAvatarSym",
		 true,
		 "UI/CharacterInfo/toggle_avatar_sym.png",
		 "UI/CharacterInfo/toggle_avatar_sym_sel.png"},
	};

	for (const TOGGLE& Toggle : TOGGLES)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(Toggle.pSlotId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
		if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight) &&
			m_bAvatarMode != Toggle.bAvatar)
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			m_bAvatarMode = Toggle.bAvatar;
			Update_Visibility();
		}

		const bool_t bSelected = m_bAvatarMode == Toggle.bAvatar;

		m_pView->Set_SlotTexture(
			Toggle.pSlotId,
			bSelected ? "UI/CharacterInfo/toggle_selected.png"
					  : (bHovered ? "UI/CharacterInfo/toggle_over.png" : "UI/CharacterInfo/toggle_normal.png"));
		m_pView->Set_SlotTexture(Toggle.pSymbolId, bSelected ? Toggle.pSymbolSelected : Toggle.pSymbolNormal);
	}

	/* The original swaps the bottom-left ARKButton with the page: weapon effect on the equipment
	page, avatar book on the avatar page (equipAvatarBookButton). */
	m_pView->Set_SlotTexture(
		"CI_BottomLeftIcon",
		m_bAvatarMode ? "UI/CharacterInfo/avatarbook_icon.png" : "UI/CharacterInfo/enhance_sym.png");

	/* The button is drawn at 2x the retail size (user request: the avatar book entry was too
	easy to miss); the icon keeps its aspect and sits vertically centred in it. */
	f32_t fIconX = 0.f, fIconY = 0.f, fIconWidth = 0.f, fIconHeight = 0.f;

	if (m_pView->Get_SlotRect("CI_BottomLeftIcon", fIconX, fIconY, fIconWidth, fIconHeight))
	{
		const f32_t fIconH = (m_bAvatarMode ? 20.f : 26.f) * BOTTOM_LEFT_BUTTON_SCALE;
		const f32_t fIconW = (m_bAvatarMode ? 22.f : 18.f) * BOTTOM_LEFT_BUTTON_SCALE;

		m_pView->Set_SlotRect(
			"CI_BottomLeftIcon",
			fIconX,
			Ref_Y(BOTTOM_LEFT_BUTTON_Y + (BOTTOM_LEFT_BUTTON_H - fIconH) * 0.5f),
			fIconW * RETAIL_SCALE,
			fIconH * RETAIL_SCALE);
	}
}

// 정보창 하단·칭호·상세·프리셋 버튼에 호버 이미지를 적용하고 클릭한 버튼에 맞는 후속 요청을 남긴다.
void CCharacterInfoWindowView::Update_Buttons()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	// CCharacterInfoWindowView::Update_Buttons의 BUTTONS 표에서 한 행을 구성한다. pSlotId, pNormal를 같은 행에서 읽는다.
	struct BUTTON
	{
		const char* pSlotId;
		const char* pNormal;
		const char* pOver;
	};
	constexpr BUTTON BUTTONS[] = {
		{"CI_BottomLeftBtn", "UI/CharacterInfo/btn_normal.png", "UI/CharacterInfo/btn_over.png"},
		{"CI_HonorTitleBtn", "UI/CharacterInfo/btn_normal.png", "UI/CharacterInfo/btn_over.png"},
		{"CI_DetailBtn", "UI/CharacterInfo/btn_normal.png", "UI/CharacterInfo/btn_over.png"},
		{"CI_PresetEditBtn", "UI/CharacterInfo/btn_normal.png", "UI/CharacterInfo/btn_over.png"},
		{"CI_PresetLoadBtn", "UI/CharacterInfo/btn_normal.png", "UI/CharacterInfo/btn_over.png"},
		{"CI_HonorBg", "UI/CharacterInfo/honor_bg.png", "UI/CharacterInfo/honor_over.png"},
		{"CI_PresetTab_0", "UI/CharacterInfo/preset_tab_1.png", "UI/CharacterInfo/preset_tab_1_over.png"},
		{"CI_ItemLevelInfo", "UI/CharacterInfo/info_btn_normal.png", "UI/CharacterInfo/info_btn_over.png"},
		{"CI_HonorInfo", "UI/CharacterInfo/info_btn_normal.png", "UI/CharacterInfo/info_btn_over.png"},
		{"CI_GearHelp", "UI/CharacterInfo/help_btn.png", "UI/CharacterInfo/help_btn_over.png"},
		{"CI_BasicHelp", "UI/CharacterInfo/help_btn.png", "UI/CharacterInfo/help_btn_over.png"},
		{"CI_CombatHelp", "UI/CharacterInfo/help_btn.png", "UI/CharacterInfo/help_btn_over.png"},
	};

	for (const BUTTON& Button : BUTTONS)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(Button.pSlotId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		Set_HoverArt(*m_pView, Button.pSlotId, bHovered, Button.pNormal, Button.pOver);

		/* The bottom-left button is the avatar book on the avatar page (equipAvatarBookButton);
		everything else is press feedback only until it has Server data behind it. */
		// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
		if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);

			if (m_bAvatarMode && 0 == strcmp(Button.pSlotId, "CI_BottomLeftBtn"))
			{
				m_bAvatarBookRequested = true;
			}

			if (0 == strcmp(Button.pSlotId, "CI_HonorTitleBtn"))
			{
				m_bHonorTitleWindowRequested = true;
			}
		}
	}
}

// 호출 위치 · CCharacterInfoWindowView::Update
// 직업 표시 자료와 서버 인벤토리의 실제 장착 슬롯으로 직업 문양·장비 아이콘·등급 배경 및 해당 슬롯의 입력을 갱신한다.
void CCharacterInfoWindowView::Update_EquipmentIcons(const CHARACTER_CLASS_ID eClass)
{
	const auto it = m_Display.Classes.find(eClass);
	const CLASS_DISPLAY* pClass = (it != m_Display.Classes.end()) ? &it->second : nullptr;

	if (nullptr != pClass && !pClass->strSymbolPath.empty())
	{
		m_pView->Set_SlotTexture("CI_ClassSym", pClass->strSymbolPath);
	}

	m_pView->Set_SlotVisible("CI_ClassSym", nullptr != pClass && !pClass->strSymbolPath.empty());

	/* What each slot wears is the Server's inventory: an entry with its equipped slot. */
	using LostArk::Shared::EQUIPMENT_SLOT;
	const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& Items = CCombatHUDViewModel::Get().Get_Inventory().Items;

	CUIInputRouter& Router = CUIInputRouter::Get();

	const bool_t bRightClick = Router.Is_RightClickEdge();
	const bool_t bShowSlots = 0 == m_iSelectedTab && !m_bAvatarMode;
	const auto Apply = [&](const string& strSlotSuffix, const EQUIPMENT_SLOT eSlot)
	{
		const ITEM_DEFINITION* pItem = nullptr;

		for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& Item : Items)
		{
			if (Item.eEquippedSlot == eSlot)
			{
				pItem = CItemCatalog::Find_ById(Item.strItemId);
				break;
			}
		}

		const bool_t bHasItem = nullptr != pItem && !pItem->strIconPath.empty();

		if (bHasItem)
		{
			m_pView->Set_SlotTexture("CI_SlotIcon_" + strSlotSuffix, pItem->strIconPath);
			m_pView->Set_SlotTexture("CI_SlotGrade_" + strSlotSuffix, Grade_BackgroundPath(pItem->strGrade));
		}

		m_pView->Set_SlotVisible("CI_SlotIcon_" + strSlotSuffix, bShowSlots && bHasItem);
		m_pView->Set_SlotVisible("CI_SlotGrade_" + strSlotSuffix, bShowSlots && bHasItem);
		m_pView->Set_SlotVisible("CI_SlotSil_" + strSlotSuffix, bShowSlots && !bHasItem);

		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 장비 해제는 아이템이 있고 현재 창이 클릭을 받을 때만 요청한다. 위에 겹친 창의 우클릭을 장비 명령으로도 쓰지 않는다.
		if (bShowSlots && bHasItem && bRightClick && !m_bCovered &&
			m_pView->Get_SlotRect("CI_SlotIcon_" + strSlotSuffix, fX, fY, fWidth, fHeight) &&
			Router.Is_Hovered(fX, fY, fWidth, fHeight, m_pView->Get_ResolutionWidth(), m_pView->Get_ResolutionHeight()))
		{
			m_eUnequipRequest = eSlot;
		}
	};

	/* Layout columns run in EQUIPMENT_SLOT order: L0..L5 helmet..weapon, R0..R6
	   necklace..bracelet. */
	for (int32_t i = 0; i < 6; ++i)
	{
		Apply("L" + std::to_string(i), static_cast<EQUIPMENT_SLOT>(ETOUI(EQUIPMENT_SLOT::HELMET) + i));
	}

	for (int32_t j = 0; j < 7; ++j)
	{
		Apply("R" + std::to_string(j), static_cast<EQUIPMENT_SLOT>(ETOUI(EQUIPMENT_SLOT::NECKLACE) + j));
	}
}

// 호출 위치 · CCharacterInfoWindowView::Update
// 캐릭터의 보유·착용·부위별 표시 상태에서 아바타 슬롯 아이콘과 표시 토글을 갱신한다.
void CCharacterInfoWindowView::Update_AvatarSlots(
	const shared_ptr<CCharacter>& pLocalCharacter, const CHARACTER_CLASS_ID eClass)
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	const bool_t bShow = 0 == m_iSelectedTab && m_bAvatarMode;
	const auto it = m_Display.Classes.find(eClass);
	const CLASS_DISPLAY* pClass = (it != m_Display.Classes.end()) ? &it->second : nullptr;

	for (int32_t k = 0; k < 8; ++k)
	{
		const string strSuffix = std::to_string(k);
		const string strIconId = "CI_AvatarIcon_" + strSuffix;
		const string strCheckId = "CI_AvatarCheck_" + strSuffix;

		/* Slot -> avatar part kind (CharacterInfoDisplay.json avatarSlotIndices). */
		EQUIPMENT_SLOT_KIND eKind = EQUIPMENT_SLOT_KIND::DEFAULT;
		const char* pItemKey = nullptr;

		if (k == m_Display.iAvatarSlotHead)
		{
			eKind = EQUIPMENT_SLOT_KIND::AVATAR_HEAD;
			pItemKey = "head";
		}
		else if (k == m_Display.iAvatarSlotOutfit)
		{
			eKind = EQUIPMENT_SLOT_KIND::AVATAR_ARMOR;
			pItemKey = "outfit";
		}

		/* Equipped = the character really wears it now (an avatar taken off in the avatar book
		leaves an empty slot here too); the eye toggle below only previews on top of that. */
		const bool_t bHasPart = nullptr != pLocalCharacter && nullptr != pItemKey &&
								pLocalCharacter->Has_AvatarPart(eKind) && pLocalCharacter->Is_AvatarPartVisible(eKind);

		const ITEM_DEFINITION* pItem = nullptr;

		if (bHasPart && nullptr != pClass)
		{
			const auto found = pClass->EquippedAvatarItemIds.find(pItemKey);

			if (found != pClass->EquippedAvatarItemIds.end() && !found->second.empty())
			{
				pItem = CItemCatalog::Find_ById(found->second);
			}
		}

		const bool_t bHasIcon = nullptr != pItem && !pItem->strIconPath.empty();

		if (bHasIcon)
		{
			m_pView->Set_SlotTexture(strIconId, pItem->strIconPath);
		}

		m_pView->Set_SlotVisible(strIconId, bShow && bHasIcon);

		/* Eye toggle: On = avatar shown, Off = hidden, disabled when this slot has no avatar. */
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(strCheckId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		if (!bHasPart)
		{
			m_pView->Set_SlotTexture(strCheckId, "UI/CharacterInfo/avatar_eye_off_dis.png");
			continue;
		}

		const bool_t bHovered = bShow && Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		/* Preview-only: the portrait draws without this part, the world character keeps it. */
		const uint32_t iKindBit = 1u << ETOUI(eKind);
		bool_t bVisible = 0u == (m_iPreviewHiddenAvatarKinds & iKindBit);

		if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			bVisible = !bVisible;
			m_iPreviewHiddenAvatarKinds ^= iKindBit;
		}

		m_pView->Set_SlotTexture(
			strCheckId,
			bVisible ? (bHovered ? "UI/CharacterInfo/avatar_eye_on_over.png" : "UI/CharacterInfo/avatar_eye_on.png")
					 : (bHovered ? "UI/CharacterInfo/avatar_eye_off_over.png" : "UI/CharacterInfo/helm_check_off.png"));
	}
}

void CCharacterInfoWindowView::Update_PortraitDrag()
{
	// 판단 1. 초상 영역의 드래그만 포착해 수평 이동을 캐릭터 초상의 yaw 회전에 누적하고 버튼을 놓으면 조작을 끝낸다.
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	f32_t fMouseX = 0.f, fMouseY = 0.f;

	if (!Router.Get_MousePosition(fRefWidth, fRefHeight, fMouseX, fMouseY))
	{
		return;
	}

	if (!m_bDraggingPortrait)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pView->Get_SlotRect("CI_Preview", fX, fY, fWidth, fHeight))
		{
			return;
		}

		/* Is_Clicked is a plain rect test with no window order, and this window updates
		before the title and avatar windows that sit on top of it. A press that lands on
		their art belongs to them, so the portrait skips it the same way its labels do. */
		f32_t fCursorX = 0.f, fCursorY = 0.f;

		if (m_bCovered && Router.Get_ClientCursorPosition(fCursorX, fCursorY) &&
			Router.Is_UnderTopWindow(fCursorX, fCursorY))
		{
			return;
		}

		if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			m_bDraggingPortrait = true;
			m_fLastDragMouseX = fMouseX;
			m_fLastDragMouseY = fMouseY;
		}

		return;
	}

	Router.Claim_Mouse_This_Frame();

	if (!Router.Is_LeftDown())
	{
		m_bDraggingPortrait = false;
		return;
	}

	m_fPortraitYawDegrees += (fMouseX - m_fLastDragMouseX) * PORTRAIT_DRAG_DEGREES_PER_PX;
	m_fLastDragMouseX = fMouseX;
	m_fLastDragMouseY = fMouseY;
}

// 0.f 값이 fDeltaX와 같은 경우 그리고 0.f 값이 fDeltaY와 같은 경우 이 단계에서 반환한다. m_pView->Set_SlotPosition에 strId를 인자로 전달한다.
void CCharacterInfoWindowView::Update_PanelDrag()
{
	Clamp_ToScreen();
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	f32_t fMouseX = 0.f, fMouseY = 0.f;

	// 판단 1. m_fLastDragMouseX 갱신에 필요한 fRefWidth의 조건을 먼저 확인한다. !Router.Get_MousePosition(fRefWidth,
	// fRefHeight, fMouseX, fMouseY)인 경우에는 이 호출을 끝낸다.
	if (!Router.Get_MousePosition(fRefWidth, fRefHeight, fMouseX, fMouseY))
	{
		return;
	}

	if (!m_bDraggingPanel)
	{
		f32_t fCloseX = 0.f, fCloseY = 0.f, fCloseWidth = 0.f, fCloseHeight = 0.f;

		if (m_pView->Get_SlotRect("CI_Close", fCloseX, fCloseY, fCloseWidth, fCloseHeight) &&
			Router.Is_Hovered(fCloseX, fCloseY, fCloseWidth, fCloseHeight, fRefWidth, fRefHeight))
		{
			return;
		}

		/* The retail title bar: the strip above the tabs, full window width. */
		const f32_t fBarX = Ref_X(0.f);
		const f32_t fBarY = Ref_Y(0.f);

		if (Router.Is_Clicked(
				fBarX,
				fBarY,
				WINDOW_WIDTH * RETAIL_SCALE,
				TITLE_BAR_HEIGHT * RETAIL_SCALE,
				fRefWidth,
				fRefHeight))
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

	for (const string& strId : m_SlotIds)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (m_pView->Get_SlotRect(strId, fX, fY, fWidth, fHeight))
		{
			m_pView->Set_SlotPosition(strId, fX + fDeltaX, fY + fDeltaY);
		}
	}
}

// 0.f 값이 fDeltaX와 같은 경우 그리고 0.f 값이 fDeltaY와 같은 경우 이 단계에서 반환한다. m_pView->Set_SlotPosition에 strId를 인자로 전달한다.
void CCharacterInfoWindowView::Clamp_ToScreen()
{
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ResolutionWidth 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pView->Get_SlotRect("CI_WinBg", fX, fY, fWidth, fHeight))
	{
		return;
	}

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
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

	if (0.f == fDeltaX && 0.f == fDeltaY)
	{
		return;
	}

	for (const string& strId : m_SlotIds)
	{
		f32_t fSlotX = 0.f, fSlotY = 0.f, fSlotWidth = 0.f, fSlotHeight = 0.f;

		if (m_pView->Get_SlotRect(strId, fSlotX, fSlotY, fSlotWidth, fSlotHeight))
		{
			m_pView->Set_SlotPosition(strId, fSlotX + fDeltaX, fSlotY + fDeltaY);
		}
	}
}

// "CI_WinBg", fX, fY를 m_pView->Get_SlotRect에 넘긴다.
bool_t CCharacterInfoWindowView::Get_WindowOrigin(f32_t& fX, f32_t& fY) const
{
	f32_t fWidth = 0.f, fHeight = 0.f;

	return m_pView->Get_SlotRect("CI_WinBg", fX, fY, fWidth, fHeight);
}

// 호출 위치 · CCharacterInfoWindowView::Update_PanelDrag
// Get_WindowOrigin에 fX, fY를 인자로 전달한다.
f32_t CCharacterInfoWindowView::Ref_X(const f32_t fRetailX) const
{
	f32_t fX = 0.f, fY = 0.f;
	(void)Get_WindowOrigin(fX, fY);

	return fX + fRetailX * RETAIL_SCALE;
}

// 호출 위치 · CCharacterInfoWindowView::Update_PanelDrag
// Get_WindowOrigin에 fX, fY를 인자로 전달한다.
f32_t CCharacterInfoWindowView::Ref_Y(const f32_t fRetailY) const
{
	f32_t fX = 0.f, fY = 0.f;
	(void)Get_WindowOrigin(fX, fY);

	return fY + fRetailY * RETAIL_SCALE;
}

// 호출 위치 · CCharacterInfoWindowView::Update_Chrome
// strId 슬롯에 마우스를 올렸을 때 pOverPath, 평소에는 pNormalPath의 이미지를 적용한다.
void CCharacterInfoWindowView::Set_HoverArt(
	CUILayoutRuntime& View, const string& strId, const bool_t bHovered, const char* pNormalPath, const char* pOverPath)
{
	View.Set_SlotTexture(strId, bHovered ? pOverPath : pNormalPath);
}

// 직접 호출 · CAvatarBookWindowView::Update(AvatarBookWindowView.cpp)
// eClass를 키로 m_Display.Classes에서 대응 항목을 찾는다.
const wstring& CCharacterInfoWindowView::Get_ClassDisplayName(const CHARACTER_CLASS_ID eClass) const
{
	static const wstring EMPTY;
	const auto it = m_Display.Classes.find(eClass);

	return (it != m_Display.Classes.end()) ? it->second.strDisplayName : EMPTY;
}

void CCharacterInfoWindowView::Set_Covered(bool_t bCovered)
{
	m_bCovered = bCovered;
}

// 머리·방어구 아바타 종류를 화면의 해당 슬롯 번호로 바꾼다. 지원하지 않는 종류는 -1이다.
int32_t CCharacterInfoWindowView::Get_AvatarSlotIndex(const EQUIPMENT_SLOT_KIND eKind) const
{
	// 판단 1. EQUIPMENT_SLOT_KIND::AVATAR_HEAD 상태에서는 호출자에게 m_Display.iAvatarSlotHead를 반환한다.
	if (EQUIPMENT_SLOT_KIND::AVATAR_HEAD == eKind)
	{
		return m_Display.iAvatarSlotHead;
	}

	if (EQUIPMENT_SLOT_KIND::AVATAR_ARMOR == eKind)
	{
		return m_Display.iAvatarSlotOutfit;
	}

	return -1;
}

// 직업과 아바타 슬롯에 대응하는 장착 아이템 ID를 찾는다. 직업 또는 아이템을 찾지 못하면 수명이 유지되는 빈 문자열을 반환한다.
const string& CCharacterInfoWindowView::Get_EquippedAvatarItemId(
	const CHARACTER_CLASS_ID eClass, const EQUIPMENT_SLOT_KIND eKind) const
{
	static const string EMPTY;
	const auto it = m_Display.Classes.find(eClass);

	// 판단 1. m_Display.Classes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 EMPTY를 반환한다.
	if (it == m_Display.Classes.end())
	{
		return EMPTY;
	}

	const char* pKey = (EQUIPMENT_SLOT_KIND::AVATAR_HEAD == eKind)    ? "head"
					   : (EQUIPMENT_SLOT_KIND::AVATAR_ARMOR == eKind) ? "outfit"
																	  : nullptr;

	if (nullptr == pKey)
	{
		return EMPTY;
	}

	const auto found = it->second.EquippedAvatarItemIds.find(pKey);

	return (found != it->second.EquippedAvatarItemIds.end()) ? found->second : EMPTY;
}

void CCharacterInfoWindowView::Cancel_Interaction()
{
	m_bDraggingPanel = m_bDraggingPortrait = false;
	m_eUnequipRequest = LostArk::Shared::EQUIPMENT_SLOT::NONE;
}

// Is_Open 검사를 통과하지 못한 경우 또는 m_pView가 null인 경우 false를 반환한다. m_pView->Get_SlotRect에 "CI_WinBg", fRefX, fRefY를 인자로 전달한다.
bool_t CCharacterInfoWindowView::Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const
{
	// 판단 1. m_pView의 멤버 Get_SlotRect에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Is_Open() || nullptr == m_pView)
	{
		return false;
	}

	f32_t fRefX = 0.f, fRefY = 0.f, fRefWidth = 0.f, fRefHeight = 0.f;

	// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
	if (!m_pView->Get_SlotRect("CI_WinBg", fRefX, fRefY, fRefWidth, fRefHeight))
	{
		return false;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewport.x / m_pView->Get_ResolutionWidth();
	const f32_t fScaleY = vViewport.y / m_pView->Get_ResolutionHeight();
	fX = fRefX * fScaleX;
	fY = fRefY * fScaleY;
	fWidth = fRefWidth * fScaleX;
	fHeight = fRefHeight * fScaleY;

	return true;
}

// m_bOpen 조건이 꺼진 경우 또는 m_pView가 null인 경우 이 단계에서 반환한다. Draw_Label에 FONT_YOON, TEXT_TITLE, 18.f를 인자로 전달한다.
void CCharacterInfoWindowView::Render_Text()
{
	if (!m_bOpen || nullptr == m_pView)
	{
		return;
	}

	if (!CCombatHUDViewModel::Get().Get_Player().isValid)
	{
		return;
	}

	const float2_t CENTER(0.5f, 0.5f);
	const float2_t LEFT(0.f, 0.5f);
	const float2_t RIGHT(1.f, 0.5f);

	/* Window chrome: s_titleButton_V2_onlyUIWindow (YoonGasiIIM 18, #fff7e2, centred). */
	Draw_Label(FONT_YOON, TEXT_TITLE, WINDOW_WIDTH * 0.5f, 18.f, 18.f, COLOR_CREAM, CENTER);

	/* EFToggleButton_Tab_V2 labels: 16px, white when selected, #919ca6 otherwise. */
	constexpr f32_t TAB_X[5] = {0.f, 172.f, 344.f, 516.f, 689.f};
	constexpr f32_t TAB_W[5] = {168.4f, 168.4f, 168.4f, 169.4f, 169.4f};

	for (int32_t i = 0; i < 5; ++i)
	{
		Draw_Label(
			FONT_YOON,
			TEXT_TAB[i],
			16.f + TAB_X[i] + TAB_W[i] * 0.5f,
			57.f,
			16.f,
			(i == m_iSelectedTab) ? COLOR_WHITE : COLOR_MUTED,
			CENTER);
	}

	if (0 != m_iSelectedTab)
	{
		return;
	}

	/* Ability page (843,106): item level box, combat power, basic stats. */
	Draw_Label(FONT_YOON, TEXT_ITEM_LEVEL, 951.f, 138.f, 16.f, COLOR_MUTED, CENTER);
	Draw_Label(FONT_YOON, m_Display.strItemLevel, 951.f, 190.f, 32.f, COLOR_WHITE, CENTER);
	Draw_Label(FONT_YOON, TEXT_COMBAT_POWER, 958.f, 235.f, 18.f, COLOR_WHITE, CENTER);
	Draw_Label(FONT_YOON, m_Display.strCombatPower, 951.f, 262.f, 17.6f, COLOR_WHITE, CENTER);
	Draw_Label(FONT_YOON, TEXT_BASIC_STATS, 951.f, 301.f, 16.f, COLOR_MUTED, CENTER);
	{
		wstring strAttack = m_bHasAttackPower ? std::to_wstring(m_iAttackPower) : L"-";
		wstring strMaxHp = (0u != m_iMaximumHp) ? std::to_wstring(m_iMaximumHp) : L"-";
		const STAT_ROW BasicRows[2] = {{TEXT_ATTACK, strAttack}, {TEXT_MAX_HP, strMaxHp}};

		for (int32_t r = 0; r < 2; ++r)
		{
			const f32_t fRowY = 324.f + 33.f * static_cast<f32_t>(r) + 14.f;

			Draw_Label(FONT_YG760, BasicRows[r].strName, 869.f, fRowY, 14.f, COLOR_GOLD, LEFT);
			Draw_Label(FONT_YG760, BasicRows[r].strValue, 1040.f, fRowY, 14.f, COLOR_WHITE, RIGHT);
		}
	}

	if (!m_bAvatarMode)
	{
		Draw_Label(FONT_YOON, TEXT_COMBAT_STATS, 951.f, 411.f, 16.f, COLOR_MUTED, CENTER);

		for (size_t r = 0; r < m_Display.CombatStats.size() && r < 6; ++r)
		{
			const f32_t fRowY = 436.f + 32.3f * static_cast<f32_t>(r) + 14.f;

			Draw_Label(FONT_YG760, m_Display.CombatStats[r].strName, 869.f, fRowY, 14.f, COLOR_GOLD, LEFT);
			Draw_Label(FONT_YG760, m_Display.CombatStats[r].strValue, 1040.f, fRowY, 14.f, COLOR_WHITE, RIGHT);
		}
	}

	/* Info page (13,77): class, name, level rows under the emblem. */
	{
		wstring strClassName;
		const auto it = m_Display.Classes.find(m_ePortraitClass);

		// 판단 1. it가 m_Display.Classes의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (it != m_Display.Classes.end())
		{
			strClassName = it->second.strDisplayName;
		}

		Draw_Label(FONT_YOON, strClassName, 190.f, 183.f, 14.f, COLOR_MUTED, CENTER);
		Draw_Label(FONT_YOON, m_strNickName, 190.f, 213.f, 18.f, COLOR_NAME_YELLOW, CENTER);
		Draw_Label(FONT_YOON, m_Display.strCharacterLevel, 186.f, 234.f, 14.f, COLOR_LEVEL_GOLD, CENTER);
		Draw_Label(FONT_YOON, m_Display.strExpeditionLevel, 55.f, 236.f, 15.f, COLOR_LEVEL_GOLD, CENTER);

		/* Title row: the worn title (Server snapshot -> catalog name), then the change-title button
		label (sys.characterinfo.button_change_honortitle) at the row's right end. */
		const wstring* pRows[3] = {&m_strHonorTitleName, &m_Display.strGuild, &m_Display.strEstate};
		const fvector_t RowColors[3] = {COLOR_TITLE_BLUE, COLOR_MUTED, COLOR_WHITE};

		for (int32_t r = 0; r < 3; ++r)
		{
			Draw_Label(
				FONT_YOON,
				*pRows[r],
				183.f,
				314.f + 35.f * static_cast<f32_t>(r) + 18.f,
				14.f,
				RowColors[r],
				CENTER);
		}

		Draw_Label(
			FONT_YG760,
			CHonorTitleCatalog::Get_Strings().strChange,
			287.f + 30.f,
			320.f + 12.f,
			12.f,
			COLOR_WHITE,
			CENTER);
		Draw_Label(FONT_YOON, TEXT_SPECIAL_GEAR, 190.f, 466.f, 14.f, COLOR_WHITE, CENTER);

		for (size_t k = 0; k < m_Display.ArkPassivePoints.size() && k < 3; ++k)
		{
			Draw_Label(
				FONT_YG760,
				m_Display.ArkPassivePoints[k],
				36.f + 112.f * static_cast<f32_t>(k) + 46.f,
				605.f,
				14.f,
				COLOR_WHITE,
				CENTER);
		}
	}

	/* Preset strip, bottom bar. Shared_PresetBtn: the two unlocked tabs carry "1"/"2"
	(YG760 16, white); the locked ones show the lock art only. */
	{
		f32_t fTabX = 0.f, fTabY = 0.f, fTabWidth = 0.f, fTabHeight = 0.f;

		for (int32_t p = 0; p < 2; ++p)
		{
			// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
			if (!m_pView->Get_SlotRect("CI_PresetTab_" + std::to_string(p), fTabX, fTabY, fTabWidth, fTabHeight))
			{
				continue;
			}

			f32_t fOriginX = 0.f, fOriginY = 0.f;
			(void)Get_WindowOrigin(fOriginX, fOriginY);
			Draw_Label(
				FONT_YG760,
				std::to_wstring(p + 1),
				(fTabX + fTabWidth * 0.5f - fOriginX) / RETAIL_SCALE,
				(fTabY + fTabHeight * 0.5f - fOriginY) / RETAIL_SCALE - 1.f,
				16.f,
				COLOR_WHITE,
				CENTER);
		}
	}
	Draw_Label(FONT_YOON, m_Display.strPresetName, 360.f, 142.f, 13.f, COLOR_WHITE, LEFT);
	Draw_Label(
		FONT_YG760,
		m_bAvatarMode ? TEXT_AVATAR_BOOK : TEXT_WEAPON_EFFECT,
		BOTTOM_LEFT_BUTTON_X + 34.f * BOTTOM_LEFT_BUTTON_SCALE +
			(BOTTOM_LEFT_BUTTON_W - 34.f * BOTTOM_LEFT_BUTTON_SCALE) * 0.5f,
		BOTTOM_LEFT_BUTTON_Y + BOTTOM_LEFT_BUTTON_H * 0.5f,
		13.f * BOTTOM_LEFT_BUTTON_SCALE,
		COLOR_WHITE,
		CENTER);
	Draw_Label(FONT_YG760, TEXT_DETAIL, 954.f, 661.f, 14.f, COLOR_WHITE, CENTER);
	Draw_Label(FONT_YG760, TEXT_EQUIP, 558.f, 620.f, 14.f, m_bAvatarMode ? COLOR_DIM : COLOR_WHITE, CENTER);
	Draw_Label(FONT_YG760, TEXT_AVATAR, 692.f, 620.f, 14.f, m_bAvatarMode ? COLOR_WHITE : COLOR_DIM, CENTER);
	Draw_Label(FONT_YG760, TEXT_HONOR + L" " + m_Display.strHonor, 614.f, 663.f, 14.f, COLOR_WHITE, CENTER);
}

// 호출 위치 · CCharacterInfoWindowView::Render_Text
// strText가 비어 있는 경우 이 단계에서 반환한다. 입력 strFont와 fScale를 UILabelFont::Resolve에 전달한다.
void CCharacterInfoWindowView::Draw_Label(
	const wstring_t& strFont,
	const wstring& strText,
	const f32_t fRetailX,
	const f32_t fRetailY,
	const f32_t fRetailPx,
	const fvector_t vColor,
	const float2_t& vOrigin)
{
	if (strText.empty())
	{
		return;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewport.x / m_pView->Get_ResolutionWidth();
	const f32_t fScaleY = vViewport.y / m_pView->Get_ResolutionHeight();
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	/* Baked size nearest the on-screen line height, drawn 1:1 when it matches (no blur). */
	f32_t fScale = 1.f;
	const wstring_t strUseFont =
		UILabelFont::Resolve(strFont, fRetailPx * RETAIL_SCALE * fUiScale * TEXT_BOOST, fScale);

	/* SpriteFont applies the origin as a fractional pixel offset (measured * 0.5 for a centred
	label), which would push a 1:1 baked glyph off the pixel grid; anchor the whole string at a
	whole-pixel top-left instead and draw with a zero origin. */
	const float2_t vMeasured = CGameInstance::Get().Measure_Text(strUseFont, strText.c_str());

	const float2_t vPosition(
		std::round(Ref_X(fRetailX) * fScaleX - vMeasured.x * fScale * vOrigin.x),
		std::round(Ref_Y(fRetailY) * fScaleY - vMeasured.y * fScale * vOrigin.y));
	const float2_t vTopLeft(0.f, 0.f);

	if (m_bCovered && CUIInputRouter::Get().Is_UnderTopWindow(
						  vPosition.x + vMeasured.x * fScale * 0.5f,
						  vPosition.y + vMeasured.y * fScale * 0.5f))
	{
		return;
	}

	CGameInstance::Get().Draw_Text(
		strUseFont,
		strText.c_str(),
		float2_t(vPosition.x + 1.f, vPosition.y + 1.f),
		XMVectorSet(0.f, 0.f, 0.f, 0.75f),
		0.f,
		vTopLeft,
		fScale);
	CGameInstance::Get().Draw_Text(strUseFont, strText.c_str(), vPosition, vColor, 0.f, vTopLeft, fScale);
}
NS_END
