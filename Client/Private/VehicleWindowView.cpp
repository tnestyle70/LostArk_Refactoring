/* WinSock2 ahead of everything else (Client_Defines pulls the socket headers). */
#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "VehicleWindowView.h"
#include <DirectXColors.h>
#include "ActorCatalog.h"
#include "Character.h"
#include "CombatHUDViewModel.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "UISoundPlayer.h"
#include "PlayerController.h"
#include "ProjectDataRoot.h"
#include "UIInputRouter.h"
#include "UILabelFont.h"
#include "UITextOcclusion.h"
#include "UILayoutRuntime.h"

/* vehicle.gfx is authored at 1920x1080; the layout document scales it onto the 1280x720
	reference (2/3 x the document's own enlargement), so every retail px offset below goes
	through m_fRetailScale, read from the VH_WinBg slot against this retail width. */
static constexpr f32_t TEXT_BOOST = 1.15f;
static constexpr int32_t MAX_LAYOUT_ROWS = 64;
/* VehicleListItem text placement (retail px inside the row): name (99,10), description
	(99,32), additionalStat right-aligned to x 427 -- see the 09-14 extraction doc 3.2. */
static constexpr f32_t ROW_X = 14.f;
static constexpr f32_t ROW_Y0 = 60.f;
static constexpr f32_t ROW_PITCH = 60.f;
static constexpr f32_t ROW_TEXT_X = 99.f;
static constexpr f32_t ROW_NAME_Y = 10.f;
static constexpr f32_t ROW_DESC_Y = 32.f;
static constexpr f32_t ROW_FONT_PX = 14.f;
static constexpr f32_t TITLE_X = 22.f;
static constexpr f32_t TITLE_Y = 12.f;
static constexpr f32_t TITLE_PX = 18.f;
/* Header band of the stretched WindowBG_V2 (drag handle), retail px. */
static constexpr f32_t WINDOW_WIDTH = 480.f;
static constexpr f32_t TITLE_BAR_HEIGHT = 49.f;
/* Rows run to the window's right padding (build_vehicle_ui.py ROW_W); text stops short of
	the row edge by this much. */
static constexpr f32_t ROW_W = WINDOW_WIDTH - ROW_X * 2.f;
static constexpr f32_t ROW_TEXT_RIGHT_PAD = 10.f;
static constexpr f32_t HINT_X = 17.f;

static constexpr f32_t BUTTON_W = 103.f;
static constexpr f32_t BUTTON_H = 36.f;
static constexpr f32_t MOUNT_BUTTON_X = 259.f;
static constexpr f32_t CLOSE_BUTTON_X = 365.f;
static constexpr f32_t BUTTON_PX = 16.f;

static const wstring_t FONT_YOON = TEXT("Font_YoonGasiIIM");
static const wstring_t FONT_YG760 = TEXT("Font_YG760");

static const fvector_t COLOR_TITLE = XMVectorSet(1.f, 247.f / 255.f, 226.f / 255.f, 1.f); // #fff7e2
static const fvector_t COLOR_NAME =
	XMVectorSet(213.f / 255.f, 172.f / 255.f, 102.f / 255.f, 1.f); // #d5ac66 (every row, user request)
static const fvector_t COLOR_DESC = XMVectorSet(145.f / 255.f, 156.f / 255.f, 166.f / 255.f, 1.f); // #919ca6
static const fvector_t COLOR_MOUNTED = XMVectorSet(35.f / 255.f, 201.f / 255.f, 1.f, 1.f);         // #23c9ff
static const fvector_t COLOR_DISABLED = XMVectorSet(120.f / 255.f, 120.f / 255.f, 120.f / 255.f, 1.f);

static const char* ART_BTN_NORMAL = "UI/Vehicle/Vehicle_Btn_Normal.png";
static const char* ART_BTN_OVER = "UI/Vehicle/Vehicle_Btn_Over.png";
static const char* ART_BTN_DOWN = "UI/Vehicle/Vehicle_Btn_Down.png";
static const char* ART_BTN_DISABLED = "UI/Vehicle/Vehicle_Btn_Disabled.png";
static const char* ART_CLOSE_NORMAL = "UI/Vehicle/Vehicle_Close_Normal.png";
static const char* ART_CLOSE_OVER = "UI/Vehicle/Vehicle_Close_Over.png";

// 호출 위치 · CVehicleWindowView::Load_Catalog 내부 람다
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

/* GameMsg strings carry Scaleform HTML (<FONT COLOR=...>, <br>); this window draws plain
	labels, so tags go and line breaks become a space. */
