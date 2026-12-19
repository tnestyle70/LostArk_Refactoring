#include "ItemUpgradeWindow.h"
#include "Client_StdDefines.h"
#include "UITextConversion.h"
#include "CharacterSelectionState.h"
#include "ClientPresentationClock.h"
#include "CombatHUDViewModel.h"
#include "GameInstance.h"
#include "ItemCatalog.h"
#include "Level_Bern.h"
#include "PlayerCommandSink.h"
#include "Profiler.h"
#include "RuntimeAssetRoot.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include "UISoundPlayer.h"
#include "UITextOcclusion.h"
#include <DirectXColors.h>
#include <random>

// 재련 목록·선택·결과 표시가 같은 item ID·이름·아이콘 값을 사용한다.
// 복제 인벤토리에서 매번 새 목록을 구성하므로 별도 cache 무효화 없이 다음 snapshot이 표시된다.
// ItemUpgradeWindow.cpp의 BuildItemUpgradeSlots에서 eSlot·iUpgradeLevel 필드에 값을 기록한다.
// ItemUpgradeWindow.cpp의 CItemUpgradeWindow::Update_ItemUpgradeReforgeButton에서 eSlot·iUpgradeLevel 값을 읽는다.
struct ITEM_UPGRADE_SLOT_INFO
{
	string strItemId;
	wstring strName;
	string strIconPath;
	LostArk::Shared::EQUIPMENT_SLOT eSlot = LostArk::Shared::EQUIPMENT_SLOT::NONE;
	uint16_t iUpgradeLevel = 0;
};

// 복제 인벤토리에 실제 보유한 강화 가능 장비만 목록으로 만든다. 장착 장비도 포함하며 순서는 snapshot을 따른다.
// 대표 호출 위치 · CItemUpgradeWindow::Open
static vector<ITEM_UPGRADE_SLOT_INFO> BuildItemUpgradeSlots()
{
	vector<ITEM_UPGRADE_SLOT_INFO> slots;

	for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& item :
		 Client::CCombatHUDViewModel::Get().Get_Inventory().Items)
	{
		const ITEM_DEFINITION* pDefinition = CItemCatalog::Find_ById(item.strItemId);

		// 판단 1. pDefinition의 멤버 strItemId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!item.iQuantity || nullptr == pDefinition || "combat" != pDefinition->strCategory)
		{
			continue;
		}

		if (!LostArk::Shared::Is_Upgradeable_Equipment(pDefinition->strItemId, pDefinition->strEquipSlot))
		{
			continue;
		}

		wstring strName;

		if (!ConvertUtf8ToWide(pDefinition->strDisplayName, strName))
		{
			continue;
		}

		ITEM_UPGRADE_SLOT_INFO info{};
		info.strItemId = pDefinition->strItemId;
		info.strName = std::move(strName);
		info.strIconPath = pDefinition->strIconPath;
		info.eSlot = item.eEquippedSlot;
		info.iUpgradeLevel = item.iUpgradeLevel;
		slots.push_back(std::move(info));
	}

	return slots;
}

// 대표 호출 위치 · CItemUpgradeWindow::Open
static void SyncItemUpgradeSlotSprites(
	CUILayoutRuntime& view, const vector<ITEM_UPGRADE_SLOT_INFO>& slots, int32_t& selected)
{
	// 판단 1. 저작 예시 아이콘을 실제 보유 장비로 바꾸고 표시 가능한 최대 6행 안에서 선택 index를 제한한다.
	const int32_t count = static_cast<int32_t>((std::min)(slots.size(), size_t{6}));

	for (int32_t i = 0; i < 6; ++i)
	{
		const string suffix = to_string(i);
		view.Set_SlotVisible("ItemUpgrade_ListItemIcon" + suffix, i < count);
		view.Set_SlotVisible("ItemUpgrade_ListGradeBg" + suffix, i < count);

		if (i < count)
		{
			view.Set_SlotTexture("ItemUpgrade_ListItemIcon" + suffix, slots[i].strIconPath);
		}
	}

	view.Set_SlotVisible("ItemUpgrade_ListSelectedExample", count > 0);
	view.Set_SlotVisible("ItemUpgrade_SelectedItemIcon", count > 0);
	selected = count > 0 ? std::clamp(selected, 0, count - 1) : 0;

	if (!count)
	{
		return;
	}

	view.Set_SlotTexture("ItemUpgrade_SelectedItemIcon", slots[selected].strIconPath);
	f32_t x = 0.f, y = 0.f, width = 0.f, height = 0.f;

	if (view.Get_SlotRect("ItemUpgrade_ListGradeBg" + to_string(selected), x, y, width, height))
	{
		view.Set_SlotPosition("ItemUpgrade_ListSelectedExample", x, y);
	}
}

// STATIC 재련 슬롯은 명시적으로 표시 상태를 관리한다.
// 전체 숨김 또는 최초 열기 후 modal·완료 이펙트를 별도로 숨기는 공통 목록이다.
static constexpr const char_t* ITEM_UPGRADE_ALL_SLOTS[] = {
	// 중앙 장식의 투명한 가장자리 사이로 월드가 비치지 않도록 창 전체 아래에 두는 불투명 배경이다.
	"ItemUpgrade_WindowBg",
	"ItemUpgrade_SuccessModalBg",
	"ItemUpgrade_PanelBg",
	"ItemUpgrade_RecipeIconBgExample",
	"ItemUpgrade_RecipeMaterial0",
	"ItemUpgrade_RecipeAmount0",
	"ItemUpgrade_RecipeIconBg1",
	"ItemUpgrade_RecipeMaterial1",
	"ItemUpgrade_RecipeAmount1",
	"ItemUpgrade_RecipeIconBg2",
	"ItemUpgrade_RecipeMaterial2",
	"ItemUpgrade_RecipeAmount2",
	"ItemUpgrade_DecoIcon",
	"ItemUpgrade_LevelUpMotion2Big",
	"ItemUpgrade_GaugeFill",
	"ItemUpgrade_WingedRingGold",
	"ItemUpgrade_SelectedItemIconBounds",
	"ItemUpgrade_LevelUpBtn",
	"ItemUpgrade_EquipExpPageLine",
	"ItemUpgrade_SmeltGlow",
	"ItemUpgrade_CoreFlash",
	"ItemUpgrade_ShockwaveRing",
	"ItemUpgrade_CompleteEffect",
	"ItemUpgrade_WingDecoFade",
	"ItemUpgrade_LeftListBg",
	"ItemUpgrade_ListGradeBg0",
	"ItemUpgrade_SelectedItemGradeBg",
	"ItemUpgrade_SelectedItemIcon",
	"ItemUpgrade_ItemNameLabel",
	"ItemUpgrade_CurLevelLabel",
	"ItemUpgrade_NextLevelLabel",
	"ItemUpgrade_ListGradeBg1",
	"ItemUpgrade_ListGradeBg2",
	"ItemUpgrade_ListGradeBg3",
	"ItemUpgrade_RightGradeListBg",
	"ItemUpgrade_GradeRowEmblem0",
	"ItemUpgrade_GradeRowEmblem1",
	"ItemUpgrade_GradeRowEmblem2",
	"ItemUpgrade_GradeRowEmblem3",
	"ItemUpgrade_GradeRowEmblem4",
	"ItemUpgrade_GradeRowEmblem5",
	"ItemUpgrade_GradeRowEmblem6",
	"ItemUpgrade_GradeStripB0",
	"ItemUpgrade_GradeStripB1",
	"ItemUpgrade_ListSelectedExample",
	"ItemUpgrade_GradeStripB2",
	"ItemUpgrade_GradeStripB6",
	"ItemUpgrade_GradeStripB5",
	"ItemUpgrade_GradeStripB4",
	"ItemUpgrade_GradeStripB3",
	"ItemUpgrade_GradeSelectedExample",
	"ItemUpgrade_ListItemIcon0",
	"ItemUpgrade_ReforgeButton",
	"ItemUpgrade_ListLevel0",
	"ItemUpgrade_ListItemName0",
	"ItemUpgrade_ListLevel1",
	"ItemUpgrade_ListItemName1",
	"ItemUpgrade_ListLevel2",
	"ItemUpgrade_ListItemName2",
	"ItemUpgrade_ListLevel3",
	"ItemUpgrade_ListItemName3",
	"ItemUpgrade_ListLevel4",
	"ItemUpgrade_ListItemName4",
	"ItemUpgrade_ListLevel5",
	"ItemUpgrade_ListItemName5",
	"ItemUpgrade_GradeRowText6",
	"ItemUpgrade_GradeRowText0",
	"ItemUpgrade_GradeRowText5",
	"ItemUpgrade_GradeRowText1",
	"ItemUpgrade_GradeRowText4",
	"ItemUpgrade_GradeRowText2",
	"ItemUpgrade_GradeRowText3",
	"ItemUpgrade_ListItemIcon1",
	"ItemUpgrade_ListItemIcon2",
	"ItemUpgrade_ListItemIcon3",
	"ItemUpgrade_ListItemIcon4",
	"ItemUpgrade_ListGradeBg4",
	"ItemUpgrade_ListGradeBg5",
	"ItemUpgrade_LevelArrowBase",
	"ItemUpgrade_LevelArrow",
	"ItemUpgrade_ListItemIcon5",
	"ItemUpgrade_FailModalBg",
	"ItemUpgrade_ResultWaitBg",
	"ItemUpgrade_ResultWaitEmblem",
	"ItemUpgrade_SuccessEffect",
	"ItemUpgrade_FailEffect",
	"ItemUpgrade_SuccessDiamondWinged",
	"ItemUpgrade_SuccessDiamondFrame",
	"ItemUpgrade_SuccessItemIconMarker",
	"ItemUpgrade_SuccessItemNameMarker",
	"ItemUpgrade_SuccessGradeMarker",
	"ItemUpgrade_SuccessStatusMarker",
	"ItemUpgrade_FailDiamondFrame",
	"ItemUpgrade_FailItemIconMarker",
	"ItemUpgrade_FailItemNameMarker",
	"ItemUpgrade_FailStatusMarker",
	"ItemUpgrade_SuccessOkBtn",
	"ItemUpgrade_FailOkBtn",
};

