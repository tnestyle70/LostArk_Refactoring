// Windows 헤더보다 WinSock2를 먼저 포함하고 Esc 검사에 필요한 DIK_ESCAPE를 가져온다.
#include "Client_StdDefines.h"
#include <WinSock2.h>
#include <dinput.h>

// ID를 든 상태와 마우스 추적 아이콘을 갱신한다.
#include "QuickSlotDragView.h"

// DIK_ESCAPE의 현재 키 상태를 조회한다.
#include "GameInstance.h"
// 문서 기준 커서 위치·왼쪽 눌림을 읽고 게임 마우스를 점유한다.
#include "UIInputRouter.h"
// 운반 아이콘의 이미지·위치·표시를 바꾼다.
#include "UILayoutRuntime.h"
// 일반 창 앞에 그릴 MODAL 정렬값을 사용한다.
#include "UITextOcclusion.h"

static const char* ICON_SLOT = "QuickSlotDrag_Icon";

NS_BEGIN(Client)
// 생성 위치 · CPlayerUIInput::Initialize_QuickSlotDrag(PlayerUIInput.cpp)에서 이 형식의 소유 객체를 생성한다.
CQuickSlotDragView::CQuickSlotDragView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pView{std::make_unique<CUILayoutRuntime>(
		  pDevice, pContext, ETOUI(LEVEL::STATIC), TEXT("Layer_UI"), L"UI/Common/QuickSlotDrag_Layout.json")}
{
	// 운반 아이콘을 일반 창보다 앞인 MODAL layer에 배치한다.
	m_pView->Set_UISortLayer(UI_TEXT_LAYER::MODAL);
	// STATIC Level의 아이콘은 생성 직후 숨겨 운반 전 노출을 막는다.
	Hide();
}

CQuickSlotDragView::~CQuickSlotDragView() = default;

// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_QuickSlotDrag
void CQuickSlotDragView::Begin_ItemCarry(const string& strItemId, const string& strIconPath)
{
	m_ePayload = PAYLOAD::ITEM;
	m_strItemId = strItemId;
	m_iVehicleId = 0u;
	m_bBeganThisFrame = true;

	if (!strIconPath.empty())
	{
		m_pView->Set_SlotTexture(ICON_SLOT, strIconPath);
	}
}

// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_QuickSlotDrag
// iVehicleId 값을 m_iVehicleId에 기록한다. 입력 strIconPath와 ICON_SLOT를 m_pView->Set_SlotTexture에 전달한다.
void CQuickSlotDragView::Begin_VehicleCarry(const uint32_t iVehicleId, const string& strIconPath)
{
	m_ePayload = PAYLOAD::VEHICLE;
	m_strItemId.clear();
	m_iVehicleId = iVehicleId;
	m_bBeganThisFrame = true;

	if (!strIconPath.empty())
	{
		m_pView->Set_SlotTexture(ICON_SLOT, strIconPath);
	}
}

// CPlayerUIInput이 놓기·취소를 처리하며 창 전환 경로에서도 운반 데이터를 비운다.
// 대표 호출 위치 · CQuickSlotDragView::Update
void CQuickSlotDragView::Cancel()
{
	m_ePayload = PAYLOAD::NONE;
	m_strItemId.clear();
	m_iVehicleId = 0u;
	m_bBeganThisFrame = false;
	Hide();
}

// CPlayerUIInput::Update_QuickSlotDrag가 호출해 커서 추적 뒤 취소·놓기 입력을 받는다.
// 호출 위치 · PlayerUIInput.cpp의 CPlayerUIInput::Update_QuickSlotDrag
bool_t CQuickSlotDragView::Update()
{
	if (!Is_Carrying())
	{
		Hide();
		m_bEscapeDownLastFrame = false;
		return false;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pView->Get_ResolutionHeight();
	f32_t fMouseX = 0.f, fMouseY = 0.f;
	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 커서와 슬롯 조회가 모두 성공한 때 아이콘 중심을 문서 기준 커서 위치에 맞춘다.
	if (Router.Get_MousePosition(fRefWidth, fRefHeight, fMouseX, fMouseY) &&
		m_pView->Get_SlotRect(ICON_SLOT, fX, fY, fWidth, fHeight))
	{
		m_pView->Set_SlotPosition(ICON_SLOT, fMouseX - fWidth * 0.5f, fMouseY - fHeight * 0.5f);
		m_pView->Set_SlotVisible(ICON_SLOT, true);
	}

	// 운반 중 마우스는 UI가 점유해 gameplay 이동 명령을 막는다.
	Router.Claim_Mouse_This_Frame();

	const bool_t bEscapeDown = 0 != (CGameInstance::Get().Get_DIKeyState(DIK_ESCAPE) & 0x80);

	if (bEscapeDown && !m_bEscapeDownLastFrame)
	{
		m_bEscapeDownLastFrame = bEscapeDown;
		Cancel();
		return false;
	}

	m_bEscapeDownLastFrame = bEscapeDown;

	const bool_t bClicked = Router.Is_LeftClickEdge();

	// 판단 1. 입력 m_bBeganThisFrame에 대응하는 반환값은 false이다. 이 조건을 통과하지 않은 입력에는 bClicked를 사용한다.
	if (m_bBeganThisFrame)
	{
		// 집어 든 직후의 첫 Update는 놓기 클릭으로 반환하지 않는다.
		m_bBeganThisFrame = false;
		return false;
	}

	return bClicked;
}

// 대표 호출 위치 · CQuickSlotDragView::Cancel
void CQuickSlotDragView::Hide()
{
	m_pView->Set_SlotVisible(ICON_SLOT, false);
}

NS_END