// 호출 위치 · CVehicleWindowView::Load_Catalog 내부 람다
// 탈것 설명의 표시용 마크업을 순회하며 제거하고 위젯에 그릴 순수 문자를 모은다.
static string Strip_Markup(const string& strText)
{
	string strOut;
	strOut.reserve(strText.size());
	size_t i = 0;

	while (i < strText.size())
	{
		const char c = strText[i];

		if ('<' == c)
		{
			const size_t iEnd = strText.find('>', i);

			// 판단 1. 태그 끝을 찾지 못하면 이후 글자까지 정상 태그로 건너뛸 수 없다. 닫는 꺾쇠가 있는 경우에만 태그 단위로 처리한다.
			if (string::npos == iEnd)
			{
				break;
			}

			if (0 == strText.compare(i, 3, "<br") || 0 == strText.compare(i, 3, "<BR"))
			{
				strOut.push_back(' ');
			}

			i = iEnd + 1;
			continue;
		}

		strOut.push_back(('\n' == c || '\r' == c) ? ' ' : c);
		++i;
	}

	return strOut;
}

// 대표 호출 위치 · CVehicleWindowView::Update_Rows
// 탈것 목록의 행 번호와 세부 항목 접미사로 해당 행의 고유 UI 슬롯 ID를 만든다.
static string Row_Slot(const int32_t iRow, const char* pSuffix)
{
	return "VH_Row" + std::to_string(iRow) + "_" + pSuffix;
}

NS_BEGIN(Client)

// 탈것 UI의 슬롯과 카탈로그를 준비한 뒤 창을 숨긴 상태에서 시작한다.
// 생성 위치 · CPlayerWindowSet::Initialize_VehicleWindow(PlayerWindowServices.cpp)에서 이 형식의 소유 객체를 생성한다.
CVehicleWindowView::CVehicleWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pDevice{pDevice}, m_pContext{pContext},
	  m_pView{std::make_unique<CUILayoutRuntime>(
		  pDevice, pContext, ETOUI(LEVEL::STATIC), TEXT("Layer_UI"), L"UI/Vehicle/Vehicle_Layout.json")}
{
	/* Draw order for this window's panel; the same number orders its labels
	(Register_UITextOccluders) and its clicks. */
	m_pView->Set_UISortLayer(UI_TEXT_LAYER::WINDOW_VEHICLE);
	m_SlotIds = m_pView->Get_SlotIds();
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	if (m_pView->Get_SlotRect("VH_WinBg", fX, fY, fWidth, fHeight) && fWidth > 0.f)
	{
		m_fRetailScale = fWidth / WINDOW_WIDTH;
	}

	// The authored layout owns row capacity; adding a catalog entry never
	// silently loses it behind a second, hardcoded six-row limit.
	for (; m_iLayoutRowCount < MAX_LAYOUT_ROWS; ++m_iLayoutRowCount)
	{
		bool_t complete = true;

		for (const char* suffix : {"Bg", "Over", "Selected", "Equip", "Icon", "Slot", "Star"})
		{
			complete &= m_pView->Get_SlotRect(Row_Slot(m_iLayoutRowCount, suffix), fX, fY, fWidth, fHeight);
		}

		// 판단 1. 한 행에는 배경·선택·아이콘처럼 함께 쓰는 슬롯이 있다. 일부만 존재하는 마지막 행을 완성된 장비 행 수에 포함하지 않는다.
		if (!complete)
		{
			break;
		}
	}

	Load_Catalog();
	/* Same reason as CInventoryView: LEVEL::STATIC sprites are visible from construction. */
	Hide();
}

CVehicleWindowView::~CVehicleWindowView() = default;

void CVehicleWindowView::Cancel_Interaction()
{
	m_Drag.Reset();
	m_bIconPicked = false;
}