using namespace LostArk::Shared;

NS_BEGIN(Client)
// CItemUpgradeWindow의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CItemUpgradeWindow::CItemUpgradeWindow() = default;

CItemUpgradeWindow::~CItemUpgradeWindow() = default;
NS_END
CItemUpgradeWindow& CItemUpgradeWindow::operator=(CItemUpgradeWindow&&) noexcept = default;

NS_BEGIN(Client)
// NPC가 처음 열 때 재련 요청 identity와 연출 시각을 초기화하고 보유 장비 sprite를 맞춘다. 이미 열린 창은 보존한다.
void CItemUpgradeWindow::Open()
{
	if (nullptr == m_pItemUpgradeView || m_bItemUpgradePreviewVisible)
	{
		return;
	}

	m_bItemUpgradePreviewVisible = true;
	m_iPendingItemUpgradeRequest = 0;
	m_bItemUpgradeResultUnavailable = false;
	m_bItemUpgradePendingAttemptSuccess = false;

	// 판단 1. 전체 저작 슬롯의 표시 소유권을 명시적으로 설정한 뒤 아래에서 완료 전용·modal·결과 슬롯을 숨긴다.
	for (const char_t* pSlotId : ITEM_UPGRADE_ALL_SLOTS)
	{
		m_pItemUpgradeView->Set_SlotVisible(pSlotId, true);
	}

	// 다시 열면 gauge를 0% 대기로 초기화한다. 이전 완료 이펙트와 예약 시각이 새 화면으로 이어지지 않게 비운다.
	m_iItemUpgradePreviousPercent = 0;
	m_bItemUpgradeGrowing = false;
	m_dItemUpgradeGrowStartSeconds = -1.0;
	m_bItemUpgradeCoreFlashPending = false;
	m_dItemUpgradeShockwaveScheduledAt = -1.0;
	m_dItemUpgradeCompleteRevealStartSeconds = -1.0;
	m_dItemUpgradeResultSettleAt = -1.0;
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_WingedRingGold", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_LevelUpMotion2Big", false);
	m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_WingedRingGold", 0.f);
	m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_LevelUpMotion2Big", 0.f);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_CompleteEffect", false);
	m_eItemUpgradeAttemptResult = ITEM_UPGRADE_ATTEMPT_RESULT::NONE;
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessModalBg", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessOkBtn", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailModalBg", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailOkBtn", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitBg", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitEmblem", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessEffect", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailEffect", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessDiamondWinged", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessDiamondFrame", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessItemIconMarker", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailDiamondFrame", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailItemIconMarker", false);
	Set_ItemUpgradeCenterPanelVisible(true);
	SyncItemUpgradeSlotSprites(*m_pItemUpgradeView, BuildItemUpgradeSlots(), m_iItemUpgradeSelectedSlot);
}

// m_bItemUpgradePreviewVisible를 false로 되돌린다.
void CItemUpgradeWindow::Close()
{
	m_bItemUpgradePreviewVisible = false;
	Hide_ItemUpgrade();
}

// m_pItemUpgradeView에 CUILayoutRuntime를 만들어 단독 소유한다.
void CItemUpgradeWindow::Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	m_pItemUpgradeView = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		ETOUI(LEVEL::STATIC),
		TEXT("Layer_UI"),
		L"UI/ItemUpgrade/ItemUpgradeUI.json");
	Hide_ItemUpgrade();
}

void CItemUpgradeWindow::Shutdown()
{
	// 다음 앱 초기화에서 이전 요청 번호나 결과 표시를 이어받지 않도록 창의 수명을 여기서 끝낸다.
	*this = CItemUpgradeWindow{};
}