// Is_Open 검사를 통과하지 못한 경우 또는 m_pView가 null인 경우 false를 반환한다. m_pView->Get_SlotRect에 "VH_WinBg", fRefX, fRefY를 인자로 전달한다.
bool_t CVehicleWindowView::Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const
{
	// 판단 1. m_pView의 멤버 Get_SlotRect에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Is_Open() || nullptr == m_pView)
	{
		return false;
	}

	f32_t fRefX = 0.f, fRefY = 0.f, fRefWidth = 0.f, fRefHeight = 0.f;

	// 판단 2. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
	if (!m_pView->Get_SlotRect("VH_WinBg", fRefX, fRefY, fRefWidth, fRefHeight))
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

void CVehicleWindowView::Toggle()
{
	// 판단 1. m_bOpen 조건이 켜진 경우 그리고 m_bShipMode 조건이 켜진 경우 이 단계에서 반환한다.
	if (m_bOpen && m_bShipMode)
	{
		m_bOpen = false;
		return;
	}

	m_bOpen = !m_bOpen;
	Set_ShipMode(false);
}

// true 값을 m_bOpen에 기록한다. Set_ShipMode에 true를 인자로 전달한다.
void CVehicleWindowView::Open_Ships()
{
	Set_ShipMode(true);
	m_bOpen = true;
}

void CVehicleWindowView::Close()
{
	m_bOpen = false;
}

// 직접 호출 · CPlayerWindowSet::Update_LocalPlayerWindows(PlayerHUDWindows.cpp)
// 탈것 창의 열림 상태에 따라 슬롯·드래그를 정리하거나 목록·버튼·스크롤을 갱신하고 창 위 포인터를 소비한다.
void CVehicleWindowView::Update(
	const f32_t fTimeDelta, const shared_ptr<CCharacter>& pLocalCharacter, const HUD_PLAYER_STATE& Player)
{
	/* Hit tests below belong to this window; the router refuses a press that lands on the
	window in front and lets only one widget take any one press. */
	CUIPointerScope PointerScope(this);
	(void)fTimeDelta;

	if (!m_bOpen)
	{
		Hide();
		m_Drag.Reset();
		return;
	}

	// 판단 1. m_SlotIds에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const string& strId : m_SlotIds)
	{
		m_pView->Set_SlotVisible(strId, true);
	}

	/* Header-band drag first: while a drag is live the rows / buttons below see no click. */
	m_Drag.Update(
		*m_pView,
		m_SlotIds,
		Ref_X(0.f),
		Ref_Y(0.f),
		WINDOW_WIDTH * m_fRetailScale,
		TITLE_BAR_HEIGHT * m_fRetailScale,
		"VH_Close");
	Update_Chrome();
	Update_Rows(pLocalCharacter, Player);
	Update_Buttons(Player);
	{
		/* Ship list: more ships than the layout has rows, so the wheel pages it while the cursor is
		over the window. */
		f32_t fWheelX = 0.f, fWheelY = 0.f, fWheelW = 0.f, fWheelH = 0.f;
		const int32_t iWheel = CGameInstance::Get().Get_DIMouseMove(DIMM::WHEEL);

		if (0 != iWheel && m_pView->Get_SlotRect("VH_WinBg", fWheelX, fWheelY, fWheelW, fWheelH) &&
			CUIInputRouter::Get().Is_Hovered(
				fWheelX,
				fWheelY,
				fWheelW,
				fWheelH,
				m_pView->Get_ResolutionWidth(),
				m_pView->Get_ResolutionHeight()))
		{
			m_iScroll += iWheel > 0 ? -1 : 1;
			Rebuild_VisibleRows();
		}
	}

	/* Anything over the window belongs to the window -- keeps a click on the panel from
	turning into a gameplay move command underneath. */
	CUIInputRouter& Router = CUIInputRouter::Get();

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	if (m_pView->Get_SlotRect("VH_WinBg", fX, fY, fWidth, fHeight) &&
		Router.Is_Hovered(fX, fY, fWidth, fHeight, m_pView->Get_ResolutionWidth(), m_pView->Get_ResolutionHeight()))
	{
		Router.Claim_Mouse_This_Frame();
	}
}

void CVehicleWindowView::Render_Text()
{
	// 판단 1. m_bOpen 조건이 꺼진 경우 또는 m_pView가 null인 경우 이 단계에서 반환한다. Draw_Label에 FONT_YOON, TITLE_Y, TITLE_PX를 인자로 전달한다.
	if (!m_bOpen || nullptr == m_pView)
	{
		return;
	}

	f32_t fOriginX = 0.f, fOriginY = 0.f;

	if (!Get_WindowOrigin(fOriginX, fOriginY))
	{
		return;
	}

	const float2_t vTopLeft(0.f, 0.f);
	const float2_t vTopCenter(0.5f, 0.f);
	const float2_t vCenter(0.5f, 0.5f);

	Refit_Descriptions();
	Draw_Label(
		FONT_YOON,
		(m_bShipMode && !m_strShipTitle.empty()) ? m_strShipTitle : m_strTitle,
		WINDOW_WIDTH * 0.5f,
		TITLE_Y,
		TITLE_PX,
		COLOR_TITLE,
		vTopCenter);

	for (size_t i = 0; i < m_Rows.size(); ++i)
	{
		const VEHICLE_ROW& Row = m_Rows[i];
		const f32_t fRowY = ROW_Y0 + ROW_PITCH * static_cast<f32_t>(i);
		const f32_t fNameWidth = Draw_Label(
			FONT_YG760,
			Row.strName,
			ROW_X + ROW_TEXT_X,
			fRowY + ROW_NAME_Y,
			ROW_FONT_PX,
			COLOR_NAME,
			vTopLeft);

		if (0u != Row.iVehicleId && Row.iVehicleId == m_iMountedVehicleId)
		{
			Draw_Label(
				FONT_YG760,
				m_strMountedSuffix,
				ROW_X + ROW_TEXT_X + fNameWidth,
				fRowY + ROW_NAME_Y,
				ROW_FONT_PX,
				COLOR_MOUNTED,
				vTopLeft);
		}

		Draw_Label(
			FONT_YG760,
			Row.strDescriptionFit,
			ROW_X + ROW_TEXT_X,
			fRowY + ROW_DESC_Y,
			ROW_FONT_PX,
			COLOR_DESC,
			vTopLeft);
	}

	const f32_t HINT_Y = ROW_Y0 + ROW_PITCH * static_cast<f32_t>(m_iLayoutRowCount) + 10.f;
	const f32_t BUTTON_Y = HINT_Y + 30.f;

	Draw_Label(
		FONT_YG760,
		(m_bShipMode && !m_strShipHint.empty()) ? m_strShipHint : m_strHint,
		HINT_X,
		HINT_Y,
		ROW_FONT_PX,
		COLOR_DESC,
		vTopLeft);
	Draw_Label(
		FONT_YOON,
		m_bSelectedIsMounted ? m_strDismount : m_strMount,
		MOUNT_BUTTON_X + BUTTON_W * 0.5f,
		BUTTON_Y + BUTTON_H * 0.5f,
		BUTTON_PX,
		m_bMountEnabled ? Colors::White : COLOR_DISABLED,
		vCenter);
	Draw_Label(
		FONT_YOON,
		m_strClose,
		CLOSE_BUTTON_X + BUTTON_W * 0.5f,
		BUTTON_Y + BUTTON_H * 0.5f,
		BUTTON_PX,
		Colors::White,
		vCenter);
}

// 탈것 창이 등록해 둔 모든 슬롯을 숨겨 목록과 버튼을 함께 정리한다.
void CVehicleWindowView::Hide()
{
	// 판단 1. m_SlotIds에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const string& strId : m_SlotIds)
	{
		m_pView->Set_SlotVisible(strId, false);
	}
}

// m_bRidingRequested 조건이 꺼진 경우 false를 반환한다. m_iRequestedVehicleId 값을 인자 outVehicleId에 기록한다.
bool_t CVehicleWindowView::Take_RidingRequest(uint32_t& outVehicleId)
{
	// 판단 1. m_bRidingRequested 갱신에 필요한 m_bRidingRequested의 조건을 먼저 확인한다. !m_bRidingRequested인 경우에는 false를
	// 반환한다.
	if (!m_bRidingRequested)
	{
		return false;
	}

	m_bRidingRequested = false;
	outVehicleId = m_iRequestedVehicleId;

	return true;
}

bool_t CVehicleWindowView::Take_IconPick(uint32_t& outVehicleId, string& outIconPath)
{
	// 판단 1. m_bIconPicked 조건이 꺼진 경우 false를 반환한다. m_iPickedVehicleId 값을 인자 outVehicleId에 기록한다. Find_IconAsset에 m_iPickedVehicleId를 인자로 전달한다.
	if (!m_bIconPicked)
	{
		return false;
	}

	m_bIconPicked = false;
	outVehicleId = m_iPickedVehicleId;

	const string* pIcon = Find_IconAsset(m_iPickedVehicleId);
	outIconPath = nullptr != pIcon ? *pIcon : string();

	return true;
}

// 호출 위치 · CVehicleWindowView::Take_IconPick
// m_AllRows를 순회해 조건에 맞는 항목의 &Row.strIconAsset를 반환한다. 찾지 못하면 nullptr다.
const string* CVehicleWindowView::Find_IconAsset(const uint32_t iVehicleId) const
{
	// 판단 1. m_AllRows의 항목이 조건을 만족하면 &Row.strIconAsset을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const VEHICLE_ROW& Row : m_AllRows)
	{
		if (Row.iVehicleId == iVehicleId)
		{
			return &Row.strIconAsset;
		}
	}

	return nullptr;
}

// 직접 호출 · CCombatHUDPresenter::Update_SpecialSlot(CombatHUDPresenter.cpp)
// m_AllRows를 순회해 조건에 맞는 항목의 &Row.Skills를 반환한다. 찾지 못하면 nullptr다.
const vector<VEHICLE_SKILL_UI>* CVehicleWindowView::Find_Skills(const uint32_t iVehicleId) const
{
	// 판단 1. m_AllRows의 항목이 조건을 만족하면 &Row.Skills을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const VEHICLE_ROW& Row : m_AllRows)
	{
		if (Row.iVehicleId == iVehicleId)
		{
			return &Row.Skills;
		}
	}

	return nullptr;
}

// Text를 JSON 값 Root으로 해석한다. 결과의 "strings", "vehicles" 필드를 확인한다.
void CVehicleWindowView::Load_Catalog()
{
	if (m_iLayoutRowCount <= 0)
	{
		return;
	}

	vector<VEHICLE_ROW> stagedRows;
	const filesystem::path DataPath = CProjectDataRoot::Resolve(L"UI/Vehicle/VehicleUiCatalog.json");
	ifstream Stream(DataPath, ios::binary);

	if (!Stream.is_open())
	{
		OutputDebugStringA("[VehicleWindow] VehicleUiCatalog.json missing -- the list stays empty.\n");
		return;
	}

	const string Text((istreambuf_iterator<char>(Stream)), istreambuf_iterator<char>());
	DATA_JSON_VALUE Root;
	string Error;

	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		OutputDebugStringA(("[VehicleWindow] VehicleUiCatalog.json parse failed: " + Error + "\n").c_str());
		return;
	}

	const auto ReadText = [](const DATA_JSON_VALUE& Object, const char* pKey, wstring& outText)
	{
		const DATA_JSON_VALUE* pText = Object.Find(pKey);

		// 판단 1. pText의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
		if (nullptr != pText && pText->Is_String())
		{
			(void)ConvertUtf8ToWide(Strip_Markup(pText->Get_String()), outText);
		}
	};

	if (const DATA_JSON_VALUE* pStrings = Root.Find("strings"); nullptr != pStrings && pStrings->Is_Object())
	{
		ReadText(*pStrings, "title", m_strTitle);
		ReadText(*pStrings, "mount", m_strMount);
		ReadText(*pStrings, "dismount", m_strDismount);
		ReadText(*pStrings, "close", m_strClose);
		ReadText(*pStrings, "mountedSuffix", m_strMountedSuffix);
		ReadText(*pStrings, "quickslotHint", m_strHint);
		ReadText(*pStrings, "shipTitle", m_strShipTitle);
		ReadText(*pStrings, "shipHint", m_strShipHint);
	}

	const DATA_JSON_VALUE* pVehicles = Root.Find("vehicles");

	if (nullptr == pVehicles || !pVehicles->Is_Array())
	{
		return;
	}

	for (const DATA_JSON_VALUE& Value : pVehicles->Get_Array())
	{
		// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!Value.Is_Object())
		{
			continue;
		}

		const DATA_JSON_VALUE* pId = Value.Find("vehicleId");

		if (nullptr == pId || !pId->Is_Number())
		{
			continue;
		}

		VEHICLE_ROW Row{};
		Row.iVehicleId = static_cast<uint32_t>(pId->Get_Number());

		/* Only vehicles the actor catalog can actually spawn get a row; the UI catalog is
		display data joined to that contract, not a second list of rideable things. */
		if (nullptr == CActorCatalog::Find_Vehicle(Row.iVehicleId))
		{
			continue;
		}

		if (const DATA_JSON_VALUE* pIcon = Value.Find("iconAsset"); nullptr != pIcon && pIcon->Is_String())
		{
			Row.strIconAsset = pIcon->Get_String();
		}

		ReadText(Value, "name", Row.strName);
		ReadText(Value, "description", Row.strDescription);

		if (const DATA_JSON_VALUE* pSkills = Value.Find("skills"); nullptr != pSkills && pSkills->Is_Array())
		{
			// 판단 3. Row.Skills에 넣을 값은 pSkills->Get_Array()의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& Skill : pSkills->Get_Array())
			{
				const DATA_JSON_VALUE* pSlot = Skill.Is_Object() ? Skill.Find("slot") : nullptr;
				const DATA_JSON_VALUE* pSkillId = Skill.Is_Object() ? Skill.Find("skillId") : nullptr;
				const DATA_JSON_VALUE* pCooldown = Skill.Is_Object() ? Skill.Find("cooldownMs") : nullptr;
				const DATA_JSON_VALUE* pAsset = Skill.Is_Object() ? Skill.Find("iconAsset") : nullptr;

				// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pSlot의 JSON 형식을 먼저 확인한다.
				if (nullptr == pSlot || !pSlot->Is_String() || nullptr == pSkillId || !pSkillId->Is_Number() ||
					nullptr == pAsset || !pAsset->Is_String())
				{
					continue;
				}

				VEHICLE_SKILL_UI Entry{};
				Entry.strSlot = pSlot->Get_String();
				Entry.iSkillId = static_cast<uint32_t>(pSkillId->Get_Number());
				Entry.iCooldownMs = (nullptr != pCooldown && pCooldown->Is_Number())
										? static_cast<uint32_t>(pCooldown->Get_Number())
										: 0u;
				Entry.strIconAsset = pAsset->Get_String();
				Row.Skills.push_back(std::move(Entry));
			}
		}

		stagedRows.push_back(std::move(Row));
	}

	m_AllRows = std::move(stagedRows);
	Rebuild_VisibleRows();
}

// m_Rows에 보관한 항목을 비운다. CActorCatalog::Find_Vehicle에 Row.iVehicleId를 인자로 전달한다.
void CVehicleWindowView::Rebuild_VisibleRows()
{
	const uint32_t iSelectedVehicle = (m_iSelectedRow >= 0 && m_iSelectedRow < static_cast<int32_t>(m_Rows.size()))
										  ? m_Rows[static_cast<size_t>(m_iSelectedRow)].iVehicleId
										  : 0u;
	vector<const VEHICLE_ROW*> Matching;

	// 판단 1. Matching에 넣을 값은 m_AllRows의 각 항목에서 가져온다.
	for (const VEHICLE_ROW& Row : m_AllRows)
	{
		const VEHICLE_ACTOR_ENTRY* pVehicle = CActorCatalog::Find_Vehicle(Row.iVehicleId);

		if (nullptr != pVehicle && pVehicle->isShip == m_bShipMode)
		{
			Matching.push_back(&Row);
		}
	}

	const int32_t iMaxScroll = (std::max)(0, static_cast<int32_t>(Matching.size()) - m_iLayoutRowCount);

	m_iScroll = (std::clamp)(m_iScroll, 0, iMaxScroll);
	m_Rows.clear();

	for (size_t i = static_cast<size_t>(m_iScroll);
		 i < Matching.size() && static_cast<int32_t>(m_Rows.size()) < m_iLayoutRowCount;
		 ++i)
	{
		m_Rows.push_back(*Matching[i]);
	}

	/* Keep the chosen vehicle selected when it is still on the page; otherwise the first row. */
	m_iSelectedRow = m_Rows.empty() ? -1 : 0;

	for (size_t i = 0; 0u != iSelectedVehicle && i < m_Rows.size(); ++i)
	{
		if (m_Rows[i].iVehicleId == iSelectedVehicle)
		{
			m_iSelectedRow = static_cast<int32_t>(i);
		}
	}

	/* The description column was fitted for the previous page. */
	m_vFitViewport = float2_t(0.f, 0.f);
}