// 제품 Update가 재련 응답·선택·버튼을 처리한 뒤 gauge와 결과 연출을 갱신한다.
// 성장 퍼센트와 연출 시각은 Client 표시값이며 성공 여부는 Server 결과 경로가 정한다.
// 직접 호출 · CClientUIManager::Update_ProductInput(ClientUIFrame.cpp)
void CItemUpgradeWindow::Update(const f32_t fTimeDelta)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.ItemUpgrade.Update");
	// 판단 1. m_pItemUpgradeView의 멤버 Update에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pItemUpgradeView)
	{
		return;
	}

	// 재련 창의 표시 플래그와 지원 Level을 함께 검사한다.
	// STATIC 슬롯은 호출을 생략해도 남으므로 로비 등 지원 범위 밖에서는 명시적으로 숨긴다.
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t isSupportedLevel = currentLevel == ETOUI(LEVEL::BERN) || currentLevel == ETOUI(LEVEL::VALTAN_ARENA) ||
									currentLevel == ETOUI(LEVEL::DEVELOPMENT) ||
									currentLevel == ETOUI(LEVEL::CHARACTER_SELECT) ||
									currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA);

	if (!m_bItemUpgradePreviewVisible || !isSupportedLevel)
	{
		Hide_ItemUpgrade();
		return;
	}

	// 이 view의 일반 flipbook은 delta 초로 갱신한다. GaugeFill만 아래 수동 퍼센트에 대응한 정확한 frame으로 고정한다.
	m_pItemUpgradeView->Update(fTimeDelta);

	Update_ItemUpgradeServerResult();
	Update_ItemUpgradeSelection();
	Update_ItemUpgradeGrowButton();
	// 기존 WAITING의 결과 공개 클릭을 새 재련 시작보다 먼저 검사한다.
	// 재련 버튼을 누른 같은 edge가 새로 연 대기 화면까지 즉시 통과하지 않게 순서를 지킨다.
	Update_ItemUpgradeResultWaitClick();
	Update_ItemUpgradeReforgeButton();
	Update_ItemUpgradeResultOkButton();

	// 성장 버튼은 Client 게이지를 0→100으로 한 번 재생한다. 별도 재련 버튼이 Server에 요청하고 응답으로 성공 여부를 받는다.
	if (m_bItemUpgradeGrowing)
	{
		constexpr f32_t GAUGE_FILL_FPS = 45.f;
		constexpr f32_t GAUGE_FILL_FRAME_COUNT = 100.f;
		const f32_t fCycleSeconds = GAUGE_FILL_FRAME_COUNT / GAUGE_FILL_FPS;
		const f64_t fElapsed = Product_Now_Seconds() - m_dItemUpgradeGrowStartSeconds;
		const int32_t iPercent =
			std::clamp(static_cast<int32_t>(fElapsed / fCycleSeconds * GAUGE_FILL_FRAME_COUNT), 0, 100);

		if (100 <= iPercent)
		{
			m_iItemUpgradePreviousPercent = 100;
			m_bItemUpgradeGrowing = false;
			// 완료 슬롯을 그릴 수 있게 하되 alpha는 0에서 시작한다. 아래 시간 기반 fade가 실제 표시량을 올린다.
			m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_WingedRingGold", true);
			m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_LevelUpMotion2Big", true);
			m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_WingedRingGold", 0.f);
			m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_LevelUpMotion2Big", 0.f);
			m_dItemUpgradeCompleteRevealStartSeconds = Product_Now_Seconds();
			m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_CompleteEffect", true);
			m_pItemUpgradeView->Restart_Animation("ItemUpgrade_CompleteEffect");
		}
		else
		{
			m_iItemUpgradePreviousPercent = iPercent;
			// flipbook 자체 시계와 성장 시작 기준 퍼센트가 어긋나지 않도록 매 갱신에 GaugeFill frame을 고정한다.
			m_pItemUpgradeView->Set_Animation_Frame("ItemUpgrade_GaugeFill", iPercent);
		}
	}
	else if (100 == m_iItemUpgradePreviousPercent)
	{
		// 100%를 유지할 때도 마지막 frame 99를 고정해 JSON의 loop 시계가 처음으로 되돌아가지 않게 한다.
		m_pItemUpgradeView->Set_Animation_Frame("ItemUpgrade_GaugeFill", 99);

		if (m_dItemUpgradeCompleteRevealStartSeconds >= 0.0)
		{
			constexpr f64_t REVEAL_FADE_SECONDS = 0.45;
			const f32_t fFadeAlpha = static_cast<f32_t>(std::clamp(
				(Product_Now_Seconds() - m_dItemUpgradeCompleteRevealStartSeconds) / REVEAL_FADE_SECONDS,
				0.0,
				1.0));

			m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_WingedRingGold", fFadeAlpha);
			m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_LevelUpMotion2Big", fFadeAlpha);
		}
	}

	// 판단 2. 성장 시작 프레임에 CoreFlash를 한 번 재생하고 28프레임/20fps 뒤에 ShockwaveRing을 예약한다.
	// 동시에 시작하지 않아 원래 두 layer의 순서를 유지한다.
	if (m_bItemUpgradeCoreFlashPending)
	{
		m_pItemUpgradeView->Restart_Animation("ItemUpgrade_CoreFlash");
		constexpr f64_t CORE_FLASH_DURATION_SECONDS = 28.0 / 20.0;

		m_dItemUpgradeShockwaveScheduledAt = Product_Now_Seconds() + CORE_FLASH_DURATION_SECONDS;
		m_bItemUpgradeCoreFlashPending = false;
	}

	if (m_dItemUpgradeShockwaveScheduledAt >= 0.0 && Product_Now_Seconds() >= m_dItemUpgradeShockwaveScheduledAt)
	{
		m_pItemUpgradeView->Restart_Animation("ItemUpgrade_ShockwaveRing");
		m_dItemUpgradeShockwaveScheduledAt = -1.0;
	}

	if (m_dItemUpgradeResultSettleAt >= 0.0 && Product_Now_Seconds() >= m_dItemUpgradeResultSettleAt)
	{
		// 결과 효과가 끝나면 아이콘·상세 글자로 전환한다. 아래에서 settle 예약을 비워 텍스트 pass도 같은 프레임부터 상세 화면을 그리게 한다.
		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitEmblem", false);
		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessEffect", false);
		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailEffect", false);

		const bool_t bSuccess = m_bItemUpgradePendingAttemptSuccess;

		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessOkBtn", bSuccess);
		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailOkBtn", !bSuccess);
		// 성공·실패 모두 공통 장식 frame을 쓰고 결과 아이콘만 고른다. 상세 글자는 뒤의 텍스트 pass가 같은 결과 상태로 그린다.
		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessDiamondFrame", true);
		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessItemIconMarker", bSuccess);
		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailItemIconMarker", !bSuccess);
		m_pItemUpgradeView->Set_SlotTexture(
			bSuccess ? "ItemUpgrade_SuccessItemIconMarker" : "ItemUpgrade_FailItemIconMarker",
			m_strItemUpgradeAttemptIcon);
		m_dItemUpgradeResultSettleAt = -1.0;
	}

	// SmeltGlow는 채우지 않는 0% 대기에서만 표시한다.
	// 완료 이펙트는 100% 유지에서만 보이며 새 성장 클릭은 같은 프레임에 다시 숨긴다.
	const bool_t bIdle = !m_bItemUpgradeGrowing && 0 == m_iItemUpgradePreviousPercent;

	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SmeltGlow", bIdle);

	// 대기 중에도 GaugeFill을 frame 0에 고정해 자체 loop가 진행되는 모습을 막는다.
	if (bIdle)
	{
		m_pItemUpgradeView->Set_Animation_Frame("ItemUpgrade_GaugeFill", 0);
	}
}

// 강화 버튼·강화 단계 등 창의 텍스트를 각 표시 함수에 순서대로 제출한다.
void CItemUpgradeWindow::Render_Text()
{
	RenderItemUpgradeButtonText();
	RenderItemUpgradeLevelText();
	RenderItemUpgradeMaterialCounts();
	RenderItemUpgradeGaugePercentText();
	RenderItemUpgradeResultWaitText();
	RenderItemUpgradeSuccessDetailText();
	RenderItemUpgradeFailDetailText();
	RenderItemUpgradeListText();
}

void CItemUpgradeWindow::Register_TextOccluder() const
{
	// 판단 1. 강화 미리보기 창이 실제로 표시될 때만 그 창을 텍스트 가림 영역으로 등록한다.
	if (m_bItemUpgradePreviewVisible && nullptr != m_pItemUpgradeView)
	{
		CUITextOcclusion::Get().Add_SlotOccluder(
			UI_TEXT_LAYER::WINDOW_ITEM_UPGRADE,
			*m_pItemUpgradeView,
			"ItemUpgrade_WindowBg");
	}
}

// Render의 텍스트 단계에서 일반 재련 화면의 재련·성장 버튼 문구를 슬롯 크기에 맞춰 그린다.
// 좌표는 1280×720 기준에서 축별 변환하고 글자 크기는 작은 축 배율로 통일한다.
void CItemUpgradeWindow::RenderItemUpgradeButtonText()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::NONE != m_eItemUpgradeAttemptResult)
	{
		return;
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ViewportSize 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pItemUpgradeView->Get_SlotRect("ItemUpgrade_ReforgeButton", fX, fY, fWidth, fHeight))
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	const f32_t fCenterX = fX + fWidth * 0.5f;
	const f32_t fCenterY = fY + fHeight * 0.5f;

	const wchar_t* pLabel = L"\xC7A5\xBE44 \xC7AC\xB828"; // "장비 재련"
	const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pLabel);

	const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * 0.32f / vMeasured.y) : 1.f;
	const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.8f / vMeasured.x) : 1.f;
	const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
	CGameInstance::Get().Draw_Text(
		TEXT("Font_YoonGasiIIM"),
		pLabel,
		float2_t(fCenterX * textScaleX, fCenterY * textScaleY),
		Colors::White,
		0.f,
		float2_t(0.5f, 0.5f),
		fScale * textUiScale);

	// 성장 글자는 재련 버튼과 같은 슬롯 측정·가운데 정렬을 사용한다.
	f32_t fGrowX = 0.f, fGrowY = 0.f, fGrowWidth = 0.f, fGrowHeight = 0.f;

	if (m_pItemUpgradeView->Get_SlotRect("ItemUpgrade_LevelUpBtn", fGrowX, fGrowY, fGrowWidth, fGrowHeight))
	{
		const wchar_t* pGrowLabel = L"\xC131\xC7A5"; // "성장"
		const float2_t vGrowMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pGrowLabel);

		const f32_t fGrowScaleByHeight =
			(vGrowMeasured.y > 0.f) ? (fGrowHeight * 0.35f / vGrowMeasured.y) : 1.f; // 0.5 * 0.7
		const f32_t fGrowScaleByWidth = (vGrowMeasured.x > 0.f) ? (fGrowWidth * 0.8f / vGrowMeasured.x) : 1.f;
		const f32_t fGrowScale = (std::min)(fGrowScaleByHeight, fGrowScaleByWidth);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pGrowLabel,
			float2_t((fGrowX + fGrowWidth * 0.5f) * textScaleX, (fGrowY + fGrowHeight * 0.5f) * textScaleY),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fGrowScale * textUiScale);
	}
}