// 호출 위치 · CVehicleWindowView::Toggle
// m_bShipMode 값이 bShip와 같은 경우 이 단계에서 반환한다. bShip 값을 m_bShipMode에 기록한다.
void CVehicleWindowView::Set_ShipMode(const bool_t bShip)
{
	if (m_bShipMode == bShip)
	{
		return;
	}

	m_bShipMode = bShip;
	m_iScroll = 0;
	m_iSelectedRow = 0;
	Rebuild_VisibleRows();
}

// false 값을 m_bMountEnabled에 기록한다. Player.iVehicleId 값을 m_iMountedVehicleId에 대응시켜 기록한다.
void CVehicleWindowView::Update_Rows(const shared_ptr<CCharacter>& pLocalCharacter, const HUD_PLAYER_STATE& Player)
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();

	if (m_iSelectedRow >= static_cast<int32_t>(m_Rows.size()))
	{
		m_iSelectedRow = m_Rows.empty() ? -1 : 0;
	}

	m_iHoveredRow = -1;
	m_bMountEnabled = false;
	m_bSelectedIsMounted = false;
	m_iMountedVehicleId = Player.iVehicleId;

	for (int32_t iRow = 0; iRow < m_iLayoutRowCount; ++iRow)
	{
		const bool_t bHasRow = iRow < static_cast<int32_t>(m_Rows.size());

		for (const char* pSuffix : {"Bg", "Over", "Selected", "Equip", "Icon", "Slot", "Star"})
		{
			m_pView->Set_SlotVisible(Row_Slot(iRow, pSuffix), bHasRow);
		}

		if (!bHasRow)
		{
			continue;
		}

		const VEHICLE_ROW& Row = m_Rows[static_cast<size_t>(iRow)];
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;
		const bool_t bHovered = m_pView->Get_SlotRect(Row_Slot(iRow, "Bg"), fX, fY, fWidth, fHeight) &&
								Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		if (bHovered)
		{
			m_iHoveredRow = iRow;

			// 판단 1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
			if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight) && iRow != m_iSelectedRow)
			{
				Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
				m_iSelectedRow = iRow;

				/* The H key mounts the window's current choice too. */
				if (!m_bShipMode)
				{
					CPlayerController::Set_PreferredVehicleId(Row.iVehicleId);
				}
			}

			/* A click on the icon itself also picks the vehicle up for a quick slot. */
			f32_t fIconX = 0.f, fIconY = 0.f, fIconWidth = 0.f, fIconHeight = 0.f;

			if (m_pView->Get_SlotRect(Row_Slot(iRow, "Slot"), fIconX, fIconY, fIconWidth, fIconHeight) &&
				!m_bShipMode && Router.Is_Clicked(fIconX, fIconY, fIconWidth, fIconHeight, fRefWidth, fRefHeight))
			{
				m_bIconPicked = true;
				m_iPickedVehicleId = Row.iVehicleId;
			}
		}

		const bool_t bSelected = iRow == m_iSelectedRow;
		const bool_t bMounted = Row.iVehicleId == Player.iVehicleId;

		m_pView->Set_SlotVisible(Row_Slot(iRow, "Over"), bHovered && !bSelected);
		m_pView->Set_SlotVisible(Row_Slot(iRow, "Selected"), bSelected);
		m_pView->Set_SlotVisible(Row_Slot(iRow, "Equip"), bMounted);

		if (!Row.strIconAsset.empty())
		{
			m_pView->Set_SlotTexture(Row_Slot(iRow, "Icon"), Row.strIconAsset);
		}

		if (bSelected)
		{
			m_bSelectedIsMounted = bMounted;

			const VEHICLE_ACTOR_ENTRY* pVehicle = CActorCatalog::Find_Vehicle(Row.iVehicleId);

			m_bMountEnabled = bMounted || (nullptr != pVehicle && nullptr != pLocalCharacter &&
										   nullptr != pVehicle->Find_Rider(pLocalCharacter->Get_CharacterClass()));
		}
	}
}