// 기본 화면에서 선택한 보유 장비의 이름·현재 단계·다음 단계 문구를 그린다. 목록 문자열 참조는 이 함수 호출 동안만 사용한다.
void CItemUpgradeWindow::RenderItemUpgradeLevelText()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::NONE != m_eItemUpgradeAttemptResult)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	// 선택 index를 현재 보유 장비 목록 범위로 제한한 뒤 이름과 단계를 표시한다. 목록이 비었으면 출력하지 않는다.
	// 이름은 아래 금주황색, 현재 단계는 금색, 다음 단계는 연두색 인자를 사용하며 화살표는 별도 animation 슬롯이다.
	const vector<ITEM_UPGRADE_SLOT_INFO> upgradeSlots = BuildItemUpgradeSlots();

	if (upgradeSlots.empty())
	{
		return;
	}

	const int32_t iSelectedSlot =
		std::clamp(m_iItemUpgradeSelectedSlot, 0, static_cast<int32_t>(upgradeSlots.size()) - 1);
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (m_pItemUpgradeView->Get_SlotRect("ItemUpgrade_ItemNameLabel", fX, fY, fWidth, fHeight))
		{
			const wchar_t* pLabel = upgradeSlots[iSelectedSlot].strName.c_str();
			const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pLabel);

			const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * 0.95f / vMeasured.y) : 1.f;
			const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.95f / vMeasured.x) : 1.f;
			const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YoonGasiIIM"),
				pLabel,
				float2_t((fX + fWidth * 0.5f) * textScaleX, (fY + fHeight * 0.5f) * textScaleY),
				XMVectorSet(1.0f, 0.5686f, 0.0f, 1.f),
				0.f,
				float2_t(0.5f, 0.5f),
				fScale * textUiScale);
		}
	}

	// 현재 단계는 Server 인벤토리 값이며 다음 단계 표시는 현재+1을 Shared의 최대 강화 단계로 제한한다.
	const int32_t iLevel = upgradeSlots[iSelectedSlot].iUpgradeLevel;
	const wstring strCurLevel = to_wstring(iLevel) + L"\xB2E8\xACC4";
	const wstring strNextLevel =
		to_wstring((std::min)(iLevel + 1, static_cast<int32_t>(LostArk::Shared::MAX_EQUIPMENT_UPGRADE_LEVEL))) +
		L"\xB2E8\xACC4";
	// CItemUpgradeWindow::RenderItemUpgradeLevelText의 SLOTS에서 pSlotId, strLabel를 함께 보관한다.
	struct LEVEL_TEXT_ENTRY
	{
		const char* pSlotId;
		const wstring& strLabel;
		f32_t fHeightRatio;
		fvector_t vColor;
	};
	const LEVEL_TEXT_ENTRY SLOTS[] = {
		{"ItemUpgrade_CurLevelLabel", strCurLevel, 0.95f, XMVectorSet(1.0f, 0.7412f, 0.2902f, 1.f)},
		{"ItemUpgrade_NextLevelLabel", strNextLevel, 0.95f, XMVectorSet(0.7176f, 0.9843f, 0.0f, 1.f)},
	};

	for (const LEVEL_TEXT_ENTRY& Slot : SLOTS)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pItemUpgradeView->Get_SlotRect(Slot.pSlotId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const f32_t fCenterX = fX + fWidth * 0.5f;
		const f32_t fCenterY = fY + fHeight * 0.5f;

		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), Slot.strLabel.c_str());

		const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * Slot.fHeightRatio / vMeasured.y) : 1.f;
		const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.95f / vMeasured.x) : 1.f;
		const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			Slot.strLabel.c_str(),
			float2_t(fCenterX * textScaleX, fCenterY * textScaleY),
			Slot.vColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
	}
}

// 기본 재련 화면의 재료 칸에 현재 무료 정책을 표시한다. 슬롯 세 개가 같은 글자 배율을 쓰도록 먼저 공통 크기를 구한다.
void CItemUpgradeWindow::RenderItemUpgradeMaterialCounts()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::NONE != m_eItemUpgradeAttemptResult)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	// 현재 Server 재련 경로가 재료·재화를 차감하지 않으므로 세 재료 칸에 무료 문구를 표시한다.
	const wstring strAmount = L"\xBB34\xB8CC";
	const char* SLOT_IDS[3] = {"ItemUpgrade_RecipeAmount0", "ItemUpgrade_RecipeAmount1", "ItemUpgrade_RecipeAmount2"};
	const fvector_t vSufficientColor = XMVectorSet(
		0.7176f,
		0.9843f,
		0.0f,
		1.f); // #B7FB00 색을 사용하며 세 재료 슬롯에 들어가는 배율 중 최솟값을 모든 문구에 공통 적용한다.
	f32_t fSharedScale = 1.f;
	{
		bool_t bAny = false;

		for (int32_t i = 0; i < 3; ++i)
		{
			f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

			// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
			if (!m_pItemUpgradeView->Get_SlotRect(SLOT_IDS[i], fX, fY, fW, fH))
			{
				continue;
			}

			const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strAmount.c_str());

			// 판단 2. vMeasured.y는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
			if (vMeasured.y <= 0.f || vMeasured.x <= 0.f)
			{
				continue;
			}

			const f32_t fFit = (std::min)(fH * 0.9f / vMeasured.y, fW * 0.95f / vMeasured.x);
			fSharedScale = bAny ? (std::min)(fSharedScale, fFit) : fFit;
			bAny = true;
		}
	}

	for (int32_t i = 0; i < 3; ++i)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pItemUpgradeView->Get_SlotRect(SLOT_IDS[i], fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const f32_t fCenterX = fX + fWidth * 0.5f;
		const f32_t fCenterY = fY + fHeight * 0.5f;

		const fvector_t vColor = vSufficientColor;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strAmount.c_str(),
			float2_t(fCenterX * textScaleX, fCenterY * textScaleY),
			vColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fSharedScale * textUiScale);
	}
}

// Client 성장 표시 상태의 정수 퍼센트를 게이지 가운데 그린다. Server 재련 확률·진행률을 나타내는 값은 아니다.
void CItemUpgradeWindow::RenderItemUpgradeGaugePercentText()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::NONE != m_eItemUpgradeAttemptResult)
	{
		return;
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ViewportSize 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pItemUpgradeView->Get_SlotRect("ItemUpgrade_GaugeFill", fX, fY, fWidth, fHeight))
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	const wstring strPercent = to_wstring(m_iItemUpgradePreviousPercent) + L"%";
	const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strPercent.c_str());

	const f32_t fScale = (vMeasured.y > 0.f) ? (fHeight * 0.2f / vMeasured.y) : 1.f;

	// 게이지 퍼센트와 결과 안내 문구에 같은 금노랑색 #FFD959를 사용한다.
	const fvector_t vColor = XMVectorSet(1.0f, 0.851f, 0.353f, 1.f); // 색상 #FFD959
	CGameInstance::Get().Draw_Text(
		TEXT("Font_YoonGasiIIM"),
		strPercent.c_str(),
		float2_t((fX + fWidth * 0.5f) * textScaleX, (fY + fHeight * 0.5f) * textScaleY),
		vColor,
		0.f,
		float2_t(0.5f, 0.5f),
		fScale * textUiScale);
}

// WAITING 화면의 현재 요청 상태를 문구로 표시한다. 전송 실패나 시간 초과도 결과 확인 불가 안내를 통해 기본 창으로 돌아갈 수 있다.
void CItemUpgradeWindow::RenderItemUpgradeResultWaitText()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::WAITING != m_eItemUpgradeAttemptResult)
	{
		return;
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ViewportSize 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pItemUpgradeView->Get_SlotRect("ItemUpgrade_ResultWaitBg", fX, fY, fWidth, fHeight))
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	// WAITING 안내 한 줄이 서버 응답 대기·확인 불가·결과 공개 가능 상태를 구분한다. pending sequence가 남으면 결과 공개 클릭을 받지 않는다.
	const wstring strPrompt =
		m_iPendingItemUpgradeRequest
			? L"\xC11C\xBC84 \xACB0\xACFC\xB97C \xAE30\xB2E4\xB9AC\xB294 \xC911\xC785\xB2C8\xB2E4"
			: (m_bItemUpgradeResultUnavailable
				   ? L"\xACB0\xACFC\xB97C \xD655\xC778\xD558\xC9C0 \xBABB\xD588\xC2B5\xB2C8\xB2E4. \xD074\xB9AD\xD558\xC5EC \xB3CC\xC544\xAC00\xAE30"
				   : L"\xD654\xBA74\xC744 \xD074\xB9AD\xD558\xC5EC \xACB0\xACFC \xC989\xC2DC \xD655\xC778");
	const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strPrompt.c_str());

	const f32_t fScale = (vMeasured.y > 0.f) ? (fHeight * 0.045f / vMeasured.y) : 1.f;

	// 게이지 퍼센트와 결과 안내 문구에 같은 금노랑색 #FFD959를 사용한다.
	const fvector_t vColor = XMVectorSet(1.0f, 0.851f, 0.353f, 1.f); // 색상 #FFD959
	CGameInstance::Get().Draw_Text(
		TEXT("Font_YoonGasiIIM"),
		strPrompt.c_str(),
		float2_t((fX + fWidth * 0.5f) * textScaleX, (fY + fHeight * 0.88f) * textScaleY),
		vColor,
		0.f,
		float2_t(0.5f, 0.5f),
		fScale * textUiScale);
}