// 목록의 선택과 실제 플레이어 상태로 탑승 버튼의 사용 가능 여부를 결정하고 클릭한 경우 선택된 탈것 탑승 요청을 준비한다.
void CVehicleWindowView::Update_Buttons(const HUD_PLAYER_STATE& Player)
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	const bool_t bCanRequest = m_bMountEnabled && Player.isValid && !Player.isPreview;

	if (m_pView->Get_SlotRect("VH_MountBtn", fX, fY, fWidth, fHeight))
	{
		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		m_pView->Set_SlotTexture(
			"VH_MountBtn",
			!bCanRequest ? ART_BTN_DISABLED : (bHovered ? ART_BTN_OVER : ART_BTN_NORMAL));

		// 판단 1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
		if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight) && bCanRequest &&
			m_iSelectedRow >= 0 && m_iSelectedRow < static_cast<int32_t>(m_Rows.size()))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			m_pView->Set_SlotTexture("VH_MountBtn", ART_BTN_DOWN);
			m_bRidingRequested = true;
			m_iRequestedVehicleId = m_bSelectedIsMounted ? 0u : m_Rows[static_cast<size_t>(m_iSelectedRow)].iVehicleId;

			if (m_bShipMode)
			{
				Close();
			}
		}
	}

	if (m_pView->Get_SlotRect("VH_CloseBtn", fX, fY, fWidth, fHeight))
	{
		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		m_pView->Set_SlotTexture("VH_CloseBtn", bHovered ? ART_BTN_OVER : ART_BTN_NORMAL);

		if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
			Close();
		}
	}
}

// 탈것 창의 닫기 영역에서 호버 이미지를 바꾸고 클릭이면 음향을 재생하며 창을 닫는다.
void CVehicleWindowView::Update_Chrome()
{
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Set_SlotTexture 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pView->Get_SlotRect("VH_Close", fX, fY, fWidth, fHeight))
	{
		return;
	}

	const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

	m_pView->Set_SlotTexture("VH_Close", bHovered ? ART_CLOSE_OVER : ART_CLOSE_NORMAL);

	if (bHovered && Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
		Close();
	}
}

// "VH_WinBg", fX, fY를 m_pView->Get_SlotRect에 넘긴다.
bool_t CVehicleWindowView::Get_WindowOrigin(f32_t& fX, f32_t& fY) const
{
	f32_t fWidth = 0.f, fHeight = 0.f;

	return m_pView->Get_SlotRect("VH_WinBg", fX, fY, fWidth, fHeight);
}

// 호출 위치 · CVehicleWindowView::Update
// Get_WindowOrigin에 fX, fY를 인자로 전달한다.
f32_t CVehicleWindowView::Ref_X(const f32_t fRetailX) const
{
	f32_t fX = 0.f, fY = 0.f;
	(void)Get_WindowOrigin(fX, fY);

	return fX + fRetailX * m_fRetailScale;
}

// 호출 위치 · CVehicleWindowView::Update
// Get_WindowOrigin에 fX, fY를 인자로 전달한다.
f32_t CVehicleWindowView::Ref_Y(const f32_t fRetailY) const
{
	f32_t fX = 0.f, fY = 0.f;
	(void)Get_WindowOrigin(fX, fY);

	return fY + fRetailY * m_fRetailScale;
}