// 성공 연출이 끝난 뒤 요청 당시 이름과 Server가 확정한 단계·성공 문구·확인 버튼 글자를 표시한다.
void CItemUpgradeWindow::RenderItemUpgradeSuccessDetailText()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::SUCCESS != m_eItemUpgradeAttemptResult ||
		// 결과 연출 중에는 상세 글자를 그리지 않는다. Update_ItemUpgrade가 전환 예약을 비운 다음부터 표시한다.
		m_dItemUpgradeResultSettleAt >= 0.0)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	const auto DrawCentered =
		[&](const char_t* pSlotId, const wchar_t* pLabel, f32_t fHeightRatio, const fvector_t& vColor)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. Draw_Text 호출에 필요한 fWidth의 조건을 먼저 확인한다. !m_pItemUpgradeView->Get_SlotRect(pSlotId, fX, fY,
		// fWidth, fHeight)인 경우에는 이 호출을 끝낸다.
		if (!m_pItemUpgradeView->Get_SlotRect(pSlotId, fX, fY, fWidth, fHeight))
		{
			return;
		}

		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pLabel);

		const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * fHeightRatio / vMeasured.y) : 1.f;
		const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.95f / vMeasured.x) : 1.f;
		const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pLabel,
			float2_t((fX + fWidth * 0.5f) * textScaleX, (fY + fHeight * 0.5f) * textScaleY),
			vColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
	};

	// 요청 당시 보관한 장비 이름을 현재 레이아웃의 성공 아이콘 아래 슬롯에 표시한다. 기본 화면과 같은 금주황색·높이 비율을 사용한다.
	const fvector_t vGoldOrange = XMVectorSet(1.0f, 0.5686f, 0.0f, 1.f);

	DrawCentered("ItemUpgrade_SuccessItemNameMarker", m_strItemUpgradeAttemptName.c_str(), 0.95f, vGoldOrange);

	// sequence·world가 일치하고 인벤토리 단계와 대조한 Server 응답의 확정 단계를 표시한다.
	const wstring strReachedLevel = to_wstring(m_iItemUpgradeConfirmedLevel) + L"\xB2E8\xACC4";

	DrawCentered("ItemUpgrade_SuccessGradeMarker", strReachedLevel.c_str(), 0.9f, vGoldOrange);

	// "재련 성공"은 지정된 연두색 #90EE90으로 표시한다.
	const fvector_t vLightGreen = XMVectorSet(0.5647f, 0.9333f, 0.5647f, 1.f); // 색상 #90EE90
	DrawCentered("ItemUpgrade_SuccessStatusMarker", L"\xC7AC\xB828 \xC131\xACF5", 0.9f, vLightGreen);

	// 결과 연출이 끝난 뒤 SuccessOkBtn에 "확인"을 그린다. 기본 버튼과 같은 흰색·높이 0.32 비율을 사용한다.
	DrawCentered("ItemUpgrade_SuccessOkBtn", L"\xD655\xC778", 0.32f, Colors::White);
}

// 유효한 실패 결과의 연출이 끝난 뒤 요청 당시 이름과 실패 문구·확인 버튼 글자를 표시한다. 거절/확인 불가 상태는 이 화면으로 보내지 않는다.
void CItemUpgradeWindow::RenderItemUpgradeFailDetailText()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::FAIL != m_eItemUpgradeAttemptResult ||
		// 결과 연출 중에는 상세 글자를 그리지 않는다. Update_ItemUpgrade가 전환 예약을 비운 다음부터 표시한다.
		m_dItemUpgradeResultSettleAt >= 0.0)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	const auto DrawCentered =
		[&](const char_t* pSlotId, const wchar_t* pLabel, f32_t fHeightRatio, const fvector_t& vColor)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. Draw_Text 호출에 필요한 fWidth의 조건을 먼저 확인한다. !m_pItemUpgradeView->Get_SlotRect(pSlotId, fX, fY,
		// fWidth, fHeight)인 경우에는 이 호출을 끝낸다.
		if (!m_pItemUpgradeView->Get_SlotRect(pSlotId, fX, fY, fWidth, fHeight))
		{
			return;
		}

		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pLabel);

		const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * fHeightRatio / vMeasured.y) : 1.f;
		const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.95f / vMeasured.x) : 1.f;
		const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pLabel,
			float2_t((fX + fWidth * 0.5f) * textScaleX, (fY + fHeight * 0.5f) * textScaleY),
			vColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
	};

	// 실패 화면도 요청 당시 장비 이름과 기본 화면의 금주황색·높이 비율을 사용한다.
	const fvector_t vGoldOrange = XMVectorSet(1.0f, 0.5686f, 0.0f, 1.f);

	DrawCentered("ItemUpgrade_FailItemNameMarker", m_strItemUpgradeAttemptName.c_str(), 0.95f, vGoldOrange);

	// "재련 실패"는 지정된 빨간색 #E82929로 표시한다. 실패 응답은 장비 단계를 올리지 않으므로 도달 단계 문구를 붙이지 않는다.
	const fvector_t vRed = XMVectorSet(0.9098f, 0.1608f, 0.1608f, 1.f); // 색상 #E82929
	DrawCentered("ItemUpgrade_FailStatusMarker", L"\xC7AC\xB828 \xC2E4\xD328", 0.9f, vRed);

	// 결과 연출이 끝난 뒤 FailOkBtn의 "확인"을 기본 버튼과 같은 흰색·높이 0.32 비율로 표시한다.
	DrawCentered("ItemUpgrade_FailOkBtn", L"\xD655\xC778", 0.32f, Colors::White);
}

// 보유 장비의 목록과 선택 장비의 현재·예상 단계 표를 그린다. 인벤토리를 복사해 표시할 뿐 강화 요청이나 상태 변경은 하지 않는다.
void CItemUpgradeWindow::RenderItemUpgradeListText()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::NONE != m_eItemUpgradeAttemptResult)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	auto DrawFit = [&](const char* pSlotId, const wchar_t* pLabel, f32_t fHeightRatio, fvector_t vColor)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pItemUpgradeView->Get_SlotRect(pSlotId, fX, fY, fWidth, fHeight))
		{
			return;
		}

		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pLabel);

		const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * fHeightRatio / vMeasured.y) : 1.f;
		const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.95f / vMeasured.x) : 1.f;
		const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pLabel,
			float2_t(fX * textScaleX, (fY + fHeight * 0.5f) * textScaleY),
			vColor,
			0.f,
			float2_t(0.f, 0.5f),
			fScale * textUiScale);
	};

	// 복제 인벤토리에서 강화 가능한 보유 장비를 모아 최대 여섯 행의 단계·이름을 그린다.
	// 각 글자의 위치는 저작된 슬롯 rect를 사용하며 여기에 없는 장비의 행은 출력하지 않는다.
	const vector<ITEM_UPGRADE_SLOT_INFO> upgradeSlots = BuildItemUpgradeSlots();

	// 단계 글자는 금색 #FFBD4A, 이름은 크림색 #E3C7A1을 사용한다.
	const fvector_t vLevelColor = XMVectorSet(1.0f, 0.7412f, 0.2902f, 1.f);   // 색상 #FFBD4A
	const fvector_t vNameColor = XMVectorSet(0.8902f, 0.7804f, 0.6314f, 1.f); // 색상 #E3C7A1
	for (int32_t i = 0; i < 6 && i < static_cast<int32_t>(upgradeSlots.size()); ++i)
	{
		const string strLevelSlot = "ItemUpgrade_ListLevel" + to_string(i);
		const string strNameSlot = "ItemUpgrade_ListItemName" + to_string(i);
		const wstring strLevel = to_wstring(upgradeSlots[i].iUpgradeLevel) + L"\xB2E8\xACC4"; // "N단계"
		DrawFit(strLevelSlot.c_str(), strLevel.c_str(), 0.765f, vLevelColor);                 // "18단계" (0.85 * 0.9)
		DrawFit(strNameSlot.c_str(), upgradeSlots[i].strName.c_str(), 0.72f, vNameColor);     // 0.8 * 0.9
	}

	// 선택 장비의 Server 인벤토리 단계를 기준으로 최대 일곱 단계 행을 표시한다.
	// 현재 Server 재련 정책의 성공률은 50%이며 이 표는 별도 공격력 보너스를 계산하지 않는다.
	const fvector_t vRowGray = XMVectorSet(0.4039f, 0.4039f, 0.4039f, 1.f);   // #676767
	const fvector_t vSelectedGold = XMVectorSet(1.0f, 0.7412f, 0.2902f, 1.f); // 색상 #FFBD4A
	const int32_t ROW_COUNT = 7;
	const int32_t iSelectedForLadder =
		upgradeSlots.empty() ? -1
							 : std::clamp(m_iItemUpgradeSelectedSlot, 0, static_cast<int32_t>(upgradeSlots.size()) - 1);
	const int32_t iCurrentLevel = (iSelectedForLadder >= 0) ? upgradeSlots[iSelectedForLadder].iUpgradeLevel : 0;
	int32_t ROW_LEVELS[ROW_COUNT];

	for (int32_t i = 0; i < ROW_COUNT; ++i)
	{
		ROW_LEVELS[i] = (std::min)(iCurrentLevel + (ROW_COUNT - 1 - i),
								   static_cast<int32_t>(LostArk::Shared::MAX_EQUIPMENT_UPGRADE_LEVEL));
	}

	for (int32_t i = 0; i < ROW_COUNT; ++i)
	{
		const string strSlot = "ItemUpgrade_GradeRowText" + to_string(i);
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pItemUpgradeView->Get_SlotRect(strSlot.c_str(), fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const bool_t bSelected = (iCurrentLevel == ROW_LEVELS[i]);
		const fvector_t vNumColor = bSelected ? vSelectedGold : vRowGray;
		const fvector_t vStatTextColor = bSelected ? Colors::White : vRowGray;

		const wstring strNum = to_wstring(ROW_LEVELS[i]);
		const wchar_t* pDanggye = L"\xB2E8\xACC4";         // "단계"
		const wstring strStat = L"\xC131\xACF5\xB960 50%"; // 현재 Server 재련 성공률 표시다.

		const float2_t vNumMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strNum.c_str());

		const f32_t fNumScale = (std::min)((vNumMeasured.y > 0.f) ? fHeight * 0.24f / vNumMeasured.y : 1.f,
										   (vNumMeasured.x > 0.f) ? fWidth * 0.3f / vNumMeasured.x : 1.f);

		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strNum.c_str(),
			float2_t((fX + fWidth * 0.15f) * textScaleX, (fY + fHeight * 0.35f) * textScaleY),
			vNumColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fNumScale * textUiScale);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pDanggye,
			float2_t((fX + fWidth * 0.15f) * textScaleX, (fY + fHeight * 0.65f) * textScaleY),
			vNumColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fNumScale * textUiScale);

		const float2_t vStatMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strStat.c_str());

		const f32_t fStatScale = (vStatMeasured.y > 0.f) ? (fHeight * 0.18f / vStatMeasured.y) : 1.f;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strStat.c_str(),
			float2_t((fX + fWidth * 0.35f) * textScaleX, (fY + fHeight * 0.5f) * textScaleY),
			vStatTextColor,
			0.f,
			float2_t(0.f, 0.5f),
			fStatScale * textUiScale);
	}
}