// 호출 위치 · CVehicleWindowView::Refit_Descriptions
// 입력 strFont와 fScale를 UILabelFont::Resolve에 전달한다.
wstring CVehicleWindowView::Fit_Label(
	const wstring_t& strFont, const wstring& strText, const f32_t fRetailPx, const f32_t fMaxRetailWidth) const
{
	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	if (strText.empty() || vViewport.x <= 0.f || vViewport.y <= 0.f)
	{
		return strText;
	}

	const f32_t fScaleX = vViewport.x / m_pView->Get_ResolutionWidth();
	const f32_t fScaleY = vViewport.y / m_pView->Get_ResolutionHeight();
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);
	f32_t fScale = 1.f;
	const wstring_t strUseFont =
		UILabelFont::Resolve(strFont, fRetailPx * m_fRetailScale * fUiScale * TEXT_BOOST, fScale);

	/* Same measure Draw_Label draws with, brought back to retail px. */
	const auto RetailWidth = [&](const wstring& str) -> f32_t
	{
		return CGameInstance::Get().Measure_Text(strUseFont, str.c_str()).x * fScale / (fScaleX * m_fRetailScale);
	};

	if (RetailWidth(strText) <= fMaxRetailWidth)
	{
		return strText;
	}

	const wstring strEllipsis = L"...";
	wstring strFit = strText;

	// 판단 1. strFit에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
	while (!strFit.empty())
	{
		strFit.pop_back();

		if (RetailWidth(strFit + strEllipsis) <= fMaxRetailWidth)
		{
			break;
		}
	}

	return strFit + strEllipsis;
}

// 현재 뷰포트 크기를 확인해 탈것 설명 텍스트의 배치를 다시 맞춘다.
void CVehicleWindowView::Refit_Descriptions()
{
	/* Fit_Label uses both viewport axes to select the font and measure the text. */
	const float2_t viewport = CGameInstance::Get().Get_ViewportSize();

	if (viewport.x <= 0.f || viewport.y <= 0.f || (viewport.x == m_vFitViewport.x && viewport.y == m_vFitViewport.y))
	{
		return;
	}

	m_vFitViewport = viewport;

	const f32_t fMaxWidth = ROW_W - ROW_TEXT_X - ROW_TEXT_RIGHT_PAD;

	// 판단 1. m_Rows에는 개별 적용 대상이 들어 있다. Row.strDescriptionFit 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (VEHICLE_ROW& Row : m_Rows)
	{
		Row.strDescriptionFit = Fit_Label(FONT_YG760, Row.strDescription, ROW_FONT_PX, fMaxWidth);
	}
}

// 호출 위치 · CVehicleWindowView::Render_Text
// strText가 비어 있는 경우 0을 반환한다. 입력 strFont와 fScale를 UILabelFont::Resolve에 전달한다.
f32_t CVehicleWindowView::Draw_Label(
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
		return 0.f;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	if (vViewport.x <= 0.f || vViewport.y <= 0.f)
	{
		return 0.f;
	}

	const f32_t fScaleX = vViewport.x / m_pView->Get_ResolutionWidth();
	const f32_t fScaleY = vViewport.y / m_pView->Get_ResolutionHeight();
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	/* Baked size nearest the on-screen line height, drawn 1:1 when it matches (no blur) --
	same rule as CCharacterInfoWindowView::Draw_Label, whole-pixel top-left anchoring included. */
	f32_t fScale = 1.f;
	const wstring_t strUseFont =
		UILabelFont::Resolve(strFont, fRetailPx * m_fRetailScale * fUiScale * TEXT_BOOST, fScale);
	const float2_t vMeasured = CGameInstance::Get().Measure_Text(strUseFont, strText.c_str());

	const float2_t vPosition(
		std::round(Ref_X(fRetailX) * fScaleX - vMeasured.x * fScale * vOrigin.x),
		std::round(Ref_Y(fRetailY) * fScaleY - vMeasured.y * fScale * vOrigin.y));
	const float2_t vTopLeft(0.f, 0.f);
	CGameInstance::Get().Draw_Text(
		strUseFont,
		strText.c_str(),
		float2_t(vPosition.x + 1.f, vPosition.y + 1.f),
		XMVectorSet(0.f, 0.f, 0.f, 0.75f),
		0.f,
		vTopLeft,
		fScale);
	CGameInstance::Get().Draw_Text(strUseFont, strText.c_str(), vPosition, vColor, 0.f, vTopLeft, fScale);

	/* Screen px -> retail px so the caller can place a follow-up label right after this one. */
	return vMeasured.x * fScale / (fScaleX * m_fRetailScale);
}

NS_END