// 창 닫기·Level 전환이 WAITING 반복음을 멈추고 현재 요청/결과 표시를 비운다.
// Server 인벤토리는 바꾸지 않으며 STATIC 슬롯만 숨긴다.
void CItemUpgradeWindow::Hide_ItemUpgrade()
{
	// 판단 1. ITEM_UPGRADE_ATTEMPT_RESULT::WAITING 상태에 들어온 경우의 동작은 Stop_LoopingSound 호출로 처리한다.
	if (ITEM_UPGRADE_ATTEMPT_RESULT::WAITING == m_eItemUpgradeAttemptResult)
	{
		CGameInstance::Get().Stop_LoopingSound();
	}

	m_iPendingItemUpgradeRequest = 0;
	m_eItemUpgradeAttemptResult = ITEM_UPGRADE_ATTEMPT_RESULT::NONE;

	// 판단 2. m_pItemUpgradeView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pItemUpgradeView)
	{
		return;
	}

	for (const char_t* pSlotId : ITEM_UPGRADE_ALL_SLOTS)
	{
		m_pItemUpgradeView->Set_SlotVisible(pSlotId, false);
	}
}

// 일반 재련 화면의 장비 행 클릭을 선택 index와 표시 아이콘에 반영한다.
// 목록을 복제 인벤토리에서 다시 구성해 사라진 항목을 제외하고 최대 여섯 행의 sprite와 선택 범위를 맞춘다.
void CItemUpgradeWindow::Update_ItemUpgradeSelection()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::NONE != m_eItemUpgradeAttemptResult)
	{
		return;
	}

	const vector<ITEM_UPGRADE_SLOT_INFO> upgradeSlots = BuildItemUpgradeSlots();

	SyncItemUpgradeSlotSprites(*m_pItemUpgradeView, upgradeSlots, m_iItemUpgradeSelectedSlot);
	f32_t fListX = 0.f, fListY = 0.f, fListWidth = 0.f, fListHeight = 0.f;

	if (!m_pItemUpgradeView->Get_SlotRect("ItemUpgrade_LeftListBg", fListX, fListY, fListWidth, fListHeight))
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pItemUpgradeView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pItemUpgradeView->Get_ResolutionHeight();

	for (int32_t i = 0; i < 6 && i < static_cast<int32_t>(upgradeSlots.size()); ++i)
	{
		const string strGradeBgSlot = "ItemUpgrade_ListGradeBg" + to_string(i);
		f32_t fRowX = 0.f, fRowY = 0.f, fRowWidth = 0.f, fRowHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pItemUpgradeView->Get_SlotRect(strGradeBgSlot.c_str(), fRowX, fRowY, fRowWidth, fRowHeight))
		{
			continue;
		}

		// 아이콘의 좁은 rect 대신 목록 배경의 X·폭과 각 행의 Y·높이로 판정해 이름 부분을 눌러도 같은 행을 선택한다.
		const bool_t bHovered = Router.Is_Hovered(fListX, fRowY, fListWidth, fRowHeight, fRefWidth, fRefHeight);

		if (!bHovered)
		{
			continue;
		}

		Router.Claim_Mouse_This_Frame();

		if (!Router.Is_Clicked(fListX, fRowY, fListWidth, fRowHeight, fRefWidth, fRefHeight))
		{
			continue;
		}

		Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);
		m_iItemUpgradeSelectedSlot = i;

		f32_t fTargetX = 0.f, fTargetY = 0.f, fTargetWidth = 0.f, fTargetHeight = 0.f;

		if (m_pItemUpgradeView->Get_SlotRect(strGradeBgSlot.c_str(), fTargetX, fTargetY, fTargetWidth, fTargetHeight))
		{
			m_pItemUpgradeView->Set_SlotPosition("ItemUpgrade_ListSelectedExample", fTargetX, fTargetY);
		}

		m_pItemUpgradeView->Set_SlotTexture("ItemUpgrade_SelectedItemIcon", upgradeSlots[i].strIconPath);
		break;
	}
}

// 성장 버튼 클릭은 Client의 게이지 연출만 다시 시작한다. Server 재련 요청은 100% 이후 별도 재련 버튼이 제출한다.
void CItemUpgradeWindow::Update_ItemUpgradeGrowButton()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::NONE != m_eItemUpgradeAttemptResult || BuildItemUpgradeSlots().empty())
	{
		return;
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ResolutionWidth 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pItemUpgradeView->Get_SlotRect("ItemUpgrade_LevelUpBtn", fX, fY, fWidth, fHeight))
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pItemUpgradeView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pItemUpgradeView->Get_ResolutionHeight();

	// 판단 2. Play_UISound 호출에 필요한 fWidth의 조건을 먼저 확인한다. !Router.Is_Hovered(fX, fY, fWidth, fHeight,
	// fRefWidth, fRefHeight)인 경우에는 이 호출을 끝낸다.
	if (!Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		return;
	}

	Router.Claim_Mouse_This_Frame();

	if (!Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		return;
	}

	Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);

	// 성장 표시를 매번 0에서 다시 시작한다. 완료 상태의 장식·alpha·예약 시간을 함께 초기화해 이전 100% 표시가 남지 않게 한다.
	m_iItemUpgradePreviousPercent = 0;
	m_bItemUpgradeGrowing = true;
	m_dItemUpgradeGrowStartSeconds = Product_Now_Seconds();
	m_bItemUpgradeCoreFlashPending = true;
	m_dItemUpgradeShockwaveScheduledAt = -1.0;
	m_dItemUpgradeCompleteRevealStartSeconds = -1.0;
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_WingedRingGold", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_LevelUpMotion2Big", false);
	m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_WingedRingGold", 0.f);
	m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_LevelUpMotion2Big", 0.f);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_CompleteEffect", false);

	const filesystem::path growSoundPath =
		CRuntimeAssetRoot::Resolve(L"Sound/UI/Enhancement/sys_enhance_levelup_growup_full1__465402134.wav");

	CGameInstance::Get().Play_Sound(growSoundPath.wstring(), 1.f);
}

// 성장 완료 화면의 클릭을 Bern command sink에 재련 요청으로 제출한다.
// 아이템 ID·장착 슬롯·예상 단계를 요청에 넣고 결과 표시용 이름·아이콘을 값으로 보관한다. 실제 단계 변경은 Server 응답을 따른다.
void CItemUpgradeWindow::Update_ItemUpgradeReforgeButton()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible || m_bItemUpgradeGrowing ||
		100 != m_iItemUpgradePreviousPercent || ITEM_UPGRADE_ATTEMPT_RESULT::NONE != m_eItemUpgradeAttemptResult ||
		BuildItemUpgradeSlots().empty())
	{
		return;
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ResolutionWidth 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pItemUpgradeView->Get_SlotRect("ItemUpgrade_ReforgeButton", fX, fY, fWidth, fHeight))
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pItemUpgradeView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pItemUpgradeView->Get_ResolutionHeight();

	// 판단 2. Play_UISound 호출에 필요한 fWidth의 조건을 먼저 확인한다. !Router.Is_Hovered(fX, fY, fWidth, fHeight,
	// fRefWidth, fRefHeight)인 경우에는 이 호출을 끝낸다.
	if (!Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		return;
	}

	Router.Claim_Mouse_This_Frame();

	if (!Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		return;
	}

	Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);

	// 요청 직전 목록을 다시 읽고 캐릭터 저장·복원 대기 중에는 명령을 만들지 않는다. sequence가 0으로 소진된 경우도 제출하지 않는다.
	const vector<ITEM_UPGRADE_SLOT_INFO> slots = BuildItemUpgradeSlots();

	if (slots.empty() || !m_iNextItemUpgradeRequest || CCharacterSelectionState::Is_WorldStateSyncPending())
	{
		return;
	}

	const auto& item = slots[std::clamp(m_iItemUpgradeSelectedSlot, 0, static_cast<int32_t>(slots.size()) - 1)];
	auto* bern = CLevel_Bern::Get_Active();
	const auto sink = bern ? bern->Get_PlayerCommandSink() : nullptr;
	LostArk::Shared::C2S_UPGRADE_EQUIPMENT request{};
	request.iRequestSequence = m_iNextItemUpgradeRequest++;
	request.strItemId = item.strItemId;
	request.eSlot = item.eSlot;
	request.iExpectedUpgradeLevel = item.iUpgradeLevel;
	m_strItemUpgradeAttemptItemId = item.strItemId;
	m_strItemUpgradeAttemptIcon = item.strIconPath;
	m_strItemUpgradeAttemptName = item.strName;
	m_eItemUpgradeAttemptSlot = item.eSlot;
	m_iItemUpgradeConfirmedLevel = item.iUpgradeLevel;
	m_bItemUpgradePendingAttemptSuccess = false;

	// 요청 번호는 제출 시도 전에 이미 증가한다. 실제 제출 성공 때만 pending sequence를 보관하며 실패도 대기 화면의 확인 불가 상태로 보여준다.
	const bool submitted = CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::BERN) && sink &&
						   sink->Request_UpgradeEquipment(request);

	m_iPendingItemUpgradeRequest = submitted ? request.iRequestSequence : 0;
	m_dItemUpgradeRequestDeadline = Product_Now_Seconds() + 5.0;
	m_bItemUpgradeResultUnavailable = !submitted;
	m_eItemUpgradeAttemptResult = ITEM_UPGRADE_ATTEMPT_RESULT::WAITING;
	// 대기 화면을 준비하면서 성장 게이지를 0으로 되돌리고 중앙 기본 패널의 아이콘·버튼을 숨긴다.
	// 전송 실패도 WAITING 상태로 들어가지만 대기 문양·반복 사운드는 켜지 않고 결과 확인 불가 문구를 표시한다.
	Reset_ItemUpgradeIdleGauge();
	Set_ItemUpgradeCenterPanelVisible(false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitBg", true);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitEmblem", submitted);
	m_pItemUpgradeView->Restart_Animation("ItemUpgrade_ResultWaitEmblem");

	// 이 UI 반복 사운드 경로는 Level BGM과 분리되어 있다. 실제 제출에 성공한 경우에만 재생을 시작한다.
	const filesystem::path waitSoundPath =
		CRuntimeAssetRoot::Resolve(L"Sound/UI/Enhancement/sys_enhance_3_waiting1__95424590.wav");

	if (submitted)
	{
		CGameInstance::Get().Play_LoopingSound(waitSoundPath.wstring(), 1.f);
	}
}

// Update_ItemUpgrade가 pending sequence와 Bern world가 일치하는 응답을 현재 인벤토리와 대조한다.
// 일치하는 응답의 거절·항목 부재·단계 불일치는 확인 불가로 처리한다. 일치하는 응답이 없을 때 Bern 이탈·기한 도달을 검사하며 시간 초과가 서버 명령 취소를 뜻하지는 않는다.
void CItemUpgradeWindow::Update_ItemUpgradeServerResult()
{
	if (!m_iPendingItemUpgradeRequest)
	{
		return;
	}

	const auto& hud = CCombatHUDViewModel::Get();

	const auto& result = hud.Get_UpgradeEquipmentResult();
	const bool inBern = CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::BERN) && CLevel_Bern::Get_Active() &&
						hud.Get_Player().isValid;

	// 판단 1. Server는 인벤토리 snapshot을 결과보다 먼저 같은 reliable 묶음에 담는다.
	// 여기서는 해당 장비의 현재 복제 단계가 응답 단계와 맞는지 확인하고, 거절과 정상 실패를 구분한다.
	if (inBern && result.iRequestSequence == m_iPendingItemUpgradeRequest && result.eWorldId == WORLD_ID::BERN)
	{
		const auto& items = hud.Get_Inventory().Items;
		const auto item = std::find_if(
			items.begin(),
			items.end(),
			[this](const INVENTORY_ITEM_SNAPSHOT& entry)
			{
				return entry.strItemId == m_strItemUpgradeAttemptItemId &&
					   entry.eEquippedSlot == m_eItemUpgradeAttemptSlot;
			});

		m_bItemUpgradeResultUnavailable = result.eResult == EQUIPMENT_UPGRADE_RESULT::REJECTED || item == items.end() ||
										  item->iUpgradeLevel != result.iUpgradeLevel;
		m_bItemUpgradePendingAttemptSuccess =
			!m_bItemUpgradeResultUnavailable && result.eResult == EQUIPMENT_UPGRADE_RESULT::SUCCEEDED;
		m_iItemUpgradeConfirmedLevel = result.iUpgradeLevel;
		m_iPendingItemUpgradeRequest = 0;
	}
	else if (!inBern || Product_Now_Seconds() >= m_dItemUpgradeRequestDeadline)
	{
		m_iPendingItemUpgradeRequest = 0;
		m_bItemUpgradeResultUnavailable = true;
	}

	if (m_bItemUpgradeResultUnavailable)
	{
		CGameInstance::Get().Stop_LoopingSound();
		m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitEmblem", false);
	}
}

// 응답 대기가 끝난 WAITING 화면을 누르면 확인 불가는 기본 창을 다시 열고, 유효 결과는 성공/실패 연출로 넘어간다.
// 이 함수는 저장된 결과를 공개하며 재련 성공 여부를 다시 추첨하지 않는다.
void CItemUpgradeWindow::Update_ItemUpgradeResultWaitClick()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		ITEM_UPGRADE_ATTEMPT_RESULT::WAITING != m_eItemUpgradeAttemptResult || m_iPendingItemUpgradeRequest ||
		!CUIInputRouter::Get().Is_LeftClickEdge())
	{
		return;
	}

	// 응답이 끝난 WAITING 화면의 왼쪽 클릭 edge를 확인하고 이번 프레임 마우스를 점유한다.
	// 이 경로는 rect 기반 Is_Clicked를 호출하지 않으며, 다른 재련 버튼은 각자의 상태 조건으로 입력을 건너뛴다.
	CUIInputRouter::Get().Claim_Mouse_This_Frame();

	if (m_bItemUpgradeResultUnavailable)
	{
		m_bItemUpgradePreviewVisible = false;
		Hide_ItemUpgrade();
		Open();
		return;
	}

	// 판단 1. 대기 배경을 유지한 채 성공/실패 연출을 시작하고 4초 뒤 상세 표시 전환을 예약한다.
	// 현재 ItemUpgradeUI.json의 두 결과 flipbook은 각각 120장·30fps이며, 상세 전환은 Update_ItemUpgrade의 시계 검사에서 수행한다.
	// 이 상수는 실제 animation 완료 통지를 기다리는 값이 아니므로 JSON 재생 길이와 함께 유지해야 한다.
	constexpr f64_t RESULT_BURST_DURATION_SECONDS = 120.0 / 30.0;

	m_dItemUpgradeResultSettleAt = Product_Now_Seconds() + RESULT_BURST_DURATION_SECONDS;

	const bool_t bSuccess = m_bItemUpgradePendingAttemptSuccess;

	m_eItemUpgradeAttemptResult = bSuccess ? ITEM_UPGRADE_ATTEMPT_RESULT::SUCCESS : ITEM_UPGRADE_ATTEMPT_RESULT::FAIL;
	// 대기 문양을 숨기고 성공/실패 효과 중 하나만 켠 뒤 처음부터 재생한다. 넓은 SuccessModalBg/FailModalBg는 여기서 켜지 않는다.
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitEmblem", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessEffect", bSuccess);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailEffect", !bSuccess);

	if (bSuccess)
	{
		m_pItemUpgradeView->Restart_Animation("ItemUpgrade_SuccessEffect");
	}
	else
	{
		m_pItemUpgradeView->Restart_Animation("ItemUpgrade_FailEffect");
	}

	CGameInstance::Get().Stop_LoopingSound();

	// 성공은 세 파일 중 난수 나머지값, 실패는 두 파일 중 난수 나머지값으로 사운드를 고른다.
	// 함수 static 난수 상태는 메인 UI 호출 흐름에서 사용하며 이번 사운드 선택은 Server 재련 결과와 무관하다.
	static std::mt19937 s_itemUpgradeResultSoundRng{std::random_device{}()};

	if (bSuccess)
	{
		static const wchar_t* const SUCCESS_SOUNDS[] = {
			L"Sound/UI/Enhancement/sys_enhance_1_success1__168050678.wav",
			L"Sound/UI/Enhancement/sys_enhance_2_success1__225949772.wav",
			L"Sound/UI/Enhancement/sys_enhance_4_success1__596670890.wav",
		};
		const filesystem::path soundPath =
			CRuntimeAssetRoot::Resolve(SUCCESS_SOUNDS[s_itemUpgradeResultSoundRng() % 3u]);

		CGameInstance::Get().Play_Sound(soundPath.wstring(), 1.f);
	}
	else
	{
		static const wchar_t* const FAIL_SOUNDS[] = {
			L"Sound/UI/Enhancement/sys_enhance_3_casting_fail1__668013724.wav",
			L"Sound/UI/Enhancement/sys_enhance_4_casting_fail1__490424786.wav",
		};
		const filesystem::path soundPath = CRuntimeAssetRoot::Resolve(FAIL_SOUNDS[s_itemUpgradeResultSoundRng() % 2u]);
		CGameInstance::Get().Play_Sound(soundPath.wstring(), 1.f);
	}
}

// 결과 연출이 끝난 SUCCESS/FAIL 화면의 확인 버튼을 처리해 기본 재련 화면으로 복귀한다.
void CItemUpgradeWindow::Update_ItemUpgradeResultOkButton()
{
	if (nullptr == m_pItemUpgradeView || !m_bItemUpgradePreviewVisible ||
		(ITEM_UPGRADE_ATTEMPT_RESULT::SUCCESS != m_eItemUpgradeAttemptResult &&
		 ITEM_UPGRADE_ATTEMPT_RESULT::FAIL != m_eItemUpgradeAttemptResult) ||
		// 결과 연출 종료 시각이 아직 예약되어 있으면 확인 버튼의 입력을 받지 않는다.
		m_dItemUpgradeResultSettleAt >= 0.0)
	{
		return;
	}

	const char_t* pOkButtonSlotId = ITEM_UPGRADE_ATTEMPT_RESULT::SUCCESS == m_eItemUpgradeAttemptResult
										? "ItemUpgrade_SuccessOkBtn"
										: "ItemUpgrade_FailOkBtn";

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// 판단 1. Get_ResolutionWidth 호출은 Get_SlotRect 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_pItemUpgradeView->Get_SlotRect(pOkButtonSlotId, fX, fY, fWidth, fHeight))
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pItemUpgradeView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pItemUpgradeView->Get_ResolutionHeight();

	// 판단 2. Play_UISound 호출에 필요한 fWidth의 조건을 먼저 확인한다. !Router.Is_Hovered(fX, fY, fWidth, fHeight,
	// fRefWidth, fRefHeight)인 경우에는 이 호출을 끝낸다.
	if (!Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		return;
	}

	Router.Claim_Mouse_This_Frame();

	if (!Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
	{
		return;
	}

	Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);

	m_eItemUpgradeAttemptResult = ITEM_UPGRADE_ATTEMPT_RESULT::NONE;
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitBg", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_ResultWaitEmblem", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessModalBg", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessOkBtn", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailModalBg", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailOkBtn", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessEffect", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailEffect", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessDiamondWinged", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessDiamondFrame", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_SuccessItemIconMarker", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailDiamondFrame", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_FailItemIconMarker", false);

	// 결과 확인 뒤 성장 게이지를 0으로 돌리고 가려 둔 기본 재련 패널을 다시 연다. Server 장비 단계는 응답으로 확정된 값을 유지한다.
	Reset_ItemUpgradeIdleGauge();
	Set_ItemUpgradeCenterPanelVisible(true);
}

// 성장·연출 예약 시간을 초기화하고 완료 장식을 숨긴다. 호출자가 유효한 m_pItemUpgradeView를 보장한다.
// 요청 sequence·확정 장비 단계·결과 enum 자체를 취소하는 함수는 아니다.
void CItemUpgradeWindow::Reset_ItemUpgradeIdleGauge()
{
	m_iItemUpgradePreviousPercent = 0;
	m_bItemUpgradeGrowing = false;
	m_dItemUpgradeGrowStartSeconds = -1.0;
	m_bItemUpgradeCoreFlashPending = false;
	m_dItemUpgradeShockwaveScheduledAt = -1.0;
	m_dItemUpgradeCompleteRevealStartSeconds = -1.0;
	m_dItemUpgradeResultSettleAt = -1.0;
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_WingedRingGold", false);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_LevelUpMotion2Big", false);
	m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_WingedRingGold", 0.f);
	m_pItemUpgradeView->Set_SlotAlpha("ItemUpgrade_LevelUpMotion2Big", 0.f);
	m_pItemUpgradeView->Set_SlotVisible("ItemUpgrade_CompleteEffect", false);
}

// 기본 중앙 패널의 지정 슬롯만 같은 visible 값으로 바꾼다. 목록·결과 배경 등 이 배열 밖 슬롯은 각 화면 전환이 관리한다.
void CItemUpgradeWindow::Set_ItemUpgradeCenterPanelVisible(bool_t bVisible)
{
	if (nullptr == m_pItemUpgradeView)
	{
		return;
	}

	constexpr const char_t* CENTER_PANEL_SLOTS[] = {
		"ItemUpgrade_WindowBg",
		"ItemUpgrade_PanelBg",
		"ItemUpgrade_RecipeIconBgExample",
		"ItemUpgrade_RecipeMaterial0",
		"ItemUpgrade_RecipeAmount0",
		"ItemUpgrade_RecipeIconBg1",
		"ItemUpgrade_RecipeMaterial1",
		"ItemUpgrade_RecipeAmount1",
		"ItemUpgrade_RecipeIconBg2",
		"ItemUpgrade_RecipeMaterial2",
		"ItemUpgrade_RecipeAmount2",
		"ItemUpgrade_DecoIcon",
		"ItemUpgrade_GaugeFill",
		"ItemUpgrade_SelectedItemIconBounds",
		"ItemUpgrade_SelectedItemIcon",
		"ItemUpgrade_LevelUpBtn",
		"ItemUpgrade_EquipExpPageLine",
		"ItemUpgrade_ReforgeButton",
		"ItemUpgrade_LevelArrowBase",
		"ItemUpgrade_LevelArrow",
	};

	for (const char_t* pSlotId : CENTER_PANEL_SLOTS)
	{
		m_pItemUpgradeView->Set_SlotVisible(pSlotId, bVisible);
	}

	// 판단 1. 숨길 때만 완료 효과 목록도 함께 내린다. 다시 보일 시점은 성장 입력과 Update_ItemUpgrade의 시간 처리가 결정한다.
	if (!bVisible)
	{
		constexpr const char_t* CENTER_PANEL_EFFECT_SLOTS[] = {
			"ItemUpgrade_WingedRingGold",
			"ItemUpgrade_LevelUpMotion2Big",
			"ItemUpgrade_SmeltGlow",
			"ItemUpgrade_CoreFlash",
			"ItemUpgrade_ShockwaveRing",
			"ItemUpgrade_CompleteEffect",
			"ItemUpgrade_WingDecoFade",
		};

		for (const char_t* pSlotId : CENTER_PANEL_EFFECT_SLOTS)
		{
			m_pItemUpgradeView->Set_SlotVisible(pSlotId, false);
		}
	}
}
NS_END
